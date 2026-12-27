#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stop_token>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "core/executable_probe.h"

TEST(ExecutableProbeChecks, captures_standard_output_and_reports_the_exit_code) {
    // arrange
#if defined(_WIN32)
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce.exe");
    _putenv_s("XYCE_FAKE_STDOUT", "first|second");
#else
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce");
    setenv("XYCE_FAKE_STDOUT", "first|second", 1);
#endif
    // act
    const auto result = run_executable_probe(fake.string(), {"dummy.cir"});
    // assert
    ASSERT_TRUE(result.exit_code.has_value());
    EXPECT_EQ(*result.exit_code, 0);
    EXPECT_NE(result.standard_output.find("first"), std::string::npos);
    EXPECT_NE(result.standard_output.find("second"), std::string::npos);
    EXPECT_TRUE(result.timed_out_output.empty());
#if defined(_WIN32)
    _putenv_s("XYCE_FAKE_STDOUT", "");
#else
    unsetenv("XYCE_FAKE_STDOUT");
#endif
}

TEST(ExecutableProbeChecks, captures_standard_error_separately_from_standard_output) {
    // arrange
#if defined(_WIN32)
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce.exe");
    _putenv_s("XYCE_FAKE_STDOUT", "to-stdout");
    _putenv_s("XYCE_FAKE_STDERR", "to-stderr");
#else
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce");
    setenv("XYCE_FAKE_STDOUT", "to-stdout", 1);
    setenv("XYCE_FAKE_STDERR", "to-stderr", 1);
#endif
    // act
    const auto result = run_executable_probe(fake.string(), {"dummy.cir"});
    // assert
    ASSERT_TRUE(result.exit_code.has_value());
    EXPECT_NE(result.standard_output.find("to-stdout"), std::string::npos);
    EXPECT_EQ(result.standard_output.find("to-stderr"), std::string::npos);
    EXPECT_NE(result.standard_error.find("to-stderr"), std::string::npos);
#if defined(_WIN32)
    _putenv_s("XYCE_FAKE_STDOUT", "");
    _putenv_s("XYCE_FAKE_STDERR", "");
#else
    unsetenv("XYCE_FAKE_STDOUT");
    unsetenv("XYCE_FAKE_STDERR");
#endif
}

TEST(ExecutableProbeChecks, reports_a_nonzero_exit_code) {
    // arrange
#if defined(_WIN32)
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce.exe");
    _putenv_s("XYCE_FAKE_EXIT_CODE", "3");
#else
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce");
    setenv("XYCE_FAKE_EXIT_CODE", "3", 1);
#endif
    // act
    const auto result = run_executable_probe(fake.string(), {"dummy.cir"});
    // assert
    ASSERT_TRUE(result.exit_code.has_value());
    EXPECT_EQ(*result.exit_code, 3);
#if defined(_WIN32)
    _putenv_s("XYCE_FAKE_EXIT_CODE", "");
#else
    unsetenv("XYCE_FAKE_EXIT_CODE");
#endif
}

TEST(ExecutableProbeChecks, reports_no_exit_code_for_an_empty_program) {
    // arrange / act
    const auto result = run_executable_probe("", {"-capabilities"});
    // assert
    EXPECT_FALSE(result.exit_code.has_value());
    EXPECT_TRUE(result.standard_output.empty());
    EXPECT_TRUE(result.standard_error.empty());
}

TEST(ExecutableProbeChecks, reports_a_failed_launch_for_a_missing_program) {
    // arrange
    const auto missing = std::filesystem::temp_directory_path() / "xyce_studio_probe_absent_executable";
    // act
    const auto result = run_executable_probe(missing.string(), {});
    // assert
#if defined(_WIN32)
    EXPECT_FALSE(result.exit_code.has_value());
#else
    ASSERT_TRUE(result.exit_code.has_value());
    EXPECT_EQ(*result.exit_code, 127);
#endif
}

TEST(ExecutableProbeChecks, kills_a_program_that_outlives_the_timeout) {
    // arrange
#if defined(_WIN32)
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce.exe");
    _putenv_s("XYCE_FAKE_STDOUT", "started");
    _putenv_s("XYCE_FAKE_SLEEP_MS", "30000");
#else
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce");
    setenv("XYCE_FAKE_STDOUT", "started", 1);
    setenv("XYCE_FAKE_SLEEP_MS", "30000", 1);
#endif
    // act
    const auto result = run_executable_probe(fake.string(), {"dummy.cir"}, {}, std::chrono::milliseconds(1500));
    // assert
    EXPECT_FALSE(result.exit_code.has_value());
    EXPECT_NE(result.timed_out_output.find("started"), std::string::npos);
#if defined(_WIN32)
    _putenv_s("XYCE_FAKE_STDOUT", "");
    _putenv_s("XYCE_FAKE_SLEEP_MS", "");
#else
    unsetenv("XYCE_FAKE_STDOUT");
    unsetenv("XYCE_FAKE_SLEEP_MS");
#endif
}

