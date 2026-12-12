#include <cerrno>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "core/util.h"
#include "xyce_res_file.h"

namespace
{
    // the prn suffixes whose base name names the shared .res sidecar, longest first
    constexpr std::string_view PRN_SUFFIXES[] = {".fd.sens.prn", ".hb.fd.prn", ".hb.td.prn", ".hb_ic.prn", ".startup.prn", ".homotopy.prn", ".tradj.prn", ".noise.prn", ".sens.prn", ".es.prn", ".pce.prn", ".fd.prn", ".td.prn", ".prn"};

    // the footer every complete parameter sweep sidecar carries
    constexpr std::string_view RES_FOOTER = "End of Xyce(TM) Parameter Sweep";

    // parse one unsigned step index token
    bool parse_step_index(std::string_view token, size_t& value) {
        // reject empty tokens
        if (token.empty())
            return false;
        // parse the full token as an unsigned integer
        size_t parsed = 0;
        const std::from_chars_result result = std::from_chars(token.data(), token.data() + token.size(), parsed);
        // reject a malformed or trailing character
        if (result.ec != std::errc() || result.ptr != token.data() + token.size())
            return false;
        // update the output value
        value = parsed;
        // indicate successful parsing
        return true;
    }

    // parse one numeric token
    bool parse_number(std::string_view token, double& value) {
        // reject empty tokens
        if (token.empty())
            return false;
        // copy the token so strtod receives a terminated string
        const std::string text(token);
        // parse the number
        char* end = nullptr;
        errno = 0;
        const double parsed = std::strtod(text.c_str(), &end);
        // the token must be fully consumed without range errors
        if (end != text.c_str() + text.size() || errno == ERANGE)
            return false;
        // update the output value
        value = parsed;
        // indicate successful parsing
        return true;
    }

    // build the .res candidate the prn suffix names
    std::optional<std::filesystem::path> derived_res_path(const std::filesystem::path& prn_filename) {
        // the original file name and its lower case comparison form
        const std::string name = prn_filename.filename().string();
        const std::string lower_name = to_lower(name);
        // remove the longest known analysis suffix
        for (const std::string_view suffix : PRN_SUFFIXES) {
            // skip suffixes the name does not carry
            if (!lower_name.ends_with(suffix))
                continue;
            // the base name Xyce used for every output of the run
            const std::string base = name.substr(0, name.size() - suffix.size());
            // the sidecar path beside the prn
            return prn_filename.parent_path() / (base + ".res");
        }
        // an unknown prn name has no derivable sidecar
        return std::nullopt;
    }
} // namespace

std::optional<ParameterSweepInformation> xyce_res_file_parser(const std::filesystem::path& filename) {
    // check the file exists
    if (!std::filesystem::exists(filename))
        return {};
    // open the sidecar
    std::ifstream file(filename);
    // reject an unreadable file
    if (!file.is_open())
        return {};
    // the parsed step parameter names and rows
    ParameterSweepInformation information;
    // the reusable line buffer
    std::string line;
    // whether the STEP header was consumed
    bool header_found = false;
    // whether the sweep footer was consumed
    bool footer_found = false;
    // process the file line by line
    while (std::getline(file, line)) {
        // drop the carriage return left by Windows line endings
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        // trim the line before its markers are compared
        const std::string trimmed = trim(line);
        // skip blank lines
        if (trimmed.empty())
            continue;
        // consume the STEP header first
        if (!header_found) {
            // tokenize the header
            const std::vector<std::string_view> tokens = tokenize(trimmed);
            // the first token names the STEP table
            if (tokens.empty() || to_lower(tokens.front()) != "step")
                return {};
            // collect the step parameter names until a .RESULT expression starts
            for (size_t index = 1; index < tokens.size(); ++index) {
                // a brace starts an appended .RESULT expression column
                if (tokens[index].starts_with("{"))
                    break;
                // append the step parameter name
                information.keys.emplace_back(tokens[index]);
            }
            // a STEP table without parameters is malformed
            if (information.keys.empty())
                return {};
            // mark the header consumed
            header_found = true;
            // next line
            continue;
        }
        // the footer ends the table
        if (trimmed == RES_FOOTER) {
            // mark the footer consumed
            footer_found = true;
            // stop parsing
            break;
        }
        // any other Xyce footer means this is not a complete sweep sidecar
        if (trimmed.starts_with("End of Xyce(TM)"))
            return {};
        // tokenize the data row
        const std::vector<std::string_view> tokens = tokenize(trimmed);
        // the row needs the index and one value per step parameter
        if (tokens.size() < 1 + information.keys.size())
            return {};
        // parse the step index
        size_t step_index = 0;
        if (!parse_step_index(tokens.front(), step_index))
            return {};
        // the rows must be contiguous and start at zero
        if (step_index != information.values.size())
            return {};
        // parse one value per step parameter
        std::vector<double> values;
        values.reserve(information.keys.size());
        // consume the parameter values and ignore any trailing .RESULT values
        for (size_t index = 0; index < information.keys.size(); ++index) {
            // parse the next parameter value
            double value = 0.0;
            if (!parse_number(tokens[1 + index], value))
                return {};
            // append the value
            values.push_back(value);
        }
        // append the step row
        information.values.push_back(std::move(values));
    }
    // a complete sidecar carries the footer and at least one step
    if (!footer_found || information.values.empty())
        return {};
    // hand out the parsed sidecar
    return information;
}

std::optional<std::filesystem::path> xyce_res_file_path(const std::filesystem::path& prn_filename) {
    // derive the sidecar candidate from the prn suffix
    const std::optional<std::filesystem::path> candidate = derived_res_path(prn_filename);
    // an unknown suffix has no sidecar
    if (!candidate.has_value())
        return std::nullopt;
    // a missing candidate has no sidecar
    std::error_code error;
    if (!std::filesystem::is_regular_file(*candidate, error))
        return std::nullopt;
    // hand out the existing sidecar path
    return candidate;
}
