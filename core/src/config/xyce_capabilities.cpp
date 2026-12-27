#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#if !defined(_WIN32)
#include <unistd.h>
#endif

#include <spdlog/spdlog.h>

#include "config/xyce_capabilities.h"
#include "core/executable_probe.h"
#include "core/util.h"

namespace
{
    // the flag a Xyce binary answers with its build capabilities
    constexpr std::string_view CAPABILITIES_FLAG = "-capabilities";

    // the prefix of the capability banner line a parallel build reports
    constexpr std::string_view PARALLEL_PREFIX = "parallel";

    // the Open MPI flag that prints the job map carrying the slot count, passed as two arguments
    constexpr std::string_view DISPLAY_MAP_FLAG = "--display";
    // the value paired with the display flag
    constexpr std::string_view DISPLAY_MAP_VALUE = "map";

    // the marker the job map uses to report the allocated slots
    constexpr std::string_view SLOTS_MARKER = "Total slots allocated ";

    // the launcher names searched on PATH, in preference order
    constexpr std::array<std::string_view, 2> LAUNCHER_NAMES{"mpirun", "mpiexec"};

    // search every PATH directory for an executable carrying the given name
    std::string search_path_for_executable(const std::string_view name) {
        // query the PATH environment variable
        const auto path_env = get_environment_variable("PATH");
        // nothing to search without PATH
        if (!path_env.has_value() || path_env->empty())
            return {};
#if defined(_WIN32)
        // Windows uses semicolon as path separator and the executable carries an .exe suffix
        constexpr char separator = ';';
        constexpr std::string_view suffix = ".exe";
#else
        // POSIX uses colon as path separator and the executable carries no suffix
        constexpr char separator = ':';
        constexpr std::string_view suffix = "";
#endif
        // iterate over each directory in PATH
        for (const auto directory : split_by(*path_env, separator)) {
            // skip an empty PATH entry, which names the current directory
            if (directory.empty())
                continue;
            // the candidate executable inside this directory
            const auto candidate = std::filesystem::path(directory) / (std::string(name) + std::string(suffix));
            // the filesystem lookup error channel
            std::error_code ec;
            // the candidate has to be a regular file
            if (!std::filesystem::is_regular_file(candidate, ec))
                continue;
            // clear the error before the executable check
            ec.clear();
#if defined(_WIN32)
            // a regular file is launchable on Windows
            return candidate.string();
#else
            // the candidate also needs the executable permission bit
            if (::access(candidate.c_str(), X_OK) == 0)
                return candidate.string();
#endif
        }
        // no PATH directory carried the name
        return {};
    }

    // return the first non-blank line of a capture, trimmed
    std::string first_non_blank_line(std::string_view text) {
        // the offset of the current line start
        size_t start = 0;
        // walk the lines until one carries text
        while (start < text.size()) {
            // the extent of the current line
            const auto line_end = text.find('\n', start);
            const auto extent = line_end == std::string_view::npos ? text.substr(start) : text.substr(start, line_end - start);
            // trim the carriage return a Windows program leaves at the end of the line
            auto candidate = trim(extent);
            // the first non-blank line is the banner line
            if (!candidate.empty())
                return candidate;
            // stop at the final line
            if (line_end == std::string_view::npos)
                break;
            // continue after the line break
            start = line_end + 1;
        }
        // no non-blank line was captured
        return {};
    }
} // namespace

std::optional<XyceCapabilities> parse_xyce_capabilities(std::string_view banner) {
    // the first non-blank capability line
    std::string capability_line = first_non_blank_line(banner);
    // a banner without a single non-blank line carries no classification
    if (capability_line.empty())
        return std::nullopt;
    // only the capability line classifies the binary, a run banner also contains the word parallel
    return XyceCapabilities{probe_text_first_line_starts_with(capability_line, PARALLEL_PREFIX), std::move(capability_line)};
}

std::optional<unsigned> parse_launcher_slot_count(std::string_view job_map) {
    // an empty job map carries no slot count
    if (job_map.empty())
        return std::nullopt;
    // search the capture for the slot count marker
    const auto marker = job_map.find(SLOTS_MARKER);
    // the launcher did not report a slot count
    if (marker == std::string_view::npos)
        return std::nullopt;
    // the offset of the digits that follow the marker
    const auto digits_start = marker + SLOTS_MARKER.size();
    // the offset of the first character that cannot be part of the number
    const auto digits_end = job_map.find_first_not_of("0123456789", digits_start);
    // the slot count occupies the rest of the capture when no delimiter follows it
    const auto digits = job_map.substr(digits_start, digits_end == std::string_view::npos ? std::string_view::npos : digits_end - digits_start);
    // the launcher reported a marker without a usable number
    if (digits.empty())
        return std::nullopt;
    // the parsed slot count
    unsigned slots = 0;
    // convert the digits, a value the platform cannot represent is rejected
    const auto converted = std::from_chars(digits.data(), digits.data() + digits.size(), slots);
    // reject a partial conversion and a value the unsigned type could not hold
    if (converted.ec != std::errc{} || converted.ptr != digits.data() + digits.size())
        return std::nullopt;
    return slots;
}