TEST(ExecutableProbeChecks, runs_the_program_in_the_requested_working_directory) {
    // arrange
    const auto directory = std::filesystem::temp_directory_path() / "xyce_studio_probe_cwd";
    std::error_code ec;
    std::filesystem::remove_all(directory, ec);
    std::filesystem::create_directories(directory);
#if defined(_WIN32)
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce.exe");
    _putenv_s("XYCE_FAKE_CWD", "1");
#else
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce");
    setenv("XYCE_FAKE_CWD", "1", 1);
#endif
    // act
    const auto result = run_executable_probe(fake.string(), {"dummy.cir"}, directory);
    // assert
    ASSERT_TRUE(result.exit_code.has_value());
    EXPECT_NE(result.standard_output.find(directory.filename().string()), std::string::npos);
#if defined(_WIN32)
    _putenv_s("XYCE_FAKE_CWD", "");
#else
    unsetenv("XYCE_FAKE_CWD");
#endif
    std::filesystem::remove_all(directory, ec);
}

TEST(ExecutableProbeChecks, forwards_the_arguments_to_the_program) {
    // arrange
#if defined(_WIN32)
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce.exe");
    _putenv_s("XYCE_FAKE_ECHO_ARGS", "1");
#else
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce");
    setenv("XYCE_FAKE_ECHO_ARGS", "1", 1);
#endif
    // act
    const auto result = run_executable_probe(fake.string(), {"-np", "4", "value with space"});
    // assert
    ASSERT_TRUE(result.exit_code.has_value());
    EXPECT_NE(result.standard_output.find("arg:-np"), std::string::npos);
    EXPECT_NE(result.standard_output.find("arg:4"), std::string::npos);
    EXPECT_NE(result.standard_output.find("arg:value with space"), std::string::npos);
#if defined(_WIN32)
    _putenv_s("XYCE_FAKE_ECHO_ARGS", "");
#else
    unsetenv("XYCE_FAKE_ECHO_ARGS");
#endif
}

TEST(ExecutableProbeChecks, resolves_a_bare_program_name_through_the_platform_loader) {
    // arrange
#if defined(_WIN32)
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce.exe");
#else
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce");
#endif
    const auto directory = fake.parent_path().string();
    const char* previous_path = std::getenv("PATH");
    const std::string previous = previous_path != nullptr ? previous_path : "";
#if defined(_WIN32)
    _putenv_s("PATH", directory.c_str());
    _putenv_s("XYCE_FAKE_STDOUT", "loaded");
#else
    setenv("PATH", directory.c_str(), 1);
    setenv("XYCE_FAKE_STDOUT", "loaded", 1);
#endif
    // act
    const auto result = run_executable_probe(fake.filename().string(), {"dummy.cir"});
    // assert
    ASSERT_TRUE(result.exit_code.has_value());
    EXPECT_NE(result.standard_output.find("loaded"), std::string::npos);
#if defined(_WIN32)
    _putenv_s("PATH", previous.c_str());
    _putenv_s("XYCE_FAKE_STDOUT", "");
#else
    setenv("PATH", previous.c_str(), 1);
    unsetenv("XYCE_FAKE_STDOUT");
#endif
}

TEST(ExecutableProbeChecks, build_exec_argv_puts_the_program_first_and_terminates_the_array) {
    // arrange
    const std::vector<std::string> command{"/usr/local/bin/mpirun", "-np", "4", "/opt/Xyce", "/tmp/run.cir"};
    // act
    const auto argv = build_exec_argv(command);
    // assert
    ASSERT_EQ(argv.size(), command.size() + 1);
    EXPECT_EQ(argv[0], command[0].c_str());
    EXPECT_EQ(argv[1], command[1].c_str());
    EXPECT_EQ(argv[2], command[2].c_str());
    EXPECT_EQ(argv[3], command[3].c_str());
    EXPECT_EQ(argv[4], command[4].c_str());
    EXPECT_EQ(argv[5], nullptr);
}

TEST(ExecutableProbeChecks, build_exec_argv_terminates_an_empty_command) {
    // arrange / act
    const auto argv = build_exec_argv({});
    // assert
    ASSERT_EQ(argv.size(), 1u);
    EXPECT_EQ(argv[0], nullptr);
}

