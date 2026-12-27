#include "ipc/live_bridge.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <future>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <nng/nng.h>
#include <nng/supplemental/http/http.h>
#include <spdlog/spdlog.h>

#include "core/json_reader.h"
#include "core/json_writer.h"
#include "io/npy.h"
#include "ipc/discovery.h"
#include "ipc/live_data.h"

namespace
{
    // the largest npy chunk one response carries
    constexpr std::size_t CHUNK_BYTES = 8 * 1024 * 1024;

    // the cache budget the materialized snapshots share
    constexpr std::size_t CACHE_BYTES = 256 * 1024 * 1024;

    // how long a handler waits for the ui thread
    constexpr std::chrono::seconds UI_TIMEOUT{5};

    // the protocol version the endpoint speaks
    constexpr int PROTOCOL_VERSION = 1;

    // the query parameters one request carries
    struct Query
    {
        // the first sample the chunk starts at
        std::uint64_t offset = 0;

        // the sample count the caller requested
        std::optional<std::uint64_t> count;

        // the revision the caller read from the listing
        std::optional<std::uint64_t> revision;

        // the expression a measurement request names
        std::optional<std::string> expression;

        // the measurement operation a request names
        std::optional<std::string> operation;

        // the optional step index a measurement request names
        std::optional<std::uint64_t> step;

        // the optional inclusive lower abscissa bound
        std::optional<double> from;

        // the optional inclusive upper abscissa bound
        std::optional<double> to;

        // whether a parameter failed to decode or parse
        bool malformed = false;
    };

    // the result of resolving the datasets of one window
    struct WindowDatasets
    {
        // whether the window still exists
        bool found = false;

        // whether the ui thread did not answer in time
        bool unavailable = false;

        // the datasets the window shows
        std::vector<studio::LiveDatasetDescriptor> datasets;
    };

    // the result of resolving the Fourier tables of one dataset
    struct WindowFourier
    {
        // whether the window still exists
        bool found = false;

        // whether the ui thread did not answer in time
        bool unavailable = false;

        // the tables the dataset carries
        std::vector<fourier::SignalTable> tables;
    };

    // the result of reading the current revision of one dataset
    struct RevisionResult
    {
        // whether the dataset still exists
        bool found = false;

        // whether the ui thread did not answer in time
        bool unavailable = false;

        // the revision the dataset carries
        std::uint64_t revision = 0;
    };

    // the result of resolving one dataset snapshot
    struct SnapshotResult
    {
        // the outcomes a snapshot request can produce
        enum class Status
        {
            Ok,
            Missing,
            Stale,
            Unavailable
        };

        // the outcome the lookup produced
        Status status = Status::Missing;

        // the revision the dataset currently carries
        std::uint64_t current_revision = 0;

        // the materialized dataset
        studio::LiveDatasetSnapshot snapshot;
    };

    // split one request path into its non-empty segments
    std::vector<std::string> split_path(const std::string_view path) {
        // the segments the path carries
        std::vector<std::string> segments;
        // the start of the segment under construction
        std::size_t start = 0;
        // walk the path
        while (start < path.size()) {
            // the next separator
            const std::size_t slash = path.find('/', start);
            // the segment ends at the separator or at the end of the path
            const std::size_t end = slash == std::string_view::npos ? path.size() : slash;
            // skip empty segments, which a leading or repeated slash produces
            if (end > start)
                segments.emplace_back(path.substr(start, end - start));
            // the last segment ends the walk
            if (slash == std::string_view::npos)
                break;
            // continue after the separator
            start = slash + 1;
        }
        // hand out the segments
        return segments;
    }

    // parse one unsigned parameter
    std::optional<std::uint64_t> parse_unsigned(const std::string_view text) {
        // an empty value names no number
        if (text.empty())
            return std::nullopt;
        // the value under construction
        std::uint64_t value = 0;
        // parse the complete token
        const std::from_chars_result result = std::from_chars(text.data(), text.data() + text.size(), value);
        // a failed or partial parse names no number
        if (result.ec != std::errc{} || result.ptr != text.data() + text.size())
            return std::nullopt;
        // hand out the value
        return value;
    }

    // decode one percent-encoded query component
    std::optional<std::string> decode_query_component(const std::string_view text) {
        // decode the characters one at a time
        std::string decoded;
        decoded.reserve(text.size());
        // walk the encoded text
        for (std::size_t index = 0; index < text.size(); ++index) {
            // read one source character
            const char character = text[index];
            // convert plus into a space for form-style queries
            if (character == '+') {
                decoded.push_back(' ');
                continue;
            }
            // copy an unescaped character
            if (character != '%') {
                decoded.push_back(character);
                continue;
            }
            // require two hexadecimal digits after the escape
            if (index + 2 >= text.size())
                return std::nullopt;
            // parse the first hexadecimal digit
            const auto hex_value = [](const char digit) -> std::optional<unsigned> {
                // decode a decimal digit
                if (digit >= '0' && digit <= '9')
                    return static_cast<unsigned>(digit - '0');
                // decode a lower hexadecimal digit
                if (digit >= 'a' && digit <= 'f')
                    return static_cast<unsigned>(digit - 'a' + 10);
                // decode an upper hexadecimal digit
                if (digit >= 'A' && digit <= 'F')
                    return static_cast<unsigned>(digit - 'A' + 10);
                // reject a non-hexadecimal digit
                return std::nullopt;
            };
            // parse both digits
            const std::optional<unsigned> high = hex_value(text[index + 1]);
            const std::optional<unsigned> low = hex_value(text[index + 2]);
            // reject an invalid escape
            if (!high.has_value() || !low.has_value())
                return std::nullopt;
            // append the decoded byte
            decoded.push_back(static_cast<char>((*high << 4) | *low));
            // skip the consumed digits
            index += 2;
        }
        // hand out the decoded text
        return decoded;
    }

    // report whether a string carries only whitespace
    bool is_blank(const std::string_view text) {
        // find any non-whitespace character
        return std::none_of(text.begin(), text.end(), [](const char character) { return std::isspace(static_cast<unsigned char>(character)) == 0; });
    }

    // parse one floating point query component
    std::optional<double> parse_double(const std::string_view text) {
        // an empty value names no number
        if (text.empty())
            return std::nullopt;
        // copy the token for the C parser
        const std::string owned(text);
        // parse the complete token
        char* end = nullptr;
        // convert the value
        const double value = std::strtod(owned.c_str(), &end);
        // reject a partial or non-finite value
        if (end == owned.c_str() || *end != '\0' || !std::isfinite(value))
            return std::nullopt;
        // hand out the value
        return value;
    }

