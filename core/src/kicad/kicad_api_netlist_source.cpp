#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <system_error>
#include <tuple>
#include <utility>

#if defined(_WIN32)
#include <windows.h>
#else
#include <unistd.h>
#endif

#include <spdlog/spdlog.h>

#include "common/types/jobs.pb.h"
#include "kicad_api_netlist_source.h"
#include "kicad_session.h"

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
        // read the live context for the job status log
        const SchematicContext& context = m_session.context();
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