TEST(ExecutableProbeChecks, build_exec_argv_preserves_an_argument_holding_spaces) {
    // arrange
    const std::vector<std::string> command{"/usr/local/bin/mpirun", "--hostfile", "/tmp/my hosts", "Xyce"};
    // act
    const auto argv = build_exec_argv(command);
    // assert
    ASSERT_EQ(argv.size(), command.size() + 1);
    EXPECT_STREQ(argv[2], "/tmp/my hosts");
    EXPECT_STREQ(argv[3], "Xyce");
}

TEST(ExecutableProbeChecks, probe_text_contains_ignores_case) {
    // arrange / act
    const auto found = probe_text_contains("mpirun (Open MPI) 5.0.11", "open mpi");
    // assert
    EXPECT_TRUE(found);
}

TEST(ExecutableProbeChecks, probe_text_contains_rejects_an_absent_needle) {
    // arrange / act
    const auto found = probe_text_contains("mpirun (Open MPI) 5.0.11", "MPICH");
    // assert
    EXPECT_FALSE(found);
}

TEST(ExecutableProbeChecks, probe_text_contains_treats_an_empty_needle_as_a_match) {
    // arrange / act
    const auto found = probe_text_contains("anything", "");
    // assert
    EXPECT_TRUE(found);
}

TEST(ExecutableProbeChecks, probe_text_contains_rejects_empty_text_for_a_nonempty_needle) {
    // arrange / act
    const auto found = probe_text_contains("", "parallel");
    // assert
    EXPECT_FALSE(found);
}

TEST(ExecutableProbeChecks, probe_text_first_line_starts_with_accepts_a_matching_first_line) {
    // arrange / act
    const auto matched = probe_text_first_line_starts_with("Parallel with MPI\nVerilog-A models\n", "parallel");
    // assert
    EXPECT_TRUE(matched);
}

TEST(ExecutableProbeChecks, probe_text_first_line_starts_with_skips_leading_blank_lines) {
    // arrange / act
    const auto matched = probe_text_first_line_starts_with("\n\n   \nParallel with MPI\n", "PARALLEL");
    // assert
    EXPECT_TRUE(matched);
}

TEST(ExecutableProbeChecks, probe_text_first_line_starts_with_rejects_a_nonmatching_first_line) {
    // arrange / act
    const auto matched = probe_text_first_line_starts_with("Serial\nFFT (FFTW)\n", "parallel");
    // assert
    EXPECT_FALSE(matched);
}

TEST(ExecutableProbeChecks, probe_text_first_line_starts_with_treats_an_empty_prefix_as_a_match) {
    // arrange / act
    const auto matched = probe_text_first_line_starts_with("Serial", "");
    // assert
    EXPECT_TRUE(matched);
}

TEST(ExecutableProbeChecks, probe_text_first_line_starts_with_rejects_empty_text) {
    // arrange / act
    const auto matched = probe_text_first_line_starts_with("", "parallel");
    // assert
    EXPECT_FALSE(matched);
}

TEST(ExecutableProbeChecks, probe_text_first_line_starts_with_rejects_text_of_only_blank_lines) {
    // arrange / act
    const auto matched = probe_text_first_line_starts_with("\n \n\t\n", "parallel");
    // assert
    EXPECT_FALSE(matched);
}

TEST(ExecutableProbeChecks, stop_token_kills_and_reaps_a_running_child) {
    // arrange
#if defined(_WIN32)
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce.exe");
    _putenv_s("XYCE_FAKE_STDOUT", "started");
    _putenv_s("XYCE_FAKE_SLEEP_MS", "30000");
#else
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce");
    setenv("XYCE_FAKE_STDOUT", "started", 1);
    setenv("XYCE_FAKE_SLEEP_MS", "30000", 1);
#endif
    std::stop_source source;
    std::thread stopper([&source] {
        // give the child time to start before requesting stop
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        source.request_stop();
    });
    // act
    const auto started = std::chrono::steady_clock::now();
    const auto result = run_executable_probe(fake.string(), {"dummy.cir"}, {}, std::chrono::milliseconds(30000), source.get_token());
    const auto elapsed = std::chrono::steady_clock::now() - started;
    stopper.join();
    // assert: the stop request killed the child promptly and reported no exit code
    EXPECT_LT(elapsed, std::chrono::milliseconds(2000));
    EXPECT_FALSE(result.exit_code.has_value());
    EXPECT_NE(result.standard_output.find("started"), std::string::npos);
#if defined(_WIN32)
    _putenv_s("XYCE_FAKE_STDOUT", "");
    _putenv_s("XYCE_FAKE_SLEEP_MS", "");
#else
    unsetenv("XYCE_FAKE_STDOUT");
    unsetenv("XYCE_FAKE_SLEEP_MS");
#endif
}
