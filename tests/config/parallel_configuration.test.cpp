#include <string>

#include <gtest/gtest.h>

#include "config/parallel_configuration.h"

TEST(ParallelConfigurationChecks, trimmed_or_empty_returns_the_trimmed_value) {
    // arrange / act
    const auto trimmed = trimmed_or_empty("  /usr/bin/env \t\n");
    // assert
    ASSERT_EQ(trimmed, "/usr/bin/env");
}

TEST(ParallelConfigurationChecks, trimmed_or_empty_returns_empty_for_whitespace_only) {
    // arrange / act
    const auto trimmed = trimmed_or_empty(" \t\r\n ");
    // assert
    ASSERT_TRUE(trimmed.empty());
}

TEST(ParallelConfigurationChecks, trimmed_or_empty_returns_empty_for_an_empty_value) {
    // arrange / act
    const auto trimmed = trimmed_or_empty("");
    // assert
    ASSERT_TRUE(trimmed.empty());
}

TEST(ParallelConfigurationChecks, describe_capabilities_reports_a_parallel_build) {
    // arrange
    const XyceCapabilities capabilities{true, "Parallel with MPI"};
    // act
    const auto state = describe_capabilities(capabilities, true);
    // assert
    EXPECT_EQ(state.text, "Parallel with MPI");
    EXPECT_TRUE(state.parallel_capable);
    EXPECT_FALSE(state.capabilities_unknown);
    EXPECT_TRUE(state.parallel_enabled);
}

TEST(ParallelConfigurationChecks, describe_capabilities_reports_a_serial_build_and_drops_the_request) {
    // arrange
    const XyceCapabilities capabilities{false, "Serial"};
    // act
    const auto state = describe_capabilities(capabilities, true);
    // assert
    EXPECT_EQ(state.text, "Serial build — parallel execution unavailable");
    EXPECT_FALSE(state.parallel_capable);
    EXPECT_FALSE(state.capabilities_unknown);
    EXPECT_FALSE(state.parallel_enabled);
}

TEST(ParallelConfigurationChecks, describe_capabilities_reports_an_unclassifiable_binary) {
    // arrange / act
    const auto state = describe_capabilities(std::nullopt, true);
    // assert
    EXPECT_EQ(state.text, "Capability probe failed");
    EXPECT_FALSE(state.parallel_capable);
    EXPECT_TRUE(state.capabilities_unknown);
    EXPECT_FALSE(state.parallel_enabled);
}

TEST(ParallelConfigurationChecks, describe_capabilities_keeps_a_disabled_request_disabled) {
    // arrange
    const XyceCapabilities capabilities{true, "Parallel with MPI"};
    // act
    const auto state = describe_capabilities(capabilities, false);
    // assert
    EXPECT_TRUE(state.parallel_capable);
    EXPECT_FALSE(state.parallel_enabled);
}

TEST(ParallelConfigurationChecks, describe_pending_capabilities_reports_the_probe_in_flight) {
    // arrange / act
    const auto state = describe_pending_capabilities(false);
    // assert
    EXPECT_EQ(state.text, "Detecting…");
    EXPECT_FALSE(state.parallel_capable);
    EXPECT_FALSE(state.capabilities_unknown);
    EXPECT_FALSE(state.parallel_enabled);
}

TEST(ParallelConfigurationChecks, describe_pending_capabilities_carries_a_parallel_request_through) {
    // arrange / act
    const auto state = describe_pending_capabilities(true);
    // assert
    EXPECT_TRUE(state.parallel_enabled);
}

TEST(ParallelConfigurationChecks, a_pending_probe_does_not_clear_a_seeded_parallel_request) {
    // arrange
    const XyceCapabilities capabilities{true, "Parallel with MPI"};
    // act
    const auto pending = describe_pending_capabilities(true);
    const auto settled = describe_capabilities(capabilities, pending.parallel_enabled);
    // assert
    EXPECT_TRUE(pending.parallel_enabled);
    EXPECT_TRUE(settled.parallel_enabled);
    EXPECT_TRUE(settled.parallel_capable);
}

