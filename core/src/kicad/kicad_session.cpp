#include "kicad_session.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <spdlog/spdlog.h>

#include "common/commands/editor_commands.pb.h"
#include "common/commands/variant_commands.pb.h"
#include "common/types/jobs.pb.h"
#include "core/util.h"
#include "kicad_api_netlist_source.h"
#include "kicad_cli_netlist_source.h"
#include "schematic/schematic_commands.pb.h"
#include "schematic/schematic_jobs.pb.h"

namespace
{
    // name of the environment variable holding the active project directory
    constexpr const char* PROJECT_DIR_ENV = "KIPRJMOD";

    // KiCad versions at or above 11, including the 10.99 nightly series, expose the schematic API
    bool supports_schematic_api(const kiapi::common::types::KiCadVersion& version) { return version.major() >= 11 || (version.major() == 10 && version.minor() >= 99); }

    // whether an API status asks the session to fall back to the CLI exporter
    bool is_capability_fallback(const kiapi::common::ApiStatusCode status) { return status == kiapi::common::AS_UNHANDLED || status == kiapi::common::AS_UNIMPLEMENTED; }

    // format the connected version for logs
    std::string version_text(const kiapi::common::types::KiCadVersion& version) {
        if (!version.full_version().empty())
            return version.full_version();
        // compose the numeric triple when the full identifier is absent
        return std::to_string(version.major()) + "." + std::to_string(version.minor()) + "." + std::to_string(version.patch());
    }

    // discover the active schematic document, sheet, project, variant, and modified state
    SchematicContext discover_context(KiCadConnection& connection) {
        // query the open schematic documents
        kiapi::common::commands::GetOpenDocuments command;
        command.set_type(kiapi::common::types::DOCTYPE_SCHEMATIC);
        const auto document_response = connection.request<kiapi::common::commands::GetOpenDocumentsResponse>(command);
        // fail when the API reports no open schematic
        if (document_response.documents().empty())
            throw std::runtime_error("KiCad did not report an open schematic document");
        // adopt the active document specifier
        SchematicContext context;
        context.document = document_response.documents().Get(0);
        context.project_name = context.document.project().name();
        context.project_path = context.document.project().path();
        // record the human-readable sheet path when the document names one
        if (context.document.has_sheet_path())
            context.sheet_path = context.document.sheet_path().path_human_readable();
        // query the current design variant for the active document
        kiapi::common::commands::GetCurrentVariant variant_command;
        *variant_command.mutable_document() = context.document;
        const auto variant_response = connection.request<kiapi::common::commands::CurrentVariantResponse>(variant_command);
        // an absent variant names the default variant
        if (variant_response.has_name())
            context.variant = variant_response.name();
        // query whether the live hierarchy carries unsaved changes
        kiapi::common::types::DocumentSpecifier modified_document = context.document;
        modified_document.clear_sheet_path();
        kiapi::common::commands::GetDocumentModifiedState modified_command;
        *modified_command.mutable_document() = modified_document;
        const auto modified_response = connection.request<kiapi::common::commands::GetDocumentModifiedStateResponse>(modified_command);
        // record the modified state the API reports
        context.modified = modified_response.state() == kiapi::common::commands::DMS_MODIFIED;
        // exit
        return context;
    }

    // log the connected KiCad version and live document context
    void log_context(const kiapi::common::types::KiCadVersion& version, const SchematicContext& context) { spdlog::info("Connected to KiCad {}: document={}, project={}, sheet={}, variant={}, modified={}", version_text(version), context.document_title(), context.project_path, context.sheet_display(), context.variant_display(), context.modified ? "yes" : "no"); }

    // one schematic sheet in the active hierarchy
    struct SchematicSheet
    {
        kiapi::common::types::SheetPath path;
        std::filesystem::path file;
        bool resolved = false;
    };

