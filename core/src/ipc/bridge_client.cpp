#include "ipc/bridge_client.h"

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <nng/nng.h>
#include <nng/supplemental/http/http.h>

#include "core/json_reader.h"
#include "core/json_writer.h"
#include "ipc/discovery.h"

namespace
{
    // the timeout one HTTP transaction waits for
    constexpr int REQUEST_TIMEOUT_MS = 10000;

    // free a NNG url when leaving scope
    struct UrlDeleter
    {
        void operator()(nng_url* value) const { nng_url_free(value); }
    };

    // free a NNG HTTP client when leaving scope
    struct ClientDeleter
    {
        void operator()(nng_http_client* value) const { nng_http_client_free(value); }
    };

    // free a NNG HTTP request when leaving scope
    struct RequestDeleter
    {
        void operator()(nng_http_req* value) const { nng_http_req_free(value); }
    };

    // free a NNG HTTP response when leaving scope
    struct ResponseDeleter
    {
        void operator()(nng_http_res* value) const { nng_http_res_free(value); }
    };

    // free a NNG async context when leaving scope
    struct AioDeleter
    {
        void operator()(nng_aio* value) const { nng_aio_free(value); }
    };

    // normalize one project path for comparison
    std::string normalize_path(const std::string& text) {
        // an empty path stays empty
        if (text.empty())
            return {};
        // use the canonical path when the directory exists
        std::error_code error;
        std::filesystem::path path = std::filesystem::weakly_canonical(std::filesystem::path(text), error);
        // fall back to lexical normalization when canonicalization fails
        if (error)
            path = std::filesystem::path(text).lexically_normal();
        // build the textual comparison key
        std::string key = path.string();
        // drop a trailing separator except at a root
        while (key.size() > 1 && (key.back() == '/' || key.back() == '\\'))
            key.pop_back();
        // hand out the normalized key
        return key;
    }

    // parse one integer field from a JSON value
    std::optional<std::uint64_t> json_unsigned(const JsonValue* value) {
        // reject a non-number field
        if (value == nullptr || !value->is_number())
            return std::nullopt;
        // reject a negative or fractional value
        if (value->number() < 0.0)
            return std::nullopt;
        // convert the number to an integer
        return static_cast<std::uint64_t>(value->number());
    }

    // parse a JSON document and return its root object
    JsonValue parse_object(const std::string& body) {
        // parse the response body
        const std::optional<JsonValue> document = parse_json(body);
        // reject a non-object document
        if (!document.has_value() || !document->is_object())
            throw studio::BridgeClientError(0, "invalid JSON response from the live bridge");
        // hand out the root object
        return *document;
    }

    // read one required string member from an object
    std::string required_string(const JsonValue& object, const std::string_view key) {
        // find the member
        const JsonValue* value = object.find(key);
        // reject a missing or non-string member
        if (value == nullptr || !value->is_string())
            throw studio::BridgeClientError(0, "missing string field " + std::string(key) + " in bridge response");
        // hand out the string
        return value->string();
    }

    // read one optional string member from an object
    std::string optional_string(const JsonValue& object, const std::string_view key) {
        // find the member
        const JsonValue* value = object.find(key);
        // an absent or non-string member reads as empty
        if (value == nullptr || !value->is_string())
            return {};
        // hand out the string
        return value->string();
    }
} // namespace

studio::BridgeClientError::BridgeClientError(const int status, std::string message, std::string code, std::optional<std::uint64_t> revision) :
    std::runtime_error(std::move(message)), m_status(status), m_code(std::move(code)), m_revision(revision) {}

int studio::BridgeClientError::status() const noexcept { return m_status; }

const std::string& studio::BridgeClientError::code() const noexcept { return m_code; }

std::optional<std::uint64_t> studio::BridgeClientError::revision() const noexcept { return m_revision; }

studio::BridgeClient::BridgeClient(std::string endpoint, std::string token) :
    m_endpoint(std::move(endpoint)), m_token(std::move(token)) {}

