#include <gtest/gtest.h>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <nng/nng.h>
#include <nng/supplemental/http/http.h>

#include "charts/fourier_results.h"
#include "ipc/live_bridge.h"
#include "ipc/live_data.h"

namespace
{
    // the window double the bridge serves
    class FakeLiveWindow final : public studio::LiveWindow
    {
    public:
        FakeLiveWindow() {
            // the abscissa and the signals the dataset carries
            abscissa = {0.0, 1.0, 2.0};
            signal = {3.0, 4.0, 5.0};
            complex_signal = {{1.0, 2.0}, {3.0, 4.0}, {5.0, 6.0}};
            large_signal = std::vector<double>(1048577, 1.0);
            // the dataset identity and the revision the client reads
            descriptor.id = 1;
            descriptor.title = "test dataset";
            descriptor.revision = 3;
            descriptor.plot_type = PlotType::TRANSIENT;
            descriptor.abscissa_scale = AbscissaScale::LINEAR;
            // the one step the dataset carries
            descriptor.step_count = 1;
            descriptor.step_keys = {"R1"};
            descriptor.step_values = {{1000.0}};
            // the abscissa descriptor
            descriptor.abscissa = studio::LiveArrayDescriptor{.key = "abscissa", .name = "time", .unit = "s", .complex = false, .samples = 3, .steps = {{0, 3}}};
            // the real signal descriptor
            descriptor.expressions.push_back(studio::LiveArrayDescriptor{.key = "signal_0000", .name = "V(1)", .unit = "V", .complex = false, .samples = 3, .steps = {{0, 3}}});
            // the complex signal descriptor
            descriptor.expressions.push_back(studio::LiveArrayDescriptor{.key = "signal_0001", .name = "V(2)", .unit = "V", .complex = true, .samples = 3, .steps = {{0, 3}}});
            // the signal the chunk limit refuses
            descriptor.expressions.push_back(studio::LiveArrayDescriptor{.key = "signal_0002", .name = "V(3)", .unit = "V", .complex = false, .samples = 1048577, .steps = {{0, 1048577}}});
            // the chart selection
            descriptor.charts.push_back(studio::LiveChartState{.kind = ChartKind::XY, .expressions = {"V(1)"}, .steps = {0}, .zoom = studio::LiveZoom{.left = -1.0, .top = -1.0, .right = -1.0, .bottom = -1.0}});
            // the Fourier table the dataset carries
            descriptor.fourier_available = true;
            // the table the Fourier endpoint serves
            table.signal = "V(1)";
            table.thd = "1.0 %";
            table.rows.push_back(fourier::ResultRow{.harmonic = 1, .frequency = "1.000000e+03", .magnitude = "1.000000e+00", .phase = "0.000000e+00", .norm_magnitude = "1.000000e+00", .norm_phase = "0.000000e+00"});
        }

        [[nodiscard]] std::uint64_t live_window_id() const override { return 7; }

        [[nodiscard]] std::string live_window_title() const override { return "test window"; }

        [[nodiscard]] std::string live_project_path() const override { return project_path; }

        [[nodiscard]] std::vector<studio::LiveDatasetDescriptor> live_datasets() const override { return {descriptor}; }

        [[nodiscard]] std::optional<studio::LiveDatasetSnapshot> live_dataset_snapshot(const int dataset_id, const std::uint64_t revision) override {
            // a closed dataset names no snapshot
            if (!open)
                return std::nullopt;
            // a request for another dataset or revision names no snapshot
            if (dataset_id != descriptor.id || revision != descriptor.revision)
                return std::nullopt;
            // the snapshot the bridge serves
            studio::LiveDatasetSnapshot snapshot;
            snapshot.descriptor = descriptor;
            // keep the vectors alive through the spans
            snapshot.abscissa = studio::LiveArrayData{.descriptor = descriptor.abscissa, .values = std::span<const double>(abscissa)};
            snapshot.expressions.push_back(studio::LiveArrayData{.descriptor = descriptor.expressions[0], .values = std::span<const double>(signal)});
            snapshot.expressions.push_back(studio::LiveArrayData{.descriptor = descriptor.expressions[1], .values = std::span<const std::complex<double>>(complex_signal)});
            snapshot.expressions.push_back(studio::LiveArrayData{.descriptor = descriptor.expressions[2], .values = std::span<const double>(large_signal)});
            snapshot.fourier_tables = {table};
            // hand out the snapshot
            return snapshot;
        }

        [[nodiscard]] std::optional<std::uint64_t> live_dataset_revision(const int dataset_id) const override {
            // a closed dataset names no revision
            if (!open)
                return std::nullopt;
            // a request for another dataset names no revision
            if (dataset_id != descriptor.id)
                return std::nullopt;
            // hand out the revision the client read
            return descriptor.revision;
        }

        [[nodiscard]] std::optional<std::vector<fourier::SignalTable>> live_fourier_tables(const int dataset_id) const override {
            // a request for another dataset names no table
            if (dataset_id != descriptor.id)
                return std::nullopt;
            // hand out the table the dataset carries
            return std::vector<fourier::SignalTable>{table};
        }

