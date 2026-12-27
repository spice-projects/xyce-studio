#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include <nng/nng.h>
#include <nng/protocol/reqrep0/rep.h>

#include "common/commands/base_commands.pb.h"
#include "common/commands/editor_commands.pb.h"
#include "common/envelope.pb.h"
#include "common/types/base_types.pb.h"
#include "common/types/enums.pb.h"
#include "ipc/bridge_client.h"
#include "ipc/discovery.h"
#include "ipc/live_bridge.h"
#include "ipc/live_data.h"
#include "kicad/kicad_connection.h"
#include "kicad/kicad_probe.h"
#include "probe_command.h"
#include "schematic/schematic_types.pb.h"

namespace
{
    // the studio window double the probe queries through the live bridge
    class FakeProbeWindow final : public studio::LiveWindow
    {
    public:
        FakeProbeWindow() {
            // the descriptor names one dataset with one signal
            descriptor.id = 1;
            descriptor.title = "probe dataset";
            descriptor.revision = 3;
            descriptor.plot_type = PlotType::TRANSIENT;
            descriptor.abscissa = studio::LiveArrayDescriptor{.key = "abscissa", .name = "time", .unit = "s", .complex = false, .samples = 3, .steps = {{0, 3}}};
            descriptor.expressions.push_back(studio::LiveArrayDescriptor{.key = "signal_0000", .name = "V(out)", .unit = "V", .complex = false, .samples = 3, .steps = {{0, 3}}});
        }

        [[nodiscard]] std::uint64_t live_window_id() const override { return 7; }

        [[nodiscard]] std::string live_window_title() const override { return "probe window"; }

        [[nodiscard]] std::string live_project_path() const override { return "/tmp/probe-project"; }

        [[nodiscard]] std::vector<studio::LiveDatasetDescriptor> live_datasets() const override { return has_datasets ? std::vector<studio::LiveDatasetDescriptor>{descriptor} : std::vector<studio::LiveDatasetDescriptor>{}; }

        [[nodiscard]] std::optional<studio::LiveDatasetSnapshot> live_dataset_snapshot(int, std::uint64_t) override { return std::nullopt; }

        [[nodiscard]] std::optional<std::uint64_t> live_dataset_revision(int) const override { return descriptor.revision; }

        [[nodiscard]] std::optional<std::vector<fourier::SignalTable>> live_fourier_tables(int) const override { return std::nullopt; }

        [[nodiscard]] studio::LiveMeasureResult live_measure(const studio::LiveMeasureRequest& request) override {
            // record the call and serve the stale-then-fresh result
            measure_calls++;
            if (stale_once && measure_calls == 1) {
                // bump the dataset revision the client refreshes
                descriptor.revision = 4;
                // return the conflict result
                studio::LiveMeasureResult result;
                result.status = studio::LiveMeasureResult::Status::Stale;
                result.revision = 4;
                result.message = "revision changed";
                return result;
            }
            // let a test override the measurement outcome
            if (measure_handler)
                return measure_handler(request);
            // build the successful measurement
            studio::LiveMeasureResult result;
            result.status = studio::LiveMeasureResult::Status::Ok;
            result.revision = descriptor.revision;
            result.expression = request.expression;
            result.operation = request.operation;
            result.value = 2.5;
            result.unit = "V";
            result.formatted = "2.5 V";
            result.analysis = "TRANSIENT";
            return result;
        }

        [[nodiscard]] studio::LivePlotResult live_plot(const studio::LivePlotRequest& request) override {
            // record the call and its mode and serve the stale-then-fresh result
            plot_calls++;
            last_plot_mode = request.mode;
            if (plot_stale_once && plot_calls == 1) {
                // bump the dataset revision the client refreshes
                descriptor.revision = 4;
                // return the conflict result
                studio::LivePlotResult result;
                result.status = studio::LivePlotResult::Status::Stale;
                result.revision = 4;
                result.message = "revision changed";
                return result;
            }
            // let a test override the plot outcome
            if (plot_handler)
                return plot_handler(request);
            // build a successful chart
            studio::LivePlotResult result;
            result.status = studio::LivePlotResult::Status::Ok;
            result.revision = descriptor.revision;
            result.chart_index = 1;
            result.chart.kind = ChartKind::XY;
            result.chart.expressions = request.expressions;
            return result;
        }

