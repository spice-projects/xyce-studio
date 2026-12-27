#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <system_error>
#include <thread>

#if !defined(_WIN32)
#include <sys/stat.h>
#endif

#include <gtest/gtest.h>

#include "config/xyce_capabilities.h"

TEST(XyceCapabilitiesChecks, parse_classifies_a_parallel_build_from_its_first_line) {
    // arrange
    const std::string banner = "Parallel with MPI\nVerilog-A derived (ADMS) models\nFFT (FFTW)\n";
    // act
    const auto capabilities = parse_xyce_capabilities(banner);
    // assert
    ASSERT_TRUE(capabilities.has_value());
    EXPECT_TRUE(capabilities->is_parallel);
    EXPECT_EQ(capabilities->capability_line, "Parallel with MPI");
}

TEST(XyceCapabilitiesChecks, parse_classifies_a_serial_build) {
    // arrange
    const std::string banner = "Serial\nVerilog-A derived (ADMS) models\nBuild compiler is C++17 compliant\n";
    // act
    const auto capabilities = parse_xyce_capabilities(banner);
    // assert
    ASSERT_TRUE(capabilities.has_value());
    EXPECT_FALSE(capabilities->is_parallel);
    EXPECT_EQ(capabilities->capability_line, "Serial");
}

TEST(XyceCapabilitiesChecks, parse_skips_leading_blank_lines) {
    // arrange
    const std::string banner = "\n\nParallel with MPI\n";
    // act
    const auto capabilities = parse_xyce_capabilities(banner);
    // assert
    ASSERT_TRUE(capabilities.has_value());
    EXPECT_TRUE(capabilities->is_parallel);
}

TEST(XyceCapabilitiesChecks, parse_strips_a_trailing_carriage_return) {
    // arrange
    const std::string banner = "Serial\r\nFFT (FFTW)\r\n";
    // act
    const auto capabilities = parse_xyce_capabilities(banner);
    // assert
    ASSERT_TRUE(capabilities.has_value());
    EXPECT_EQ(capabilities->capability_line, "Serial");
}

TEST(XyceCapabilitiesChecks, parse_ignores_the_parallel_word_in_a_later_line) {
    // arrange
    const std::string banner = "Serial\nWelcome to the Xyce Parallel Electronic Simulator\n";
    // act
    const auto capabilities = parse_xyce_capabilities(banner);
    // assert
    ASSERT_TRUE(capabilities.has_value());
    EXPECT_FALSE(capabilities->is_parallel);
}

TEST(XyceCapabilitiesChecks, parse_returns_nullopt_for_an_empty_banner) {
    // arrange / act
    const auto capabilities = parse_xyce_capabilities("");
    // assert
    EXPECT_FALSE(capabilities.has_value());
}

TEST(XyceCapabilitiesChecks, parse_returns_nullopt_for_a_banner_of_only_blank_lines) {
    // arrange / act
    const auto capabilities = parse_xyce_capabilities("\n \n\t\n");
    // assert
    EXPECT_FALSE(capabilities.has_value());
}

TEST(XyceCapabilitiesChecks, parse_slot_count_reads_the_job_map_total) {
    // arrange
    const std::string job_map = "Data for JOB prterun-host-123@1 offset 0 Total slots allocated 6\n            Num slots allocated: 6\tMax slots: 0\tNum procs: 1\n";
    // act
    const auto slots = parse_launcher_slot_count(job_map);
    // assert
    ASSERT_TRUE(slots.has_value());
    EXPECT_EQ(*slots, 6u);
}

TEST(XyceCapabilitiesChecks, parse_slot_count_accepts_a_single_digit_total) {
    // arrange
    const std::string job_map = "Total slots allocated 1";
    // act
    const auto slots = parse_launcher_slot_count(job_map);
    // assert
    ASSERT_TRUE(slots.has_value());
    EXPECT_EQ(*slots, 1u);
}

TEST(XyceCapabilitiesChecks, parse_slot_count_returns_nullopt_without_the_marker) {
    // arrange / act
    const auto slots = parse_launcher_slot_count("Invalid option given: --display map\n");
    // assert
    EXPECT_FALSE(slots.has_value());
}