TEST(ParallelConfigurationChecks, a_pending_probe_still_clears_the_request_for_a_serial_binary) {
    // arrange
    const XyceCapabilities capabilities{false, "Serial"};
    // act
    const auto pending = describe_pending_capabilities(true);
    const auto settled = describe_capabilities(capabilities, pending.parallel_enabled);
    // assert
    EXPECT_TRUE(pending.parallel_enabled);
    EXPECT_FALSE(settled.parallel_enabled);
    EXPECT_FALSE(settled.parallel_capable);
}

TEST(ParallelConfigurationChecks, build_form_config_accepts_a_serial_run) {
    // arrange
    const auto self = std::string(testing::internal::GetArgvs()[0]);
    PluginConfig config;
    // act
    const auto rejection = build_form_config(self, false, false, "", 4, false, 0, "", config);
    // assert
    EXPECT_EQ(rejection, ParallelFormRejection::None);
    EXPECT_EQ(config.xyce_executable_path(), self);
    EXPECT_FALSE(config.parallel_enabled());
    EXPECT_EQ(config.process_count(), 4u);
}

TEST(ParallelConfigurationChecks, build_form_config_accepts_a_parallel_run) {
    // arrange
    const auto self = std::string(testing::internal::GetArgvs()[0]);
    PluginConfig config;
    // act
    const auto rejection = build_form_config(self, true, true, self, 4, false, 0, "", config);
    // assert
    EXPECT_EQ(rejection, ParallelFormRejection::None);
    EXPECT_TRUE(config.parallel_enabled());
    EXPECT_EQ(config.mpi_launcher_path(), self);
    EXPECT_EQ(config.process_count(), 4u);
}

TEST(ParallelConfigurationChecks, build_form_config_trims_the_paths_and_arguments) {
    // arrange
    const auto self = std::string(testing::internal::GetArgvs()[0]);
    PluginConfig config;
    // act
    const auto rejection = build_form_config("  " + self + "  ", true, true, " " + self + " ", 4, false, 0, "  --oversubscribe  ", config);
    // assert
    EXPECT_EQ(rejection, ParallelFormRejection::None);
    EXPECT_EQ(config.xyce_executable_path(), self);
    EXPECT_EQ(config.mpi_launcher_path(), self);
    EXPECT_EQ(config.mpi_launcher_arguments(), "--oversubscribe");
}

TEST(ParallelConfigurationChecks, build_form_config_drops_a_request_for_a_serial_binary) {
    // arrange
    const auto self = std::string(testing::internal::GetArgvs()[0]);
    PluginConfig config;
    // act
    const auto rejection = build_form_config(self, true, false, self, 4, false, 0, "", config);
    // assert
    EXPECT_EQ(rejection, ParallelFormRejection::None);
    EXPECT_FALSE(config.parallel_enabled());
}

TEST(ParallelConfigurationChecks, build_form_config_keeps_a_user_count_above_the_probed_slots) {
    // arrange
    const auto self = std::string(testing::internal::GetArgvs()[0]);
    PluginConfig config;
    // act
    const auto rejection = build_form_config(self, true, true, self, 12, true, 6, "--oversubscribe", config);
    // assert
    EXPECT_EQ(rejection, ParallelFormRejection::None);
    EXPECT_EQ(config.process_count(), 12u);
    EXPECT_EQ(config.mpi_launcher_arguments(), "--oversubscribe");
}

TEST(ParallelConfigurationChecks, build_form_config_rejects_a_single_process) {
    // arrange
    const auto self = std::string(testing::internal::GetArgvs()[0]);
    PluginConfig config;
    // act
    const auto rejection = build_form_config(self, true, true, self, 1, false, 0, "", config);
    // assert
    EXPECT_EQ(rejection, ParallelFormRejection::ProcessCountTooLow);
    EXPECT_EQ(config.process_count(), 1u);
}