        // the descriptor the window lists
        studio::LiveDatasetDescriptor descriptor;
        // whether the window has datasets
        bool has_datasets = true;
        // whether the first measurement reports a stale revision
        bool stale_once = false;
        // whether the first plot reports a stale revision
        bool plot_stale_once = false;
        // the optional measurement override
        std::function<studio::LiveMeasureResult(const studio::LiveMeasureRequest&)> measure_handler;
        // the optional plot override
        std::function<studio::LivePlotResult(const studio::LivePlotRequest&)> plot_handler;
        // how many measurements arrived
        int measure_calls = 0;
        // how many plot commands arrived
        int plot_calls = 0;
        // the mode of the last plot command
        std::string last_plot_mode;
    };
} // namespace

TEST(ProbeCommandChecks, measures_stale_then_writes_an_annotation) {
    // arrange: a fake studio bridge over a fake window
    const std::filesystem::path directory = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "probe-command-measure";
    std::error_code error;
    std::filesystem::remove_all(directory, error);
    std::filesystem::create_directories(directory, error);
    FakeProbeWindow window;
    window.stale_once = true;
    studio::LiveBridge bridge([](std::function<void()> task) { task(); }, [&window] { return std::vector<studio::LiveWindow*>{&window}; });
    ASSERT_TRUE(bridge.start(directory));
    const std::vector<studio::DiscoveryRecord> records = studio::list_discovery_records(directory);
    ASSERT_EQ(records.size(), 1U);
    studio::BridgeConnection connection;
    connection.endpoint = records[0].endpoint;
    connection.token = records[0].token;
    connection.features = {"measure", "charts"};
    connection.window.id = 7;
    connection.window.active_dataset = 1;
    connection.window.project_path = "/tmp/probe-project";
    // arrange: a fake KiCad server accepting the annotation write sequence
    const std::string url = "ipc:///tmp/xyce_studio_probe_command_measure.sock";
    bool server_error = false;
    std::promise<void> ready;
    kiapi::schematic::types::SchematicText created_item;
    std::jthread server([&] {
        nng_socket socket;
        if (nng_rep0_open(&socket) != 0 || nng_listen(socket, url.c_str(), nullptr, 0) != 0) {
            server_error = true;
            ready.set_value();
            return;
        }
        nng_socket_set_ms(socket, NNG_OPT_RECVTIMEO, 3000);
        ready.set_value();
        for (int index = 0; index < 4; ++index) {
            void* data = nullptr;
            size_t size = 0;
            if (nng_recv(socket, &data, &size, NNG_FLAG_ALLOC) != 0) {
                server_error = true;
                break;
            }
            kiapi::common::ApiRequest request;
            const bool parsed = request.ParseFromArray(data, static_cast<int>(size));
            nng_free(data, size);
            if (!parsed) {
                server_error = true;
                break;
            }
            kiapi::common::ApiResponse response;
            response.mutable_header()->set_kicad_token("server-token");
            response.mutable_status()->set_status(kiapi::common::AS_OK);
            if (request.message().Is<kiapi::common::commands::GetItems>()) {
                kiapi::common::commands::GetItemsResponse items_response;
                items_response.set_status(kiapi::common::types::IRS_OK);
                response.mutable_message()->PackFrom(items_response);
            }
            else if (request.message().Is<kiapi::common::commands::BeginCommit>()) {
                kiapi::common::commands::BeginCommitResponse begin_response;
                begin_response.mutable_id()->set_value("commit-1");
                response.mutable_message()->PackFrom(begin_response);
            }
            else if (request.message().Is<kiapi::common::commands::CreateItems>()) {
                kiapi::common::commands::CreateItems create;
                if (!request.message().UnpackTo(&create) || !create.items(0).UnpackTo(&created_item)) {
                    server_error = true;
                    break;
                }
                kiapi::common::commands::CreateItemsResponse create_response;
                create_response.set_status(kiapi::common::types::IRS_OK);
                kiapi::common::commands::ItemCreationResult* result = create_response.add_created_items();
                result->mutable_status()->set_code(kiapi::common::commands::ISC_OK);
                response.mutable_message()->PackFrom(create_response);
            }
            else if (request.message().Is<kiapi::common::commands::EndCommit>()) {
                response.mutable_message()->PackFrom(kiapi::common::commands::EndCommitResponse{});
            }
            else {
                server_error = true;
                response.mutable_status()->set_status(kiapi::common::AS_UNHANDLED);
            }
            std::string payload;
            response.SerializeToString(&payload);
            if (nng_send(socket, payload.data(), payload.size(), 0) != 0) {
                server_error = true;
                break;
            }
        }
        nng_close(socket);
    });
    ready.get_future().wait();
    KiCadConnection kicad(url, "", "test-client");
    KiCadProbeTarget target;
    target.document.set_type(kiapi::common::types::DOCTYPE_SCHEMATIC);
    target.project_path = "/tmp/probe-project";
    target.expression = "V(out)";
    target.item_id = "wire-1";
    target.anchor.set_x_nm(0);
    target.anchor.set_y_nm(0);
    // act: run the measurement action
    const probe::ProbeOutcome outcome = probe::run_probe_action("measure-rms", kicad, target, connection);
    server.join();
    // assert: the stale revision was retried and the annotation was created
    EXPECT_FALSE(server_error);
    EXPECT_TRUE(outcome.ok) << outcome.message;
    EXPECT_EQ(window.measure_calls, 2);
    EXPECT_EQ(window.plot_calls, 0);
    EXPECT_EQ(created_item.text().text(), "V(out) RMS: 2.5 V (TRANSIENT)");
    EXPECT_TRUE(created_item.exclude_from_sim());
    EXPECT_EQ(created_item.custom_properties_size(), 4);
}

