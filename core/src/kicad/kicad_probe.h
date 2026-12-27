#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "common/types/base_types.pb.h"
#include "kicad_connection.h"

// one resolved schematic selection translated to a Xyce expression
struct KiCadProbeTarget
{
    // the active schematic document and sheet
    kiapi::common::types::DocumentSpecifier document;

    // the project directory the schematic belongs to
    std::string project_path;

    // the Xyce expression built from the selection
    std::string expression;

    // the selected item identity
    std::string item_id;

    // the anchor point where an annotation is placed
    kiapi::common::types::Vector2 anchor;
};

// one measurement annotation written into the schematic
struct KiCadProbeAnnotation
{
    // the expression the annotation describes
    std::string expression;

    // the measurement operation
    std::string operation;

    // the complete annotation text
    std::string text;

    // the formatted measurement value
    std::string formatted;

    // the analysis type the measurement came from
    std::string analysis;

    // the dataset revision the measurement came from
    std::uint64_t revision = 0;
};

// KiCad IPC operations for translating selections and writing annotations
class KiCadProbe
{
public:
    explicit KiCadProbe(KiCadConnection& connection);

    KiCadProbe(const KiCadProbe&) = delete;

    KiCadProbe& operator=(const KiCadProbe&) = delete;

    // discover the active schematic and translate the current selection
    [[nodiscard]] std::optional<KiCadProbeTarget> resolve_target(std::string& error);

    // create or update the annotation matching the target expression and operation
    bool write_annotation(const KiCadProbeTarget& target, const KiCadProbeAnnotation& annotation, std::string& error);

private:
    // resolve one selected item identity to its schematic net name
    [[nodiscard]] std::optional<std::string> net_for_item(const kiapi::common::types::DocumentSpecifier& document, const std::string& item_id, std::string& error);

    // the connection every request uses
    KiCadConnection& m_connection;
};
