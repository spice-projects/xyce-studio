#include "probe_command.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "ipc/bridge_client.h"
#include "kicad/kicad_connection.h"
#include "kicad/kicad_probe.h"
#include "kicad/schematic_context.h"

namespace
{
    // check whether a health feature list contains one capability
    bool has_feature(const std::vector<std::string>& features, const std::string& wanted) {
        // compare every advertised feature
        return std::find(features.begin(), features.end(), wanted) != features.end();
    }

    // select the dataset the probe operates on
    std::optional<studio::BridgeDatasetInfo> select_dataset(const std::vector<studio::BridgeDatasetInfo>& datasets, const int active_dataset) {
        // reject an app without datasets
        if (datasets.empty())
            return std::nullopt;
        // prefer the active dataset when it still exists
        for (const studio::BridgeDatasetInfo& dataset : datasets) {
            // return the active dataset
            if (dataset.id == active_dataset)
                return dataset;
        }
        // fall back to the first dataset like the Python client
        return datasets.front();
    }

    // find the current revision of one dataset after a conflict
    std::optional<std::uint64_t> refresh_revision(const studio::BridgeClient& client, const std::uint64_t window_id, const int dataset_id) {
        try {
            // read the refreshed dataset listing
            const std::vector<studio::BridgeDatasetInfo> datasets = client.datasets(window_id);
            // find the target dataset
            for (const studio::BridgeDatasetInfo& dataset : datasets) {
                // return the refreshed revision
                if (dataset.id == dataset_id)
                    return dataset.revision;
            }
        }
        catch (const std::exception&) {
            // a missing dataset has no refreshed revision
        }
        // report the closed dataset
        return std::nullopt;
    }

    // format the schematic annotation for one measurement
    std::string annotation_text(const std::string& expression, const studio::BridgeMeasureResponse& measurement) {
        // use the formatted value the server supplied
        const std::string formatted = measurement.formatted.empty() ? std::to_string(measurement.value) + (measurement.unit.empty() ? "" : " " + measurement.unit) : measurement.formatted;
        // include the analysis when the server supplied one
        const std::string analysis = measurement.analysis.empty() ? "" : " (" + measurement.analysis + ")";
        // build the complete annotation
        return expression + " RMS: " + formatted + analysis;
    }

    // retry one measurement once after a stale dataset revision
    std::optional<studio::BridgeMeasureResponse> measure_with_retry(const studio::BridgeClient& client, const std::uint64_t window_id, const studio::BridgeDatasetInfo& dataset, const std::string& expression, std::string& error) {
        // keep the request over the selected dataset
        studio::BridgeMeasureRequest request;
        request.expression = expression;
        request.operation = "rms";
        request.revision = dataset.revision;
        // try the request up to two times
        for (int attempt = 0; attempt < 2; ++attempt) {
            try {
                // return the successful measurement
                return client.measure(window_id, dataset.id, request);
            }
            catch (const studio::BridgeClientError& exception) {
                // refresh the revision once on a conflict
                if (exception.status() == 409 && attempt == 0) {
                    // read the refreshed revision
                    const std::optional<std::uint64_t> refreshed = refresh_revision(client, window_id, dataset.id);
                    // fail when the dataset disappeared
                    if (!refreshed.has_value()) {
                        error = "the dataset changed while probing";
                        return std::nullopt;
                    }
                    // retry with the refreshed revision
                    request.revision = *refreshed;
                    continue;
                }
                // report every other failure
                error = exception.what();
                return std::nullopt;
            }
        }
        // report a failed retry
        error = "the dataset revision kept changing";
        return std::nullopt;
    }

    // plot one expression once after a stale dataset revision
    bool plot_with_retry(const studio::BridgeClient& client, const std::uint64_t window_id, const studio::BridgeDatasetInfo& dataset, const std::string& expression, std::string& error) {
        // keep the request over the selected dataset
        studio::BridgePlotRequest request;
        request.expressions = {expression};
        request.mode = "add";
        request.revision = dataset.revision;
        // try the request up to two times
        for (int attempt = 0; attempt < 2; ++attempt) {
            try {
                // ignore the created chart metadata once the command succeeded
                (void)client.plot(window_id, dataset.id, request);
                // report success
                return true;
            }
            catch (const studio::BridgeClientError& exception) {
                // refresh the revision once on a conflict
                if (exception.status() == 409 && attempt == 0) {
                    // read the refreshed revision
                    const std::optional<std::uint64_t> refreshed = refresh_revision(client, window_id, dataset.id);
                    // fail when the dataset disappeared
                    if (!refreshed.has_value()) {
                        error = "the dataset changed while probing";
                        return false;
                    }
                    // retry with the refreshed revision
                    request.revision = *refreshed;
                    continue;
                }
                // report every other failure
                error = exception.what();
                return false;
            }
        }
        // report a failed retry
        error = "the dataset revision kept changing";
        return false;
    }
} // namespace