TEST(ProbeCommandChecks, plots_the_selected_expression) {
    // arrange: a fake studio bridge over a fake window
    const std::filesystem::path directory = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "probe-command-plot";
    std::error_code error;
    std::filesystem::remove_all(directory, error);
    std::filesystem::create_directories(directory, error);
    FakeProbeWindow window;
    studio::LiveBridge bridge([](std::function<void()> task) { task(); }, [&window] { return std::vector<studio::LiveWindow*>{&window}; });
    ASSERT_TRUE(bridge.start(directory));
    const std::vector<studio::DiscoveryRecord> records = studio::list_discovery_records(directory);
    ASSERT_EQ(records.size(), 1U);
    studio::BridgeConnection connection;
    connection.endpoint = records[0].endpoint;
    connection.token = records[0].token;
    connection.features = {"measure", "charts"};
    connection.window.id = 7;
    connection.window.active_dataset = 1;
    connection.window.project_path = "/tmp/probe-project";
    // arrange: a dummy KiCad server the plot action does not use
    const std::string url = "ipc:///tmp/xyce_studio_probe_command_plot.sock";
    std::promise<void> ready;
    std::jthread server([&] {
        nng_socket socket;
        if (nng_rep0_open(&socket) != 0 || nng_listen(socket, url.c_str(), nullptr, 0) != 0) {
            ready.set_value();
            return;
        }
        ready.set_value();
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        nng_close(socket);
    });
    ready.get_future().wait();
    KiCadConnection kicad(url, "", "test-client");
    KiCadProbeTarget target;
    target.project_path = "/tmp/probe-project";
    target.expression = "V(out)";
    target.item_id = "wire-1";
    // act: run the plot action
    const probe::ProbeOutcome outcome = probe::run_probe_action("plot", kicad, target, connection);
    server.join();
    // assert: the bridge received the plot command and no schematic write happened
    EXPECT_TRUE(outcome.ok) << outcome.message;
    EXPECT_EQ(window.plot_calls, 1);
    EXPECT_EQ(window.last_plot_mode, "add");
    EXPECT_EQ(window.measure_calls, 0);
}

