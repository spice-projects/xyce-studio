#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <spdlog/spdlog.h>

#include "core/util.h"
#include "xyce_output_file.h"
#include "xyce_print_table.h"
#include "xyce_prn_file.h"
#include "xyce_res_file.h"

namespace
{
    // format enumeration for PRN files
    enum class PrnFormat
    {
        STD,
        NOINDEX,
        GNUPLOT,
        SPLOT
    };

    // the relative tolerance a single-step progression must meet to serve as the abscissa
    constexpr double ABSCISSA_PROGRESSION_TOLERANCE = 1e-6;

    // return a format string from the PrnFormat enum
    std::string format_string(PrnFormat format) {
        // check for the NOINDEX format
        if (format == PrnFormat::NOINDEX)
            return "NOINDEX";
        // check for the GNUPLOT format
        if (format == PrnFormat::GNUPLOT)
            return "GNUPLOT";
        // check for the SPLOT format
        if (format == PrnFormat::SPLOT)
            return "SPLOT";
        // STD format
        return "STD";
    }

    // detect the plot type from the output file name
    PlotType detect_plot_type(const std::filesystem::path& filename) {
        // lowercase file name for the suffix comparisons
        const std::string name = to_lower(filename.filename().string());
        // frequency-domain output: AC, HB_FD and the HB frequency data
        if (name.find(".fd.prn") != std::string::npos || name.find(".fd.sens.prn") != std::string::npos)
            return PlotType::AC;
        // time-domain output: AC_IC, HB time data, startup, initial conditions and sensitivities
        if (name.find(".td.prn") != std::string::npos || name.find(".startup.prn") != std::string::npos || name.find(".hb_ic.prn") != std::string::npos || name.find(".homotopy.prn") != std::string::npos || name.find(".tradj.prn") != std::string::npos || name.find(".sens.prn") != std::string::npos)
            return PlotType::TRANSIENT;
        // noise analysis output
        if (name.find(".noise.prn") != std::string::npos)
            return PlotType::NOISE;
        // TRAN and DC share the plain .prn suffix and cannot be told apart from the file name alone
        if (name.find("tran") != std::string::npos)
            return PlotType::TRANSIENT;
        if (name.find("ac") != std::string::npos)
            return PlotType::AC;
        if (name.find("dc") != std::string::npos)
            return PlotType::DC;
        if (name.find("noise") != std::string::npos)
            return PlotType::NOISE;
        // unrecognized output
        return PlotType::UNKNOWN;
    }

    // one contiguous row range of a step
    struct StepBlock
    {
        // first row of the block
        size_t begin = 0;
        // one past the last row of the block
        size_t end = 0;
    };

    // one column that can serve as the abscissa
    struct AbscissaCandidate
    {
        // header column index
        size_t header_index = 0;
        // header order of the column
        size_t header_order = 0;
        // whether the block is strictly monotonic
        bool monotonic = false;
        // relative residual against the cleanest LIN/LOG progression
        double residual = std::numeric_limits<double>::max();
    };

