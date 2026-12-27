#include "schematic_context.h"

bool kicad_supports_schematic_api(const kiapi::common::types::KiCadVersion& version) {
    // KiCad 11 and the 10.99 nightly series expose the schematic API
    return version.major() >= 11 || (version.major() == 10 && version.minor() >= 99);
}

std::string SchematicContext::document_title() const {
    // the root schematic shares the project name
    if (project_name.empty())
        return "schematic.kicad_sch";
    // project names omit the extension, which the schematic adds
    if (project_name.ends_with(".kicad_sch"))
        return project_name;
    // exit
    return project_name + ".kicad_sch";
}

std::string SchematicContext::sheet_display() const {
    // prefer the human-readable sheet path KiCad reports
    if (!sheet_path.empty())
        return sheet_path;
    // the root sheet is named by a single slash
    return "/";
}

std::string SchematicContext::variant_display() const {
    // an active variant names itself
    if (!variant.empty())
        return variant;
    // the unnamed variant is the default design variant
    return "<default>";
}