    // parse the query string of one request
    Query parse_query(const std::string_view text) {
        // the query under construction
        Query query;
        // the start of the pair under construction
        std::size_t start = 0;
        // walk the pairs
        while (start < text.size()) {
            // the next pair separator
            const std::size_t ampersand = text.find('&', start);
            // the pair ends at the separator or at the end of the text
            const std::size_t end = ampersand == std::string_view::npos ? text.size() : ampersand;
            // the pair text
            const std::string_view pair = text.substr(start, end - start);
            // the key and value separator
            const std::size_t equals = pair.find('=');
            // a pair without a value is ignored
            if (equals != std::string_view::npos) {
                // the parameter name
                const std::string_view key = pair.substr(0, equals);
                // the parameter value
                const std::string_view value = pair.substr(equals + 1);
                // decode string parameters and numeric values on demand
                const std::optional<std::string> decoded = decode_query_component(value);
                // reject a malformed escape sequence
                if (!decoded.has_value()) {
                    query.malformed = true;
                }
                // parse the known parameters
                else if (key == "offset") {
                    // keep a valid offset
                    if (const std::optional<std::uint64_t> parsed = parse_unsigned(*decoded); parsed.has_value())
                        query.offset = *parsed;
                }
                // the count limits the chunk
                else if (key == "count") {
                    // keep a valid count
                    if (const std::optional<std::uint64_t> parsed = parse_unsigned(*decoded); parsed.has_value())
                        query.count = *parsed;
                }
                // the revision ties the request to the listing
                else if (key == "revision") {
                    // keep a valid revision
                    if (const std::optional<std::uint64_t> parsed = parse_unsigned(*decoded); parsed.has_value())
                        query.revision = *parsed;
                    else
                        query.malformed = true;
                }
                // the expression names the measurement expression
                else if (key == "expression") {
                    query.expression = *decoded;
                }
                // the operation names the measurement reduction
                else if (key == "operation") {
                    query.operation = *decoded;
                }
                // the step selects one sweep step
                else if (key == "step") {
                    // keep a valid step
                    if (const std::optional<std::uint64_t> parsed = parse_unsigned(*decoded); parsed.has_value())
                        query.step = *parsed;
                    else
                        query.malformed = true;
                }
                // the lower range bound filters samples
                else if (key == "from") {
                    // keep a valid bound
                    if (const std::optional<double> parsed = parse_double(*decoded); parsed.has_value())
                        query.from = *parsed;
                    else
                        query.malformed = true;
                }
                // the upper range bound filters samples
                else if (key == "to") {
                    // keep a valid bound
                    if (const std::optional<double> parsed = parse_double(*decoded); parsed.has_value())
                        query.to = *parsed;
                    else
                        query.malformed = true;
                }
            }
            // the last pair ends the walk
            if (ampersand == std::string_view::npos)
                break;
            // continue after the separator
            start = ampersand + 1;
        }
        // hand out the query
        return query;
    }

    // hand out the utf-8 bytes of a path
    std::string path_text(const std::filesystem::path& path) {
        // the utf-8 representation the json string carries
        const std::u8string text = path.u8string();
        // hand out the bytes
        return std::string(reinterpret_cast<const char*>(text.data()), text.size());
    }

    // hand out the name of one plot type
    const char* plot_type_name(const PlotType type) {
        // every analysis names its marker
        switch (type) {
        case PlotType::TRANSIENT:
            return "TRANSIENT";
        case PlotType::AC:
            return "AC";
        case PlotType::DC:
            return "DC";
        case PlotType::NOISE:
            return "NOISE";
        case PlotType::DC_OPERATING_POINT:
            return "DC_OPERATING_POINT";
        case PlotType::FFT:
            return "FFT";
        case PlotType::FOURIER:
            return "FOURIER";
        case PlotType::PCE:
            return "PCE";
        default:
            return "UNKNOWN";
        }
    }

    // hand out the name of one abscissa scale
    const char* abscissa_scale_name(const AbscissaScale scale) {
        // every scale names its marker
        switch (scale) {
        case AbscissaScale::DECADE:
            return "DECADE";
        case AbscissaScale::OCTAVE:
            return "OCTAVE";
        default:
            return "LINEAR";
        }
    }

    // hand out the name of one chart kind
    const char* chart_kind_name(const ChartKind kind) { return kind == ChartKind::SMITH ? "smith" : "xy"; }

    // write one array descriptor
    void write_array_descriptor(JsonWriter& writer, const studio::LiveArrayDescriptor& array) {
        // open the descriptor object
        writer.begin_object();
        // the endpoint key
        writer.key("key").string(array.key);
        // the expression the array carries
        writer.key("name").string(array.name);
        writer.key("unit").string(array.unit);
        // the value type the npy chunk uses
        writer.key("dtype").string(array.complex ? "complex128" : "float64");
        // the total size across every step
        writer.key("samples").unsigned_integer(array.samples);
        // the per-step slices
        writer.key("steps").begin_array();
        for (const std::pair<std::size_t, std::size_t>& step : array.steps) {
            // open one slice
            writer.begin_object();
            writer.key("start").unsigned_integer(step.first);
            writer.key("end").unsigned_integer(step.second);
            writer.end_object();
        }
        writer.end_array();
        // close the descriptor
        writer.end_object();
    }

    // write one chart selection
    void write_chart_state(JsonWriter& writer, const studio::LiveChartState& chart) {
        // open the chart object
        writer.begin_object();
        // the plane the chart draws
        writer.key("kind").string(chart_kind_name(chart.kind));
        // the plotted series
        writer.key("expressions").begin_array();
        for (const std::string& expression : chart.expressions)
            writer.string(expression);
        writer.end_array();
        // the active steps
        writer.key("steps").begin_array();
        for (const std::size_t step : chart.steps)
            writer.unsigned_integer(step);
        writer.end_array();
        // the zoom window the chart applies
        writer.key("zoom").begin_object();
        writer.key("left").number(chart.zoom.left);
        writer.key("top").number(chart.zoom.top);
        writer.key("right").number(chart.zoom.right);
        writer.key("bottom").number(chart.zoom.bottom);
        writer.end_object();
        // close the chart object
        writer.end_object();
    }

    // write one dataset descriptor
    void write_dataset_descriptor(JsonWriter& writer, const studio::LiveDatasetDescriptor& dataset) {
        // open the dataset object
        writer.begin_object();
        // the identity the endpoints name
        writer.key("id").integer(dataset.id);
        writer.key("title").string(dataset.title);
        writer.key("kind").string(chart_kind_name(dataset.kind));
        // the analysis and scale the parser reported
        writer.key("plot_type").string(plot_type_name(dataset.plot_type));
        writer.key("abscissa_scale").string(abscissa_scale_name(dataset.abscissa_scale));
        writer.key("is_complex").boolean(dataset.is_complex);
        // the revision a snapshot must match
        writer.key("revision").unsigned_integer(dataset.revision);
        // the source file and its ownership
        writer.key("source").begin_object();
        writer.key("file").string(path_text(dataset.source_file));
        writer.key("temp").boolean(dataset.temporary_source);
        writer.end_object();
        // the step metadata
        writer.key("step_info").begin_object();
        writer.key("count").unsigned_integer(dataset.step_count);
        writer.key("keys").begin_array();
        for (const std::string& key : dataset.step_keys)
            writer.string(key);
        writer.end_array();
        writer.key("values").begin_array();
        for (const std::vector<double>& values : dataset.step_values) {
            // open one parameter row
            writer.begin_array();
            for (const double value : values)
                writer.number(value);
            writer.end_array();
        }
        writer.end_array();
        writer.end_object();
        // the abscissa and signals
        writer.key("abscissa");
        write_array_descriptor(writer, dataset.abscissa);
        writer.key("expressions").begin_array();
        for (const studio::LiveArrayDescriptor& expression : dataset.expressions)
            write_array_descriptor(writer, expression);
        writer.end_array();
        // the chart selection
        writer.key("charts").begin_array();
        for (const studio::LiveChartState& chart : dataset.charts)
            write_chart_state(writer, chart);
        writer.end_array();
        // whether a Fourier endpoint carries tables
        writer.key("fourier_available").boolean(dataset.fourier_available);
        // close the dataset object
        writer.end_object();
    }