TEST(XyceCapabilitiesChecks, parse_slot_count_returns_nullopt_for_an_empty_job_map) {
    // arrange / act
    const auto slots = parse_launcher_slot_count("");
    // assert
    EXPECT_FALSE(slots.has_value());
}

TEST(XyceCapabilitiesChecks, parse_slot_count_returns_nullopt_for_a_marker_without_digits) {
    // arrange / act
    const auto slots = parse_launcher_slot_count("Total slots allocated \n");
    // assert
    EXPECT_FALSE(slots.has_value());
}

TEST(XyceCapabilitiesChecks, parse_slot_count_returns_nullopt_for_a_value_too_large_for_the_type) {
    // arrange
    const std::string job_map = "Total slots allocated 99999999999999999999999";
    // act
    const auto slots = parse_launcher_slot_count(job_map);
    // assert
    EXPECT_FALSE(slots.has_value());
}

TEST(XyceCapabilitiesChecks, default_process_count_uses_the_reported_slots) {
    // arrange / act
    const auto count = default_process_count(6);
    // assert
    EXPECT_EQ(count, 6u);
}

TEST(XyceCapabilitiesChecks, default_process_count_keeps_a_single_reported_slot) {
    // arrange / act
    const auto count = default_process_count(1);
    // assert
    EXPECT_EQ(count, 1u);
}

TEST(XyceCapabilitiesChecks, default_process_count_falls_back_to_a_parallel_floor) {
    // arrange / act
    const auto count = default_process_count(std::nullopt);
    // assert
    EXPECT_GE(count, 2u);
}

TEST(XyceCapabilitiesChecks, probe_returns_nullopt_for_an_empty_executable_path) {
    // arrange / act
    const auto capabilities = probe_xyce_capabilities({});
    // assert
    EXPECT_FALSE(capabilities.has_value());
}

TEST(XyceCapabilitiesChecks, probe_returns_nullopt_when_the_executable_cannot_be_launched) {
    // arrange
    const auto missing = std::filesystem::temp_directory_path() / "xyce_studio_capabilities_absent";
    // act
    const auto capabilities = probe_xyce_capabilities(missing);
    // assert
    EXPECT_FALSE(capabilities.has_value());
}

TEST(XyceCapabilitiesChecks, probe_reads_the_capability_banner_of_a_parallel_binary) {
    // arrange
#if defined(_WIN32)
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce.exe");
    _putenv_s("XYCE_FAKE_CAPABILITIES", "parallel");
#else
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce");
    setenv("XYCE_FAKE_CAPABILITIES", "parallel", 1);
#endif
    // act
    const auto capabilities = probe_xyce_capabilities(fake);
    // assert
    ASSERT_TRUE(capabilities.has_value());
    EXPECT_TRUE(capabilities->is_parallel);
    EXPECT_EQ(capabilities->capability_line, "Parallel with MPI");
#if defined(_WIN32)
    _putenv_s("XYCE_FAKE_CAPABILITIES", "");
#else
    unsetenv("XYCE_FAKE_CAPABILITIES");
#endif
}

TEST(XyceCapabilitiesChecks, probe_reads_the_capability_banner_of_a_serial_binary) {
    // arrange
#if defined(_WIN32)
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce.exe");
    _putenv_s("XYCE_FAKE_CAPABILITIES", "serial");
#else
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce");
    setenv("XYCE_FAKE_CAPABILITIES", "serial", 1);
#endif
    // act
    const auto capabilities = probe_xyce_capabilities(fake);
    // assert
    ASSERT_TRUE(capabilities.has_value());
    EXPECT_FALSE(capabilities->is_parallel);
    EXPECT_EQ(capabilities->capability_line, "Serial");
#if defined(_WIN32)
    _putenv_s("XYCE_FAKE_CAPABILITIES", "");
#else
    unsetenv("XYCE_FAKE_CAPABILITIES");
#endif
}

TEST(XyceCapabilitiesChecks, probe_returns_nullopt_when_the_binary_fails_the_capability_query) {
    // arrange
#if defined(_WIN32)
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce.exe");
    _putenv_s("XYCE_FAKE_CAPABILITIES", "fail");
#else
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce");
    setenv("XYCE_FAKE_CAPABILITIES", "fail", 1);
#endif
    // act
    const auto capabilities = probe_xyce_capabilities(fake);
    // assert
    EXPECT_FALSE(capabilities.has_value());
#if defined(_WIN32)
    _putenv_s("XYCE_FAKE_CAPABILITIES", "");
#else
    unsetenv("XYCE_FAKE_CAPABILITIES");
#endif
}