        [[nodiscard]] studio::LiveMeasureResult live_measure(const studio::LiveMeasureRequest& request) override {
            // record the request for later assertions
            last_measure = request;
            measure_calls++;
            // let a test override the measurement outcome
            if (measure_handler)
                return measure_handler(request);
            // build a successful measurement
            studio::LiveMeasureResult result;
            result.status = studio::LiveMeasureResult::Status::Ok;
            result.revision = descriptor.revision;
            result.expression = request.expression;
            result.operation = request.operation;
            result.value = 2.5;
            result.unit = "V";
            result.formatted = "2.5 V";
            result.analysis = "TRANSIENT";
            result.from = request.from;
            result.to = request.to;
            return result;
        }

        [[nodiscard]] studio::LivePlotResult live_plot(const studio::LivePlotRequest& request) override {
            // record the request for later assertions
            last_plot = request;
            plot_calls++;
            // let a test override the plot outcome
            if (plot_handler)
                return plot_handler(request);
            // build a successful chart
            studio::LivePlotResult result;
            result.status = studio::LivePlotResult::Status::Ok;
            result.revision = descriptor.revision;
            result.chart_index = 2;
            result.chart.kind = ChartKind::XY;
            result.chart.expressions = request.expressions;
            return result;
        }

        // whether the dataset is still open
        bool open = true;
        // the project path the window reports
        std::string project_path = "/tmp/project";
        // the last measurement request received
        studio::LiveMeasureRequest last_measure;
        // the last plot request received
        studio::LivePlotRequest last_plot;
        // how many measurement requests arrived
        int measure_calls = 0;
        // how many plot requests arrived
        int plot_calls = 0;
        // the optional measurement override
        std::function<studio::LiveMeasureResult(const studio::LiveMeasureRequest&)> measure_handler;
        // the optional plot override
        std::function<studio::LivePlotResult(const studio::LivePlotRequest&)> plot_handler;
        // the values the snapshot spans point at
        std::vector<double> abscissa;
        std::vector<double> signal;
        std::vector<std::complex<double>> complex_signal;
        // the descriptor the window lists
        studio::LiveDatasetDescriptor descriptor;
        // the table the Fourier endpoint serves
        fourier::SignalTable table;
        // the signal the chunk limit refuses
        std::vector<double> large_signal;
    };
} // namespace