    // write the Fourier tables of one dataset
    void write_fourier_tables(JsonWriter& writer, const std::vector<fourier::SignalTable>& tables) {
        // open the table array
        writer.begin_array();
        for (const fourier::SignalTable& table : tables) {
            // open one table
            writer.begin_object();
            writer.key("signal").string(table.signal);
            writer.key("step").string(table.step);
            writer.key("thd").string(table.thd);
            writer.key("harmonics").string(table.harmonics);
            writer.key("gridsize").string(table.gridsize);
            writer.key("interpolation").string(table.interpolation);
            // the harmonic rows
            writer.key("rows").begin_array();
            for (const fourier::ResultRow& row : table.rows) {
                // open one row
                writer.begin_object();
                writer.key("harmonic").integer(row.harmonic);
                writer.key("frequency").string(row.frequency);
                writer.key("magnitude").string(row.magnitude);
                writer.key("phase").string(row.phase);
                writer.key("norm_magnitude").string(row.norm_magnitude);
                writer.key("norm_phase").string(row.norm_phase);
                writer.end_object();
            }
            writer.end_array();
            // close the table
            writer.end_object();
        }
        writer.end_array();
    }
} // namespace

namespace studio
{
    // the implementation the handlers and the bridge share
    struct LiveBridge::Impl final : public std::enable_shared_from_this<LiveBridge::Impl>
    {
        // build the implementation over the dispatcher and the window provider
        Impl(Dispatcher dispatcher, WindowsProvider windows) :
            m_dispatcher(std::move(dispatcher)), m_windows(std::move(windows)) {}

        // stop the server when the last handler releases the implementation
        ~Impl() { stop(); }

        Impl(const Impl&) = delete;

        Impl& operator=(const Impl&) = delete;

        // bind the loopback endpoint and publish the discovery record
        bool start(const std::filesystem::path& directory) {
            // a running server needs no second start
            if (m_running.load())
                return true;
            // the token every request must carry
            try {
                m_token = generate_token();
            }
            catch (...) {
                spdlog::warn("Live bridge token could not be generated");
                return false;
            }
            // the url the server binds, with an ephemeral port
            nng_url* url = nullptr;
            // parse the loopback url
            if (nng_url_parse(&url, "http://127.0.0.1:0") != 0) {
                spdlog::warn("Live bridge url could not be parsed");
                return false;
            }
            // the server that owns the listener
            nng_http_server* server = nullptr;
            // hold the server for the url
            if (nng_http_server_hold(&server, url) != 0) {
                spdlog::warn("Live bridge server could not be created");
                nng_url_free(url);
                return false;
            }
            // the handler that serves every versioned route
            nng_http_handler* handler = nullptr;
            // allocate the tree handler
            if (nng_http_handler_alloc(&handler, "/v1", &Impl::handle) != 0) {
                spdlog::warn("Live bridge handler could not be created");
                nng_http_server_release(server);
                nng_url_free(url);
                return false;
            }
            // every route inspects the method itself so POST commands reach the router
            (void)nng_http_handler_set_method(handler, nullptr);
            // collect bounded request bodies for the chart command
            (void)nng_http_handler_collect_body(handler, true, 1024 * 1024);
            // the handler serves every child path under the prefix
            (void)nng_http_handler_set_tree(handler);
            // the handler keeps the implementation alive while a request runs
            (void)nng_http_handler_set_data(handler, new std::shared_ptr<Impl>(shared_from_this()), &Impl::release_handler_data);
            // add the handler to the server
            if (nng_http_server_add_handler(server, handler) != 0) {
                spdlog::warn("Live bridge handler could not be registered");
                nng_http_handler_free(handler);
                nng_http_server_release(server);
                nng_url_free(url);
                return false;
            }
            // the server owns the registered handler, so start accepting requests
            if (nng_http_server_start(server) != 0) {
                spdlog::warn("Live bridge server could not start");
                nng_http_server_release(server);
                nng_url_free(url);
                return false;
            }
            // read the port the system assigned
            nng_sockaddr address{};
            // a missing loopback address cannot be published
            if (nng_http_server_get_addr(server, &address) != 0 || address.s_family != NNG_AF_INET || address.s_in.sa_port == 0) {
                spdlog::warn("Live bridge server address could not be read");
                nng_http_server_stop(server);
                nng_http_server_release(server);
                nng_url_free(url);
                return false;
            }
            // keep the server before the discovery record names it
            m_server = server;
            m_url = url;
            // nng reports the port in network byte order
            const std::uint16_t network_port = address.s_in.sa_port;
            const std::uint16_t port = std::endian::native == std::endian::little ? static_cast<std::uint16_t>((network_port >> 8) | (network_port << 8)) : network_port;
            // the endpoint the client dials
            m_endpoint = "http://127.0.0.1:" + std::to_string(port);
            // the handlers may dispatch to the ui thread before the record appears
            m_running.store(true);
            // publish the record the client discovers
            const DiscoveryRecord record{.protocol = PROTOCOL_VERSION, .endpoint = m_endpoint, .token = m_token, .pid = current_process_id()};
            // write the record into the discovery directory
            const std::optional<std::filesystem::path> path = write_discovery_record(record, directory);
            // a client that cannot discover the app has no bridge
            if (!path.has_value()) {
                stop();
                return false;
            }
            // remember the record to remove on shutdown
            m_discovery_path = *path;
            // report the endpoint the bridge listens on
            spdlog::info("Live bridge listening on {}", m_endpoint);
            return true;
        }

        // stop the server and remove the discovery record
        void stop() {
            // a stopped bridge dispatches no new task
            m_running.store(false);
            // stop accepting requests before the handlers leave
            if (m_server != nullptr) {
                nng_http_server_stop(m_server);
                nng_http_server_release(m_server);
                m_server = nullptr;
            }
            // release the url the server was built from
            if (m_url != nullptr) {
                nng_url_free(m_url);
                m_url = nullptr;
            }
            // remove the record the client discovered
            if (!m_discovery_path.empty()) {
                remove_discovery_record(m_discovery_path);
                m_discovery_path.clear();
            }
            // release the materialized snapshots
            {
                std::scoped_lock lock(m_cache_mutex);
                m_cache.clear();
                m_cache_bytes = 0;
            }
            // forget the endpoint
            m_endpoint.clear();
        }

        // report whether the server is listening
        [[nodiscard]] bool running() const { return m_running.load(); }

        // hand out the endpoint the server listens on
        [[nodiscard]] const std::string& endpoint() const { return m_endpoint; }

        // run one task on the ui thread and wait for its result
        template <typename T>
        std::optional<T> on_ui(std::function<T()> task) {
            // a stopped bridge owns no ui thread to ask
            if (!m_running.load())
                return std::nullopt;
            // the promise the ui task fulfills
            auto promise = std::make_shared<std::promise<T>>();
            // the future the handler waits on
            std::future<T> future = promise->get_future();
            // post the task through the application dispatcher
            try {
                m_dispatcher([promise, task = std::move(task)]() mutable {
                    // a throwing task reports the failure to the waiter
                    try {
                        promise->set_value(task());
                    }
                    catch (...) {
                        promise->set_exception(std::current_exception());
                    }
                });
            }
            catch (...) {
                return std::nullopt;
            }
            // a dropped task would never fulfill the promise
            if (future.wait_for(UI_TIMEOUT) != std::future_status::ready)
                return std::nullopt;
            // hand out the result, or nothing when the task threw
            try {
                return future.get();
            }
            catch (...) {
                return std::nullopt;
            }
        }

