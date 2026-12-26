#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "common/types/base_types.pb.h"
#include "common/types/jobs.pb.h"
#include "kicad_connection.h"
#include "netlist/netlist_source.h"
#include "schematic_context.h"

class KiCadApiNetlistSource;

// bundles the KiCad API connection and the netlist source for plugin mode
class KiCadSession
{
public:
    // build a session from the environment, or nullopt when not running inside KiCad
    [[nodiscard]] static std::optional<KiCadSession> from_environment();

    // build a session over an existing connection, selecting the source by KiCad version
    [[nodiscard]] static std::optional<KiCadSession> from_connection(std::unique_ptr<KiCadConnection> connection);

    // access the KiCad API connection
    [[nodiscard]] KiCadConnection& connection() { return *m_connection; }

    // access the connected KiCad version
    [[nodiscard]] const kiapi::common::types::KiCadVersion& version() const { return m_version; }

    // access the live document context the API source exports
    [[nodiscard]] const SchematicContext& context() const { return m_context; }

    // refresh the active document, sheet, variant, and modified state through the API
    void refresh_context();

    // run the live SPICE netlist export job into the given output path
    [[nodiscard]] kiapi::common::types::RunJobResponse export_netlist(const std::filesystem::path& output_path);

    // take ownership of the netlist source built for the active project
    [[nodiscard]] std::unique_ptr<NetlistSource> take_netlist_source();

    // build the CLI source used when the API lacks a required capability
    [[nodiscard]] std::unique_ptr<NetlistSource> make_cli_fallback_source();

private:
    friend class KiCadApiNetlistSource;

    // watch the schematic files of the active project for saved edits
    [[nodiscard]] std::vector<std::filesystem::path> schematic_files();

    // path to the active project file whose sheet membership and text variables affect export
    [[nodiscard]] std::filesystem::path project_file();

    // fingerprint the modified schematic sheets to detect unsaved edits
    [[nodiscard]] std::vector<std::pair<std::string, std::uint64_t>> modified_sheet_fingerprints();

    // the source selected for the connected KiCad version
    enum class SourceMode
    {
        Cli,
        Api
    };

    KiCadSession(std::unique_ptr<KiCadConnection> connection, kiapi::common::types::KiCadVersion version, SchematicContext context, SourceMode mode, std::filesystem::path project_dir = {}, std::string kicad_cli_path = "", std::unique_ptr<NetlistSource> netlist_source = nullptr);

    std::unique_ptr<KiCadConnection> m_connection;
    kiapi::common::types::KiCadVersion m_version;
    SchematicContext m_context;
    SourceMode m_mode = SourceMode::Cli;
    std::filesystem::path m_project_dir;
    std::string m_kicad_cli_path;
    std::unique_ptr<NetlistSource> m_netlist_source;
    bool m_source_taken = false;
};