TEST(LiveBridgeChecks, serves_the_live_routes_and_array_chunks) {
    // arrange: a scratch discovery directory, a fake window and a bridge that dispatches inline
    const std::filesystem::path directory = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "live-bridge-routes";
    std::error_code error;
    std::filesystem::remove_all(directory, error);
    std::filesystem::create_directories(directory, error);
    FakeLiveWindow window;
    // the dispatcher runs the task inline, which the server thread would otherwise post
    studio::LiveBridge bridge([](std::function<void()> task) { task(); }, [&window] { return std::vector<studio::LiveWindow*>{&window}; });
    // act: start the bridge
    ASSERT_TRUE(bridge.start(directory));
    // read the discovery record the bridge published
    std::string discovery;
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(directory)) {
        // the record file the bridge wrote
        std::ifstream record(entry.path());
        // keep the document
        discovery = std::string(std::istreambuf_iterator<char>(record), std::istreambuf_iterator<char>());
    }
    // extract the bearer token from the record
    const std::size_t token_start = discovery.find("\"token\":\"") + 9;
    const std::size_t token_end = discovery.find('"', token_start);
    ASSERT_NE(token_start, std::string::npos);
    ASSERT_NE(token_end, std::string::npos);
    const std::string token = discovery.substr(token_start, token_end - token_start);
    // the endpoint the bridge listens on
    const std::string endpoint = bridge.endpoint();
    // one request the server answers
    struct Response
    {
        // the status the server reported
        std::uint16_t status = 0;
        // the body the server reported
        std::string body;
        // the revision header a conflict reports
        std::string revision;
    };
    // run one request through the nng http client
    const auto request = [&endpoint, &token](const std::string& path, const std::string& method) {
        // the response the request reads
        Response response;
        // the url the client dials
        nng_url* url = nullptr;
        // parse the endpoint
        EXPECT_EQ(nng_url_parse(&url, endpoint.c_str()), 0);
        // the client that owns the connection
        nng_http_client* client = nullptr;
        // allocate the client
        EXPECT_EQ(nng_http_client_alloc(&client, url), 0);
        // the request under construction
        nng_http_req* req = nullptr;
        // allocate the request
        EXPECT_EQ(nng_http_req_alloc(&req, url), 0);
        // name the route the request reads
        EXPECT_EQ(nng_http_req_set_uri(req, path.c_str()), 0);
        // a non-empty method replaces the default get
        if (!method.empty())
            (void)nng_http_req_set_method(req, method.c_str());
        // carry the bearer token the discovery record published
        const std::string authorization = "Bearer " + token;
        (void)nng_http_req_set_header(req, "Authorization", authorization.c_str());
        // the response under construction
        nng_http_res* res = nullptr;
        // allocate the response
        EXPECT_EQ(nng_http_res_alloc(&res), 0);
        // the aio that completes the transaction
        nng_aio* aio = nullptr;
        // allocate the transaction
        EXPECT_EQ(nng_aio_alloc(&aio, nullptr, nullptr), 0);
        // bound the transaction so a deadlock fails the test
        nng_aio_set_timeout(aio, 5000);
        // run the transaction
        nng_http_client_transact(client, req, res, aio);
        // wait for the server response
        nng_aio_wait(aio);
        // assert: the transaction completed
        EXPECT_EQ(nng_aio_result(aio), 0);
        // read the status the server reported
        response.status = nng_http_res_get_status(res);
        // read the body the server reported
        void* data = nullptr;
        std::size_t size = 0;
        nng_http_res_get_data(res, &data, &size);
        // copy the body when the response carries one
        if (data != nullptr)
            response.body.assign(static_cast<const char*>(data), size);
        // read the revision header a conflict reports
        if (const char* revision = nng_http_res_get_header(res, "X-Xyce-Revision"); revision != nullptr)
            response.revision = revision;
        // release the transaction
        nng_aio_free(aio);
        nng_http_res_free(res);
        nng_http_req_free(req);
        nng_http_client_free(client);
        nng_url_free(url);
        // hand out the response
        return response;
    };
    // assert: the health route reports the protocol and features
    const Response health = request("/v1/health", "");
    EXPECT_EQ(health.status, NNG_HTTP_STATUS_OK);
    EXPECT_NE(health.body.find("\"protocol\":1"), std::string::npos);
    EXPECT_NE(health.body.find("\"features\":[\"measure\",\"charts\"]"), std::string::npos);
    // assert: the window listing names the fake window and its project
    const Response windows = request("/v1/windows", "");
    EXPECT_EQ(windows.status, NNG_HTTP_STATUS_OK);
    EXPECT_NE(windows.body.find("\"id\":7"), std::string::npos);
    EXPECT_NE(windows.body.find("\"datasets\":1"), std::string::npos);
    EXPECT_NE(windows.body.find("\"project_path\":\"/tmp/project\""), std::string::npos);
    // assert: the dataset listing names both signals and the revision
    const Response datasets = request("/v1/windows/7/datasets", "");
    EXPECT_EQ(datasets.status, NNG_HTTP_STATUS_OK);
    EXPECT_NE(datasets.body.find("\"revision\":3"), std::string::npos);
    EXPECT_NE(datasets.body.find("\"V(1)\""), std::string::npos);
    EXPECT_NE(datasets.body.find("\"complex128\""), std::string::npos);
    EXPECT_NE(datasets.body.find("\"charts\""), std::string::npos);
    // act: read the abscissa chunk
    const Response abscissa = request("/v1/windows/7/datasets/1/arrays/abscissa?revision=3&offset=0&count=3", "");
    // assert: the chunk carries the npy header and the native values
    EXPECT_EQ(abscissa.status, NNG_HTTP_STATUS_OK);
    ASSERT_GT(abscissa.body.size(), 10U);
    EXPECT_EQ(static_cast<unsigned char>(abscissa.body[0]), 0x93U);
    EXPECT_EQ(abscissa.body[1], 'N');
    const std::size_t header_length = static_cast<std::size_t>(static_cast<unsigned char>(abscissa.body[8])) | (static_cast<std::size_t>(static_cast<unsigned char>(abscissa.body[9])) << 8);
    const std::string header = abscissa.body.substr(10, header_length);
    EXPECT_NE(header.find("'shape': (3,)"), std::string::npos);
    EXPECT_NE(header.find(std::string("'") + (std::endian::native == std::endian::little ? "<f8" : ">f8") + "'"), std::string::npos);
    ASSERT_EQ(abscissa.body.size(), 10 + header_length + 3 * sizeof(double));
    EXPECT_EQ(std::memcmp(abscissa.body.data() + 10 + header_length, window.abscissa.data(), 3 * sizeof(double)), 0);
    // act: read one real chunk and one complex chunk
    const Response real = request("/v1/windows/7/datasets/1/arrays/0?revision=3&offset=1&count=1", "");
    const Response complex = request("/v1/windows/7/datasets/1/arrays/1?revision=3&offset=0&count=3", "");
    // assert: the real chunk carries the requested sample
    EXPECT_EQ(real.status, NNG_HTTP_STATUS_OK);
    const std::size_t real_header = static_cast<std::size_t>(static_cast<unsigned char>(real.body[8])) | (static_cast<std::size_t>(static_cast<unsigned char>(real.body[9])) << 8);
    ASSERT_EQ(real.body.size(), 10 + real_header + sizeof(double));
    double real_value = 0.0;
    std::memcpy(&real_value, real.body.data() + 10 + real_header, sizeof(double));
    EXPECT_DOUBLE_EQ(real_value, 4.0);
    // assert: the complex chunk carries the complex descriptor and all three samples
    EXPECT_EQ(complex.status, NNG_HTTP_STATUS_OK);
    const std::size_t complex_header = static_cast<std::size_t>(static_cast<unsigned char>(complex.body[8])) | (static_cast<std::size_t>(static_cast<unsigned char>(complex.body[9])) << 8);
    EXPECT_NE(complex.body.substr(10, complex_header).find(std::string("'") + (std::endian::native == std::endian::little ? "<c16" : ">c16") + "'"), std::string::npos);
    ASSERT_EQ(complex.body.size(), 10 + complex_header + 3 * sizeof(std::complex<double>));
    EXPECT_EQ(std::memcmp(complex.body.data() + 10 + complex_header, window.complex_signal.data(), 3 * sizeof(std::complex<double>)), 0);
    // assert: the Fourier endpoint names the table
    const Response fourier = request("/v1/windows/7/datasets/1/fourier", "");
    EXPECT_EQ(fourier.status, NNG_HTTP_STATUS_OK);
    EXPECT_NE(fourier.body.find("\"signal\":\"V(1)\""), std::string::npos);
    // act: close the dataset while its snapshot is cached
    window.open = false;
    const Response closed = request("/v1/windows/7/datasets/1/arrays/0?revision=3", "");
    // assert: an in-flight transfer keeps reading the cached snapshot after the close
    EXPECT_EQ(closed.status, NNG_HTTP_STATUS_OK);
    EXPECT_EQ(closed.body.substr(0, 6), std::string("\x93NUMPY", 6));
}

