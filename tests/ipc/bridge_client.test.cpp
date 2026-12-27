#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include "ipc/bridge_client.h"
#include "ipc/live_bridge.h"
#include "ipc/live_data.h"

namespace
{
    // the window double the bridge client discovers
    class FakeClientWindow final : public studio::LiveWindow
    {
    public:
        FakeClientWindow() {
            descriptor.id = 1;
            descriptor.title = "client dataset";
            descriptor.revision = 2;
            descriptor.plot_type = PlotType::TRANSIENT;
            descriptor.abscissa = studio::LiveArrayDescriptor{.key = "abscissa", .name = "time", .unit = "s", .complex = false, .samples = 1, .steps = {{0, 1}}};
            descriptor.expressions.push_back(studio::LiveArrayDescriptor{.key = "signal_0000", .name = "V(out)", .unit = "V", .complex = false, .samples = 1, .steps = {{0, 1}}});
        }

        [[nodiscard]] std::uint64_t live_window_id() const override { return 9; }

        [[nodiscard]] std::string live_window_title() const override { return "client window"; }

        [[nodiscard]] std::string live_project_path() const override { return "/tmp/client-project"; }

        [[nodiscard]] std::vector<studio::LiveDatasetDescriptor> live_datasets() const override { return {descriptor}; }

        [[nodiscard]] std::optional<studio::LiveDatasetSnapshot> live_dataset_snapshot(int, std::uint64_t) override { return std::nullopt; }

        [[nodiscard]] std::optional<std::uint64_t> live_dataset_revision(int) const override { return descriptor.revision; }

        [[nodiscard]] std::optional<std::vector<fourier::SignalTable>> live_fourier_tables(int) const override { return std::nullopt; }

        // the descriptor the window lists
        studio::LiveDatasetDescriptor descriptor;
    };
} // namespace

TEST(BridgeClientChecks, percent_encodes_query_values) {
    // arrange / act: one expression containing query punctuation
    const std::string encoded = studio::BridgeClient::url_encode("V(out) * 2/a+b");
    // assert: reserved punctuation is percent encoded
    EXPECT_EQ(encoded, "V%28out%29%20%2A%202%2Fa%2Bb");
}

TEST(BridgeClientChecks, finds_the_window_matching_the_project_path) {
    // arrange: a scratch discovery directory and a running fake bridge
    const std::filesystem::path directory = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "bridge-client-discovery";
    std::error_code error;
    std::filesystem::remove_all(directory, error);
    std::filesystem::create_directories(directory, error);
    FakeClientWindow window;
    studio::LiveBridge bridge([](std::function<void()> task) { task(); }, [&window] { return std::vector<studio::LiveWindow*>{&window}; });
    ASSERT_TRUE(bridge.start(directory));
#ifndef _WIN32
    const std::optional<std::string> prior = std::getenv("XYCE_STUDIO_IPC_DIR") != nullptr ? std::optional<std::string>(std::getenv("XYCE_STUDIO_IPC_DIR")) : std::nullopt;
#endif
#ifdef _WIN32
    _putenv_s("XYCE_STUDIO_IPC_DIR", directory.string().c_str());
#else
    setenv("XYCE_STUDIO_IPC_DIR", directory.string().c_str(), 1);
#endif
    // act: find the connection for the matching project
    std::string connect_error;
    const std::optional<studio::BridgeConnection> connection = studio::BridgeClient::find_connection("/tmp/client-project", connect_error);
    // assert: the matching window and its features are returned
    ASSERT_TRUE(connection.has_value()) << connect_error;
    EXPECT_EQ(connection->window.id, 9U);
    EXPECT_EQ(connection->window.title, "client window");
    EXPECT_EQ(connection->window.project_path, "/tmp/client-project");
    EXPECT_EQ(connection->window.datasets, 1U);
    EXPECT_NE(std::find(connection->features.begin(), connection->features.end(), "measure"), connection->features.end());
    EXPECT_NE(std::find(connection->features.begin(), connection->features.end(), "charts"), connection->features.end());
    // act / assert: another project finds no window
    std::string missing_error;
    EXPECT_FALSE(studio::BridgeClient::find_connection("/tmp/other-project", missing_error).has_value());
    EXPECT_NE(missing_error.find("no running Xyce Studio for project"), std::string::npos);
    // act / assert: an empty project path is rejected instead of matching any window
    std::string empty_error;
    EXPECT_FALSE(studio::BridgeClient::find_connection("", empty_error).has_value());
    EXPECT_NE(empty_error.find("has no project path"), std::string::npos);
    // restore the discovery override
#ifdef _WIN32
    _putenv_s("XYCE_STUDIO_IPC_DIR", "");
#else
    if (prior.has_value())
        setenv("XYCE_STUDIO_IPC_DIR", prior->c_str(), 1);
    else
        unsetenv("XYCE_STUDIO_IPC_DIR");
#endif
    // release the scratch directory
    std::filesystem::remove_all(directory, error);
}
