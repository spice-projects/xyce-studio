#pragma once

#include <string>

#include "common/types/base_types.pb.h"

// report whether the connected KiCad version exposes the schematic IPC API
[[nodiscard]] bool kicad_supports_schematic_api(const kiapi::common::types::KiCadVersion& version);

// live KiCad document state captured through the schematic IPC API
struct SchematicContext
{
    kiapi::common::types::DocumentSpecifier document;
    std::string project_name;
    std::string project_path;
    std::string sheet_path;
    std::string variant;
    bool modified = false;

    // root schematic filename derived from the project name, which titles the netlist document
    [[nodiscard]] std::string document_title() const;

    // human-readable sheet path, with the root sheet named when the API omits one
    [[nodiscard]] std::string sheet_display() const;

    // variant name, with the default variant named when none is active
    [[nodiscard]] std::string variant_display() const;
};