        // list the live windows
        std::optional<std::vector<LiveWindowInfo>> list_windows() {
            // build the listing on the ui thread
            return on_ui<std::vector<LiveWindowInfo>>([this] {
                // the windows the provider reports
                std::vector<LiveWindowInfo> result;
                // ask every window for its title and dataset count
                for (LiveWindow* window : m_windows()) {
                    // a window that vanished is skipped
                    if (window == nullptr)
                        continue;
                    // the listing entry
                    LiveWindowInfo info;
                    info.id = window->live_window_id();
                    info.title = window->live_window_title();
                    info.project_path = window->live_project_path();
                    info.dataset_count = window->live_datasets().size();
                    info.active_dataset = window->live_active_dataset();
                    result.push_back(std::move(info));
                }
                // hand out the listing
                return result;
            });
        }

        // list the datasets of one window
        WindowDatasets list_datasets(const std::uint64_t window_id) {
            // the result the ui task fills
            WindowDatasets result;
            // build the listing on the ui thread
            const std::optional<WindowDatasets> listed = on_ui<WindowDatasets>([this, window_id] {
                // the result the task fills
                WindowDatasets datasets;
                // find the window the request names
                for (LiveWindow* window : m_windows()) {
                    // a window that vanished is skipped
                    if (window == nullptr || window->live_window_id() != window_id)
                        continue;
                    // keep the datasets the window shows
                    datasets.found = true;
                    datasets.datasets = window->live_datasets();
                    break;
                }
                // hand out the listing
                return datasets;
            });
            // a timed-out listing reports the ui thread failure
            if (!listed.has_value()) {
                result.unavailable = true;
                return result;
            }
            // hand out the task result
            return *listed;
        }

        // list the Fourier tables of one dataset
        WindowFourier list_fourier(const std::uint64_t window_id, const int dataset_id) {
            // the result the ui task fills
            WindowFourier result;
            // build the tables on the ui thread
            const std::optional<WindowFourier> listed = on_ui<WindowFourier>([this, window_id, dataset_id] {
                // the result the task fills
                WindowFourier fourier_result;
                // find the window the request names
                for (LiveWindow* window : m_windows()) {
                    // a window that vanished is skipped
                    if (window == nullptr || window->live_window_id() != window_id)
                        continue;
                    // keep the tables the dataset carries
                    if (const std::optional<std::vector<fourier::SignalTable>> tables = window->live_fourier_tables(dataset_id); tables.has_value()) {
                        fourier_result.found = true;
                        fourier_result.tables = *tables;
                    }
                    break;
                }
                // hand out the tables
                return fourier_result;
            });
            // a timed-out listing reports the ui thread failure
            if (!listed.has_value()) {
                result.unavailable = true;
                return result;
            }
            // hand out the task result
            return *listed;
        }

        // measure one expression on one dataset
        std::optional<LiveMeasureResult> measure(const std::uint64_t window_id, const LiveMeasureRequest& request) {
            // run the measurement on the ui thread
            return on_ui<LiveMeasureResult>([this, window_id, request] {
                // the result for a missing window
                LiveMeasureResult result;
                result.status = LiveMeasureResult::Status::NotFound;
                result.message = "window not found";
                // find the target window
                for (LiveWindow* window : m_windows()) {
                    // skip a vanished or non-matching window
                    if (window == nullptr || window->live_window_id() != window_id)
                        continue;
                    // measure through the matching window
                    result = window->live_measure(request);
                    break;
                }
                // hand out the result
                return result;
            });
        }

        // add one chart to one dataset
        std::optional<LivePlotResult> plot(const std::uint64_t window_id, const LivePlotRequest& request) {
            // run the chart command on the ui thread
            return on_ui<LivePlotResult>([this, window_id, request] {
                // the result for a missing window
                LivePlotResult result;
                result.status = LivePlotResult::Status::NotFound;
                result.message = "window not found";
                // find the target window
                for (LiveWindow* window : m_windows()) {
                    // skip a vanished or non-matching window
                    if (window == nullptr || window->live_window_id() != window_id)
                        continue;
                    // create the chart through the matching window
                    result = window->live_plot(request);
                    break;
                }
                // hand out the result
                return result;
            });
        }

        // materialize one dataset at the revision the client read
        SnapshotResult load_snapshot(const std::uint64_t window_id, const int dataset_id, const std::uint64_t revision) {
            // the result the ui task fills
            SnapshotResult result;
            // materialize the dataset on the ui thread
            const std::optional<SnapshotResult> loaded = on_ui<SnapshotResult>([this, window_id, dataset_id, revision] {
                // the result the task fills
                SnapshotResult snapshot_result;
                // find the window the request names
                for (LiveWindow* window : m_windows()) {
                    // a window that vanished is skipped
                    if (window == nullptr || window->live_window_id() != window_id)
                        continue;
                    // materialize the dataset at the revision the client read
                    if (std::optional<LiveDatasetSnapshot> snapshot = window->live_dataset_snapshot(dataset_id, revision); snapshot.has_value()) {
                        snapshot_result.status = SnapshotResult::Status::Ok;
                        snapshot_result.snapshot = std::move(*snapshot);
                        break;
                    }
                    // report the revision a stale request must refresh to
                    if (const std::optional<std::uint64_t> current = window->live_dataset_revision(dataset_id); current.has_value()) {
                        snapshot_result.status = SnapshotResult::Status::Stale;
                        snapshot_result.current_revision = *current;
                        break;
                    }
                    // the dataset no longer exists
                    snapshot_result.status = SnapshotResult::Status::Missing;
                    break;
                }
                // hand out the result
                return snapshot_result;
            });
            // a timed-out request reports the ui thread failure
            if (!loaded.has_value()) {
                result.status = SnapshotResult::Status::Unavailable;
                return result;
            }
            // hand out the task result
            return *loaded;
        }

        // read the current revision of one dataset on the ui thread
        RevisionResult dataset_revision(const std::uint64_t window_id, const int dataset_id) {
            // the result the ui task fills
            RevisionResult result;
            // read the revision on the ui thread
            const std::optional<RevisionResult> loaded = on_ui<RevisionResult>([this, window_id, dataset_id] {
                // the result the task fills
                RevisionResult revision_result;
                // find the window the request names
                for (LiveWindow* window : m_windows()) {
                    // a window that vanished is skipped
                    if (window == nullptr || window->live_window_id() != window_id)
                        continue;
                    // keep the revision the dataset carries
                    if (const std::optional<std::uint64_t> revision = window->live_dataset_revision(dataset_id); revision.has_value()) {
                        revision_result.found = true;
                        revision_result.revision = *revision;
                    }
                    break;
                }
                // hand out the revision
                return revision_result;
            });
            // a timed-out request reports the ui thread failure
            if (!loaded.has_value()) {
                result.unavailable = true;
                return result;
            }
            // hand out the task result
            return *loaded;
        }