probe::ProbeOutcome probe::run_probe_action(const std::string& action, KiCadConnection& kicad, const KiCadProbeTarget& target, const studio::BridgeConnection& connection) {
    // reject an unknown action
    if (action != "measure-rms" && action != "plot") {
        // report the accepted actions
        return ProbeOutcome{.ok = false, .message = "unknown probe action: " + action};
    }
    // check the studio supports the action
    const std::string feature = action == "measure-rms" ? "measure" : "charts";
    // reject an older studio without the capability
    if (!has_feature(connection.features, feature))
        return ProbeOutcome{.ok = false, .message = "the running Xyce Studio does not support " + feature};
    // build the bridge client
    const studio::BridgeClient client(connection.endpoint, connection.token);
    try {
        // read the datasets of the matching window
        const std::vector<studio::BridgeDatasetInfo> datasets = client.datasets(connection.window.id);
        // select the active or first dataset
        const std::optional<studio::BridgeDatasetInfo> dataset = select_dataset(datasets, connection.window.active_dataset);
        // reject an app without results loaded
        if (!dataset.has_value())
            return ProbeOutcome{.ok = false, .message = "the running Xyce Studio has no datasets"};
        // measure the selected expression for the RMS action
        if (action == "measure-rms") {
            // measure with one stale revision retry
            std::string error;
            const std::optional<studio::BridgeMeasureResponse> measurement = measure_with_retry(client, connection.window.id, *dataset, target.expression, error);
            // report a failed measurement
            if (!measurement.has_value())
                return ProbeOutcome{.ok = false, .message = error};
            // build the schematic annotation
            KiCadProbeAnnotation annotation;
            annotation.expression = target.expression;
            annotation.operation = "rms";
            annotation.text = annotation_text(target.expression, *measurement);
            annotation.formatted = measurement->formatted;
            annotation.analysis = measurement->analysis;
            annotation.revision = measurement->revision;
            // write the annotation through KiCad
            KiCadProbe probe(kicad);
            if (!probe.write_annotation(target, annotation, error))
                return ProbeOutcome{.ok = false, .message = error};
            // report success
            ProbeOutcome outcome;
            outcome.ok = true;
            return outcome;
        }
        // plot the selected expression for the plot action
        std::string error;
        if (!plot_with_retry(client, connection.window.id, *dataset, target.expression, error))
            return ProbeOutcome{.ok = false, .message = error};
        // report success
        ProbeOutcome outcome;
        outcome.ok = true;
        return outcome;
    }
    catch (const std::exception& exception) {
        // report a bridge failure
        return ProbeOutcome{.ok = false, .message = exception.what()};
    }
}

probe::ProbeOutcome probe::execute_probe_action(const std::string& action) {
    // reject an unknown action before touching KiCad
    if (action != "measure-rms" && action != "plot")
        return ProbeOutcome{.ok = false, .message = "unknown probe action: " + action};
    try {
        // connect to the KiCad API server
        std::unique_ptr<KiCadConnection> kicad = KiCadConnection::from_environment();
        // reject a launch outside the KiCad plugin environment
        if (kicad == nullptr)
            return ProbeOutcome{.ok = false, .message = "the probe must be launched from KiCad"};
        // reject a KiCad version without the schematic IPC API before touching any schematic command
        const kiapi::common::types::KiCadVersion version = kicad->get_version_info();
        if (!kicad_supports_schematic_api(version)) {
            // build the readable version for the diagnostic
            const std::string version_text = !version.full_version().empty() ? version.full_version() : std::to_string(version.major()) + "." + std::to_string(version.minor()) + "." + std::to_string(version.patch());
            // report the unsupported host
            return ProbeOutcome{.ok = false, .message = "the schematic probe actions require KiCad 11 or newer (connected KiCad " + version_text + ")"};
        }
        // resolve the selected schematic item
        KiCadProbe probe(*kicad);
        std::string error;
        const std::optional<KiCadProbeTarget> target = probe.resolve_target(error);
        // report a selection that cannot be probed
        if (!target.has_value())
            return ProbeOutcome{.ok = false, .message = error};
        // find the studio instance serving the active project
        const std::optional<studio::BridgeConnection> connection = studio::BridgeClient::find_connection(target->project_path, error);
        // report a missing studio instance
        if (!connection.has_value())
            return ProbeOutcome{.ok = false, .message = error};
        // run the requested action
        return run_probe_action(action, *kicad, *target, *connection);
    }
    catch (const std::exception& exception) {
        // report any unexpected KiCad failure
        return ProbeOutcome{.ok = false, .message = exception.what()};
    }
}