std::optional<XyceCapabilities> probe_xyce_capabilities(const std::filesystem::path& xyce_executable, const std::stop_token stop_token) {
    // nothing to probe without an executable
    if (xyce_executable.empty())
        return std::nullopt;
    // ask the binary what it was built with, it answers on standard output and exits immediately
    const auto probe = run_executable_probe(xyce_executable.string(), {std::string(CAPABILITIES_FLAG)}, {}, PROBE_TIMEOUT, stop_token);
    // a binary that could not run, timed out, or failed reports no capability
    if (!probe.exit_code.has_value() || *probe.exit_code != 0) {
        spdlog::debug("Xyce capability probe failed for {}", xyce_executable.string());
        return std::nullopt;
    }
    // classify the build from the reported banner
    auto capabilities = parse_xyce_capabilities(probe.standard_output);
    // report a parse failure the same way the caller reports an unknown binary
    if (!capabilities.has_value()) {
        spdlog::debug("Xyce capability probe returned no banner for {}", xyce_executable.string());
        return std::nullopt;
    }
    spdlog::debug("Xyce capability probe for {} reported: {}", xyce_executable.string(), capabilities->capability_line);
    return capabilities;
}

std::optional<unsigned> probe_launcher_slot_count(const std::filesystem::path& mpi_launcher, const std::filesystem::path& xyce_executable, const std::stop_token stop_token) {
    // nothing to probe without a launcher
    if (mpi_launcher.empty())
        return std::nullopt;
    // probe the job map with a single-rank run, since a launcher that rejects the flag still prints its map
    const auto probe = run_executable_probe(mpi_launcher.string(), {std::string(DISPLAY_MAP_FLAG), std::string(DISPLAY_MAP_VALUE), "-np", "1", xyce_executable.string(), std::string(CAPABILITIES_FLAG)}, {}, PROBE_TIMEOUT, stop_token);
    // the launcher printed its job map on standard error
    const auto from_stderr = parse_launcher_slot_count(probe.standard_error);
    // prefer the stderr capture, falling back to stdout for launchers that print the map there
    if (from_stderr.has_value())
        return from_stderr;
    return parse_launcher_slot_count(probe.standard_output);
}

std::optional<std::string> probe_launcher_version(const std::filesystem::path& mpi_launcher, const std::stop_token stop_token) {
    // nothing to probe without a launcher
    if (mpi_launcher.empty())
        return std::nullopt;
    // ask the launcher to identify itself
    const auto probe = run_executable_probe(mpi_launcher.string(), {"--version"}, {}, PROBE_TIMEOUT, stop_token);
    // a launcher that could not run, timed out, or failed reports no version
    if (!probe.exit_code.has_value() || *probe.exit_code != 0)
        return std::nullopt;
    // the launcher identifies itself on standard output, some print the banner on standard error
    const auto banner = probe.standard_output.empty() ? probe.standard_error : probe.standard_output;
    // extract the first non-blank line as the launcher name and version
    auto line = first_non_blank_line(banner);
    // nothing was captured at all
    if (line.empty())
        return std::nullopt;
    return line;
}

std::string discover_mpi_launcher() {
    // try each known launcher name in preference order, mpirun is the documented spelling and mpiexec its Open MPI alias
    for (const auto name : LAUNCHER_NAMES) {
        // search PATH for this launcher
        const auto found = search_path_for_executable(name);
        // keep looking when this name is not installed
        if (found.empty())
            continue;
        spdlog::debug("Found MPI launcher {} on PATH: {}", name, found);
        return found;
    }
    spdlog::debug("MPI launcher not found via discovery");
    return {};
}

unsigned default_process_count(const std::optional<unsigned> available_slots) {
    // a launcher that reported its slots sets the default to what it can run
    if (available_slots.has_value())
        return *available_slots;
    // fall back to the logical processor count when the launcher reported no slots
    const unsigned logical = std::thread::hardware_concurrency();
    // a run needs at least two processes to be parallel
    return std::max(2u, logical == 0 ? 2u : logical);
}