        // one cache entry
        struct CacheEntry
        {
            // the window the snapshot belongs to
            std::uint64_t window_id = 0;

            // the dataset the snapshot belongs to
            int dataset_id = 0;

            // the revision the snapshot was built at
            std::uint64_t revision = 0;

            // the materialized dataset
            std::shared_ptr<const LiveDatasetSnapshot> snapshot;

            // the logical bytes the snapshot occupies
            std::size_t bytes = 0;

            // the clock value of the last use
            std::uint64_t last_use = 0;
        };

        // look one snapshot up in the cache
        std::shared_ptr<const LiveDatasetSnapshot> cached(const std::uint64_t window_id, const int dataset_id, const std::uint64_t revision) {
            // protect the cache
            std::scoped_lock lock(m_cache_mutex);
            // find the snapshot the key names
            for (CacheEntry& entry : m_cache) {
                // an entry of another key is skipped
                if (entry.window_id != window_id || entry.dataset_id != dataset_id || entry.revision != revision)
                    continue;
                // mark the entry as recently used
                entry.last_use = ++m_cache_clock;
                // hand out the snapshot
                return entry.snapshot;
            }
            // a miss has no snapshot
            return nullptr;
        }

        // the dispatcher the handlers post through
        Dispatcher m_dispatcher;

        // the provider the handlers read the windows through
        WindowsProvider m_windows;

        // the server that owns the listener, null while stopped
        nng_http_server* m_server = nullptr;

        // the url the server was built from, null while stopped
        nng_url* m_url = nullptr;

        // the endpoint the client dials
        std::string m_endpoint;

        // the bearer token every request must carry
        std::string m_token;

        // the discovery record the process published
        std::filesystem::path m_discovery_path;

        // whether the handlers may dispatch a task
        std::atomic<bool> m_running{false};

        // the materialized snapshots the handlers share
        std::mutex m_cache_mutex;

        // the cache entries, oldest first
        std::vector<CacheEntry> m_cache;

        // the logical bytes the cache holds
        std::size_t m_cache_bytes = 0;

        // the clock value the cache assigns
        std::uint64_t m_cache_clock = 0;

        // release the shared implementation a handler kept alive
        static void release_handler_data(void* data) { delete static_cast<std::shared_ptr<Impl>*>(data); }

        // serve one request and hand the response to nng
        static void handle(nng_aio* aio) {
            // the request under service
            auto* request = static_cast<nng_http_req*>(nng_aio_get_input(aio, 0));
            // the handler that keeps the implementation alive
            auto* handler = static_cast<nng_http_handler*>(nng_aio_get_input(aio, 1));
            // the shared implementation the handler data holds
            auto* holder = static_cast<std::shared_ptr<Impl>*>(nng_http_handler_get_data(handler));
            // the response under construction
            nng_http_res* response = nullptr;
            // serve the request when the implementation still lives
            if (holder != nullptr && *holder != nullptr) {
                // serve the request, converting a failure into a server error
                try {
                    response = (*holder)->serve(request);
                }
                catch (...) {
                    response = nullptr;
                }
            }
            // a failed service still answers the client
            if (response == nullptr)
                (void)nng_http_res_alloc_error(&response, NNG_HTTP_STATUS_INTERNAL_SERVER_ERROR);
            // hand the response to the server
            nng_aio_set_output(aio, 0, response);
            // complete the request
            nng_aio_finish(aio, 0);
        }

        // serve one request
        nng_http_res* serve(nng_http_req* request) {
            // read the request method
            const char* method = nng_http_req_get_method(request);
            // classify the supported methods
            const bool is_get = method != nullptr && std::strcmp(method, "GET") == 0;
            const bool is_post = method != nullptr && std::strcmp(method, "POST") == 0;
            // the bearer token the request must carry
            const char* authorization = nng_http_req_get_header(request, "Authorization");
            // the header the server accepts
            const std::string expected = "Bearer " + m_token;
            // a missing or wrong token is refused
            if (authorization == nullptr || expected != authorization)
                return error_response(NNG_HTTP_STATUS_UNAUTHORIZED, "unauthorized");
            // the absolute uri the request names
            const std::string raw_uri = nng_http_req_get_uri(request);
            // the query starts after the question mark
            const std::size_t question = raw_uri.find('?');
            // the path the route matches
            const std::string path = raw_uri.substr(0, question);
            // the query parameters the request carries
            const std::string query_text = question == std::string::npos ? std::string{} : raw_uri.substr(question + 1);
            // the path segments the route matches
            const std::vector<std::string> segments = split_path(path);
            // every route starts with the version
            if (segments.size() < 2 || segments[0] != "v1")
                return error_response(NNG_HTTP_STATUS_NOT_FOUND, "not found");
            // the health route proves the token and the protocol
            if (segments.size() == 2 && segments[1] == "health") {
                // reject other methods on the health route
                if (!is_get)
                    return error_response(NNG_HTTP_STATUS_METHOD_NOT_ALLOWED, "method not allowed");
                // build the health document
                JsonWriter writer;
                writer.begin_object();
                writer.key("status").string("ok");
                writer.key("protocol").integer(PROTOCOL_VERSION);
                writer.key("features").begin_array();
                writer.string("measure");
                writer.string("charts");
                writer.end_array();
                writer.end_object();
                // hand out the document
                return json_response(writer.text());
            }
            // the window listing route
            if (segments.size() == 2 && segments[1] == "windows") {
                // reject other methods on the window listing
                if (!is_get)
                    return error_response(NNG_HTTP_STATUS_METHOD_NOT_ALLOWED, "method not allowed");
                // serve the window listing
                return serve_windows();
            }
            // every remaining route names a window
            if (segments.size() < 4 || segments[1] != "windows" || segments[3] != "datasets")
                return error_response(NNG_HTTP_STATUS_NOT_FOUND, "not found");
            // the window the route names
            const std::optional<std::uint64_t> window = parse_unsigned(segments[2]);
            // a malformed window names no route
            if (!window.has_value())
                return error_response(NNG_HTTP_STATUS_BAD_REQUEST, "invalid window");
            // the dataset listing route
            if (segments.size() == 4) {
                // reject other methods on the dataset listing
                if (!is_get)
                    return error_response(NNG_HTTP_STATUS_METHOD_NOT_ALLOWED, "method not allowed");
                // serve the dataset listing
                return serve_datasets(*window);
            }
            // the dataset the route names
            const std::optional<std::uint64_t> dataset = parse_unsigned(segments[4]);
            // a malformed dataset names no route
            if (!dataset.has_value() || *dataset > static_cast<std::uint64_t>(std::numeric_limits<int>::max()))
                return error_response(NNG_HTTP_STATUS_BAD_REQUEST, "invalid dataset");
            // the Fourier route
            if (segments.size() == 6 && segments[5] == "fourier") {
                // reject other methods on the Fourier route
                if (!is_get)
                    return error_response(NNG_HTTP_STATUS_METHOD_NOT_ALLOWED, "method not allowed");
                // serve the Fourier tables
                return serve_fourier(*window, static_cast<int>(*dataset));
            }
            // the measurement route
            if (segments.size() == 6 && segments[5] == "measure") {
                // reject other methods on the measurement route
                if (!is_get)
                    return error_response(NNG_HTTP_STATUS_METHOD_NOT_ALLOWED, "method not allowed");
                // serve the measurement query
                return serve_measure(*window, static_cast<int>(*dataset), parse_query(query_text));
            }
            // the chart creation route
            if (segments.size() == 6 && segments[5] == "charts") {
                // reject other methods on the chart route
                if (!is_post)
                    return error_response(NNG_HTTP_STATUS_METHOD_NOT_ALLOWED, "method not allowed");
                // serve the chart creation command
                return serve_chart(request, *window, static_cast<int>(*dataset));
            }
            // the array route
            if (segments.size() == 7 && segments[5] == "arrays") {
                // reject other methods on the array route
                if (!is_get)
                    return error_response(NNG_HTTP_STATUS_METHOD_NOT_ALLOWED, "method not allowed");
                // serve the array chunk
                return serve_array(*window, static_cast<int>(*dataset), segments[6], parse_query(query_text));
            }
            // an unknown route
            return error_response(NNG_HTTP_STATUS_NOT_FOUND, "not found");
        }

