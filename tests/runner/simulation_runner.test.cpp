#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <type_traits>
#include <vector>

#include <gtest/gtest.h>

#include "runner/simulation_runner.h"

TEST(SimulationRunnerChecks, start_takes_a_command_and_a_working_directory) {
    // arrange / act
    using Signature = void (SimulationRunner::*)(const std::vector<std::string>&, const std::filesystem::path&);
    // assert
    EXPECT_TRUE((std::is_same_v<decltype(&SimulationRunner::start), Signature>));
}

TEST(SimulationRunnerChecks, copy_constructor_is_deleted) {
    // arrange / act
    constexpr bool is_copy_constructible = std::is_copy_constructible_v<SimulationRunner>;
    constexpr bool is_copy_assignable = std::is_copy_assignable_v<SimulationRunner>;
    // assert
    EXPECT_FALSE(is_copy_constructible);
    EXPECT_FALSE(is_copy_assignable);
}

TEST(SimulationRunnerChecks, a_default_runner_is_not_running) {
    // arrange / act
    const SimulationRunner runner;
    // assert
    EXPECT_FALSE(runner.is_running());
    EXPECT_FALSE(runner.was_canceled());
    EXPECT_EQ(runner.exit_code(), -1);
}

TEST(SimulationRunnerChecks, a_default_runner_has_empty_run_paths) {
    // arrange / act
    const SimulationRunner runner;
    // assert
    EXPECT_TRUE(runner.working_directory().empty());
    EXPECT_TRUE(runner.netlist_file_path().empty());
}

TEST(SimulationRunnerChecks, cancelling_a_runner_that_never_started_is_harmless) {
    // arrange
    SimulationRunner runner;
    // act
    runner.cancel();
    // assert
    EXPECT_FALSE(runner.is_running());
    EXPECT_FALSE(runner.was_canceled());
}

TEST(SimulationRunnerChecks, starting_an_empty_command_reports_a_launch_failure) {
    // arrange
    SimulationRunner runner;
    // act
    runner.start({}, std::filesystem::temp_directory_path());
    // assert
    EXPECT_FALSE(runner.is_running());
    EXPECT_FALSE(runner.was_canceled());
}

TEST(SimulationRunnerChecks, launches_a_serial_command_and_streams_its_output) {
    // arrange
#if defined(_WIN32)
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce.exe");
    _putenv_s("XYCE_FAKE_STDOUT", "runner output");
#else
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce");
    setenv("XYCE_FAKE_STDOUT", "runner output", 1);
#endif
    const auto directory = std::filesystem::temp_directory_path() / "xyce_studio_runner_launch";
    std::error_code ec;
    std::filesystem::remove_all(directory, ec);
    std::filesystem::create_directories(directory);
    const auto netlist = directory / "tran.cir";
    {
        std::ofstream file(netlist);
        file << "R1 1 0 1k\n.END\n";
    }
    SimulationRunner runner;
    std::mutex mutex;
    std::vector<std::string> lines;
    std::atomic<bool> finished{false};
    std::atomic<int> code{-1};
    std::atomic<bool> canceled{true};
    runner.set_stdout_callback([&](const std::string& line) {
        std::lock_guard<std::mutex> lock(mutex);
        lines.push_back(line);
    });
    runner.set_finished_callback([&](int exit_code, bool was_canceled) {
        code.store(exit_code);
        canceled.store(was_canceled);
        finished.store(true);
    });
    // act
    runner.start({fake.string(), netlist.string()}, directory);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!finished.load() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    // assert
    ASSERT_TRUE(finished.load());
    EXPECT_EQ(code.load(), 0);
    EXPECT_FALSE(canceled.load());
    EXPECT_EQ(runner.exit_code(), 0);
    EXPECT_EQ(runner.netlist_file_path(), netlist);
    std::lock_guard<std::mutex> lock(mutex);
    ASSERT_EQ(lines.size(), 1u);
    EXPECT_EQ(lines[0], "runner output");
#if defined(_WIN32)
    _putenv_s("XYCE_FAKE_STDOUT", "");
#else
    unsetenv("XYCE_FAKE_STDOUT");
#endif
    runner.stop_and_wait();
    std::filesystem::remove_all(directory, ec);
}

TEST(SimulationRunnerChecks, forwards_every_argument_of_the_launcher_command) {
    // arrange
#if defined(_WIN32)
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce.exe");
    _putenv_s("XYCE_FAKE_ECHO_ARGS", "1");
#else
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce");
    setenv("XYCE_FAKE_ECHO_ARGS", "1", 1);
#endif
    const auto directory = std::filesystem::temp_directory_path() / "xyce_studio_runner_argv";
    std::error_code ec;
    std::filesystem::remove_all(directory, ec);
    std::filesystem::create_directories(directory);
    const auto netlist = directory / "tran.cir";
    {
        std::ofstream file(netlist);
        file << "R1 1 0 1k\n.END\n";
    }
    SimulationRunner runner;
    std::mutex mutex;
    std::vector<std::string> lines;
    std::atomic<bool> finished{false};
    runner.set_stdout_callback([&](const std::string& line) {
        std::lock_guard<std::mutex> lock(mutex);
        lines.push_back(line);
    });
    runner.set_finished_callback([&](int, bool) { finished.store(true); });
    // act
    runner.start({fake.string(), "-np", "2", fake.string(), netlist.string()}, directory);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!finished.load() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    // assert
    ASSERT_TRUE(finished.load());
    std::lock_guard<std::mutex> lock(mutex);
    const std::string joined = [&lines] {
        std::string text;
        for (const auto& line : lines) {
            text += line;
            text.push_back('\n');
        }
        return text;
    }();
    EXPECT_NE(joined.find("arg:-np"), std::string::npos);
    EXPECT_NE(joined.find("arg:2"), std::string::npos);
#if defined(_WIN32)
    _putenv_s("XYCE_FAKE_ECHO_ARGS", "");
#else
    unsetenv("XYCE_FAKE_ECHO_ARGS");
#endif
    runner.stop_and_wait();
    std::filesystem::remove_all(directory, ec);
}