TEST(ProbeCommandChecks, retries_a_stale_plot_and_reports_unknown_expressions) {
    // arrange: a fake studio bridge over a fake window
    const std::filesystem::path directory = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "probe-command-plot-stale";
    std::error_code error;
    std::filesystem::remove_all(directory, error);
    std::filesystem::create_directories(directory, error);
    FakeProbeWindow window;
    window.plot_stale_once = true;
    studio::LiveBridge bridge([](std::function<void()> task) { task(); }, [&window] { return std::vector<studio::LiveWindow*>{&window}; });
    ASSERT_TRUE(bridge.start(directory));
    const std::vector<studio::DiscoveryRecord> records = studio::list_discovery_records(directory);
    ASSERT_EQ(records.size(), 1U);
    studio::BridgeConnection connection;
    connection.endpoint = records[0].endpoint;
    connection.token = records[0].token;
    connection.features = {"measure", "charts"};
    connection.window.id = 7;
    connection.window.active_dataset = 1;
    // arrange: a dummy KiCad server the plot action does not use
    const std::string url = "ipc:///tmp/xyce_studio_probe_command_plot_stale.sock";
    std::promise<void> ready;
    std::jthread server([&] {
        nng_socket socket;
        if (nng_rep0_open(&socket) != 0 || nng_listen(socket, url.c_str(), nullptr, 0) != 0) {
            ready.set_value();
            return;
        }
        ready.set_value();
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        nng_close(socket);
    });
    ready.get_future().wait();
    KiCadConnection kicad(url, "", "test-client");
    KiCadProbeTarget target;
    target.project_path = "/tmp/probe-project";
    target.expression = "V(out)";
    // act: plot with one stale revision
    const probe::ProbeOutcome plot_outcome = probe::run_probe_action("plot", kicad, target, connection);
    // assert: the stale revision was retried once
    EXPECT_TRUE(plot_outcome.ok) << plot_outcome.message;
    EXPECT_EQ(window.plot_calls, 2);
    // arrange: a measurement handler returning an unknown expression
    window.measure_handler = [](const studio::LiveMeasureRequest&) {
        studio::LiveMeasureResult result;
        result.status = studio::LiveMeasureResult::Status::InvalidExpression;
        result.message = "expression not found";
        return result;
    };
    // act: measure through the failing handler
    const probe::ProbeOutcome measure_outcome = probe::run_probe_action("measure-rms", kicad, target, connection);
    server.join();
    // assert: the bridge error reaches the probe outcome
    EXPECT_FALSE(measure_outcome.ok);
    EXPECT_NE(measure_outcome.message.find("expression not found"), std::string::npos);
}

TEST(ProbeCommandChecks, reports_missing_kicad_environment_and_stale_socket) {
    // arrange: clear the KiCad plugin variables and remember their prior values
#ifdef _WIN32
    char* prior_socket_text = nullptr;
    size_t prior_socket_size = 0;
    _dupenv_s(&prior_socket_text, &prior_socket_size, "KICAD_API_SOCKET");
    char* prior_token_text = nullptr;
    size_t prior_token_size = 0;
    _dupenv_s(&prior_token_text, &prior_token_size, "KICAD_API_TOKEN");
    const std::optional<std::string> prior_socket = prior_socket_text != nullptr ? std::optional<std::string>(prior_socket_text) : std::nullopt;
    const std::optional<std::string> prior_token = prior_token_text != nullptr ? std::optional<std::string>(prior_token_text) : std::nullopt;
    std::free(prior_socket_text);
    std::free(prior_token_text);
    _putenv_s("KICAD_API_SOCKET", "");
    _putenv_s("KICAD_API_TOKEN", "");
#else
    const std::optional<std::string> prior_socket = std::getenv("KICAD_API_SOCKET") != nullptr ? std::optional<std::string>(std::getenv("KICAD_API_SOCKET")) : std::nullopt;
    const std::optional<std::string> prior_token = std::getenv("KICAD_API_TOKEN") != nullptr ? std::optional<std::string>(std::getenv("KICAD_API_TOKEN")) : std::nullopt;
    unsetenv("KICAD_API_SOCKET");
    unsetenv("KICAD_API_TOKEN");
#endif
    // act: run the probe outside KiCad
    const probe::ProbeOutcome outside = probe::execute_probe_action("measure-rms");
    // assert: the probe reports the missing environment
    EXPECT_FALSE(outside.ok);
    EXPECT_NE(outside.message.find("must be launched from KiCad"), std::string::npos);
    // arrange: a token with an unreachable socket
#ifdef _WIN32
    _putenv_s("KICAD_API_SOCKET", "ipc:///tmp/xyce_studio_probe_missing.sock");
    _putenv_s("KICAD_API_TOKEN", "token");
#else
    setenv("KICAD_API_SOCKET", "ipc:///tmp/xyce_studio_probe_missing.sock", 1);
    setenv("KICAD_API_TOKEN", "token", 1);
#endif
    // act: run the probe against the stale socket
    const probe::ProbeOutcome stale = probe::execute_probe_action("measure-rms");
    // assert: the failed dial becomes a reported error rather than a crash
    EXPECT_FALSE(stale.ok);
    EXPECT_FALSE(stale.message.empty());
    // restore the prior environment
#ifdef _WIN32
    _putenv_s("KICAD_API_SOCKET", prior_socket.has_value() ? prior_socket->c_str() : "");
    _putenv_s("KICAD_API_TOKEN", prior_token.has_value() ? prior_token->c_str() : "");
#else
    if (prior_socket.has_value())
        setenv("KICAD_API_SOCKET", prior_socket->c_str(), 1);
    else
        unsetenv("KICAD_API_SOCKET");
    if (prior_token.has_value())
        setenv("KICAD_API_TOKEN", prior_token->c_str(), 1);
    else
        unsetenv("KICAD_API_TOKEN");
#endif
}