        // serve the window listing
        nng_http_res* serve_windows() {
            // list the windows on the ui thread
            const std::optional<std::vector<LiveWindowInfo>> windows = list_windows();
            // a timed-out listing reports the failure
            if (!windows.has_value())
                return error_response(NNG_HTTP_STATUS_SERVICE_UNAVAILABLE, "ui thread unavailable");
            // build the listing document
            JsonWriter writer;
            writer.begin_object();
            writer.key("windows").begin_array();
            for (const LiveWindowInfo& window : *windows) {
                // open one window
                writer.begin_object();
                writer.key("id").unsigned_integer(window.id);
                writer.key("title").string(window.title);
                writer.key("project_path").string(window.project_path);
                writer.key("datasets").unsigned_integer(window.dataset_count);
                writer.key("active_dataset").integer(window.active_dataset);
                writer.end_object();
            }
            writer.end_array();
            writer.end_object();
            // hand out the document
            return json_response(writer.text());
        }

        // serve the dataset listing of one window
        nng_http_res* serve_datasets(const std::uint64_t window_id) {
            // list the datasets on the ui thread
            const WindowDatasets listed = list_datasets(window_id);
            // a ui thread that did not answer reports the failure
            if (listed.unavailable)
                return error_response(NNG_HTTP_STATUS_SERVICE_UNAVAILABLE, "ui thread unavailable");
            // a window that vanished names no dataset
            if (!listed.found)
                return error_response(NNG_HTTP_STATUS_NOT_FOUND, "window not found");
            // build the listing document
            JsonWriter writer;
            writer.begin_object();
            writer.key("datasets").begin_array();
            for (const LiveDatasetDescriptor& dataset : listed.datasets)
                write_dataset_descriptor(writer, dataset);
            writer.end_array();
            writer.end_object();
            // hand out the document
            return json_response(writer.text());
        }

        // serve the Fourier tables of one dataset
        nng_http_res* serve_fourier(const std::uint64_t window_id, const int dataset_id) {
            // list the tables on the ui thread
            const WindowFourier listed = list_fourier(window_id, dataset_id);
            // a ui thread that did not answer reports the failure
            if (listed.unavailable)
                return error_response(NNG_HTTP_STATUS_SERVICE_UNAVAILABLE, "ui thread unavailable");
            // a window that vanished names no dataset
            if (!listed.found)
                return error_response(NNG_HTTP_STATUS_NOT_FOUND, "dataset not found");
            // build the table document
            JsonWriter writer;
            writer.begin_object();
            writer.key("tables");
            write_fourier_tables(writer, listed.tables);
            writer.end_object();
            // hand out the document
            return json_response(writer.text());
        }

        // serve one measurement query
        nng_http_res* serve_measure(const std::uint64_t window_id, const int dataset_id, const Query& query) {
            // reject malformed query parameters
            if (query.malformed)
                return error_response(NNG_HTTP_STATUS_BAD_REQUEST, "invalid query parameter", "invalid_request");
            // require a non-blank measurement expression
            if (!query.expression.has_value() || is_blank(*query.expression))
                return error_response(NNG_HTTP_STATUS_BAD_REQUEST, "expression required", "invalid_request");
            // build the measurement request
            LiveMeasureRequest request;
            request.dataset_id = dataset_id;
            request.expression = *query.expression;
            request.operation = query.operation.value_or("rms");
            request.revision = query.revision;
            if (query.step.has_value())
                request.step = static_cast<std::size_t>(*query.step);
            request.from = query.from;
            request.to = query.to;
            // execute the measurement on the ui thread
            const std::optional<LiveMeasureResult> result = measure(window_id, request);
            // report a busy ui thread
            if (!result.has_value())
                return error_response(NNG_HTTP_STATUS_SERVICE_UNAVAILABLE, "ui thread unavailable");
            // report stale revisions with the current revision header
            if (result->status == LiveMeasureResult::Status::Stale) {
                // build the conflict response
                nng_http_res* response = error_response(NNG_HTTP_STATUS_CONFLICT, result->message, "stale_revision");
                // tell the client the revision it must read
                const std::string revision = std::to_string(result->revision);
                (void)nng_http_res_set_header(response, "X-Xyce-Revision", revision.c_str());
                // hand out the conflict
                return response;
            }
            // map every failure status
            if (result->status == LiveMeasureResult::Status::NotFound)
                return error_response(NNG_HTTP_STATUS_NOT_FOUND, result->message, "not_found");
            // map an invalid expression
            if (result->status == LiveMeasureResult::Status::InvalidExpression)
                return error_response(NNG_HTTP_STATUS_NOT_FOUND, result->message, "expression_not_found");
            // map an unsupported operation
            if (result->status == LiveMeasureResult::Status::UnsupportedOperation)
                return error_response(NNG_HTTP_STATUS_BAD_REQUEST, result->message, "unsupported_operation");
            // map a failed measurement
            if (result->status == LiveMeasureResult::Status::Failed)
                return error_response(NNG_HTTP_STATUS_BAD_REQUEST, result->message, "measurement_failed");
            // build the successful measurement document
            JsonWriter writer;
            writer.begin_object();
            writer.key("expression").string(result->expression);
            writer.key("operation").string(result->operation);
            writer.key("value").number(result->value);
            writer.key("unit").string(result->unit);
            writer.key("formatted").string(result->formatted);
            writer.key("analysis").string(result->analysis);
            writer.key("dataset").integer(dataset_id);
            writer.key("revision").unsigned_integer(result->revision);
            if (query.step.has_value())
                writer.key("step").unsigned_integer(*query.step);
            else
                writer.key("step").null();
            writer.key("range").begin_object();
            if (result->from.has_value())
                writer.key("from").number(*result->from);
            else
                writer.key("from").null();
            if (result->to.has_value())
                writer.key("to").number(*result->to);
            else
                writer.key("to").null();
            writer.end_object();
            writer.end_object();
            // hand out the measurement
            return json_response(writer.text());
        }