    // trim a view without copying the line
    std::string_view trim_view(std::string_view value) {
        // remove leading whitespace
        while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front())))
            value.remove_prefix(1);
        // remove trailing whitespace
        while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back())))
            value.remove_suffix(1);
        // hand out the trimmed view
        return value;
    }

    // find a header column by its case-insensitive name
    std::optional<size_t> find_header_column(const std::vector<std::string>& column_names, std::string_view name) {
        // scan the header in order
        for (size_t index = 0; index < column_names.size(); ++index) {
            // return the first matching column
            if (to_lower(column_names[index]) == name)
                return index;
        }
        // no column carries the name
        return std::nullopt;
    }

    // find the first TIME or FREQ column the header carries
    std::optional<size_t> find_named_axis_column(const std::vector<std::string>& column_names) {
        // the named axes
        const std::optional<size_t> time_column = find_header_column(column_names, "time");
        const std::optional<size_t> frequency_column = find_header_column(column_names, "freq");
        // a frequency column the longer spelling names
        const std::optional<size_t> long_frequency_column = find_header_column(column_names, "frequency");
        // choose the earliest of the named axes so the header order decides
        std::optional<size_t> chosen;
        // consider the time column first
        if (time_column.has_value())
            chosen = time_column;
        // consider the short frequency spelling next
        if (frequency_column.has_value() && (!chosen.has_value() || *frequency_column < *chosen))
            chosen = frequency_column;
        // consider the long frequency spelling last
        if (long_frequency_column.has_value() && (!chosen.has_value() || *long_frequency_column < *chosen))
            chosen = long_frequency_column;
        // hand out the chosen axis
        return chosen;
    }

    // find the plain descriptor that reads a header column
    const PrintTableColumn* find_plain_column(const std::vector<PrintTableColumn>& columns, size_t header_index) {
        // scan the descriptors
        for (const PrintTableColumn& column : columns) {
            // a plain descriptor reads its own header column
            if (!column.is_complex_column && column.source_column == header_index)
                return &column;
        }
        // no descriptor reads the header column
        return nullptr;
    }

    // whether a column name belongs to the step metadata rather than the data
    bool is_step_metadata_column(std::string_view name) {
        // the lower case name
        const std::string lower = to_lower(name);
        // INDEX and STEPNUM address the step loop, not a signal
        return lower == "index" || lower == "stepnum";
    }

    // whether a column has at least two distinct values
    bool column_varies(std::span<const double> values) {
        // a single value cannot vary
        if (values.size() < 2)
            return false;
        // compare every value against the first
        for (size_t index = 1; index < values.size(); ++index) {
            // the first different value makes the column vary
            if (values[index] != values[0])
                return true;
        }
        // every value is identical
        return false;
    }

    // whether every value is finite
    bool all_finite(std::span<const double> values) {
        // scan the values
        for (const double value : values) {
            // reject a non-finite value
            if (!std::isfinite(value))
                return false;
        }
        // every value is finite
        return true;
    }

    // whether a column is strictly increasing or strictly decreasing
    bool strictly_monotonic(std::span<const double> values) {
        // a single value cannot be monotonic
        if (values.size() < 2)
            return false;
        // track both directions
        bool increasing = true;
        bool decreasing = true;
        // compare every pair
        for (size_t index = 1; index < values.size(); ++index) {
            // an equal or reversed pair rejects increasing
            if (!(values[index] > values[index - 1]))
                increasing = false;
            // an equal or reversed pair rejects decreasing
            if (!(values[index] < values[index - 1]))
                decreasing = false;
        }
        // either direction makes the column monotonic
        return increasing || decreasing;
    }

    // score a column against a uniform or geometric progression
    double progression_residual(std::span<const double> values) {
        // a single value has no progression
        if (values.size() < 2)
            return std::numeric_limits<double>::max();
        // the mean difference a linear sweep carries
        const double mean_difference = (values.back() - values.front()) / static_cast<double>(values.size() - 1);
        // start the linear residual at its worst
        double linear_residual = std::numeric_limits<double>::max();
        // a non-zero mean difference allows a linear comparison
        if (std::abs(mean_difference) > std::numeric_limits<double>::min()) {
            // start the residual at zero
            linear_residual = 0.0;
            // compare every difference against the mean
            for (size_t index = 1; index < values.size(); ++index) {
                // the normalized deviation from the mean difference
                const double residual = std::abs((values[index] - values[index - 1]) - mean_difference) / std::abs(mean_difference);
                // keep the largest deviation
                linear_residual = std::max(linear_residual, residual);
            }
        }
        // start the geometric residual at its worst
        double geometric_residual = std::numeric_limits<double>::max();
        // a positive range allows a logarithmic comparison
        if (values.front() > 0.0 && values.back() > 0.0) {
            // the mean ratio a logarithmic sweep carries
            const double mean_ratio = std::pow(values.back() / values.front(), 1.0 / static_cast<double>(values.size() - 1));
            // a positive mean ratio allows a comparison
            if (mean_ratio > 0.0) {
                // start the residual at zero
                geometric_residual = 0.0;
                // compare every ratio against the mean
                for (size_t index = 1; index < values.size(); ++index) {
                    // the normalized deviation from the mean ratio
                    const double residual = std::abs(values[index] / values[index - 1] - mean_ratio) / mean_ratio;
                    // keep the largest deviation
                    geometric_residual = std::max(geometric_residual, residual);
                }
            }
        }
        // the cleaner progression names the column
        return std::min(linear_residual, geometric_residual);
    }

    // whether one candidate beats another
    bool candidate_is_better(const AbscissaCandidate& lhs, const AbscissaCandidate& rhs) {
        // a monotonic column beats a non-monotonic one
        if (lhs.monotonic != rhs.monotonic)
            return lhs.monotonic;
        // the cleaner progression wins
        if (lhs.residual != rhs.residual)
            return lhs.residual < rhs.residual;
        // the earlier header column wins a tie
        return lhs.header_order < rhs.header_order;
    }

    // build the row blocks a boundary list names
    std::vector<StepBlock> blocks_from_boundaries(const std::vector<size_t>& boundaries, size_t row_count) {
        // the reconstructed blocks
        std::vector<StepBlock> blocks;
        // the start of the block being reconstructed
        size_t begin = 0;
        // consume every boundary in order
        for (const size_t boundary : boundaries) {
            // skip an empty or repeated boundary
            if (boundary <= begin || boundary >= row_count)
                continue;
            // append the completed block
            blocks.push_back(StepBlock{.begin = begin, .end = boundary});
            // start the next block at the boundary
            begin = boundary;
        }
        // append the trailing block
        if (begin < row_count)
            blocks.push_back(StepBlock{.begin = begin, .end = row_count});
        // hand out the blocks
        return blocks;
    }

    // keep the boundaries that fall between two rows
    std::vector<size_t> valid_boundaries(std::vector<size_t> boundaries, size_t row_count) {
        // the filtered boundaries
        std::vector<size_t> result;
        // scan the boundaries in order
        for (const size_t boundary : boundaries) {
            // skip an empty, out of range or repeated boundary
            if (boundary == 0 || boundary >= row_count || (!result.empty() && result.back() == boundary))
                continue;
            // keep the boundary
            result.push_back(boundary);
        }
        // hand out the filtered boundaries
        return result;
    }

    // build equal sized blocks for a step count
    std::vector<size_t> equal_split_boundaries(size_t row_count, size_t step_count) {
        // the boundaries between the blocks
        std::vector<size_t> boundaries;
        // a single block has no boundaries and a non-divisible count cannot split
        if (step_count < 2 || row_count % step_count != 0)
            return boundaries;
        // the rows every block holds
        const size_t block_length = row_count / step_count;
        // append the boundary before every block after the first
        for (size_t step = 1; step < step_count; ++step)
            boundaries.push_back(step * block_length);
        // hand out the boundaries
        return boundaries;
    }

    // build the boundaries where a STEPNUM column changes
    std::vector<size_t> change_boundaries(std::span<const double> values) {
        // the boundaries between the values
        std::vector<size_t> boundaries;
        // compare every value against its predecessor
        for (size_t index = 1; index < values.size(); ++index) {
            // a changed value starts a new step
            if (values[index] != values[index - 1])
                boundaries.push_back(index);
        }
        // hand out the boundaries
        return boundaries;
    }

    // build the boundaries where an Index column restarts at zero
    std::vector<size_t> index_restart_boundaries(std::span<const double> values) {
        // the boundaries between the restarting blocks
        std::vector<size_t> boundaries;
        // compare every value against its predecessor
        for (size_t index = 1; index < values.size(); ++index) {
            // a return to zero after a nonzero value starts a new step
            if (values[index] == 0.0 && values[index - 1] > 0.0)
                boundaries.push_back(index);
        }
        // hand out the boundaries
        return boundaries;
    }

    // build the boundaries where a named TIME/FREQ column restarts
    std::vector<size_t> axis_restart_boundaries(std::span<const double> values) {
        // the boundaries between the restarting blocks
        std::vector<size_t> boundaries;
        // compare every value against its predecessor
        for (size_t index = 1; index < values.size(); ++index) {
            // a decrease starts a new step
            if (values[index] < values[index - 1])
                boundaries.push_back(index);
        }
        // hand out the boundaries
        return boundaries;
    }

    // choose the best column that repeats across equal length step blocks
    std::optional<AbscissaCandidate> best_invariant_candidate(const std::vector<PrintTableColumn>& columns, const std::vector<StepBlock>& blocks, size_t row_count) {
        // the invariant test needs at least two blocks
        if (blocks.size() < 2)
            return std::nullopt;
        // the length of the first block
        const size_t block_length = blocks.front().end - blocks.front().begin;
        // a single row block cannot carry a varying column
        if (block_length < 2)
            return std::nullopt;
        // every block must have the same length for the offset comparison
        for (const StepBlock& block : blocks) {
            // reject an unequal block
            if (block.end - block.begin != block_length)
                return std::nullopt;
        }
        // the best candidate found so far
        std::optional<AbscissaCandidate> best;
        // scan the plain columns
        for (const PrintTableColumn& column : columns) {
            // skip complex, step metadata and misaligned columns
            if (column.is_complex_column || is_step_metadata_column(column.name) || column.values.size() != row_count)
                continue;
            // the first block decides variation and progression
            const std::span<const double> first_values(column.values.data() + blocks.front().begin, block_length);
            // skip a constant or non-finite column
            if (!column_varies(first_values) || !all_finite(first_values))
                continue;
            // check the same offset in every later block
            bool invariant = true;
            for (size_t block_index = 1; block_index < blocks.size() && invariant; ++block_index) {
                // the block being compared
                const StepBlock& block = blocks[block_index];
                // compare every row against the first block
                for (size_t offset = 0; offset < block_length; ++offset) {
                    // a changed value removes the invariant
                    if (column.values[block.begin + offset] != first_values[offset]) {
                        // stop comparing this column
                        invariant = false;
                        // exit the row loop
                        break;
                    }
                }
            }
            // skip a column that changes across the steps
            if (!invariant)
                continue;
            // score the candidate
            AbscissaCandidate candidate;
            candidate.header_index = column.source_column;
            candidate.header_order = column.source_column;
            candidate.monotonic = strictly_monotonic(first_values);
            candidate.residual = progression_residual(first_values);
            // keep the better candidate
            if (!best.has_value() || candidate_is_better(candidate, *best))
                best = candidate;
        }
        // hand out the best candidate
        return best;
    }

    // choose the best clean progression a single step carries
    std::optional<AbscissaCandidate> best_single_step_candidate(const std::vector<PrintTableColumn>& columns, const StepBlock& block, size_t row_count) {
        // the block needs at least two rows and a column can only carry a progression with two values
        if (block.end - block.begin < 2)
            return std::nullopt;
        // the best candidate found so far
        std::optional<AbscissaCandidate> best;
        // scan the plain columns
        for (const PrintTableColumn& column : columns) {
            // skip complex, step metadata and misaligned columns
            if (column.is_complex_column || is_step_metadata_column(column.name) || column.values.size() != row_count)
                continue;
            // the block values decide the progression
            const std::span<const double> values(column.values.data() + block.begin, block.end - block.begin);
            // skip a constant, non-finite or non-monotonic column
            if (!column_varies(values) || !all_finite(values) || !strictly_monotonic(values))
                continue;
            // score the candidate
            AbscissaCandidate candidate;
            candidate.header_index = column.source_column;
            candidate.header_order = column.source_column;
            candidate.monotonic = true;
            candidate.residual = progression_residual(values);
            // skip a column that is not a clean progression
            if (candidate.residual > ABSCISSA_PROGRESSION_TOLERANCE)
                continue;
            // keep the better candidate
            if (!best.has_value() || candidate_is_better(candidate, *best))
                best = candidate;
        }
        // hand out the best candidate
        return best;
    }

    // find the first varying data column, which is the legacy single-step axis
    std::optional<size_t> first_varying_data_column(const std::vector<PrintTableColumn>& columns, size_t row_count) {
        // scan the plain columns in header order
        for (const PrintTableColumn& column : columns) {
            // skip complex, step metadata and misaligned columns
            if (column.is_complex_column || is_step_metadata_column(column.name) || column.values.size() != row_count)
                continue;
            // a constant or non-finite column cannot serve as an axis
            if (!column_varies(column.values) || !all_finite(column.values))
                continue;
            // hand out the first usable column
            return column.source_column;
        }
        // no data column can serve as the axis
        return std::nullopt;
    }

    // find the repeating block boundaries a NOINDEX file without a sidecar carries
    std::vector<size_t> periodic_boundaries(const std::vector<PrintTableColumn>& columns, size_t row_count) {
        // try every possible block length in ascending order
        for (size_t period = 2; period <= row_count / 2; ++period) {
            // only a block length that divides the rows can repeat
            if (row_count % period != 0)
                continue;
            // the boundaries between the repeating blocks
            std::vector<size_t> boundaries;
            // append the boundary before every block after the first
            for (size_t block = 1; block < row_count / period; ++block)
                boundaries.push_back(block * period);
            // the blocks the period names
            const std::vector<StepBlock> blocks = blocks_from_boundaries(boundaries, row_count);
            // a monotonic invariant column makes the period a step boundary
            const std::optional<AbscissaCandidate> candidate = best_invariant_candidate(columns, blocks, row_count);
            // accept a period only when its sweep-like column is monotonic
            if (candidate.has_value() && candidate->monotonic)
                return boundaries;
        }
        // no repeating step boundary was found
        return {};
    }

    // load the name-derived .res sidecar only when the prn proves the run is stepped
    std::optional<ParameterSweepInformation> load_parameter_sweep(const std::filesystem::path& filename, const std::vector<std::vector<size_t>>& structural_boundaries, bool footer_parameter_sweep, bool footer_simulation) {
        // a simulation footer never belongs to a stepped run
        if (footer_simulation)
            return {};
        // a file whose name derives no sidecar has no usable metadata
        const std::optional<std::filesystem::path> path = xyce_res_file_path(filename);
        if (!path.has_value())
            return {};
        // parse the name-derived sidecar
        std::optional<ParameterSweepInformation> information = xyce_res_file_parser(*path);
        if (!information.has_value())
            return {};
        // the parameter-sweep footer proves the sidecar belongs to the file
        if (footer_parameter_sweep)
            return information;
        // a structural split that matches the sidecar count also proves the run is stepped
        for (const std::vector<size_t>& boundaries : structural_boundaries) {
            // a matching block count proves the sidecar belongs to the file
            if (boundaries.size() + 1 == information->values.size())
                return information;
        }
        // a footer-less single step cannot trust a sidecar to invent steps
        return {};
    }

    // build the generic step keys a file without a sidecar carries
    std::vector<std::string> generic_step_keys(size_t step_count) {
        // the keys to build
        std::vector<std::string> keys;
        // reserve one key per step
        keys.reserve(step_count);
        // append the ordinal of each step
        for (size_t step = 0; step < step_count; ++step)
            keys.push_back(step == 0 ? "step" : "step " + std::to_string(step + 1));
        // hand out the keys
        return keys;
    }
} // namespace

