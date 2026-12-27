#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "config/capability_probe_runner.h"
#include "config/xyce_capabilities.h"

TEST(CapabilityProbeRunnerChecks, reports_a_parallel_capable_binary_with_the_launcher_details) {
    // arrange
#if defined(_WIN32)
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce.exe");
    _putenv_s("XYCE_FAKE_CAPABILITIES", "parallel");
    _putenv_s("XYCE_FAKE_SLOTS", "6");
#else
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce");
    setenv("XYCE_FAKE_CAPABILITIES", "parallel", 1);
    setenv("XYCE_FAKE_SLOTS", "6", 1);
#endif
    CapabilityProbeRunner runner;
    std::optional<CapabilityProbeOutcome> received;
    runner.set_outcome_callback([&](const CapabilityProbeOutcome& outcome) { received = outcome; });
    // act
    runner.start(fake.string(), fake.string());
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while ((!received.has_value() || !received->launcher_probed) && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    // assert
    ASSERT_TRUE(received.has_value());
    ASSERT_TRUE(received->capabilities.has_value());
    EXPECT_TRUE(received->capabilities->is_parallel);
    EXPECT_EQ(received->capabilities->capability_line, "Parallel with MPI");
    ASSERT_TRUE(received->available_slots.has_value());
    EXPECT_EQ(*received->available_slots, 6u);
    ASSERT_TRUE(received->launcher_version.has_value());
    EXPECT_NE(received->launcher_version->find("Open MPI"), std::string::npos);
#if defined(_WIN32)
    _putenv_s("XYCE_FAKE_CAPABILITIES", "");
    _putenv_s("XYCE_FAKE_SLOTS", "");
#else
    unsetenv("XYCE_FAKE_CAPABILITIES");
    unsetenv("XYCE_FAKE_SLOTS");
#endif
}

TEST(CapabilityProbeRunnerChecks, reports_no_slots_for_a_serial_binary) {
    // arrange
#if defined(_WIN32)
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce.exe");
    _putenv_s("XYCE_FAKE_CAPABILITIES", "serial");
#else
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce");
    setenv("XYCE_FAKE_CAPABILITIES", "serial", 1);
#endif
    CapabilityProbeRunner runner;
    std::optional<CapabilityProbeOutcome> received;
    runner.set_outcome_callback([&](const CapabilityProbeOutcome& outcome) { received = outcome; });
    // act
    runner.start(fake.string(), fake.string());
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (!received.has_value() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    // assert
    ASSERT_TRUE(received.has_value());
    ASSERT_TRUE(received->capabilities.has_value());
    EXPECT_FALSE(received->capabilities->is_parallel);
    EXPECT_FALSE(received->available_slots.has_value());
#if defined(_WIN32)
    _putenv_s("XYCE_FAKE_CAPABILITIES", "");
#else
    unsetenv("XYCE_FAKE_CAPABILITIES");
#endif
}

TEST(CapabilityProbeRunnerChecks, reports_no_launcher_version_without_a_launcher_path) {
    // arrange
#if defined(_WIN32)
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce.exe");
    _putenv_s("XYCE_FAKE_CAPABILITIES", "parallel");
#else
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce");
    setenv("XYCE_FAKE_CAPABILITIES", "parallel", 1);
#endif
    CapabilityProbeRunner runner;
    std::optional<CapabilityProbeOutcome> received;
    runner.set_outcome_callback([&](const CapabilityProbeOutcome& outcome) { received = outcome; });
    // act
    runner.start(fake.string(), "");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (!received.has_value() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    // assert
    ASSERT_TRUE(received.has_value());
    EXPECT_TRUE(received->capabilities.has_value());
    EXPECT_FALSE(received->launcher_version.has_value());
#if defined(_WIN32)
    _putenv_s("XYCE_FAKE_CAPABILITIES", "");
#else
    unsetenv("XYCE_FAKE_CAPABILITIES");
#endif
}

TEST(CapabilityProbeRunnerChecks, reports_an_unclassifiable_binary) {
    // arrange
#if defined(_WIN32)
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce.exe");
#else
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce");
#endif
    CapabilityProbeRunner runner;
    std::optional<CapabilityProbeOutcome> received;
    runner.set_outcome_callback([&](const CapabilityProbeOutcome& outcome) { received = outcome; });
    // act
    runner.start((std::filesystem::temp_directory_path() / "xyce_studio_runner_absent").string(), fake.string());
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (!received.has_value() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    // assert
    ASSERT_TRUE(received.has_value());
    EXPECT_FALSE(received->capabilities.has_value());
}

TEST(CapabilityProbeRunnerChecks, reports_no_outcome_for_an_empty_binary_path) {
    // arrange
    CapabilityProbeRunner runner;
    std::atomic<int> deliveries{0};
    runner.set_outcome_callback([&](const CapabilityProbeOutcome&) { deliveries.fetch_add(1); });
    // act
    runner.start("", "launcher");
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    // assert
    EXPECT_EQ(deliveries.load(), 0);
}

TEST(CapabilityProbeRunnerChecks, a_superseded_round_is_stopped_and_only_the_newest_reports) {
    // arrange
#if defined(_WIN32)
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce.exe");
    _putenv_s("XYCE_FAKE_CAPABILITIES", "parallel");
    _putenv_s("XYCE_FAKE_PROBE_SLEEP_MS", "300");
#else
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce");
    setenv("XYCE_FAKE_CAPABILITIES", "parallel", 1);
    setenv("XYCE_FAKE_PROBE_SLEEP_MS", "300", 1);
#endif
    CapabilityProbeRunner runner;
    std::vector<unsigned> generations;
    std::mutex mutex;
    runner.set_outcome_callback([&](const CapabilityProbeOutcome& outcome) {
        std::lock_guard<std::mutex> lock(mutex);
        generations.push_back(outcome.generation);
    });
    // act
    const auto first = runner.generation();
    runner.start(fake.string(), "");
    // let the worker start the slow round before superseding it
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    runner.start(fake.string(), "");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    // wait for the superseding round to report
    while (std::chrono::steady_clock::now() < deadline) {
        // read how many rounds reported so far
        bool complete = false;
        {
            std::lock_guard<std::mutex> lock(mutex);
            complete = !generations.empty();
        }
        // the newest round reported
        if (complete)
            break;
        // let the worker progress
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    // assert: the stopped round delivered nothing and the newest generation reported
    std::lock_guard<std::mutex> lock(mutex);
    ASSERT_EQ(generations.size(), 1u);
    EXPECT_EQ(generations[0], first + 2);
    EXPECT_EQ(runner.generation(), first + 2);
#if defined(_WIN32)
    _putenv_s("XYCE_FAKE_CAPABILITIES", "");
    _putenv_s("XYCE_FAKE_PROBE_SLEEP_MS", "");
#else
    unsetenv("XYCE_FAKE_CAPABILITIES");
    unsetenv("XYCE_FAKE_PROBE_SLEEP_MS");
#endif
}

TEST(CapabilityProbeRunnerChecks, cancel_supersedes_and_stops_the_round_without_blocking_the_caller) {
    // arrange
#if defined(_WIN32)
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce.exe");
    _putenv_s("XYCE_FAKE_CAPABILITIES", "parallel");
    _putenv_s("XYCE_FAKE_PROBE_SLEEP_MS", "30000");
#else
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce");
    setenv("XYCE_FAKE_CAPABILITIES", "parallel", 1);
    setenv("XYCE_FAKE_PROBE_SLEEP_MS", "30000", 1);
#endif
    CapabilityProbeRunner runner;
    std::atomic<unsigned> delivered_generation{0};
    runner.set_outcome_callback([&](const CapabilityProbeOutcome& outcome) { delivered_generation.store(outcome.generation); });
    // act
    runner.start(fake.string(), "");
    // let the worker start the slow probe before cancelling it
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const auto cancel_started = std::chrono::steady_clock::now();
    runner.cancel();
    const auto cancel_elapsed = std::chrono::steady_clock::now() - cancel_started;
    // assert: cancel returned promptly, advanced the generation and suppressed the stopped outcome
    EXPECT_LT(cancel_elapsed, std::chrono::milliseconds(500));
    EXPECT_EQ(runner.generation(), 2u);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    EXPECT_EQ(delivered_generation.load(), 0u);
#if defined(_WIN32)
    _putenv_s("XYCE_FAKE_CAPABILITIES", "");
    _putenv_s("XYCE_FAKE_PROBE_SLEEP_MS", "");
#else
    unsetenv("XYCE_FAKE_CAPABILITIES");
    unsetenv("XYCE_FAKE_PROBE_SLEEP_MS");
#endif
}

TEST(CapabilityProbeRunnerChecks, destruction_stops_and_joins_a_slow_probe_promptly) {
    // arrange
#if defined(_WIN32)
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce.exe");
    _putenv_s("XYCE_FAKE_CAPABILITIES", "parallel");
    _putenv_s("XYCE_FAKE_PROBE_SLEEP_MS", "30000");
#else
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce");
    setenv("XYCE_FAKE_CAPABILITIES", "parallel", 1);
    setenv("XYCE_FAKE_PROBE_SLEEP_MS", "30000", 1);
#endif
    std::atomic<int> deliveries{0};
    const auto started = std::chrono::steady_clock::now();
    // act
    {
        CapabilityProbeRunner runner;
        runner.set_outcome_callback([&](const CapabilityProbeOutcome&) { deliveries.fetch_add(1); });
        runner.start(fake.string(), "");
        // let the worker start the slow round before the destructor stops it
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    const auto elapsed = std::chrono::steady_clock::now() - started;
    // assert: the destructor killed the child and joined promptly without delivering a stopped outcome
    EXPECT_LT(elapsed, std::chrono::milliseconds(2000));
    EXPECT_EQ(deliveries.load(), 0);
#if defined(_WIN32)
    _putenv_s("XYCE_FAKE_CAPABILITIES", "");
    _putenv_s("XYCE_FAKE_PROBE_SLEEP_MS", "");
#else
    unsetenv("XYCE_FAKE_CAPABILITIES");
    unsetenv("XYCE_FAKE_PROBE_SLEEP_MS");
#endif
}

TEST(CapabilityProbeRunnerChecks, replacing_the_callback_affects_only_later_rounds) {
    // arrange
#if defined(_WIN32)
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce.exe");
    _putenv_s("XYCE_FAKE_CAPABILITIES", "parallel");
#else
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce");
    setenv("XYCE_FAKE_CAPABILITIES", "parallel", 1);
#endif
    CapabilityProbeRunner runner;
    std::atomic<int> first_deliveries{0};
    std::atomic<int> second_deliveries{0};
    runner.set_outcome_callback([&](const CapabilityProbeOutcome&) { first_deliveries.fetch_add(1); });
    // act
    runner.set_outcome_callback([&](const CapabilityProbeOutcome&) { second_deliveries.fetch_add(1); });
    runner.start(fake.string(), "");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (second_deliveries.load() == 0 && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    // assert
    EXPECT_EQ(first_deliveries.load(), 0);
    EXPECT_EQ(second_deliveries.load(), 1);
#if defined(_WIN32)
    _putenv_s("XYCE_FAKE_CAPABILITIES", "");
#else
    unsetenv("XYCE_FAKE_CAPABILITIES");
#endif
}

TEST(CapabilityProbeRunnerChecks, cancel_stops_the_launcher_probes_and_suppresses_the_final_outcome) {
    // arrange
#if defined(_WIN32)
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce.exe");
    _putenv_s("XYCE_FAKE_CAPABILITIES", "parallel");
    _putenv_s("XYCE_FAKE_PROBE_SLEEP_MS", "500");
#else
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce");
    setenv("XYCE_FAKE_CAPABILITIES", "parallel", 1);
    setenv("XYCE_FAKE_PROBE_SLEEP_MS", "500", 1);
#endif
    CapabilityProbeRunner runner;
    std::atomic<int> preliminary{0};
    std::atomic<int> final{0};
    runner.set_outcome_callback([&](const CapabilityProbeOutcome& outcome) {
        // count the preliminary and final outcomes
        if (outcome.launcher_probed)
            final.fetch_add(1);
        else
            preliminary.fetch_add(1);
    });
    // act
    runner.start(fake.string(), fake.string());
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    // wait for the capability classification to trigger the slow launcher probes
    while (preliminary.load() == 0 && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    const auto cancel_started = std::chrono::steady_clock::now();
    runner.cancel();
    const auto cancel_elapsed = std::chrono::steady_clock::now() - cancel_started;
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    // assert: cancel stopped the launcher probes promptly and suppressed the final outcome
    EXPECT_EQ(preliminary.load(), 1);
    EXPECT_EQ(final.load(), 0);
    EXPECT_LT(cancel_elapsed, std::chrono::milliseconds(500));
    EXPECT_EQ(runner.generation(), 2u);
#if defined(_WIN32)
    _putenv_s("XYCE_FAKE_CAPABILITIES", "");
    _putenv_s("XYCE_FAKE_PROBE_SLEEP_MS", "");
#else
    unsetenv("XYCE_FAKE_CAPABILITIES");
    unsetenv("XYCE_FAKE_PROBE_SLEEP_MS");
#endif
}