    // collect one sheet instance and resolve nested filenames against their parent sheet directory
    void collect_sheet_instances(const kiapi::schematic::types::SheetInstance& sheet, const std::filesystem::path& parent_dir, const bool parent_resolved, std::vector<SchematicSheet>& sheets) {
        std::filesystem::path file;
        bool resolved = parent_resolved;
        const std::string& filename = sheet.filename();
        if (resolved && !filename.empty() && filename.find('$') == std::string::npos) {
            const std::filesystem::path raw(filename);
            file = raw.is_absolute() ? raw : parent_dir / raw;
            file = file.lexically_normal();
        }
        else {
            // an unresolved filename disables saved-state caching for the hierarchy
            resolved = false;
        }
        sheets.push_back({sheet.path(), file, resolved});
        const std::filesystem::path child_dir = resolved ? file.parent_path() : std::filesystem::path();
        for (const auto& child : sheet.children())
            collect_sheet_instances(child, child_dir, resolved, sheets);
    }

    // read the active schematic hierarchy from the API
    std::vector<SchematicSheet> fetch_sheets(KiCadConnection& connection, const kiapi::common::types::DocumentSpecifier& document, const std::filesystem::path& project_dir) {
        kiapi::schematic::commands::GetSchematicHierarchy command;
        *command.mutable_document() = document;
        const auto response = connection.request<kiapi::schematic::commands::SchematicHierarchyResponse>(command);
        // fail closed when KiCad reports no hierarchy sheets
        if (response.top_level_sheets().empty())
            throw std::runtime_error("KiCad did not report a schematic hierarchy");
        // collect every top-level sheet and its children
        std::vector<SchematicSheet> sheets;
        for (const auto& sheet : response.top_level_sheets())
            collect_sheet_instances(sheet, project_dir, true, sheets);
        // exit
        return sheets;
    }

    // stable key for one sheet path
    std::string sheet_key(const kiapi::common::types::SheetPath& path) {
        if (!path.path_human_readable().empty())
            return path.path_human_readable();
        // compose the KIID path when the human-readable form is absent
        std::string key;
        for (const auto& id : path.path()) {
            key += id.value();
            key += '/';
        }
        // exit
        return key;
    }

    // deterministic 64-bit content fingerprint from FNV-1a
    std::uint64_t hash_text(const std::string& text) {
        std::uint64_t hash = 14695981039346656037ULL;
        for (const char c : text) {
            hash ^= static_cast<unsigned char>(c);
            hash *= 1099511628211ULL;
        }
        // exit
        return hash;
    }
} // namespace

std::optional<KiCadSession> KiCadSession::from_environment() {
    // the launch environment names plugin mode, so a standalone shell never reads the project variable
    if (!KiCadConnection::is_kicad_mode())
        return std::nullopt;
    try {
        // connect to the KiCad API server, which fails when the socket is gone
        auto connection = KiCadConnection::from_environment();
        // build the session over the connection
        return from_connection(std::move(connection));
    }
    catch (const std::exception& error) {
        // a stale socket or an unresolvable project degrades to the standalone app
        spdlog::error("KiCad plugin session could not be opened: {}", error.what());
        // fail when the plugin session cannot be built
        return std::nullopt;
    }
}