TEST(XyceCapabilitiesChecks, probe_slot_count_returns_nullopt_for_an_empty_launcher_path) {
    // arrange / act
    const auto slots = probe_launcher_slot_count({}, "Xyce");
    // assert
    EXPECT_FALSE(slots.has_value());
}

TEST(XyceCapabilitiesChecks, probe_slot_count_reads_the_total_from_a_launcher) {
    // arrange
#if defined(_WIN32)
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce.exe");
    _putenv_s("XYCE_FAKE_SLOTS", "6");
#else
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce");
    setenv("XYCE_FAKE_SLOTS", "6", 1);
#endif
    // act
    const auto slots = probe_launcher_slot_count(fake, fake);
    // assert
    ASSERT_TRUE(slots.has_value());
    EXPECT_EQ(*slots, 6u);
#if defined(_WIN32)
    _putenv_s("XYCE_FAKE_SLOTS", "");
#else
    unsetenv("XYCE_FAKE_SLOTS");
#endif
}

TEST(XyceCapabilitiesChecks, probe_slot_count_returns_nullopt_when_the_launcher_cannot_run) {
    // arrange
    const auto missing = std::filesystem::temp_directory_path() / "xyce_studio_capabilities_launcher_absent";
    // act
    const auto slots = probe_launcher_slot_count(missing, "Xyce");
    // assert
    EXPECT_FALSE(slots.has_value());
}

TEST(XyceCapabilitiesChecks, probe_launcher_version_returns_nullopt_for_an_empty_path) {
    // arrange / act
    const auto version = probe_launcher_version({});
    // assert
    EXPECT_FALSE(version.has_value());
}

TEST(XyceCapabilitiesChecks, probe_launcher_version_reads_the_first_banner_line) {
    // arrange
#if defined(_WIN32)
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce.exe");
    _putenv_s("XYCE_FAKE_LAUNCHER_VERSION", "mpirun (Open MPI) 5.0.11");
#else
    const auto fake = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce");
    setenv("XYCE_FAKE_LAUNCHER_VERSION", "mpirun (Open MPI) 5.0.11", 1);
#endif
    // act
    const auto version = probe_launcher_version(fake);
    // assert
    ASSERT_TRUE(version.has_value());
    EXPECT_EQ(*version, "mpirun (Open MPI) 5.0.11");
#if defined(_WIN32)
    _putenv_s("XYCE_FAKE_LAUNCHER_VERSION", "");
#else
    unsetenv("XYCE_FAKE_LAUNCHER_VERSION");
#endif
}

TEST(XyceCapabilitiesChecks, probe_launcher_version_returns_nullopt_when_the_launcher_cannot_run) {
    // arrange
    const auto missing = std::filesystem::temp_directory_path() / "xyce_studio_capabilities_version_absent";
    // act
    const auto version = probe_launcher_version(missing);
    // assert
    EXPECT_FALSE(version.has_value());
}

TEST(XyceCapabilitiesChecks, discover_prefers_mpirun_over_mpiexec_on_the_path) {
    // arrange
    const auto directory = std::filesystem::temp_directory_path() / "xyce_studio_capabilities_path";
    std::error_code ec;
    std::filesystem::remove_all(directory, ec);
    std::filesystem::create_directories(directory);
#if defined(_WIN32)
    const auto mpirun = directory / "mpirun.exe";
    const auto mpiexec = directory / "mpiexec.exe";
#else
    const auto mpirun = directory / "mpirun";
    const auto mpiexec = directory / "mpiexec";
#endif
    {
        std::ofstream mpirun_file(mpirun);
        mpirun_file << "launcher";
    }
    {
        std::ofstream mpiexec_file(mpiexec);
        mpiexec_file << "launcher";
    }
#if !defined(_WIN32)
    ::chmod(mpirun.c_str(), 0755);
    ::chmod(mpiexec.c_str(), 0755);
#endif
    const char* previous_path = std::getenv("PATH");
    const std::string previous = previous_path != nullptr ? previous_path : "";
#if defined(_WIN32)
    _putenv_s("PATH", directory.string().c_str());
#else
    setenv("PATH", directory.string().c_str(), 1);
#endif
    // act
    const auto discovered = discover_mpi_launcher();
    // assert
    EXPECT_EQ(discovered, mpirun.string());
#if defined(_WIN32)
    _putenv_s("PATH", previous.c_str());
#else
    setenv("PATH", previous.c_str(), 1);
#endif
    std::filesystem::remove_all(directory, ec);
}