TEST(ProbeCommandChecks, rejects_kicad_10_before_issuing_schematic_commands) {
    // arrange: a fake KiCad 10 server answering only the version query
    const std::string url = "ipc:///tmp/xyce_studio_probe_command_kicad10.sock";
    bool server_error = false;
    int requests = 0;
    std::promise<void> ready;
    std::jthread server([&] {
        nng_socket socket;
        if (nng_rep0_open(&socket) != 0 || nng_listen(socket, url.c_str(), nullptr, 0) != 0) {
            server_error = true;
            ready.set_value();
            return;
        }
        nng_socket_set_ms(socket, NNG_OPT_RECVTIMEO, 3000);
        ready.set_value();
        void* data = nullptr;
        size_t size = 0;
        if (nng_recv(socket, &data, &size, NNG_FLAG_ALLOC) != 0) {
            server_error = true;
            nng_close(socket);
            return;
        }
        kiapi::common::ApiRequest request;
        const bool parsed = request.ParseFromArray(data, static_cast<int>(size));
        nng_free(data, size);
        if (!parsed || !request.message().Is<kiapi::common::commands::GetVersion>()) {
            server_error = true;
            nng_close(socket);
            return;
        }
        requests++;
        kiapi::common::commands::GetVersionResponse version_response;
        version_response.mutable_version()->set_major(10);
        version_response.mutable_version()->set_minor(0);
        version_response.mutable_version()->set_patch(0);
        version_response.mutable_version()->set_full_version("10.0.0");
        kiapi::common::ApiResponse response;
        response.mutable_header()->set_kicad_token("server-token");
        response.mutable_status()->set_status(kiapi::common::AS_OK);
        response.mutable_message()->PackFrom(version_response);
        std::string payload;
        response.SerializeToString(&payload);
        if (nng_send(socket, payload.data(), payload.size(), 0) != 0)
            server_error = true;
        nng_close(socket);
    });
    ready.get_future().wait();
    // arrange: point the probe at the fake KiCad 10 server
#ifdef _WIN32
    char* prior_socket_text = nullptr;
    size_t prior_socket_size = 0;
    _dupenv_s(&prior_socket_text, &prior_socket_size, "KICAD_API_SOCKET");
    char* prior_token_text = nullptr;
    size_t prior_token_size = 0;
    _dupenv_s(&prior_token_text, &prior_token_size, "KICAD_API_TOKEN");
    const std::optional<std::string> prior_socket = prior_socket_text != nullptr ? std::optional<std::string>(prior_socket_text) : std::nullopt;
    const std::optional<std::string> prior_token = prior_token_text != nullptr ? std::optional<std::string>(prior_token_text) : std::nullopt;
    std::free(prior_socket_text);
    std::free(prior_token_text);
    _putenv_s("KICAD_API_SOCKET", url.c_str());
    _putenv_s("KICAD_API_TOKEN", "token");
#else
    const std::optional<std::string> prior_socket = std::getenv("KICAD_API_SOCKET") != nullptr ? std::optional<std::string>(std::getenv("KICAD_API_SOCKET")) : std::nullopt;
    const std::optional<std::string> prior_token = std::getenv("KICAD_API_TOKEN") != nullptr ? std::optional<std::string>(std::getenv("KICAD_API_TOKEN")) : std::nullopt;
    setenv("KICAD_API_SOCKET", url.c_str(), 1);
    setenv("KICAD_API_TOKEN", "token", 1);
#endif
    // act: run a probe action in KiCad 10
    const probe::ProbeOutcome outcome = probe::execute_probe_action("measure-rms");
    // restore the prior environment
#ifdef _WIN32
    _putenv_s("KICAD_API_SOCKET", prior_socket.has_value() ? prior_socket->c_str() : "");
    _putenv_s("KICAD_API_TOKEN", prior_token.has_value() ? prior_token->c_str() : "");
#else
    if (prior_socket.has_value())
        setenv("KICAD_API_SOCKET", prior_socket->c_str(), 1);
    else
        unsetenv("KICAD_API_SOCKET");
    if (prior_token.has_value())
        setenv("KICAD_API_TOKEN", prior_token->c_str(), 1);
    else
        unsetenv("KICAD_API_TOKEN");
#endif
    server.join();
    // assert: the probe reports the version requirement without issuing schematic commands
    EXPECT_FALSE(server_error);
    EXPECT_EQ(requests, 1);
    EXPECT_FALSE(outcome.ok);
    EXPECT_NE(outcome.message.find("require KiCad 11"), std::string::npos);
    EXPECT_NE(outcome.message.find("10.0.0"), std::string::npos);
}