TEST(LiveBridgeChecks, reports_a_busy_ui_thread) {
    // arrange: a scratch discovery directory and a dispatcher that drops every task
    const std::filesystem::path directory = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "live-bridge-busy";
    std::error_code error;
    std::filesystem::remove_all(directory, error);
    std::filesystem::create_directories(directory, error);
    FakeLiveWindow window;
    // the dispatcher drops the task, which a stopped or blocked ui thread would do
    studio::LiveBridge bridge([](std::function<void()>) {}, [&window] { return std::vector<studio::LiveWindow*>{&window}; });
    // act: start the bridge and read the discovery record
    ASSERT_TRUE(bridge.start(directory));
    std::string discovery;
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(directory)) {
        // the record file the bridge wrote
        std::ifstream record(entry.path());
        // keep the document
        discovery = std::string(std::istreambuf_iterator<char>(record), std::istreambuf_iterator<char>());
    }
    // extract the bearer token from the record
    const std::size_t token_start = discovery.find("\"token\":\"") + 9;
    const std::size_t token_end = discovery.find('"', token_start);
    ASSERT_NE(token_start, std::string::npos);
    ASSERT_NE(token_end, std::string::npos);
    const std::string token = discovery.substr(token_start, token_end - token_start);
    // the endpoint the bridge listens on
    const std::string endpoint = bridge.endpoint();
    // the url the client dials
    nng_url* url = nullptr;
    // parse the endpoint
    ASSERT_EQ(nng_url_parse(&url, endpoint.c_str()), 0);
    // the client that owns the connection
    nng_http_client* client = nullptr;
    // allocate the client
    ASSERT_EQ(nng_http_client_alloc(&client, url), 0);
    // the request under construction
    nng_http_req* req = nullptr;
    // allocate the request
    ASSERT_EQ(nng_http_req_alloc(&req, url), 0);
    // name the window listing route
    ASSERT_EQ(nng_http_req_set_uri(req, "/v1/windows"), 0);
    // carry the bearer token the record published
    const std::string authorization = "Bearer " + token;
    (void)nng_http_req_set_header(req, "Authorization", authorization.c_str());
    // the response under construction
    nng_http_res* res = nullptr;
    // allocate the response
    ASSERT_EQ(nng_http_res_alloc(&res), 0);
    // the aio that completes the transaction
    nng_aio* aio = nullptr;
    // allocate the transaction
    ASSERT_EQ(nng_aio_alloc(&aio, nullptr, nullptr), 0);
    // the server waits five seconds for the ui thread before it reports the failure
    nng_aio_set_timeout(aio, 15000);
    // run the transaction
    nng_http_client_transact(client, req, res, aio);
    // wait for the server response
    nng_aio_wait(aio);
    // assert: the transaction completed and the route reports the unavailable ui thread
    EXPECT_EQ(nng_aio_result(aio), 0);
    EXPECT_EQ(nng_http_res_get_status(res), NNG_HTTP_STATUS_SERVICE_UNAVAILABLE);
    // release the transaction
    nng_aio_free(aio);
    nng_http_res_free(res);
    nng_http_req_free(req);
    nng_http_client_free(client);
    nng_url_free(url);
}