std::optional<KiCadSession> KiCadSession::from_connection(std::unique_ptr<KiCadConnection> connection) {
    // a missing connection names no session
    if (connection == nullptr)
        return std::nullopt;
    try {
        // identify the connected KiCad version before choosing the source
        const auto version = connection->get_version_info();
        // KiCad 11 and its nightly expose the live schematic API
        if (supports_schematic_api(version)) {
            try {
                // resolve the active document, sheet, variant, and modified state through the API
                SchematicContext context = discover_context(*connection);
                // report the connected version and context for diagnosis
                log_context(version, context);
                // build an API-backed session with no environment project lookup
                return KiCadSession(std::move(connection), version, std::move(context), SourceMode::Api);
            }
            catch (const KiCadApiError& error) {
                // an unsupported capability falls through to the CLI source
                if (!is_capability_fallback(error.status()))
                    throw;
                // report the capability outcome before the CLI fallback
                spdlog::warn("KiCad schematic API capability is unavailable ({}); falling back to kicad-cli", error.what());
            }
        }
        // the CLI fallback resolves the active project from the KiCad plugin environment
        const auto project_dir = get_environment_variable(PROJECT_DIR_ENV);
        if (!project_dir.has_value() || project_dir->empty()) {
            // plugin mode without a project cannot resolve the active schematic
            spdlog::error("{} environment variable is not set", PROJECT_DIR_ENV);
            // fail when the project directory is missing
            return std::nullopt;
        }
        // resolve the kicad-cli binary path through the API connection
        const std::string kicad_cli_path = connection->get_kicad_binary_path("kicad-cli");
        // validate the project schematic before returning a CLI-backed session
        auto cli_source = std::make_unique<KicadCliNetlistSource>(*project_dir, kicad_cli_path);
        // keep the resolved project in the context for fallback diagnostics
        SchematicContext context;
        context.project_path = *project_dir;
        // report the connected version and CLI fallback project
        spdlog::info("Connected to KiCad {}: CLI netlist source for project {}", version_text(version), *project_dir);
        // build a CLI-backed session with the validated source
        return KiCadSession(std::move(connection), version, std::move(context), SourceMode::Cli, std::filesystem::path(*project_dir), kicad_cli_path, std::move(cli_source));
    }
    catch (const std::exception& error) {
        // a stale socket, unsupported version, or missing project degrades to the standalone app
        spdlog::error("KiCad plugin session could not be opened: {}", error.what());
        // fail when the session cannot be built
        return std::nullopt;
    }
}

KiCadSession::KiCadSession(std::unique_ptr<KiCadConnection> connection, kiapi::common::types::KiCadVersion version, SchematicContext context, const SourceMode mode, std::filesystem::path project_dir, std::string kicad_cli_path, std::unique_ptr<NetlistSource> netlist_source) :
    m_connection(std::move(connection)), m_version(std::move(version)), m_context(std::move(context)), m_mode(mode), m_project_dir(std::move(project_dir)), m_kicad_cli_path(std::move(kicad_cli_path)), m_netlist_source(std::move(netlist_source)) {}

void KiCadSession::refresh_context() {
    // only the API source has live context to refresh
    if (m_mode != SourceMode::Api)
        return;
    // refresh the active document, sheet, variant, and modified state through the API
    m_context = discover_context(*m_connection);
    // report the refreshed context at debug level, since every load repeats it
    spdlog::debug("Refreshed KiCad context: document={}, project={}, sheet={}, variant={}, modified={}", m_context.document_title(), m_context.project_path, m_context.sheet_display(), m_context.variant_display(), m_context.modified ? "yes" : "no");
}

kiapi::common::types::RunJobResponse KiCadSession::export_netlist(const std::filesystem::path& output_path) {
    // build the schematic netlist export job for the current live document
    kiapi::schematic::jobs::RunSchematicJobExportNetlist command;
    auto* settings = command.mutable_job_settings();
    // target the active document and the supplied output file
    *settings->mutable_document() = m_context.document;
    settings->set_output_path(output_path.string());
    // request the SPICE netlist format the plugin consumes
    command.set_format(kiapi::schematic::jobs::SNF_SPICE);
    // pass the active design variant so the export matches the live schematic state
    if (!m_context.variant.empty())
        command.set_variant_name(m_context.variant);
    // run the synchronous export job through the IPC connection
    return m_connection->request<kiapi::common::types::RunJobResponse>(command);
}

std::unique_ptr<NetlistSource> KiCadSession::take_netlist_source() {
    // the shell takes the source once
    if (m_source_taken)
        return nullptr;
    m_source_taken = true;
    // a prebuilt CLI source carries its validated schematic path
    if (m_netlist_source != nullptr)
        return std::move(m_netlist_source);
    // the API source keeps a reference to this session while it lives
    if (m_mode == SourceMode::Api)
        return std::make_unique<KiCadApiNetlistSource>(*this);
    // a CLI session without a source takes nothing
    return nullptr;
}

