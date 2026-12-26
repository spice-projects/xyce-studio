#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#else
#include <unistd.h>
#endif

#include <spdlog/spdlog.h>

#include "common/types/jobs.pb.h"
#include "kicad_api_netlist_source.h"
#include "kicad_session.h"
#include "schematic_context.h"

namespace
{
    // create a unique temporary file path for exported netlists
    std::filesystem::path create_temp_netlist_path() {
        // atomic counter for unique names
        static std::atomic<uint64_t> counter{0};
#if defined(_WIN32)
        const auto pid = static_cast<long long>(GetCurrentProcessId());
#else
        const auto pid = static_cast<long long>(getpid());
#endif
        const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto name = "kicad_xyce_api_" + std::to_string(pid) + "_" + std::to_string(now) + "_" + std::to_string(counter.fetch_add(1)) + ".net";
        // exit
        return std::filesystem::temp_directory_path() / name;
    }

    // name the job status for logs and failure messages
    const char* job_status_name(const kiapi::common::types::JobStatus status) {
        switch (status) {
        case kiapi::common::types::JS_UNSPECIFIED:
            return "JS_UNSPECIFIED";
        case kiapi::common::types::JS_SUCCESS:
            return "JS_SUCCESS";
        case kiapi::common::types::JS_WARNING:
            return "JS_WARNING";
        case kiapi::common::types::JS_ERROR:
            return "JS_ERROR";
        default:
            return "JS_UNKNOWN";
        }
    }

    // whether an API status asks the source to fall back to the CLI exporter
    bool is_capability_fallback(const kiapi::common::ApiStatusCode status) { return status == kiapi::common::AS_UNHANDLED || status == kiapi::common::AS_UNIMPLEMENTED; }
} // namespace

KiCadApiNetlistSource::KiCadApiNetlistSource(KiCadSession& session) :
    m_session(session) {}

std::string KiCadApiNetlistSource::title() const {
    // a fallback source titles the document the same way
    if (m_cli_fallback != nullptr)
        return m_cli_fallback->title();
    // the API context names the root schematic
    return m_session.context().document_title();
}

bool KiCadApiNetlistSource::is_read_only() const {
    // a schematic owns the netlist in both API and CLI fallback modes
    return true;
}

bool KiCadApiNetlistSource::has_backing_file() const {
    // the schematic backs the netlist; saving stays disabled in plugin mode
    return true;
}

std::filesystem::path KiCadApiNetlistSource::working_directory() const {
    // a fallback source runs in the project directory it resolved
    if (m_cli_fallback != nullptr)
        return m_cli_fallback->working_directory();
    // the API document names the project directory
    return std::filesystem::path(m_session.context().project_path);
}