TEST(ProbeCommandChecks, reports_missing_datasets_and_capabilities) {
    // arrange: a fake studio bridge with a window without datasets
    const std::filesystem::path directory = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "probe-command-errors";
    std::error_code error;
    std::filesystem::remove_all(directory, error);
    std::filesystem::create_directories(directory, error);
    FakeProbeWindow window;
    window.has_datasets = false;
    studio::LiveBridge bridge([](std::function<void()> task) { task(); }, [&window] { return std::vector<studio::LiveWindow*>{&window}; });
    ASSERT_TRUE(bridge.start(directory));
    const std::vector<studio::DiscoveryRecord> records = studio::list_discovery_records(directory);
    ASSERT_EQ(records.size(), 1U);
    studio::BridgeConnection connection;
    connection.endpoint = records[0].endpoint;
    connection.token = records[0].token;
    connection.features = {"measure", "charts"};
    connection.window.id = 7;
    connection.window.project_path = "/tmp/probe-project";
    const std::string url = "ipc:///tmp/xyce_studio_probe_command_errors.sock";
    std::promise<void> ready;
    std::jthread server([&] {
        nng_socket socket;
        if (nng_rep0_open(&socket) != 0 || nng_listen(socket, url.c_str(), nullptr, 0) != 0) {
            ready.set_value();
            return;
        }
        ready.set_value();
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        nng_close(socket);
    });
    ready.get_future().wait();
    KiCadConnection kicad(url, "", "test-client");
    KiCadProbeTarget target;
    target.project_path = "/tmp/probe-project";
    target.expression = "V(out)";
    // act: run the measurement on an app without datasets
    const probe::ProbeOutcome no_dataset = probe::run_probe_action("measure-rms", kicad, target, connection);
    // assert: the error names the missing results
    EXPECT_FALSE(no_dataset.ok);
    EXPECT_NE(no_dataset.message.find("no datasets"), std::string::npos);
    // arrange: an app without the measure capability
    connection.features = {};
    // act: run the measurement on the older app
    const probe::ProbeOutcome no_feature = probe::run_probe_action("measure-rms", kicad, target, connection);
    // assert: the error names the missing capability
    EXPECT_FALSE(no_feature.ok);
    EXPECT_NE(no_feature.message.find("does not support measure"), std::string::npos);
    // act: run an unknown action
    const probe::ProbeOutcome unknown = probe::run_probe_action("unknown", kicad, target, connection);
    // assert: the unknown action is refused
    EXPECT_FALSE(unknown.ok);
    EXPECT_NE(unknown.message.find("unknown probe action"), std::string::npos);
    server.join();
}