std::optional<std::shared_ptr<XyceOutputFile>> xyce_prn_file_parser(const std::filesystem::path& filename) {
    // check if file exists
    if (!std::filesystem::exists(filename))
        return {};
    // track timing
    auto start_time = std::chrono::steady_clock::now();
    // log information
    spdlog::info("Parsing PRN file: {}", filename.string());
    // open the file
    std::ifstream file(filename);
    if (!file.is_open())
        return {};
    // reused line and token buffers
    std::string line;
    std::vector<std::string_view> tokens;
    // find the header line (first non-blank line)
    bool any_line = false;
    bool header_found = false;
    // process lines to find the header
    while (std::getline(file, line)) {
        // drop the carriage return left by Windows line endings
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        // at least a line is present in the file
        any_line = true;
        // skip blank lines
        if (line.empty())
            continue;
        // the first non-blank line is considered the header
        header_found = true;
        // exit the loop after finding the header
        break;
    }
    // check we found the header line
    if (!header_found) {
        // log a warning if the header line is missing
        if (any_line)
            spdlog::warn("PRN file has no header: {}", filename.string());
        else
            spdlog::warn("PRN file is empty: {}", filename.string());
        // exit
        return {};
    }
    // tokenize header line
    print_table_tokenize_whitespace(line, tokens);
    // check if the header line is empty
    if (tokens.empty()) {
        // log information
        spdlog::warn("PRN header line is empty: {}", filename.string());
        // exit
        return {};
    }
    // store column names from header, excluding FORMAT= tokens
    std::vector<std::string> column_names;
    column_names.reserve(tokens.size());
    // capture the explicit format
    std::optional<PrnFormat> explicit_format;
    // process each token in the header line
    for (std::string_view token : tokens) {
        // lowercase token for comparison
        auto token_lowercase = to_lower(token);
        // check for a format token, it is not a column name
        if (token_lowercase.rfind("format=", 0) == 0) {
            // extract the format string after "FORMAT="
            std::string format_str = to_lower(token_lowercase.substr(7));
            // find format
            if (format_str == "noindex")
                explicit_format = PrnFormat::NOINDEX;
            else if (format_str == "gnuplot")
                explicit_format = PrnFormat::GNUPLOT;
            else if (format_str == "splot")
                explicit_format = PrnFormat::SPLOT;
            else if (format_str == "std")
                explicit_format = PrnFormat::STD;
            // next token
            continue;
        }
        // add the token to the list of column names
        column_names.emplace_back(token);
    }
    // check if any columns were found
    if (column_names.empty()) {
        // log information
        spdlog::warn("PRN header has no columns: {}", filename.string());
        // exit
        return {};
    }
    // log header information
    spdlog::debug(">> {}", line);
    spdlog::debug(">> ...");
    // locate the metadata and named-axis columns
    const std::optional<size_t> index_column = find_header_column(column_names, "index");
    const std::optional<size_t> stepnum_column = find_header_column(column_names, "stepnum");
    const std::optional<size_t> named_axis_column = find_named_axis_column(column_names);
    // the header carries an index column when its name is present
    const bool has_index = index_column.has_value();
    // column descriptors for every header column, complex pairs included
    std::vector<PrintTableColumn> columns = print_table_build_columns(column_names);
    // the rows every descriptor carries, appended together
    size_t row_count = 0;
    // blank-line boundaries the GNUPLOT and SPLOT formats carry
    std::vector<size_t> blank_boundaries;
    // whether a blank line separated data rows
    bool blank_boundary_seen = false;
    // whether the footer names a parameter sweep or a single simulation
    bool footer_parameter_sweep = false;
    bool footer_simulation = false;
    // reused per-row values buffer
    std::vector<double> row_values(column_names.size());
    // process data lines one by one, appending values directly into the column vectors
    while (std::getline(file, line)) {
        // drop the carriage return left by Windows line endings
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        // trim the line before its markers are compared
        const std::string_view trimmed = trim_view(line);
        // check for the single-dot STD footer
        if (trimmed == ".")
            break;
        // check for a footer
        if (trimmed == "End of Xyce(TM) Parameter Sweep") {
            // remember the stepped footer
            footer_parameter_sweep = true;
            // stop reading
            break;
        }
        if (trimmed == "End of Xyce(TM) Simulation") {
            // remember the single-run footer
            footer_simulation = true;
            // stop reading
            break;
        }
        // check for a blank line, which marks a step boundary in the GNUPLOT and SPLOT formats
        if (trimmed.empty()) {
            // a blank line after data separates the next block
            if (row_count > 0) {
                // remember that a blank line separated data rows
                blank_boundary_seen = true;
                // append the boundary unless the previous blank already named it
                if (blank_boundaries.empty() || blank_boundaries.back() != row_count)
                    blank_boundaries.push_back(row_count);
            }
            // next line
            continue;
        }
        // tokenize data line
        print_table_tokenize_whitespace(trimmed, tokens);
        // the line must be fully numeric and match the header column count
        if (tokens.size() != column_names.size())
            continue;
        // flag to validate all values are numeric
        bool all_numeric = true;
        // process tokens
        for (size_t t = 0; t < tokens.size(); ++t) {
            // parse each token as a number
            if (!print_table_parse_number(tokens[t], row_values[t])) {
                // invalid numeric value, skip the entire row
                all_numeric = false;
                // exit loop
                break;
            }
        }
        // skip the row if any value is non-numeric
        if (!all_numeric)
            continue;
        // process columns
        for (PrintTableColumn& column : columns) {
            // check column is complex
            if (column.is_complex_column) {
                // real and imaginary values
                column.complex_values.emplace_back(row_values[column.source_column], row_values[column.source_imag_column]);
                // next
                continue;
            }
            // real column value
            column.values.push_back(row_values[column.source_column]);
        }
        // count the accepted row
        ++row_count;
    }
    // handle the case where no data was found
    if (row_count == 0) {
        // log information
        spdlog::warn("PRN file contains no data: {}", filename.string());
        // exit
        return {};
    }
    // keep the blank boundaries that fall between rows
    blank_boundaries = valid_boundaries(std::move(blank_boundaries), row_count);
    // the structural boundary lists in their precedence order
    std::vector<std::vector<size_t>> structural_boundaries;
    // append a non-empty boundary list
    auto add_structural_boundaries = [&](std::vector<size_t> boundaries) {
        // filter the boundaries against the rows
        boundaries = valid_boundaries(std::move(boundaries), row_count);
        // skip a list that names no boundary
        if (!boundaries.empty())
            structural_boundaries.push_back(std::move(boundaries));
    };
    // the STEPNUM column is the exact step marker
    if (stepnum_column.has_value()) {
        // find the descriptor that reads the column
        if (const PrintTableColumn* column = find_plain_column(columns, *stepnum_column); column != nullptr)
            add_structural_boundaries(change_boundaries(column->values));
    }
    // the Index column restarts at zero for every step
    if (index_column.has_value()) {
        // find the descriptor that reads the column
        if (const PrintTableColumn* column = find_plain_column(columns, *index_column); column != nullptr)
            add_structural_boundaries(index_restart_boundaries(column->values));
    }
    // blank lines separate GNUPLOT and SPLOT blocks
    add_structural_boundaries(blank_boundaries);
    // named axes restart at the start of every step
    if (named_axis_column.has_value()) {
        // find the descriptor that reads the column
        if (const PrintTableColumn* column = find_plain_column(columns, *named_axis_column); column != nullptr)
            add_structural_boundaries(axis_restart_boundaries(column->values));
    }
    // load the optional sidecar that names the steps
    const std::optional<ParameterSweepInformation> parameter_sweep = load_parameter_sweep(filename, structural_boundaries, footer_parameter_sweep, footer_simulation);
    // the boundaries the file carries
    std::vector<size_t> boundaries;
    // whether the sidecar labels the steps
    bool use_res_labels = false;
    // prefer the sidecar step count when it matches a structural split
    if (parameter_sweep.has_value()) {
        // the step count the sidecar names
        const size_t target_step_count = parameter_sweep->values.size();
        // find the first structural split with the target count
        for (const std::vector<size_t>& candidate : structural_boundaries) {
            // a matching boundary count names the steps
            if (candidate.size() + 1 == target_step_count) {
                // keep the matching boundaries
                boundaries = candidate;
                // remember the sidecar labels apply
                use_res_labels = true;
                // stop scanning
                break;
            }
        }
        // a file without a structural split uses the sidecar count
        if (!use_res_labels && structural_boundaries.empty() && target_step_count > 0 && row_count % target_step_count == 0) {
            // split the rows evenly
            boundaries = equal_split_boundaries(row_count, target_step_count);
            // remember the sidecar labels apply
            use_res_labels = true;
        }
        // a structural split the sidecar disagrees with wins
        if (!use_res_labels && !structural_boundaries.empty())
            boundaries = structural_boundaries.front();
    }
    // a file without a sidecar uses its own markers
    else if (!structural_boundaries.empty()) {
        // keep the highest precedence split
        boundaries = structural_boundaries.front();
    }
    // a NOINDEX DC file repeats its sweep and needs the period to split
    else if (footer_parameter_sweep && !named_axis_column.has_value()) {
        // find the repeating block length
        boundaries = periodic_boundaries(columns, row_count);
    }
    // rebuild the blocks the boundaries name
    const std::vector<StepBlock> blocks = blocks_from_boundaries(boundaries, row_count);
    // a file without rows cannot become a dataset
    if (blocks.empty()) {
        // log information
        spdlog::warn("PRN file contains no steps: {}", filename.string());
        // exit
        return {};
    }
    // the number of steps the file carries
    const size_t step_count = blocks.size();
    // a sidecar count that disagrees with the final blocks only names labels
    if (use_res_labels && parameter_sweep->values.size() != step_count)
        use_res_labels = false;
    // the step keys and values the dataset carries
    std::vector<std::string> step_keys;
    std::vector<std::vector<double>> step_values;
    // a matched sidecar names and values every step
    if (use_res_labels) {
        // copy the sidecar labels
        step_keys = parameter_sweep->keys;
        step_values = parameter_sweep->values;
    }
    // a file without a matched sidecar uses ordinals
    else {
        // build the generic keys
        step_keys = generic_step_keys(step_count);
    }
    // the header column that serves as the abscissa
    std::optional<size_t> abscissa_column;
    // a named TIME or FREQ column is always the independent axis
    if (named_axis_column.has_value() && find_plain_column(columns, *named_axis_column) != nullptr)
        abscissa_column = named_axis_column;
    // a stepped DC file carries its sweep as a block-invariant column
    else if (step_count > 1) {
        // find the best invariant candidate
        const std::optional<AbscissaCandidate> candidate = best_invariant_candidate(columns, blocks, row_count);
        // keep the candidate's header column
        if (candidate.has_value())
            abscissa_column = candidate->header_index;
    }
    // a single-step file carries its sweep as a clean progression or its leading data column
    else {
        // find the best clean progression
        const std::optional<AbscissaCandidate> candidate = best_single_step_candidate(columns, blocks.front(), row_count);
        // keep the candidate's header column
        if (candidate.has_value())
            abscissa_column = candidate->header_index;
        // a non-uniform sweep keeps the legacy leading data column
        else if (const std::optional<size_t> legacy_column = first_varying_data_column(columns, row_count); legacy_column.has_value())
            abscissa_column = legacy_column;
    }
    // the Index column is the last real axis before a synthesized one
    if (!abscissa_column.has_value() && index_column.has_value() && find_plain_column(columns, *index_column) != nullptr)
        abscissa_column = index_column;
    // the abscissa name, unit and values
    std::string abscissa_name;
    std::string abscissa_unit;
    std::vector<double> abscissa_values;
    // extract the chosen column from the descriptors
    if (abscissa_column.has_value()) {
        // find the descriptor that reads the chosen column
        const auto it = std::find_if(columns.begin(), columns.end(), [&](const PrintTableColumn& column) { return !column.is_complex_column && column.source_column == *abscissa_column; });
        // a misaligned descriptor cannot be the axis
        if (it != columns.end() && it->values.size() == row_count) {
            // copy the axis identity
            abscissa_name = it->name;
            abscissa_unit = it->unit;
            // move the axis values
            abscissa_values = std::move(it->values);
            // remove the axis from the data columns
            columns.erase(it);
        }
    }
    // synthesize the per-step row index when no column can serve as the axis
    if (abscissa_values.empty()) {
        // name the synthesized axis
        abscissa_name = "Index";
        // reserve one value per row
        abscissa_values.reserve(row_count);
        // append the local row index of every block
        for (const StepBlock& block : blocks) {
            // append the ordinal of each row inside the block
            for (size_t offset = 0; block.begin + offset < block.end; ++offset)
                abscissa_values.push_back(static_cast<double>(offset));
        }
    }
    // a file without data expressions cannot become a chart
    if (columns.empty()) {
        // log information
        spdlog::warn("PRN file has no data columns: {}", filename.string());
        // exit
        return {};
    }
    // per-step slices and abscissa ranges
    std::vector<std::pair<size_t, size_t>> step_slices;
    std::vector<std::pair<double, double>> value_ranges;
    // reserve one entry per step
    step_slices.reserve(step_count);
    value_ranges.reserve(step_count);
    // build the per-step bookkeeping
    for (const StepBlock& block : blocks) {
        // append the row slice
        step_slices.emplace_back(block.begin, block.end);
        // start the range at the first value
        double step_min = abscissa_values[block.begin];
        double step_max = step_min;
        // scan the rest of the block
        for (size_t index = block.begin + 1; index < block.end; ++index) {
            // keep the smallest value
            step_min = std::min(step_min, abscissa_values[index]);
            // keep the largest value
            step_max = std::max(step_max, abscissa_values[index]);
        }
        // append the range
        value_ranges.emplace_back(step_min, step_max);
    }
    // detect the scale from the first block so a step restart does not hide a logarithmic axis
    std::span<const double> scale_values(abscissa_values);
    // the first block carries the scale
    const std::pair<size_t, size_t>& first_slice = step_slices.front();
    // restrict the probe to the first block
    scale_values = scale_values.subspan(first_slice.first, first_slice.second - first_slice.first);
    // detect the abscissa scale
    const AbscissaScale abscissa_scale = print_table_detect_abscissa_scale(scale_values);
    // determine the final format: the explicit token wins, otherwise the file characteristics decide
    const PrnFormat format = explicit_format.value_or(blank_boundary_seen ? PrnFormat::GNUPLOT : (has_index ? PrnFormat::STD : PrnFormat::NOINDEX));
    // file-level metadata
    std::unordered_map<std::string, std::string> metadata;
    metadata["format"] = format_string(format);
    metadata["has_index"] = has_index ? "true" : "false";
    // determine plot type from the output file name
    const PlotType plot_type = detect_plot_type(filename);
    // count the data variables for the completion log before the assembly moves them out
    const size_t variables_count = columns.size();
    // assemble the parsed table into the output file
    auto xyce_file = print_table_assemble_output(filename, filename.stem().string(), abscissa_name, abscissa_unit, abscissa_values, columns, step_slices, std::move(value_ranges), std::move(step_keys), abscissa_scale, plot_type, std::move(metadata), std::move(step_values));
    // log completion
    spdlog::info("Successfully parsed PRN file: {}, format: {}, variables: {}, steps: {}, elapsed time: {}ms", filename.string(), format_string(format), variables_count, xyce_file->step_information().length(), std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start_time).count());
    // use file
    return xyce_file;
}
