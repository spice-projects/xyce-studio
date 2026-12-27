#pragma once

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace studio
{
    // error raised when a live bridge request returns a non-success status
    class BridgeClientError : public std::runtime_error
    {
    public:
        BridgeClientError(int status, std::string message, std::string code = {}, std::optional<std::uint64_t> revision = std::nullopt);

        [[nodiscard]] int status() const noexcept;

        [[nodiscard]] const std::string& code() const noexcept;

        [[nodiscard]] std::optional<std::uint64_t> revision() const noexcept;

    private:
        int m_status = 0;

        std::string m_code;

        std::optional<std::uint64_t> m_revision;
    };

    // one window a running studio publishes
    struct BridgeWindowInfo
    {
        // the window identity
        std::uint64_t id = 0;

        // the title the window presents
        std::string title;

        // how many datasets the window shows
        std::size_t datasets = 0;

        // the active dataset identity, or -1 on the netlist view
        int active_dataset = -1;

        // the project directory the window serves
        std::string project_path;
    };

    // one dataset summary a running studio publishes
    struct BridgeDatasetInfo
    {
        // the dataset identity
        int id = 0;

        // the dataset title
        std::string title;

        // the content revision
        std::uint64_t revision = 0;

        // the analysis type
        std::string plot_type;
    };

    // the studio endpoint, token, capabilities and matching window
    struct BridgeConnection
    {
        // the loopback endpoint
        std::string endpoint;

        // the bearer token
        std::string token;

        // the capabilities the bridge reports
        std::vector<std::string> features;

        // the window matching the active project
        BridgeWindowInfo window;
    };

    // one measurement request against a dataset
    struct BridgeMeasureRequest
    {
        // the Xyce expression to measure
        std::string expression;

        // the measurement operation
        std::string operation = "rms";

        // the optional expected dataset revision
        std::optional<std::uint64_t> revision;

        // the optional step index
        std::optional<std::uint64_t> step;

        // the optional inclusive lower abscissa bound
        std::optional<double> from;

        // the optional inclusive upper abscissa bound
        std::optional<double> to;
    };

    // one measurement result returned by a dataset
    struct BridgeMeasureResponse
    {
        // the expression measured
        std::string expression;

        // the operation performed
        std::string operation;

        // the numeric value
        double value = 0.0;

        // the unit inferred for the expression
        std::string unit;

        // the formatted value with unit
        std::string formatted;

        // the analysis type name
        std::string analysis;

        // the dataset identity
        int dataset = 0;

        // the dataset revision measured
        std::uint64_t revision = 0;

        // the step measured when one was requested
        std::optional<std::uint64_t> step;

        // the inclusive range measured when one was requested
        std::optional<double> from;

        std::optional<double> to;
    };

    // one chart creation request against a dataset
    struct BridgePlotRequest
    {
        // the expressions to plot
        std::vector<std::string> expressions;

        // the chart mode
        std::string mode = "add";

        // the optional expected dataset revision
        std::optional<std::uint64_t> revision;
    };

    // one chart creation result returned by a dataset
    struct BridgePlotResponse
    {
        // the chart index the server created
        std::size_t chart_index = 0;

        // the expressions plotted
        std::vector<std::string> expressions;
    };

    // client for the studio live bridge over loopback HTTP
    class BridgeClient
    {
    public:
        BridgeClient(std::string endpoint, std::string token);

        BridgeClient(const BridgeClient&) = delete;

        BridgeClient& operator=(const BridgeClient&) = delete;

        // find the running studio window matching the given project path
        [[nodiscard]] static std::optional<BridgeConnection> find_connection(const std::string& project_path, std::string& error);

        // read the bridge health document and its features
        [[nodiscard]] std::vector<std::string> health() const;

        // list the windows the running app keeps
        [[nodiscard]] std::vector<BridgeWindowInfo> windows() const;

        // list the datasets of one window
        [[nodiscard]] std::vector<BridgeDatasetInfo> datasets(std::uint64_t window_id) const;

        // request one measurement from a dataset
        [[nodiscard]] BridgeMeasureResponse measure(std::uint64_t window_id, int dataset_id, const BridgeMeasureRequest& request) const;

        // request one chart creation on a dataset
        [[nodiscard]] BridgePlotResponse plot(std::uint64_t window_id, int dataset_id, const BridgePlotRequest& request) const;

        // percent-encode one query component
        [[nodiscard]] static std::string url_encode(std::string_view text);

    private:
        // one HTTP response the transport returned
        struct HttpResponse
        {
            // the HTTP status code
            int status = 0;

            // the response body
            std::string body;

            // the revision header when the server reported one
            std::optional<std::uint64_t> revision;
        };

        // send one HTTP request through the NNG client
        [[nodiscard]] HttpResponse request(std::string_view method, std::string_view path, std::string_view body = {}) const;

        // parse a JSON object response or throw a client error
        [[nodiscard]] static std::string error_message(std::string_view body);

        // raise a client error from one non-success response
        [[nodiscard]] static BridgeClientError make_error(const HttpResponse& response, std::string_view path);

        // the loopback endpoint
        std::string m_endpoint;

        // the bearer token every request carries
        std::string m_token;
    };
} // namespace studio