std::unique_ptr<NetlistSource> KiCadSession::make_cli_fallback_source() {
    // a CLI session already carries the resolved project directory and binary path
    if (m_mode == SourceMode::Cli && !m_kicad_cli_path.empty())
        return std::make_unique<KicadCliNetlistSource>(m_project_dir, m_kicad_cli_path);
    // an API session falls back using the project directory the API reported
    if (m_context.project_path.empty())
        throw std::runtime_error("KiCad API document has no project directory for CLI fallback");
    // resolve the kicad-cli binary path through the API connection
    const std::string kicad_cli_path = m_connection->get_kicad_binary_path("kicad-cli");
    // build the CLI source for the active project
    return std::make_unique<KicadCliNetlistSource>(m_context.project_path, kicad_cli_path);
}

std::vector<std::filesystem::path> KiCadSession::schematic_files() {
    const std::filesystem::path project_dir(m_context.project_path);
    if (project_dir.empty())
        throw std::runtime_error("KiCad API document has no project directory for schematic file tracking");
    // resolve every sheet file from the live hierarchy
    std::vector<std::filesystem::path> files;
    for (const SchematicSheet& sheet : fetch_sheets(*m_connection, m_context.document, project_dir)) {
        // a sheet without a resolved file cannot participate in saved-state caching
        if (!sheet.resolved || sheet.file.empty())
            throw std::runtime_error("KiCad schematic hierarchy has an unresolved sheet filename");
        files.push_back(sheet.file);
    }
    // sort and deduplicate the watched files
    std::sort(files.begin(), files.end());
    files.erase(std::unique(files.begin(), files.end()), files.end());
    if (files.empty())
        throw std::runtime_error("KiCad schematic hierarchy reported no watched files");
    // exit
    return files;
}

std::filesystem::path KiCadSession::project_file() {
    // the project file path requires both the project directory and name
    if (m_context.project_path.empty())
        throw std::runtime_error("KiCad API document has no project directory for project file tracking");
    if (m_context.project_name.empty())
        throw std::runtime_error("KiCad API document has no project name for project file tracking");
    // append the KiCad project extension when the API name omits it
    std::string filename = m_context.project_name;
    if (!filename.ends_with(".kicad_pro"))
        filename += ".kicad_pro";
    // exit
    return (std::filesystem::path(m_context.project_path) / filename).lexically_normal();
}

std::vector<std::pair<std::string, std::uint64_t>> KiCadSession::modified_sheet_fingerprints() {
    std::vector<std::pair<std::string, std::uint64_t>> fingerprints;
    // query each sheet in the live hierarchy
    for (const SchematicSheet& sheet : fetch_sheets(*m_connection, m_context.document, std::filesystem::path(m_context.project_path))) {
        kiapi::common::types::DocumentSpecifier sheet_document = m_context.document;
        *sheet_document.mutable_sheet_path() = sheet.path;
        // skip sheets that carry no unsaved changes
        kiapi::common::commands::GetDocumentModifiedState modified_command;
        *modified_command.mutable_document() = sheet_document;
        const auto modified_response = m_connection->request<kiapi::common::commands::GetDocumentModifiedStateResponse>(modified_command);
        if (modified_response.state() != kiapi::common::commands::DMS_MODIFIED)
            continue;
        // fingerprint the modified sheet contents serialized by KiCad
        kiapi::common::commands::SaveDocumentToString save_command;
        *save_command.mutable_document() = sheet_document;
        const auto saved_response = m_connection->request<kiapi::common::commands::SavedDocumentResponse>(save_command);
        fingerprints.emplace_back(sheet_key(sheet.path), hash_text(saved_response.contents()));
    }
    // exit
    return fingerprints;
}