TEST(ParallelConfigurationChecks, build_form_config_rejects_a_nonpositive_count) {
    // arrange
    const auto self = std::string(testing::internal::GetArgvs()[0]);
    PluginConfig config;
    // act
    const auto rejection = build_form_config(self, true, true, self, 0, false, 0, "", config);
    // assert
    EXPECT_EQ(rejection, ParallelFormRejection::ProcessCountTooLow);
}

TEST(ParallelConfigurationChecks, build_form_config_rejects_a_launcher_reporting_too_few_slots) {
    // arrange
    const auto self = std::string(testing::internal::GetArgvs()[0]);
    PluginConfig config;
    // act
    const auto rejection = build_form_config(self, true, true, self, 4, true, 1, "", config);
    // assert
    EXPECT_EQ(rejection, ParallelFormRejection::LauncherTooFewSlots);
}

TEST(ParallelConfigurationChecks, build_form_config_rejects_a_launcher_reporting_zero_slots) {
    // arrange
    const auto self = std::string(testing::internal::GetArgvs()[0]);
    PluginConfig config;
    // act
    const auto rejection = build_form_config(self, true, true, self, 4, true, 0, "", config);
    // assert
    EXPECT_EQ(rejection, ParallelFormRejection::LauncherTooFewSlots);
}

TEST(ParallelConfigurationChecks, build_form_config_accepts_a_launcher_reporting_exactly_the_floor) {
    // arrange
    const auto self = std::string(testing::internal::GetArgvs()[0]);
    PluginConfig config;
    // act
    const auto rejection = build_form_config(self, true, true, self, 4, true, 2, "", config);
    // assert
    EXPECT_EQ(rejection, ParallelFormRejection::None);
    EXPECT_EQ(config.process_count(), 4u);
}

TEST(ParallelConfigurationChecks, build_form_config_rejects_an_empty_xyce_path) {
    // arrange
    PluginConfig config;
    // act
    const auto rejection = build_form_config("   ", false, false, "", 4, false, 0, "", config);
    // assert
    EXPECT_EQ(rejection, ParallelFormRejection::XyceMissing);
}

TEST(ParallelConfigurationChecks, build_form_config_rejects_a_nonexistent_xyce_path) {
    // arrange
    PluginConfig config;
    // act
    const auto rejection = build_form_config("/nonexistent/path/to/Xyce", false, false, "", 4, false, 0, "", config);
    // assert
    EXPECT_EQ(rejection, ParallelFormRejection::XyceInvalid);
}

TEST(ParallelConfigurationChecks, build_form_config_rejects_a_parallel_run_without_a_launcher) {
    // arrange
    const auto self = std::string(testing::internal::GetArgvs()[0]);
    PluginConfig config;
    // act
    const auto rejection = build_form_config(self, true, true, "  ", 4, false, 0, "", config);
    // assert
    EXPECT_EQ(rejection, ParallelFormRejection::LauncherMissing);
}

TEST(ParallelConfigurationChecks, build_form_config_rejects_a_parallel_run_with_a_missing_launcher) {
    // arrange
    const auto self = std::string(testing::internal::GetArgvs()[0]);
    PluginConfig config;
    // act
    const auto rejection = build_form_config(self, true, true, "/nonexistent/path/to/mpirun", 4, false, 0, "", config);
    // assert
    EXPECT_EQ(rejection, ParallelFormRejection::LauncherInvalid);
}

TEST(ParallelConfigurationChecks, build_form_config_rejects_a_directory_launcher) {
    // arrange
    const auto self = std::string(testing::internal::GetArgvs()[0]);
    PluginConfig config;
    // act
    const auto rejection = build_form_config(self, true, true, "/usr/local", 4, false, 0, "", config);
    // assert
    EXPECT_EQ(rejection, ParallelFormRejection::LauncherInvalid);
}