TEST(LiveBridgeChecks, refuses_bad_auth_methods_and_stale_revisions) {
    // arrange: a scratch discovery directory and a bridge over the fake window
    const std::filesystem::path directory = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "live-bridge-errors";
    std::error_code error;
    std::filesystem::remove_all(directory, error);
    std::filesystem::create_directories(directory, error);
    FakeLiveWindow window;
    // the dispatcher runs the task inline, which the server thread would otherwise post
    studio::LiveBridge bridge([](std::function<void()> task) { task(); }, [&window] { return std::vector<studio::LiveWindow*>{&window}; });
    // act: start the bridge
    ASSERT_TRUE(bridge.start(directory));
    // read the discovery record the bridge published
    std::string discovery;
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(directory)) {
        // the record file the bridge wrote
        std::ifstream record(entry.path());
        // keep the document
        discovery = std::string(std::istreambuf_iterator<char>(record), std::istreambuf_iterator<char>());
    }
    // extract the bearer token from the record
    const std::size_t token_start = discovery.find("\"token\":\"") + 9;
    const std::size_t token_end = discovery.find('"', token_start);
    ASSERT_NE(token_start, std::string::npos);
    ASSERT_NE(token_end, std::string::npos);
    const std::string token = discovery.substr(token_start, token_end - token_start);
    // the endpoint the bridge listens on
    const std::string endpoint = bridge.endpoint();
    // one request the server answers
    struct Response
    {
        // the status the server reported
        std::uint16_t status = 0;
        // the body the server reported
        std::string body;
        // the revision header a conflict reports
        std::string revision;
        // the chunk limit a too-large request reports
        std::string max_samples;
    };
    // run one request through the nng http client
    const auto request = [&endpoint](const std::string& path, const std::string& method, const std::string& authorization) {
        // the response the request reads
        Response response;
        // the url the client dials
        nng_url* url = nullptr;
        // parse the endpoint
        EXPECT_EQ(nng_url_parse(&url, endpoint.c_str()), 0);
        // the client that owns the connection
        nng_http_client* client = nullptr;
        // allocate the client
        EXPECT_EQ(nng_http_client_alloc(&client, url), 0);
        // the request under construction
        nng_http_req* req = nullptr;
        // allocate the request
        EXPECT_EQ(nng_http_req_alloc(&req, url), 0);
        // name the route the request reads
        EXPECT_EQ(nng_http_req_set_uri(req, path.c_str()), 0);
        // a non-empty method replaces the default get
        if (!method.empty())
            (void)nng_http_req_set_method(req, method.c_str());
        // carry the bearer token when the caller supplies one
        if (!authorization.empty())
            (void)nng_http_req_set_header(req, "Authorization", authorization.c_str());
        // the response under construction
        nng_http_res* res = nullptr;
        // allocate the response
        EXPECT_EQ(nng_http_res_alloc(&res), 0);
        // the aio that completes the transaction
        nng_aio* aio = nullptr;
        // allocate the transaction
        EXPECT_EQ(nng_aio_alloc(&aio, nullptr, nullptr), 0);
        // bound the transaction so a deadlock fails the test
        nng_aio_set_timeout(aio, 5000);
        // run the transaction
        nng_http_client_transact(client, req, res, aio);
        // wait for the server response
        nng_aio_wait(aio);
        // assert: the transaction completed
        EXPECT_EQ(nng_aio_result(aio), 0);
        // read the status the server reported
        response.status = nng_http_res_get_status(res);
        // read the body the server reported
        void* data = nullptr;
        std::size_t size = 0;
        nng_http_res_get_data(res, &data, &size);
        // copy the body when the response carries one
        if (data != nullptr)
            response.body.assign(static_cast<const char*>(data), size);
        // read the revision header a conflict reports
        if (const char* revision = nng_http_res_get_header(res, "X-Xyce-Revision"); revision != nullptr)
            response.revision = revision;
        // read the chunk limit a too-large request reports
        if (const char* max_samples = nng_http_res_get_header(res, "X-Xyce-Max-Samples"); max_samples != nullptr)
            response.max_samples = max_samples;
        // release the transaction
        nng_aio_free(aio);
        nng_http_res_free(res);
        nng_http_req_free(req);
        nng_http_client_free(client);
        nng_url_free(url);
        // hand out the response
        return response;
    };
    // assert: a request without the token is refused
    const Response unauthorized = request("/v1/health", "", "");
    EXPECT_EQ(unauthorized.status, NNG_HTTP_STATUS_UNAUTHORIZED);
    // assert: a mutating method is refused
    const Response method = request("/v1/health", "POST", "Bearer " + token);
    EXPECT_EQ(method.status, NNG_HTTP_STATUS_METHOD_NOT_ALLOWED);
    // assert: a stale revision reports the current one
    const Response stale = request("/v1/windows/7/datasets/1/arrays/0?revision=99", "", "Bearer " + token);
    EXPECT_EQ(stale.status, NNG_HTTP_STATUS_CONFLICT);
    EXPECT_EQ(stale.revision, "3");
    // assert: an offset past the array is refused
    const Response range = request("/v1/windows/7/datasets/1/arrays/0?revision=3&offset=4", "", "Bearer " + token);
    EXPECT_EQ(range.status, NNG_HTTP_STATUS_RANGE_NOT_SATISFIABLE);
    // assert: a chunk above the budget is refused with its limit
    const Response oversized = request("/v1/windows/7/datasets/1/arrays/2?revision=3&offset=0&count=1048577", "", "Bearer " + token);
    EXPECT_EQ(oversized.status, NNG_HTTP_STATUS_PAYLOAD_TOO_LARGE);
    EXPECT_EQ(oversized.max_samples, "1048576");
    // assert: an unknown route is refused
    const Response missing = request("/v1/unknown", "", "Bearer " + token);
    EXPECT_EQ(missing.status, NNG_HTTP_STATUS_NOT_FOUND);
}