TEST(XyceCapabilitiesChecks, discover_falls_back_to_mpiexec_when_mpirun_is_absent) {
    // arrange
    const auto directory = std::filesystem::temp_directory_path() / "xyce_studio_capabilities_path_fallback";
    std::error_code ec;
    std::filesystem::remove_all(directory, ec);
    std::filesystem::create_directories(directory);
#if defined(_WIN32)
    const auto mpiexec = directory / "mpiexec.exe";
#else
    const auto mpiexec = directory / "mpiexec";
#endif
    {
        std::ofstream mpiexec_file(mpiexec);
        mpiexec_file << "launcher";
    }
#if !defined(_WIN32)
    ::chmod(mpiexec.c_str(), 0755);
#endif
    const char* previous_path = std::getenv("PATH");
    const std::string previous = previous_path != nullptr ? previous_path : "";
#if defined(_WIN32)
    _putenv_s("PATH", directory.string().c_str());
#else
    setenv("PATH", directory.string().c_str(), 1);
#endif
    // act
    const auto discovered = discover_mpi_launcher();
    // assert
    EXPECT_EQ(discovered, mpiexec.string());
#if defined(_WIN32)
    _putenv_s("PATH", previous.c_str());
#else
    setenv("PATH", previous.c_str(), 1);
#endif
    std::filesystem::remove_all(directory, ec);
}

TEST(XyceCapabilitiesChecks, discover_returns_empty_when_no_launcher_is_on_the_path) {
    // arrange
    const auto directory = std::filesystem::temp_directory_path() / "xyce_studio_capabilities_path_empty";
    std::error_code ec;
    std::filesystem::remove_all(directory, ec);
    std::filesystem::create_directories(directory);
    const char* previous_path = std::getenv("PATH");
    const std::string previous = previous_path != nullptr ? previous_path : "";
#if defined(_WIN32)
    _putenv_s("PATH", directory.string().c_str());
#else
    setenv("PATH", directory.string().c_str(), 1);
#endif
    // act
    const auto discovered = discover_mpi_launcher();
    // assert
    EXPECT_TRUE(discovered.empty());
#if defined(_WIN32)
    _putenv_s("PATH", previous.c_str());
#else
    setenv("PATH", previous.c_str(), 1);
#endif
    std::filesystem::remove_all(directory, ec);
}

TEST(XyceCapabilitiesChecks, discover_ignores_a_launcher_without_the_executable_permission) {
#if defined(_WIN32)
    GTEST_SKIP() << "Windows has no executable permission bit";
#else
    // arrange
    const auto directory = std::filesystem::temp_directory_path() / "xyce_studio_capabilities_path_plain";
    std::error_code ec;
    std::filesystem::remove_all(directory, ec);
    std::filesystem::create_directories(directory);
    const auto mpirun = directory / "mpirun";
    {
        std::ofstream mpirun_file(mpirun);
        mpirun_file << "launcher";
    }
    ::chmod(mpirun.c_str(), 0644);
    const char* previous_path = std::getenv("PATH");
    const std::string previous = previous_path != nullptr ? previous_path : "";
    setenv("PATH", directory.string().c_str(), 1);
    // act
    const auto discovered = discover_mpi_launcher();
    // assert
    EXPECT_TRUE(discovered.empty());
    setenv("PATH", previous.c_str(), 1);
    std::filesystem::remove_all(directory, ec);
#endif
}

TEST(XyceCapabilitiesChecks, default_process_count_without_slots_uses_the_hardware_count_floor) {
    // arrange
    const unsigned logical = std::thread::hardware_concurrency();
    // act
    const auto count = default_process_count(std::nullopt);
    // assert
    EXPECT_EQ(count, std::max(2u, logical == 0 ? 2u : logical));
}