        // serve one chart creation command
        nng_http_res* serve_chart(nng_http_req* request, const std::uint64_t window_id, const int dataset_id) {
            // read the request body
            void* data = nullptr;
            size_t size = 0;
            nng_http_req_get_data(request, &data, &size);
            // copy the body text
            const std::string body = data != nullptr && size > 0 ? std::string(static_cast<const char*>(data), size) : std::string{};
            // parse the JSON request
            std::string parse_error;
            const std::optional<JsonValue> document = parse_json(body, &parse_error);
            // reject a malformed request document
            if (!document.has_value() || !document->is_object())
                return error_response(NNG_HTTP_STATUS_BAD_REQUEST, "invalid JSON request", "invalid_request");
            // require the expressions array
            const JsonValue* expressions = document->find("expressions");
            // reject a missing, empty or non-array field
            if (expressions == nullptr || !expressions->is_array() || expressions->array().empty())
                return error_response(NNG_HTTP_STATUS_BAD_REQUEST, "expressions array required", "invalid_request");
            // build the plot request
            LivePlotRequest plot_request;
            plot_request.dataset_id = dataset_id;
            // read every expression string
            for (const JsonValue& expression : expressions->array()) {
                // reject a non-string or blank expression
                if (!expression.is_string() || is_blank(expression.string()))
                    return error_response(NNG_HTTP_STATUS_BAD_REQUEST, "expressions must be non-empty strings", "invalid_request");
                // keep the expression
                plot_request.expressions.push_back(expression.string());
            }
            // read the optional mode
            if (const JsonValue* mode = document->find("mode"); mode != nullptr) {
                // reject a non-string mode
                if (!mode->is_string())
                    return error_response(NNG_HTTP_STATUS_BAD_REQUEST, "mode must be a string", "invalid_request");
                // keep the requested mode
                plot_request.mode = mode->string();
            }
            // read the optional revision
            if (const JsonValue* revision = document->find("revision"); revision != nullptr) {
                // reject a non-numeric revision
                if (!revision->is_number() || revision->number() < 0.0 || std::floor(revision->number()) != revision->number())
                    return error_response(NNG_HTTP_STATUS_BAD_REQUEST, "revision must be an integer", "invalid_request");
                // keep the expected revision
                plot_request.revision = static_cast<std::uint64_t>(revision->number());
            }
            // execute the chart command on the ui thread
            const std::optional<LivePlotResult> result = plot(window_id, plot_request);
            // report a busy ui thread
            if (!result.has_value())
                return error_response(NNG_HTTP_STATUS_SERVICE_UNAVAILABLE, "ui thread unavailable");
            // report stale revisions with the current revision header
            if (result->status == LivePlotResult::Status::Stale) {
                // build the conflict response
                nng_http_res* response = error_response(NNG_HTTP_STATUS_CONFLICT, result->message, "stale_revision");
                // tell the client the revision it must read
                const std::string revision = std::to_string(result->revision);
                (void)nng_http_res_set_header(response, "X-Xyce-Revision", revision.c_str());
                // hand out the conflict
                return response;
            }
            // map every failure status
            if (result->status == LivePlotResult::Status::NotFound)
                return error_response(NNG_HTTP_STATUS_NOT_FOUND, result->message, "not_found");
            // map an invalid expression
            if (result->status == LivePlotResult::Status::InvalidExpression)
                return error_response(NNG_HTTP_STATUS_NOT_FOUND, result->message, "expression_not_found");
            // map an unsupported operation
            if (result->status == LivePlotResult::Status::UnsupportedOperation)
                return error_response(NNG_HTTP_STATUS_BAD_REQUEST, result->message, "unsupported_operation");
            // map a failed chart command
            if (result->status == LivePlotResult::Status::Failed)
                return error_response(NNG_HTTP_STATUS_BAD_REQUEST, result->message, "chart_failed");
            // build the successful chart document
            JsonWriter writer;
            writer.begin_object();
            writer.key("chart").begin_object();
            writer.key("index").unsigned_integer(result->chart_index);
            writer.key("kind").string(chart_kind_name(result->chart.kind));
            writer.key("expressions").begin_array();
            for (const std::string& expression : result->chart.expressions)
                writer.string(expression);
            writer.end_array();
            writer.key("steps").begin_array();
            for (const std::size_t step : result->chart.steps)
                writer.unsigned_integer(step);
            writer.end_array();
            writer.key("zoom").begin_object();
            writer.key("left").number(result->chart.zoom.left);
            writer.key("top").number(result->chart.zoom.top);
            writer.key("right").number(result->chart.zoom.right);
            writer.key("bottom").number(result->chart.zoom.bottom);
            writer.end_object();
            writer.end_object();
            writer.end_object();
            // hand out the created chart
            return json_response(writer.text());
        }

        // serve one array chunk
        nng_http_res* serve_array(const std::uint64_t window_id, const int dataset_id, const std::string& key, const Query& query) {
            // an array request without a revision cannot be matched to the listing
            if (!query.revision.has_value())
                return error_response(NNG_HTTP_STATUS_BAD_REQUEST, "revision required");
            // the revision the dataset carries now
            const RevisionResult current = dataset_revision(window_id, dataset_id);
            // a ui thread that did not answer reports the failure
            if (current.unavailable)
                return error_response(NNG_HTTP_STATUS_SERVICE_UNAVAILABLE, "ui thread unavailable");
            // a stale request refreshes the listing before the cache is read
            if (current.found && current.revision != *query.revision) {
                // build the conflict response
                nng_http_res* response = error_response(NNG_HTTP_STATUS_CONFLICT, "revision changed");
                // tell the client the revision it must read
                const std::string revision = std::to_string(current.revision);
                (void)nng_http_res_set_header(response, "X-Xyce-Revision", revision.c_str());
                // hand out the conflict
                return response;
            }
            // the snapshot the request reads
            std::shared_ptr<const LiveDatasetSnapshot> snapshot = cached(window_id, dataset_id, *query.revision);
            // a closed dataset serves the cached snapshot for an in-flight transfer
            if (snapshot == nullptr && !current.found)
                return error_response(NNG_HTTP_STATUS_NOT_FOUND, "dataset not found");
            // a miss materializes the dataset on the ui thread
            if (snapshot == nullptr) {
                // materialize the dataset at the revision the client read
                SnapshotResult result = load_snapshot(window_id, dataset_id, *query.revision);
                // a stale request refreshes the listing
                if (result.status == SnapshotResult::Status::Stale) {
                    // build the conflict response
                    nng_http_res* response = error_response(NNG_HTTP_STATUS_CONFLICT, "revision changed");
                    // tell the client the revision it must read
                    const std::string revision = std::to_string(result.current_revision);
                    (void)nng_http_res_set_header(response, "X-Xyce-Revision", revision.c_str());
                    // hand out the conflict
                    return response;
                }
                // a ui thread that did not answer reports the failure
                if (result.status == SnapshotResult::Status::Unavailable)
                    return error_response(NNG_HTTP_STATUS_SERVICE_UNAVAILABLE, "ui thread unavailable");
                // a missing dataset names no array
                if (result.status != SnapshotResult::Status::Ok)
                    return error_response(NNG_HTTP_STATUS_NOT_FOUND, "dataset not found");
                // keep the snapshot for the remaining chunks
                snapshot = std::make_shared<LiveDatasetSnapshot>(std::move(result.snapshot));
                // the descriptor carries the window and dataset identity for the cache key
                store_snapshot(window_id, dataset_id, *query.revision, snapshot);
            }
            // the array the request names
            const LiveArrayData* array = nullptr;
            // the abscissa has its own key
            if (key == "abscissa")
                array = &snapshot->abscissa;
            else {
                // the signal key the listing published, or its bare index
                const std::string index_text = key.rfind("signal_", 0) == 0 ? key.substr(7) : key;
                // the signal index the key names
                const std::optional<std::uint64_t> index = parse_unsigned(index_text);
                // a malformed or past-the-end index names no array
                if (!index.has_value() || *index >= snapshot->expressions.size())
                    return error_response(NNG_HTTP_STATUS_NOT_FOUND, "array not found");
                // the signal the index names
                array = &snapshot->expressions[static_cast<std::size_t>(*index)];
            }
            // the sample count the array carries
            const std::uint64_t samples = array->descriptor.samples;
            // the first sample the chunk starts at
            const std::uint64_t offset = query.offset;
            // a chunk past the array names no sample
            if (offset > samples)
                return error_response(NNG_HTTP_STATUS_RANGE_NOT_SATISFIABLE, "offset past the array");
            // the sample count the chunk carries
            const std::uint64_t count = std::min(query.count.value_or(samples - offset), samples - offset);
            // the bytes one sample occupies
            const std::size_t sample_bytes = array->descriptor.complex ? sizeof(std::complex<double>) : sizeof(double);
            // a chunk larger than the response budget is refused
            if (count * sample_bytes > CHUNK_BYTES) {
                // the response that tells the client the largest chunk
                nng_http_res* response = error_response(NNG_HTTP_STATUS_PAYLOAD_TOO_LARGE, "chunk too large");
                // the largest sample count a chunk can carry
                const std::string limit = std::to_string(CHUNK_BYTES / sample_bytes);
                (void)nng_http_res_set_header(response, "X-Xyce-Max-Samples", limit.c_str());
                // hand out the refusal
                return response;
            }
            // the npy payload the response carries
            std::vector<std::byte> payload;
            // encode the slice of the array the chunk names
            std::visit([&payload, offset, count](auto values) { payload = npy::encode(values.subspan(static_cast<std::size_t>(offset), static_cast<std::size_t>(count))); }, array->values);
            // the response starts with the npy content type
            nng_http_res* response = make_response(NNG_HTTP_STATUS_OK, "", "application/x-npy");
            // the client needs the array size and the chunk position
            const std::string total = std::to_string(samples);
            const std::string start = std::to_string(offset);
            const std::string revision = std::to_string(*query.revision);
            (void)nng_http_res_set_header(response, "X-Xyce-Total-Samples", total.c_str());
            (void)nng_http_res_set_header(response, "X-Xyce-Offset", start.c_str());
            (void)nng_http_res_set_header(response, "X-Xyce-Revision", revision.c_str());
            // attach the payload
            if (nng_http_res_copy_data(response, payload.data(), payload.size()) != 0) {
                // a failed attach leaves the server error
                nng_http_res_free(response);
                return error_response(NNG_HTTP_STATUS_INTERNAL_SERVER_ERROR, "response too large");
            }
            // hand out the chunk
            return response;
        }