std::tuple<bool, std::string> KiCadApiNetlistSource::load_netlist() {
    // an established fallback exports through the CLI without calling the API again
    if (m_cli_fallback != nullptr)
        return m_cli_fallback->load_netlist();
    try {
        // refresh the live document, sheet, variant, and modified state before exporting
        m_session.refresh_context();
        // reuse the exported netlist when the live schematic state is unchanged
        const SchematicContext& context = m_session.context();
        if (can_reuse_cached_netlist(context))
            return {false, m_cached_netlist};
        // create the temporary output path the job writes into
        const std::filesystem::path temp_path = create_temp_netlist_path();
        // remove the temporary path and any reported alternate output when leaving scope
        struct TempFileGuard
        {
            std::filesystem::path temp_path;
            std::filesystem::path output_path;

            ~TempFileGuard() {
                // ignore cleanup errors so the export result stays authoritative
                std::error_code error;
                std::filesystem::remove(temp_path, error);
                // remove the reported output path when it differs from the temporary path
                if (!output_path.empty() && output_path != temp_path)
                    std::filesystem::remove(output_path, error);
            }
        } guard{temp_path, {}};
        // run the live netlist export job
        const kiapi::common::types::RunJobResponse response = m_session.export_netlist(temp_path);
        // resolve the output path the job reported, falling back to the supplied path
        const std::filesystem::path output_path = response.output_path_size() > 0 ? std::filesystem::path(response.output_path(0)) : temp_path;
        guard.output_path = output_path;
        // read the job status for the status log
        const auto status = response.status();
        const char* status_name = job_status_name(status);
        // report a failed job with its status and message before throwing
        if (status != kiapi::common::types::JS_SUCCESS && status != kiapi::common::types::JS_WARNING) {
            // log the job status and context for diagnosis
            spdlog::error("KiCad API netlist export failed with job status {} for document={} sheet={} variant={}: {}", status_name, context.document_title(), context.sheet_display(), context.variant_display(), response.message());
            // build the failure message
            std::string message = "KiCad API netlist export failed with job status " + std::string(status_name);
            if (!response.message().empty())
                message += ": " + response.message();
            // fail the load
            throw std::runtime_error(message);
        }
        // log a warning job status without failing the load
        if (status == kiapi::common::types::JS_WARNING) {
            // report the warning status and context
            spdlog::warn("KiCad API netlist export finished with job status {} for document={} sheet={} variant={}: {}", status_name, context.document_title(), context.sheet_display(), context.variant_display(), response.message());
        }
        else {
            // report the successful job status and context
            spdlog::info("KiCad API netlist export completed with job status {} for document={} sheet={} variant={}", status_name, context.document_title(), context.sheet_display(), context.variant_display());
        }
        // read the exported netlist content
        std::ifstream file(output_path, std::ios::in);
        // fail when the exported file could not be opened
        if (!file.is_open())
            throw std::runtime_error("failed to open the exported netlist file");
        // read the exported content
        std::string netlist;
        netlist.assign((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        // close the file before the guard removes it
        file.close();
        // remember the export and the live state it was captured from
        m_cached_netlist = netlist;
        try {
            // store the cache keys and watched file state
            store_cache(context);
        }
        catch (const std::exception& error) {
            // a failed cache update keeps the export result without serving stale content next time
            m_cache.reset();
            spdlog::debug("KiCad netlist cache could not be updated: {}", error.what());
        }
        // indicate a fresh export was performed
        return {true, std::move(netlist)};
    }
    catch (const KiCadApiError& error) {
        // an unsupported API command falls back to the CLI exporter
        if (!is_capability_fallback(error.status()))
            throw;
        // log the capability outcome before creating the fallback
        spdlog::warn("KiCad API command is unsupported ({}); falling back to kicad-cli netlist export", error.what());
        // create the fallback source lazily
        m_cli_fallback = m_session.make_cli_fallback_source();
        // delegate this load to the CLI source
        return m_cli_fallback->load_netlist();
    }
}

void KiCadApiNetlistSource::save_netlist(const std::string&) {}

bool KiCadApiNetlistSource::using_cli_fallback() const { return m_cli_fallback != nullptr; }

bool KiCadApiNetlistSource::can_reuse_cached_netlist(const SchematicContext& context) {
    // a missing cache has nothing to reuse
    if (!m_cache.has_value())
        return false;
    const CachedExport& cache = *m_cache;
    // a different project or variant needs a fresh export
    if (cache.project_name != context.project_name || cache.project_path != context.project_path || cache.variant != context.variant)
        return false;
    // a modified-state transition can mean a save, revert, or new unsaved edit
    if (cache.modified != context.modified)
        return false;
    // the project file affects sheet membership and text variables in both cache modes
    if (!cache.project_file.has_value())
        return false;
    std::error_code project_error;
    const auto project_time = std::filesystem::last_write_time(cache.project_file->path, project_error);
    if (project_error || project_time != cache.project_file->modified_time)
        return false;
    try {
        if (context.modified) {
            // an empty unsaved fingerprint cannot prove the cache current
            if (cache.dirty_fingerprints.empty())
                return false;
            // compare the unsaved sheet fingerprints against the exported state
            const auto current = m_session.modified_sheet_fingerprints();
            return current == cache.dirty_fingerprints;
        }
        // a saved-state cache without watched files cannot detect edits
        if (cache.files.empty())
            return false;
        // saved state revalidates every watched schematic file by modification time
        for (const CachedFileState& file : cache.files) {
            std::error_code error;
            const auto modified_time = std::filesystem::last_write_time(file.path, error);
            if (error || modified_time != file.modified_time)
                return false;
        }
        return true;
    }
    catch (const std::exception& error) {
        // a failed cache check falls back to exporting fresh content
        spdlog::debug("KiCad netlist cache check failed: {}", error.what());
        return false;
    }
}

void KiCadApiNetlistSource::store_cache(const SchematicContext& context) {
    CachedExport cache;
    cache.project_name = context.project_name;
    cache.project_path = context.project_path;
    cache.variant = context.variant;
    cache.modified = context.modified;
    // watch the project file for saved sheet membership or text variable changes
    const std::filesystem::path project_file_path = m_session.project_file();
    CachedFileState project_state;
    project_state.path = project_file_path;
    std::error_code project_error;
    project_state.modified_time = std::filesystem::last_write_time(project_file_path, project_error);
    if (project_error)
        throw std::runtime_error("KiCad project file cannot be watched: " + project_file_path.string());
    cache.project_file = std::move(project_state);
    if (context.modified) {
        // fingerprint only the dirty sheets so unchanged unsaved work reuses the export
        cache.dirty_fingerprints = m_session.modified_sheet_fingerprints();
        // an empty dirty set cannot prove a modified hierarchy current
        if (cache.dirty_fingerprints.empty())
            throw std::runtime_error("KiCad modified hierarchy produced no dirty sheet fingerprints");
    }
    else {
        // resolve every watched schematic file before installing a saved-state cache
        const std::vector<std::filesystem::path> files = m_session.schematic_files();
        for (const std::filesystem::path& path : files) {
            CachedFileState file;
            file.path = path;
            std::error_code error;
            file.modified_time = std::filesystem::last_write_time(path, error);
            // a missing or unreadable schematic file disables saved-state caching
            if (error)
                throw std::runtime_error("KiCad schematic file cannot be watched: " + path.string());
            cache.files.push_back(std::move(file));
        }
        // an empty file set cannot detect saved edits
        if (cache.files.empty())
            throw std::runtime_error("KiCad schematic hierarchy reported no watched files");
    }
    m_cache = std::move(cache);
}