std::string studio::BridgeClient::url_encode(const std::string_view text) {
    // hexadecimal digits used by percent encoding
    constexpr char HEX[] = "0123456789ABCDEF";
    // the encoded result
    std::string encoded;
    // reserve enough room for the worst case
    encoded.reserve(text.size() * 3);
    // encode every byte
    for (const char character : text) {
        // keep unreserved characters unchanged
        const auto byte = static_cast<unsigned char>(character);
        // test the unreserved set
        if ((byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z') || (byte >= '0' && byte <= '9') || byte == '-' || byte == '_' || byte == '.' || byte == '~') {
            // keep the literal character
            encoded.push_back(character);
            continue;
        }
        // encode the character as two uppercase hex digits
        encoded.push_back('%');
        encoded.push_back(HEX[(byte >> 4) & 0x0f]);
        encoded.push_back(HEX[byte & 0x0f]);
    }
    // hand out the encoded text
    return encoded;
}

std::optional<studio::BridgeConnection> studio::BridgeClient::find_connection(const std::string& project_path, std::string& error) {
    // normalize the requested project directory
    const std::string wanted = normalize_path(project_path);
    // reject a schematic without a project directory
    if (wanted.empty()) {
        error = "the active schematic has no project path";
        return std::nullopt;
    }
    // read every discovery record
    const std::vector<DiscoveryRecord> records = list_discovery_records();
    // remember whether any reachable app answered
    bool any_reachable = false;
    // search the newest record first
    for (auto it = records.rbegin(); it != records.rend(); ++it) {
        try {
            // talk to the app the record names
            const BridgeClient client(it->endpoint, it->token);
            // verify the protocol and read the features
            const std::vector<std::string> features = client.health();
            // read the windows the app keeps
            const std::vector<BridgeWindowInfo> windows = client.windows();
            // mark the app as reachable
            any_reachable = true;
            // find the matching window
            for (const BridgeWindowInfo& window : windows) {
                // compare normalized project directories
                if (normalize_path(window.project_path) != wanted)
                    continue;
                // build the connection description
                BridgeConnection connection;
                connection.endpoint = it->endpoint;
                connection.token = it->token;
                connection.features = features;
                connection.window = window;
                // hand out the matching connection
                return connection;
            }
        }
        catch (const std::exception&) {
            // a stale or incompatible app is skipped
            continue;
        }
    }
    // report why no connection exists
    if (!any_reachable)
        error = "no running Xyce Studio with the live bridge found";
    else
        error = "no running Xyce Studio for project " + project_path;
    // hand out nothing
    return std::nullopt;
}

std::vector<std::string> studio::BridgeClient::health() const {
    // request the health route
    const HttpResponse response = request("GET", "/v1/health");
    // reject any error status
    if (response.status < 200 || response.status >= 300)
        throw make_error(response, "/v1/health");
    // parse the health document
    const JsonValue document = parse_object(response.body);
    // require the protocol version this client understands
    const std::optional<std::uint64_t> protocol = json_unsigned(document.find("protocol"));
    // reject a missing or incompatible protocol
    if (!protocol.has_value() || *protocol != 1)
        throw BridgeClientError(0, "unsupported live bridge protocol");
    // collect the advertised features
    std::vector<std::string> features;
    // find the features array
    if (const JsonValue* list = document.find("features"); list != nullptr && list->is_array()) {
        // read every feature name
        for (const JsonValue& entry : list->array()) {
            // keep string entries
            if (entry.is_string())
                features.push_back(entry.string());
        }
    }
    // hand out the features
    return features;
}

std::vector<studio::BridgeWindowInfo> studio::BridgeClient::windows() const {
    // request the window listing
    const HttpResponse response = request("GET", "/v1/windows");
    // reject any error status
    if (response.status < 200 || response.status >= 300)
        throw make_error(response, "/v1/windows");
    // parse the listing document
    const JsonValue document = parse_object(response.body);
    // find the windows array
    const JsonValue* list = document.find("windows");
    // reject a missing array
    if (list == nullptr || !list->is_array())
        throw BridgeClientError(0, "missing windows array in bridge response");
    // collect the windows
    std::vector<BridgeWindowInfo> result;
    // read every window
    for (const JsonValue& entry : list->array()) {
        // skip a non-object entry
        if (!entry.is_object())
            continue;
        // build the window summary
        BridgeWindowInfo window;
        window.id = json_unsigned(entry.find("id")).value_or(0);
        window.title = optional_string(entry, "title");
        window.datasets = static_cast<std::size_t>(json_unsigned(entry.find("datasets")).value_or(0));
        const JsonValue* active = entry.find("active_dataset");
        window.active_dataset = active != nullptr && active->is_number() ? static_cast<int>(active->number()) : -1;
        window.project_path = optional_string(entry, "project_path");
        // keep the window
        result.push_back(std::move(window));
    }
    // hand out the windows
    return result;
}

std::vector<studio::BridgeDatasetInfo> studio::BridgeClient::datasets(const std::uint64_t window_id) const {
    // build the dataset listing route
    const std::string path = "/v1/windows/" + std::to_string(window_id) + "/datasets";
    // request the listing
    const HttpResponse response = request("GET", path);
    // reject any error status
    if (response.status < 200 || response.status >= 300)
        throw make_error(response, path);
    // parse the listing document
    const JsonValue document = parse_object(response.body);
    // find the datasets array
    const JsonValue* list = document.find("datasets");
    // reject a missing array
    if (list == nullptr || !list->is_array())
        throw BridgeClientError(0, "missing datasets array in bridge response");
    // collect the datasets
    std::vector<BridgeDatasetInfo> result;
    // read every dataset
    for (const JsonValue& entry : list->array()) {
        // skip a non-object entry
        if (!entry.is_object())
            continue;
        // build the dataset summary
        BridgeDatasetInfo dataset;
        dataset.id = static_cast<int>(json_unsigned(entry.find("id")).value_or(0));
        dataset.title = optional_string(entry, "title");
        dataset.revision = json_unsigned(entry.find("revision")).value_or(0);
        dataset.plot_type = optional_string(entry, "plot_type");
        // keep the dataset
        result.push_back(std::move(dataset));
    }
    // hand out the datasets
    return result;
}

studio::BridgeMeasureResponse studio::BridgeClient::measure(const std::uint64_t window_id, const int dataset_id, const BridgeMeasureRequest& measurement) const {
    // build the measure route
    std::string path = "/v1/windows/" + std::to_string(window_id) + "/datasets/" + std::to_string(dataset_id) + "/measure";
    // start the query string
    path += "?expression=" + url_encode(measurement.expression);
    // append the operation
    path += "&operation=" + url_encode(measurement.operation);
    // append the optional revision
    if (measurement.revision.has_value())
        path += "&revision=" + std::to_string(*measurement.revision);
    // append the optional step
    if (measurement.step.has_value())
        path += "&step=" + std::to_string(*measurement.step);
    // append the optional range bounds
    if (measurement.from.has_value()) {
        // format the lower bound
        std::ostringstream stream;
        // keep the numeric precision exact
        stream << std::setprecision(17) << *measurement.from;
        // append the query parameter
        path += "&from=" + url_encode(stream.str());
    }
    // append the optional upper bound
    if (measurement.to.has_value()) {
        // format the upper bound
        std::ostringstream stream;
        // keep the numeric precision exact
        stream << std::setprecision(17) << *measurement.to;
        // append the query parameter
        path += "&to=" + url_encode(stream.str());
    }
    // request the measurement
    const HttpResponse response = request("GET", path);
    // reject any error status
    if (response.status < 200 || response.status >= 300)
        throw make_error(response, path);
    // parse the measurement document
    const JsonValue document = parse_object(response.body);
    // build the measurement result
    BridgeMeasureResponse result;
    result.expression = required_string(document, "expression");
    result.operation = required_string(document, "operation");
    const JsonValue* value = document.find("value");
    // require a numeric value
    if (value == nullptr || !value->is_number())
        throw BridgeClientError(0, "missing value in measure response");
    result.value = value->number();
    result.unit = optional_string(document, "unit");
    result.formatted = optional_string(document, "formatted");
    result.analysis = optional_string(document, "analysis");
    result.dataset = static_cast<int>(json_unsigned(document.find("dataset")).value_or(0));
    result.revision = json_unsigned(document.find("revision")).value_or(0);
    // read the optional step
    const JsonValue* step = document.find("step");
    if (step != nullptr && step->is_number())
        result.step = static_cast<std::uint64_t>(step->number());
    // read the optional range
    const JsonValue* range = document.find("range");
    if (range != nullptr && range->is_object()) {
        // read the lower bound
        const JsonValue* from = range->find("from");
        if (from != nullptr && from->is_number())
            result.from = from->number();
        // read the upper bound
        const JsonValue* to = range->find("to");
        if (to != nullptr && to->is_number())
            result.to = to->number();
    }
    // hand out the measurement
    return result;
}

studio::BridgePlotResponse studio::BridgeClient::plot(const std::uint64_t window_id, const int dataset_id, const BridgePlotRequest& plot_request) const {
    // build the chart creation body
    JsonWriter writer;
    writer.begin_object();
    writer.key("expressions").begin_array();
    for (const std::string& expression : plot_request.expressions)
        writer.string(expression);
    writer.end_array();
    writer.key("mode").string(plot_request.mode);
    if (plot_request.revision.has_value())
        writer.key("revision").unsigned_integer(*plot_request.revision);
    writer.end_object();
    // build the chart creation route
    const std::string path = "/v1/windows/" + std::to_string(window_id) + "/datasets/" + std::to_string(dataset_id) + "/charts";
    // send the request
    const HttpResponse response = request("POST", path, writer.text());
    // reject any error status
    if (response.status < 200 || response.status >= 300)
        throw make_error(response, path);
    // parse the chart document
    const JsonValue document = parse_object(response.body);
    // find the chart object
    const JsonValue* chart = document.find("chart");
    // require the chart object
    if (chart == nullptr || !chart->is_object())
        throw BridgeClientError(0, "missing chart object in plot response");
    // build the plot result
    BridgePlotResponse result;
    result.chart_index = static_cast<std::size_t>(json_unsigned(chart->find("index")).value_or(0));
    // read the plotted expressions
    if (const JsonValue* expressions = chart->find("expressions"); expressions != nullptr && expressions->is_array()) {
        // collect every expression name
        for (const JsonValue& expression : expressions->array()) {
            // keep string entries
            if (expression.is_string())
                result.expressions.push_back(expression.string());
        }
    }
    // hand out the plot result
    return result;
}

studio::BridgeClient::HttpResponse studio::BridgeClient::request(const std::string_view method, const std::string_view path, const std::string_view body) const {
    // combine the endpoint and route
    const std::string url_text = m_endpoint + std::string(path);
    // parse the loopback endpoint
    nng_url* raw_url = nullptr;
    // reject an invalid endpoint
    if (nng_url_parse(&raw_url, url_text.c_str()) != 0)
        throw BridgeClientError(0, "invalid live bridge endpoint");
    // own the parsed url
    std::unique_ptr<nng_url, UrlDeleter> url(raw_url);
    // create the HTTP client
    nng_http_client* raw_client = nullptr;
    // reject a failed client allocation
    if (nng_http_client_alloc(&raw_client, url.get()) != 0)
        throw BridgeClientError(0, "failed to create live bridge client");
    // own the client
    std::unique_ptr<nng_http_client, ClientDeleter> client(raw_client);
    // allocate the request
    nng_http_req* raw_request = nullptr;
    // reject a failed request allocation
    if (nng_http_req_alloc(&raw_request, url.get()) != 0)
        throw BridgeClientError(0, "failed to create live bridge request");
    // own the request
    std::unique_ptr<nng_http_req, RequestDeleter> request(raw_request);
    // set the HTTP method
    (void)nng_http_req_set_method(request.get(), std::string(method).c_str());
    // set the route including its query
    (void)nng_http_req_set_uri(request.get(), std::string(path).c_str());
    // attach the bearer token
    const std::string authorization = "Bearer " + m_token;
    (void)nng_http_req_set_header(request.get(), "Authorization", authorization.c_str());
    // attach a JSON body when one was supplied
    if (!body.empty()) {
        // declare the body type
        (void)nng_http_req_set_header(request.get(), "Content-Type", "application/json");
        // copy the body into the request
        (void)nng_http_req_copy_data(request.get(), body.data(), body.size());
    }
    // allocate the response
    nng_http_res* raw_response = nullptr;
    // reject a failed response allocation
    if (nng_http_res_alloc(&raw_response) != 0)
        throw BridgeClientError(0, "failed to create live bridge response");
    // own the response
    std::unique_ptr<nng_http_res, ResponseDeleter> response(raw_response);
    // allocate the transaction context
    nng_aio* raw_aio = nullptr;
    // reject a failed context allocation
    if (nng_aio_alloc(&raw_aio, nullptr, nullptr) != 0)
        throw BridgeClientError(0, "failed to create live bridge transaction");
    // own the transaction context
    std::unique_ptr<nng_aio, AioDeleter> aio(raw_aio);
    // bound the transaction
    nng_aio_set_timeout(aio.get(), REQUEST_TIMEOUT_MS);
    // execute the transaction
    nng_http_client_transact(client.get(), request.get(), response.get(), aio.get());
    // wait for the transaction to finish
    nng_aio_wait(aio.get());
    // reject a failed transport
    if (nng_aio_result(aio.get()) != 0)
        throw BridgeClientError(0, "live bridge request failed: " + std::string(nng_strerror(nng_aio_result(aio.get()))));
    // build the response record
    HttpResponse result;
    result.status = static_cast<int>(nng_http_res_get_status(response.get()));
    // read the response body
    void* data = nullptr;
    size_t size = 0;
    nng_http_res_get_data(response.get(), &data, &size);
    // copy a non-empty body
    if (data != nullptr && size > 0)
        result.body.assign(static_cast<const char*>(data), size);
    // read the revision header when present
    if (const char* revision = nng_http_res_get_header(response.get(), "X-Xyce-Revision"); revision != nullptr) {
        // parse the unsigned header value
        std::uint64_t parsed = 0;
        // reject a malformed header
        const std::string revision_text(revision);
        // parse the complete number
        const std::from_chars_result conversion = std::from_chars(revision_text.data(), revision_text.data() + revision_text.size(), parsed);
        // keep a valid value
        if (conversion.ec == std::errc{} && conversion.ptr == revision_text.data() + revision_text.size())
            result.revision = parsed;
    }
    // hand out the response
    return result;
}

std::string studio::BridgeClient::error_message(const std::string_view body) {
    // parse an error document when possible
    const std::optional<JsonValue> document = parse_json(body);
    // fall back to the raw body
    if (!document.has_value() || !document->is_object())
        return std::string(body);
    // read the error field
    const JsonValue* error = document->find("error");
    // use a string error directly
    if (error != nullptr && error->is_string())
        return error->string();
    // fall back to the raw body
    return std::string(body);
}

studio::BridgeClientError studio::BridgeClient::make_error(const HttpResponse& response, const std::string_view path) {
    // build a readable message with the path and status
    std::string message = std::string(path) + " returned HTTP " + std::to_string(response.status);
    // read the structured error message
    const std::string detail = error_message(response.body);
    // append the detail when it carries one
    if (!detail.empty() && detail != response.body)
        message += ": " + detail;
    // read the optional error code
    std::string code;
    // parse the body for a code field
    if (const std::optional<JsonValue> document = parse_json(response.body); document.has_value() && document->is_object())
        code = optional_string(*document, "code");
    // hand out the client error
    return BridgeClientError(response.status, std::move(message), std::move(code), response.revision);
}