TEST(LiveBridgeChecks, serves_measurement_and_chart_commands) {
    // arrange: a scratch discovery directory and a fake window
    const std::filesystem::path directory = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "live-bridge-commands";
    std::error_code error;
    std::filesystem::remove_all(directory, error);
    std::filesystem::create_directories(directory, error);
    FakeLiveWindow window;
    studio::LiveBridge bridge([](std::function<void()> task) { task(); }, [&window] { return std::vector<studio::LiveWindow*>{&window}; });
    ASSERT_TRUE(bridge.start(directory));
    std::string discovery;
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(directory)) {
        std::ifstream record(entry.path());
        discovery = std::string(std::istreambuf_iterator<char>(record), std::istreambuf_iterator<char>());
    }
    const std::size_t token_start = discovery.find("\"token\":\"") + 9;
    const std::size_t token_end = discovery.find('"', token_start);
    ASSERT_NE(token_start, std::string::npos);
    ASSERT_NE(token_end, std::string::npos);
    const std::string token = discovery.substr(token_start, token_end - token_start);
    const std::string endpoint = bridge.endpoint();
    struct Response
    {
        std::uint16_t status = 0;
        std::string body;
        std::string revision;
    };
    const auto request = [&endpoint, &token](const std::string& path, const std::string& method, const std::string& body) {
        Response response;
        nng_url* url = nullptr;
        EXPECT_EQ(nng_url_parse(&url, endpoint.c_str()), 0);
        nng_http_client* client = nullptr;
        EXPECT_EQ(nng_http_client_alloc(&client, url), 0);
        nng_http_req* req = nullptr;
        EXPECT_EQ(nng_http_req_alloc(&req, url), 0);
        EXPECT_EQ(nng_http_req_set_uri(req, path.c_str()), 0);
        (void)nng_http_req_set_method(req, method.c_str());
        const std::string authorization = "Bearer " + token;
        (void)nng_http_req_set_header(req, "Authorization", authorization.c_str());
        if (!body.empty()) {
            (void)nng_http_req_set_header(req, "Content-Type", "application/json");
            (void)nng_http_req_copy_data(req, body.data(), body.size());
        }
        nng_http_res* res = nullptr;
        EXPECT_EQ(nng_http_res_alloc(&res), 0);
        nng_aio* aio = nullptr;
        EXPECT_EQ(nng_aio_alloc(&aio, nullptr, nullptr), 0);
        nng_aio_set_timeout(aio, 5000);
        nng_http_client_transact(client, req, res, aio);
        nng_aio_wait(aio);
        EXPECT_EQ(nng_aio_result(aio), 0);
        response.status = nng_http_res_get_status(res);
        void* data = nullptr;
        std::size_t size = 0;
        nng_http_res_get_data(res, &data, &size);
        if (data != nullptr)
            response.body.assign(static_cast<const char*>(data), size);
        if (const char* revision = nng_http_res_get_header(res, "X-Xyce-Revision"); revision != nullptr)
            response.revision = revision;
        nng_aio_free(aio);
        nng_http_res_free(res);
        nng_http_req_free(req);
        nng_http_client_free(client);
        nng_url_free(url);
        return response;
    };
    // act: request one RMS measurement with encoded expression and range
    const Response measure = request("/v1/windows/7/datasets/1/measure?expression=V(out)%20*%202&operation=rms&from=0&to=2&step=0&revision=3", "GET", "");
    // assert: the measurement response carries the measured metadata
    EXPECT_EQ(measure.status, NNG_HTTP_STATUS_OK);
    EXPECT_NE(measure.body.find("\"expression\":\"V(out) * 2\""), std::string::npos);
    EXPECT_NE(measure.body.find("\"operation\":\"rms\""), std::string::npos);
    EXPECT_NE(measure.body.find("\"value\":2.5"), std::string::npos);
    EXPECT_NE(measure.body.find("\"unit\":\"V\""), std::string::npos);
    EXPECT_NE(measure.body.find("\"formatted\":\"2.5 V\""), std::string::npos);
    EXPECT_NE(measure.body.find("\"analysis\":\"TRANSIENT\""), std::string::npos);
    EXPECT_NE(measure.body.find("\"step\":0"), std::string::npos);
    EXPECT_EQ(window.measure_calls, 1);
    EXPECT_EQ(window.last_measure.dataset_id, 1);
    EXPECT_EQ(window.last_measure.expression, "V(out) * 2");
    EXPECT_EQ(window.last_measure.operation, "rms");
    EXPECT_EQ(window.last_measure.revision, 3U);
    EXPECT_EQ(window.last_measure.step, 0U);
    EXPECT_DOUBLE_EQ(window.last_measure.from.value(), 0.0);
    EXPECT_DOUBLE_EQ(window.last_measure.to.value(), 2.0);
    // act: request one chart creation
    const Response chart = request("/v1/windows/7/datasets/1/charts", "POST", "{\"expressions\":[\"V(1)\"],\"mode\":\"new_chart\",\"revision\":3}");
    // assert: the chart response names the created chart
    EXPECT_EQ(chart.status, NNG_HTTP_STATUS_OK);
    EXPECT_NE(chart.body.find("\"index\":2"), std::string::npos);
    EXPECT_NE(chart.body.find("\"expressions\":[\"V(1)\"]"), std::string::npos);
    EXPECT_EQ(window.plot_calls, 1);
    EXPECT_EQ(window.last_plot.dataset_id, 1);
    EXPECT_EQ(window.last_plot.expressions, std::vector<std::string>{"V(1)"});
    EXPECT_EQ(window.last_plot.mode, "new_chart");
    EXPECT_EQ(window.last_plot.revision, 3U);
}

