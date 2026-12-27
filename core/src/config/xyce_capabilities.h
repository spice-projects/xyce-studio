#pragma once

#include <filesystem>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>

// outcome of asking a Xyce binary what it was built with
struct XyceCapabilities
{
    // the binary was built with MPI support and can be launched through an MPI launcher
    bool is_parallel;
    // the capability banner line the classification was taken from
    std::string capability_line;
};

// parse the capability banner of `Xyce -capabilities`; only the first non-blank line classifies the binary
[[nodiscard]] std::optional<XyceCapabilities> parse_xyce_capabilities(std::string_view banner);

// parse the slot count out of the job map an Open MPI launcher prints for `mpirun --display map`
[[nodiscard]] std::optional<unsigned> parse_launcher_slot_count(std::string_view job_map);

// ask the Xyce binary what it was built with
[[nodiscard]] std::optional<XyceCapabilities> probe_xyce_capabilities(const std::filesystem::path& xyce_executable, std::stop_token stop_token = {});

// ask an MPI launcher how many process slots it can offer, which can be far below the logical processor count
[[nodiscard]] std::optional<unsigned> probe_launcher_slot_count(const std::filesystem::path& mpi_launcher, const std::filesystem::path& xyce_executable, std::stop_token stop_token = {});

// ask an MPI launcher to identify itself
[[nodiscard]] std::optional<std::string> probe_launcher_version(const std::filesystem::path& mpi_launcher, std::stop_token stop_token = {});

// search PATH for an MPI launcher, preferring mpirun over its mpiexec alias
[[nodiscard]] std::string discover_mpi_launcher();

// resolve the process count a parallel run should default to, using the launcher slots when the launcher reported them
[[nodiscard]] unsigned default_process_count(std::optional<unsigned> available_slots);
