#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// the parameter values of one stepped run, read from the Xyce .res sidecar
struct ParameterSweepInformation
{
    // step parameter names in the order Xyce lists them
    std::vector<std::string> keys;
    // one row of parameter values per step
    std::vector<std::vector<double>> values;
};

// parse a .res sidecar, returning nullopt when the file is missing or malformed
[[nodiscard]] std::optional<ParameterSweepInformation> xyce_res_file_parser(const std::filesystem::path& filename);

// return the sibling .res path the prn name derives, when it exists
[[nodiscard]] std::optional<std::filesystem::path> xyce_res_file_path(const std::filesystem::path& prn_filename);