TEST(LiveBridgeChecks, reports_measurement_and_chart_errors) {
    // arrange: a scratch discovery directory and a fake window
    const std::filesystem::path directory = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "live-bridge-command-errors";
    std::error_code error;
    std::filesystem::remove_all(directory, error);
    std::filesystem::create_directories(directory, error);
    FakeLiveWindow window;
    studio::LiveBridge bridge([](std::function<void()> task) { task(); }, [&window] { return std::vector<studio::LiveWindow*>{&window}; });
    ASSERT_TRUE(bridge.start(directory));
    std::string discovery;
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(directory)) {
        std::ifstream record(entry.path());
        discovery = std::string(std::istreambuf_iterator<char>(record), std::istreambuf_iterator<char>());
    }
    const std::size_t token_start = discovery.find("\"token\":\"") + 9;
    const std::size_t token_end = discovery.find('"', token_start);
    ASSERT_NE(token_start, std::string::npos);
    ASSERT_NE(token_end, std::string::npos);
    const std::string token = discovery.substr(token_start, token_end - token_start);
    const std::string endpoint = bridge.endpoint();
    struct Response
    {
        std::uint16_t status = 0;
        std::string body;
        std::string revision;
    };
    const auto request = [&endpoint, &token](const std::string& path, const std::string& method, const std::string& body) {
        Response response;
        nng_url* url = nullptr;
        EXPECT_EQ(nng_url_parse(&url, endpoint.c_str()), 0);
        nng_http_client* client = nullptr;
        EXPECT_EQ(nng_http_client_alloc(&client, url), 0);
        nng_http_req* req = nullptr;
        EXPECT_EQ(nng_http_req_alloc(&req, url), 0);
        EXPECT_EQ(nng_http_req_set_uri(req, path.c_str()), 0);
        (void)nng_http_req_set_method(req, method.c_str());
        const std::string authorization = "Bearer " + token;
        (void)nng_http_req_set_header(req, "Authorization", authorization.c_str());
        if (!body.empty())
            (void)nng_http_req_copy_data(req, body.data(), body.size());
        nng_http_res* res = nullptr;
        EXPECT_EQ(nng_http_res_alloc(&res), 0);
        nng_aio* aio = nullptr;
        EXPECT_EQ(nng_aio_alloc(&aio, nullptr, nullptr), 0);
        nng_aio_set_timeout(aio, 5000);
        nng_http_client_transact(client, req, res, aio);
        nng_aio_wait(aio);
        EXPECT_EQ(nng_aio_result(aio), 0);
        response.status = nng_http_res_get_status(res);
        void* data = nullptr;
        std::size_t size = 0;
        nng_http_res_get_data(res, &data, &size);
        if (data != nullptr)
            response.body.assign(static_cast<const char*>(data), size);
        if (const char* revision = nng_http_res_get_header(res, "X-Xyce-Revision"); revision != nullptr)
            response.revision = revision;
        nng_aio_free(aio);
        nng_http_res_free(res);
        nng_http_req_free(req);
        nng_http_client_free(client);
        nng_url_free(url);
        return response;
    };
    // arrange: a stale measurement result
    window.measure_handler = [](const studio::LiveMeasureRequest&) {
        studio::LiveMeasureResult result;
        result.status = studio::LiveMeasureResult::Status::Stale;
        result.revision = 4;
        result.message = "revision changed";
        return result;
    };
    // act: request a measurement against an old revision
    const Response stale = request("/v1/windows/7/datasets/1/measure?expression=V(1)&revision=3", "GET", "");
    // assert: the conflict reports the current revision
    EXPECT_EQ(stale.status, NNG_HTTP_STATUS_CONFLICT);
    EXPECT_EQ(stale.revision, "4");
    EXPECT_NE(stale.body.find("\"code\":\"stale_revision\""), std::string::npos);
    // arrange: an unknown expression and an unsupported operation
    window.measure_handler = [](const studio::LiveMeasureRequest&) {
        studio::LiveMeasureResult result;
        result.status = studio::LiveMeasureResult::Status::InvalidExpression;
        result.message = "expression not found";
        return result;
    };
    // act / assert: the unknown expression is refused
    const Response invalid = request("/v1/windows/7/datasets/1/measure?expression=V(9)", "GET", "");
    EXPECT_EQ(invalid.status, NNG_HTTP_STATUS_NOT_FOUND);
    EXPECT_NE(invalid.body.find("\"code\":\"expression_not_found\""), std::string::npos);
    window.measure_handler = [](const studio::LiveMeasureRequest&) {
        studio::LiveMeasureResult result;
        result.status = studio::LiveMeasureResult::Status::UnsupportedOperation;
        result.message = "unsupported measurement operation";
        return result;
    };
    // act / assert: the unsupported operation is refused
    const Response unsupported = request("/v1/windows/7/datasets/1/measure?expression=V(1)&operation=avg", "GET", "");
    EXPECT_EQ(unsupported.status, NNG_HTTP_STATUS_BAD_REQUEST);
    EXPECT_NE(unsupported.body.find("\"code\":\"unsupported_operation\""), std::string::npos);
    // act / assert: a missing expression and malformed escape are refused
    window.measure_handler = {};
    const Response missing_expression = request("/v1/windows/7/datasets/1/measure?operation=rms", "GET", "");
    EXPECT_EQ(missing_expression.status, NNG_HTTP_STATUS_BAD_REQUEST);
    EXPECT_NE(missing_expression.body.find("\"code\":\"invalid_request\""), std::string::npos);
    const Response malformed = request("/v1/windows/7/datasets/1/measure?expression=%ZZ", "GET", "");
    EXPECT_EQ(malformed.status, NNG_HTTP_STATUS_BAD_REQUEST);
    EXPECT_NE(malformed.body.find("\"code\":\"invalid_request\""), std::string::npos);
    const Response invalid_revision = request("/v1/windows/7/datasets/1/measure?expression=V(1)&revision=abc", "GET", "");
    EXPECT_EQ(invalid_revision.status, NNG_HTTP_STATUS_BAD_REQUEST);
    EXPECT_NE(invalid_revision.body.find("\"code\":\"invalid_request\""), std::string::npos);
    const Response blank_expression = request("/v1/windows/7/datasets/1/measure?expression=%20%20", "GET", "");
    EXPECT_EQ(blank_expression.status, NNG_HTTP_STATUS_BAD_REQUEST);
    EXPECT_NE(blank_expression.body.find("\"code\":\"invalid_request\""), std::string::npos);
    // act / assert: the chart route refuses GET and malformed JSON
    const Response wrong_method = request("/v1/windows/7/datasets/1/charts", "GET", "");
    EXPECT_EQ(wrong_method.status, NNG_HTTP_STATUS_METHOD_NOT_ALLOWED);
    const Response malformed_json = request("/v1/windows/7/datasets/1/charts", "POST", "{not json");
    EXPECT_EQ(malformed_json.status, NNG_HTTP_STATUS_BAD_REQUEST);
    EXPECT_NE(malformed_json.body.find("\"code\":\"invalid_request\""), std::string::npos);
    const Response non_object = request("/v1/windows/7/datasets/1/charts", "POST", "[]");
    EXPECT_EQ(non_object.status, NNG_HTTP_STATUS_BAD_REQUEST);
    EXPECT_NE(non_object.body.find("\"code\":\"invalid_request\""), std::string::npos);
    const Response empty_expressions = request("/v1/windows/7/datasets/1/charts", "POST", "{\"expressions\":[]}");
    EXPECT_EQ(empty_expressions.status, NNG_HTTP_STATUS_BAD_REQUEST);
    EXPECT_NE(empty_expressions.body.find("\"code\":\"invalid_request\""), std::string::npos);
    const Response non_string_expression = request("/v1/windows/7/datasets/1/charts", "POST", "{\"expressions\":[1]}");
    EXPECT_EQ(non_string_expression.status, NNG_HTTP_STATUS_BAD_REQUEST);
    EXPECT_NE(non_string_expression.body.find("\"code\":\"invalid_request\""), std::string::npos);
    const Response blank_chart_expression = request("/v1/windows/7/datasets/1/charts", "POST", "{\"expressions\":[\"  \"]}");
    EXPECT_EQ(blank_chart_expression.status, NNG_HTTP_STATUS_BAD_REQUEST);
    EXPECT_NE(blank_chart_expression.body.find("\"code\":\"invalid_request\""), std::string::npos);
    // arrange: a stale chart command
    window.plot_handler = [](const studio::LivePlotRequest&) {
        studio::LivePlotResult result;
        result.status = studio::LivePlotResult::Status::Stale;
        result.revision = 9;
        result.message = "revision changed";
        return result;
    };
    // act / assert: the chart conflict reports its current revision
    const Response stale_chart = request("/v1/windows/7/datasets/1/charts", "POST", "{\"expressions\":[\"V(1)\"],\"mode\":\"new_chart\",\"revision\":3}");
    EXPECT_EQ(stale_chart.status, NNG_HTTP_STATUS_CONFLICT);
    EXPECT_EQ(stale_chart.revision, "9");
    EXPECT_NE(stale_chart.body.find("\"code\":\"stale_revision\""), std::string::npos);
    // arrange: an unsupported chart mode
    window.plot_handler = [](const studio::LivePlotRequest&) {
        studio::LivePlotResult result;
        result.status = studio::LivePlotResult::Status::UnsupportedOperation;
        result.message = "unsupported chart mode";
        return result;
    };
    // act / assert: the unsupported chart mode is refused
    const Response unsupported_chart = request("/v1/windows/7/datasets/1/charts", "POST", "{\"expressions\":[\"V(1)\"],\"mode\":\"replace\"}");
    EXPECT_EQ(unsupported_chart.status, NNG_HTTP_STATUS_BAD_REQUEST);
    EXPECT_NE(unsupported_chart.body.find("\"code\":\"unsupported_operation\""), std::string::npos);
}
