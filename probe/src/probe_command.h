#pragma once

#include <string>

#include "ipc/bridge_client.h"
#include "kicad/kicad_connection.h"
#include "kicad/kicad_probe.h"

namespace probe
{
    // the outcome of one probe action
    struct ProbeOutcome
    {
        // whether the action completed
        bool ok = false;

        // the diagnostic shown on failure
        std::string message;
    };

    // execute one action against an explicit KiCad connection and studio connection
    [[nodiscard]] ProbeOutcome run_probe_action(const std::string& action, KiCadConnection& kicad, const KiCadProbeTarget& target, const studio::BridgeConnection& connection);

    // execute one action from the KiCad plugin environment
    [[nodiscard]] ProbeOutcome execute_probe_action(const std::string& action);
} // namespace probe