        // keep one materialized snapshot in the cache
        void store_snapshot(const std::uint64_t window_id, const int dataset_id, const std::uint64_t revision, const std::shared_ptr<const LiveDatasetSnapshot>& snapshot) {
            // protect the cache
            std::scoped_lock lock(m_cache_mutex);
            // the bytes the snapshot occupies
            std::size_t bytes = 0;
            // count one array
            const auto count = [&bytes](const LiveArrayData& array) {
                // a complex sample holds two doubles
                const std::size_t sample = array.descriptor.complex ? sizeof(std::complex<double>) : sizeof(double);
                // count every sample
                bytes += array.descriptor.samples * sample;
            };
            // count the abscissa and every signal
            count(snapshot->abscissa);
            for (const LiveArrayData& array : snapshot->expressions)
                count(array);
            // replace the entry of the same dataset at the same revision
            const auto existing = std::find_if(m_cache.begin(), m_cache.end(), [window_id, dataset_id, revision](const CacheEntry& entry) { return entry.window_id == window_id && entry.dataset_id == dataset_id && entry.revision == revision; });
            // release the bytes the replaced entry held
            if (existing != m_cache.end()) {
                m_cache_bytes -= existing->bytes;
                m_cache.erase(existing);
            }
            // keep the cache under the byte budget
            while (!m_cache.empty() && m_cache_bytes + bytes > CACHE_BYTES) {
                // the least recently used entry
                const auto oldest = std::min_element(m_cache.begin(), m_cache.end(), [](const CacheEntry& lhs, const CacheEntry& rhs) { return lhs.last_use < rhs.last_use; });
                // a missing entry ends the eviction
                if (oldest == m_cache.end())
                    break;
                // release the bytes the entry held
                m_cache_bytes -= oldest->bytes;
                // drop the entry
                m_cache.erase(oldest);
            }
            // keep the snapshot
            m_cache.push_back(CacheEntry{.window_id = window_id, .dataset_id = dataset_id, .revision = revision, .snapshot = snapshot, .bytes = bytes, .last_use = ++m_cache_clock});
            // account for the new bytes
            m_cache_bytes += bytes;
        }

        // build a json response
        static nng_http_res* json_response(const std::string& body) { return make_response(NNG_HTTP_STATUS_OK, body, "application/json"); }

        // build a response with the given status and body
        static nng_http_res* make_response(const std::uint16_t status, const std::string& body, const char* content_type) {
            // the response under construction
            nng_http_res* response = nullptr;
            // a response that cannot be allocated is reported by the caller
            if (nng_http_res_alloc(&response) != 0)
                return nullptr;
            // set the status and content type
            (void)nng_http_res_set_status(response, status);
            (void)nng_http_res_set_header(response, "Content-Type", content_type);
            // attach a non-empty body
            if (!body.empty() && nng_http_res_copy_data(response, body.data(), body.size()) != 0) {
                // a failed attach leaves no response
                nng_http_res_free(response);
                return nullptr;
            }
            // hand out the response
            return response;
        }

        // build a json error response
        static nng_http_res* error_response(const std::uint16_t status, const std::string& message, const std::string& code = {}) {
            // build the error document
            JsonWriter writer;
            writer.begin_object();
            writer.key("error").string(message);
            if (!code.empty())
                writer.key("code").string(code);
            writer.end_object();
            // hand out the response
            return make_response(status, writer.text(), "application/json");
        }
    };
} // namespace studio

studio::LiveBridge::LiveBridge(Dispatcher dispatcher, WindowsProvider windows) :
    m_impl(std::make_shared<Impl>(std::move(dispatcher), std::move(windows))) {}

studio::LiveBridge::~LiveBridge() { stop(); }

bool studio::LiveBridge::start() { return start(discovery_directory()); }

bool studio::LiveBridge::start(const std::filesystem::path& discovery_directory) {
    // a missing implementation has nothing to start
    if (m_impl == nullptr)
        return false;
    // start the server
    return m_impl->start(discovery_directory);
}

void studio::LiveBridge::stop() {
    // a missing implementation has nothing to stop
    if (m_impl == nullptr)
        return;
    // stop the server and release the implementation when no handler still reads it
    m_impl->stop();
    m_impl.reset();
}

bool studio::LiveBridge::running() const {
    // a missing implementation is stopped
    return m_impl != nullptr && m_impl->running();
}

std::string studio::LiveBridge::endpoint() const {
    // a missing implementation names no endpoint
    return m_impl != nullptr ? m_impl->endpoint() : std::string{};
}
