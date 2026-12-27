#include <optional>
#include <string>

#include "config/parallel_configuration.h"
#include "config/plugin_config.h"
#include "config/xyce_capabilities.h"
#include "core/util.h"

namespace
{
    // capability line shown while the probe is still in flight
    constexpr const char* PROBING_TEXT = "Detecting…";

    // capability line shown for a binary that reports MPI support
    constexpr const char* PARALLEL_TEXT = "Parallel with MPI";

    // capability line shown for a binary without MPI support
    constexpr const char* SERIAL_TEXT = "Serial build — parallel execution unavailable";

    // capability line shown when the binary could not be classified
    constexpr const char* PROBE_FAILED_TEXT = "Capability probe failed";
} // namespace

std::string trimmed_or_empty(const std::string& value) { return trim(value); }

CapabilityPanelState describe_capabilities(const std::optional<XyceCapabilities>& capabilities, const bool parallel_requested) {
    // a binary that could not be classified offers no parallel section
    if (!capabilities.has_value())
        return CapabilityPanelState{PROBE_FAILED_TEXT, false, true, false};
    // a serial build can never be launched through an MPI launcher
    if (!capabilities->is_parallel)
        return CapabilityPanelState{SERIAL_TEXT, false, false, false};
    // a parallel build keeps the request and shows the parallel status line
    return CapabilityPanelState{PARALLEL_TEXT, true, false, parallel_requested};
}

CapabilityPanelState describe_pending_capabilities(const bool parallel_requested) { return CapabilityPanelState{PROBING_TEXT, false, false, parallel_requested}; }

ParallelFormRejection build_form_config(const std::string& xyce_path, const bool parallel_requested, const bool parallel_capable, const std::string& launcher_path, const int process_count, const bool slots_known, const int available_slots, const std::string& launcher_arguments, PluginConfig& config) {
    // a run needs an Xyce binary to launch at all
    const auto trimmed_xyce_path = trimmed_or_empty(xyce_path);
    // reject an empty path before building the configuration
    if (trimmed_xyce_path.empty())
        return ParallelFormRejection::XyceMissing;
    // the configuration starts from the validated path
    config = PluginConfig(trimmed_xyce_path);
    // a parallel request only survives for a binary that reports MPI support
    config.set_parallel_enabled(parallel_requested && parallel_capable);
    // the launcher path and the additional arguments are stored trimmed
    config.set_mpi_launcher_path(trimmed_or_empty(launcher_path));
    config.set_mpi_launcher_arguments(trimmed_or_empty(launcher_arguments));
    // the panel reports a signed spinner value, a non-positive count is stored as one
    config.set_process_count(process_count > 0 ? static_cast<unsigned>(process_count) : 1u);
    // reject a path that is not an executable file
    if (!config.is_xyce_executable_valid())
        return ParallelFormRejection::XyceInvalid;
    // a serial run has no launcher or process count to validate
    if (!config.parallel_enabled())
        return ParallelFormRejection::None;
    // a parallel run cannot start without a launcher
    if (config.mpi_launcher_path().empty())
        return ParallelFormRejection::LauncherMissing;
    // a launcher that answered the slot probe with fewer than two slots cannot start a parallel run
    if (slots_known && available_slots < 2)
        return ParallelFormRejection::LauncherTooFewSlots;
    // a parallel run needs more than one process
    if (config.process_count() < 2)
        return ParallelFormRejection::ProcessCountTooLow;
    // a launcher that cannot be executed cannot launch a parallel run
    if (!config.is_parallel_configuration_valid())
        return ParallelFormRejection::LauncherInvalid;
    return ParallelFormRejection::None;
}
