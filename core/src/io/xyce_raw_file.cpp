#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <complex>
#include <limits>
#include <memory>
#include <optional>
#include <regex>
#include <span>
#include <system_error>
#ifndef _WIN32
#include <unistd.h>
#endif
#include <utility>

#include <spdlog/spdlog.h>

#include "core/step_information.h"
#include "core/util.h"
#include "expression/expression.h"
#include "mapped_file.h"
#include "xyce_output_file.h"
#include "xyce_raw_file.h"

namespace
{
    struct BlockHeaderScanResult
    {
        std::string title;
        std::string plotname;
        bool is_complex = false;
        size_t data_offset = 0;
        bool is_ascii = false;
        size_t num_points = 0;
        bool points_inferred = false;
        std::vector<std::tuple<int, std::string, VariableType, std::variant<std::monostate, View<double>, View<std::complex<double>>>>> variables;
    };

    std::vector<std::string> split(const std::string& line) {
        // split by tab characters
        std::vector<std::string> parts;
        // init start
        size_t start = 0;
        // find first tab
        size_t tab = line.find('\t');
        while (tab != std::string::npos) {
            // append part
            parts.push_back(line.substr(start, tab - start));
            // update start
            start = tab + 1;
            // find next tab
            tab = line.find('\t', start);
        }
        // append last part
        parts.push_back(line.substr(start));
        // exit
        return parts;
    }

    std::optional<size_t> parse_count(const std::string& value) {
        // initialize the parsed count
        size_t count = 0;
        // parse the whole value without throwing
        const std::from_chars_result result = std::from_chars(value.data(), value.data() + value.size(), count);
        // reject a partial or failed conversion
        if (result.ec != std::errc() || result.ptr != value.data() + value.size())
            return std::nullopt;
        // return the parsed count
        return count;
    }

    std::optional<BlockHeaderScanResult> scan_block_header(const char* data, const size_t length, const size_t start_pos) {
        // initialize result
        BlockHeaderScanResult result;
        // headers
        std::unordered_map<std::string, std::string> headers;
        // initialize variables status
        bool in_variables = false;
        // initialize position
        size_t pos = start_pos;
        // initialize marker status
        bool found_marker = false;
        // process buffer
        while (pos < length) {
            // find next newline
            size_t newline = pos;
            while (newline < length && data[newline] != '\n') {
                // increment newline
                newline++;
            }
            if (newline >= length && pos == newline) {
                // break loop
                break;
            }
            // extract line
            std::string line(data + pos, newline - pos);
            // trim whitespace
            line = trim(line);
            // log information
            spdlog::debug(">> {}", line);
            // advance position
            pos = newline + 1;
            // check we are processing variables
            if (in_variables) {
                // check for end of variables
                if (line == "Binary:" || line == "Values:") {
                    // log transition
                    spdlog::debug(">> ...");
                    // record offset
                    result.data_offset = pos;
                    // record ascii status
                    result.is_ascii = (line == "Values:");
                    // update status
                    found_marker = true;
                    // break loop
                    break;
                }
                // split by tab characters
                if (std::vector<std::string> parts = split(line); parts.size() == 3) {
                    // parse index
                    int index = std::stoi(parts[0]);
                    // parse name
                    std::string name = parts[1];
                    // parse variable type
                    VariableType variable_type = classify_variable_type(parts[1], parts[2]);
                    // insert variable definition
                    result.variables.emplace_back(index, name, variable_type, std::monostate());
                }
                // continue loop
                continue;
            }
            if (line == "Variables:") {
                // update status
                in_variables = true;
                // continue loop
                continue;
            }
            // find colon
            if (size_t colon = line.find(':'); colon != std::string::npos) {
                // extract key
                std::string key = line.substr(0, colon);
                // extract value
                std::string value = line.substr(colon + 1);
                // trim key
                key = trim(key);
                // trim value
                value = trim(value);
                // insert to map
                headers[key] = value;
            }
        }
        if (!found_marker) {
            // empty result
            return std::nullopt;
        }
        // extract Title
        if (headers.contains("Title")) {
            // update result
            result.title = headers.at("Title");
        }
        // extract Plotname
        if (headers.contains("Plotname")) {
            // update result
            result.plotname = headers.at("Plotname");
        }
        // check header Flags
        if (headers.contains("Flags")) {
            // get flag string
            std::string flags = headers.at("Flags");
            // convert to lowercase
            std::ranges::transform(flags, flags.begin(), [](const unsigned char c) { return std::tolower(c); });
            if (flags.find("complex") != std::string::npos) {
                // update complex flag
                result.is_complex = true;
            }
        }
        // check No variables
        if (headers.contains("No. Variables")) {
            // parse count
            const std::optional<size_t> num_variables = parse_count(headers.at("No. Variables"));
            // reject a missing or malformed variable count
            if (!num_variables || result.variables.size() != *num_variables)
                return std::nullopt;
        }
        // find the points header
        const auto points_header = headers.find("No. Points");
        // use a declared count when it carries a value
        if (points_header != headers.end() && !points_header->second.empty()) {
            // parse count
            const std::optional<size_t> num_points = parse_count(points_header->second);
            // reject a malformed point count
            if (!num_points)
                return std::nullopt;
            // record count
            result.num_points = *num_points;
        }
        else {
            // ascii data cannot be measured from the file size
            if (result.is_ascii)
                return std::nullopt;
            // get the variable count the payload stores per point
            const size_t num_variables = result.variables.size();
            // compute the bytes one real or complex point occupies
            const size_t bytes_per_point = result.is_complex ? num_variables * sizeof(std::complex<double>) : num_variables * sizeof(double);
            // get the bytes available after the marker
            const size_t available_bytes = result.data_offset < length ? length - result.data_offset : 0;
            // reject a block without a complete point
            if (bytes_per_point == 0 || available_bytes < bytes_per_point)
                return std::nullopt;
            // infer the complete points from the remaining payload
            result.num_points = available_bytes / bytes_per_point;
            // mark the count as inferred so the scan stops after the payload
            result.points_inferred = true;
        }
        // return result
        return result;
    }

    std::vector<std::string> get_tokens(const std::string& line) {
        // initialize tokens
        std::vector<std::string> tokens;
        // initialize start
        size_t start = 0;
        while (start < line.size()) {
            while (start < line.size() && std::isspace(static_cast<unsigned char>(line[start]))) {
                // advance start
                start++;
            }
            if (start >= line.size()) {
                // break loop
                break;
            }
            // initialize end
            size_t end = start;
            while (end < line.size() && !std::isspace(static_cast<unsigned char>(line[end]))) {
                // advance end
                end++;
            }
            // add token
            tokens.push_back(line.substr(start, end - start));
            // update start
            start = end;
        }
        // return tokens
        return tokens;
    }

    bool parse_ascii_variables(const char* data, const size_t length, const size_t offset, std::vector<std::tuple<int, std::string, VariableType, std::variant<std::monostate, View<double>, View<std::complex<double>>>>>& variables, bool is_complex, const size_t num_points) {
        // number of variables
        const size_t num_variables = variables.size();
        // compute floats per point
        const size_t floats_per_point = is_complex ? num_variables * 2 : num_variables;
        // compute tokens per line
        const size_t tokens_per_line = 1 + floats_per_point;
        // initialize floats buffer
        std::vector<double> all_floats;
        // initialize expected index
        size_t expected_index = 0;
        // initialize position
        size_t pos = offset;
        while (pos < length) {
            // find next newline
            size_t newline = pos;
            while (newline < length && data[newline] != '\n') {
                // increment newline
                newline++;
            }
            if (newline >= length && pos == newline) {
                // break loop
                break;
            }
            // extract line
            std::string line(data + pos, newline - pos);
            // advance position
            pos = newline + 1;
            // trim line
            line = trim(line);
            // check empty
            if (line.empty()) {
                // skip empty
                continue;
            }
            // get tokens
            std::vector<std::string> tokens = get_tokens(line);
            if (tokens.size() != tokens_per_line) {
                // log information
                spdlog::warn("Invalid Xyce RAW file, expected {} tokens per line, got {} tokens => {}", tokens_per_line, tokens.size(), line);
                // error return
                return false;
            }
            try {
                // parse index
                const size_t index = static_cast<size_t>(std::stoull(tokens[0]));
                if (index != expected_index) {
                    // log information
                    spdlog::warn("Invalid Xyce RAW file, expected index {}, got {} => {}", expected_index, index, line);
                    // error return
                    return false;
                }
                for (size_t i = 1; i < tokens.size(); ++i) {
                    // append parsed double
                    all_floats.push_back(std::stod(tokens[i]));
                }
                // increment expected index
                expected_index++;
            }
            catch (...) {
                // log information
                spdlog::warn("Invalid Xyce RAW file, failed to parse line => {}", line);
                // error return
                return false;
            }
        }
        // compute actual points
        const size_t actual_points = all_floats.size() / floats_per_point;
        if (num_points > 0 && actual_points != num_points) {
            // error return
            return false;
        }
        // process variable definitions
        for (auto& variable : variables) {
            // get variable index
            const int idx = std::get<0>(variable);
            // the index names a slot in the flat point record, which is a count
            const size_t variable_index = static_cast<size_t>(idx);
            // check complex variables are expected
            if (is_complex) {
                // abscissa is always real
                if (idx == 0) {
                    // create abscissa data
                    std::vector<double> variable_data;
                    // reserve memory
                    variable_data.reserve(actual_points);
                    // loop expected points
                    for (size_t r = 0; r < actual_points; ++r) {
                        // append real part
                        variable_data.push_back(all_floats[r * floats_per_point + variable_index * 2]);
                    }
                    // add owning view
                    std::get<3>(variable) = View(std::move(variable_data));
                    // next
                    continue;
                }
                // create variable data
                std::vector<std::complex<double>> variable_data;
                // reserve memory
                variable_data.reserve(actual_points);
                // loop expected points
                for (size_t r = 0; r < actual_points; ++r) {
                    // get real part
                    double real_part = all_floats[r * floats_per_point + variable_index * 2];
                    // get imag part
                    double imag_part = all_floats[r * floats_per_point + variable_index * 2 + 1];
                    // append complex value
                    variable_data.emplace_back(real_part, imag_part);
                }
                // add owning view
                std::get<3>(variable) = View(std::move(variable_data));
                // next
                continue;
            }
            // create variable data for real
            std::vector<double> variable_data;
            // reserve memory
            variable_data.reserve(actual_points);
            // loop expected points
            for (size_t r = 0; r < actual_points; ++r) {
                // append value
                variable_data.push_back(all_floats[r * floats_per_point + variable_index]);
            }
            // add owning view
            std::get<3>(variable) = View(std::move(variable_data));
        }
        return true;
    }

    bool parse_binary_variables(const char* data, const size_t length, const size_t offset, std::vector<std::tuple<int, std::string, VariableType, std::variant<std::monostate, View<double>, View<std::complex<double>>>>>& variables, bool is_complex, const size_t num_points, const std::shared_ptr<MappedFile>& mapped_file) {
        // number of variables
        const size_t num_variables = variables.size();
        // build a strided view that reads its samples from the mapped file
        const auto make_view = [&mapped_file]<typename T>(const T* pointer, const size_t size, const size_t stride) {
            // byte offset of the view inside the file
            const auto source_offset = static_cast<size_t>(reinterpret_cast<const char*>(pointer) - mapped_file->data());
            // return the file backed view
            return View<T>(pointer, size, stride, nullptr, mapped_file, source_offset);
        };
        // check we need to read complex numbers from file
        if (is_complex) {
            // validate file length
            if (offset + num_points * num_variables * sizeof(std::complex<double>) > length)
                return false;
            // cast base pointer
            auto* base_ptr = reinterpret_cast<const std::complex<double>*>(data + offset);
            // loop variable definitions
            for (auto& variable : variables) {
                // parse variable index
                int idx = std::get<0>(variable);
                // parse variable name
                std::string name = std::get<1>(variable);
                // reject an index that cannot name a variable slot
                if (idx < 0 || static_cast<size_t>(idx) >= num_variables)
                    return false;
                // check this is the abscissa (always a real number)
                if (idx == 0) {
                    // cast pointer to double for real abscissa
                    auto ptr = reinterpret_cast<const double*>(base_ptr);
                    // create stride view
                    std::get<3>(variable) = make_view(ptr, num_points, 2 * num_variables);
                }
                else {
                    // cast pointer for complex variables
                    auto ptr = base_ptr + idx;
                    // create stride view
                    std::get<3>(variable) = make_view(ptr, num_points, num_variables);
                }
            }
            return true;
        }
        // validate file length
        if (offset + num_variables * num_points * sizeof(double) > length)
            return false;
        // cast base pointer
        auto* base_ptr = reinterpret_cast<const double*>(data + offset);
        // loop variable definitions
        for (auto& variable : variables) {
            // parse index
            int idx = std::get<0>(variable);
            // parse name
            std::string name = std::get<1>(variable);
            // reject an index that cannot name a variable slot
            if (idx < 0 || static_cast<size_t>(idx) >= num_variables)
                return false;
            // cast pointer
            auto ptr = base_ptr + idx;
            // create stride view
            std::get<3>(variable) = make_view(ptr, num_points, num_variables);
        }
        return true;
    }

    // tolerance for the log10 ratio variation between consecutive abscissa points
    constexpr double LOG_RATIO_TOLERANCE = 1e-9;
    // tolerance for how close the log10 ratio must match an integer step count
    constexpr double SWEEP_RESIDUAL_TOLERANCE = 1e-6;

    PlotType classify_plot_type(const std::string& plotname) {
        // copy the plotname and convert it to lowercase
        std::string name = plotname;
        std::ranges::transform(name, name.begin(), [](const unsigned char c) { return std::tolower(c); });
        // check for a DC operating point dump
        if (name.find("dc operating point") != std::string::npos) {
            // DC operating point
            return PlotType::DC_OPERATING_POINT;
        }
        // check for a transient analysis
        if (name.find("transient analysis") != std::string::npos) {
            // transient analysis
            return PlotType::TRANSIENT;
        }
        // check for a noise analysis
        if (name.find("noise analysis") != std::string::npos) {
            // noise analysis
            return PlotType::NOISE;
        }
        // check for an AC analysis
        if (name.find("ac analysis") != std::string::npos) {
            // AC analysis
            return PlotType::AC;
        }
        // check for a DC transfer characteristic
        if (name.find("dc transfer characteristic") != std::string::npos) {
            // DC sweep
            return PlotType::DC;
        }
        // unrecognized plot name
        return PlotType::UNKNOWN;
    }

    AbscissaScale detect_abscissa_scale(const std::span<const double> abscissa) {
        // logarithmic sweeps require at least three points
        if (abscissa.size() < 3) {
            // insufficient data
            return AbscissaScale::LINEAR;
        }
        // initialize the reference log10 ratio
        double reference_ratio = 0.0;
        // loop over consecutive abscissa pairs
        for (size_t i = 1; i < abscissa.size(); ++i) {
            // get previous value
            double previous = abscissa[i - 1];
            // get current value
            double current = abscissa[i];
            // logarithmic sweeps require strictly positive, increasing values
            if (previous <= 0.0 || current <= previous) {
                // invalid abscissa data
                return AbscissaScale::LINEAR;
            }
            // compute the log10 ratio
            double ratio = std::log10(current / previous);
            // record the reference ratio
            if (i == 1) {
                reference_ratio = ratio;
                continue;
            }
            // check the ratio is uniform across the sweep
            if (std::abs(ratio - reference_ratio) > LOG_RATIO_TOLERANCE) {
                // non-uniform spacing is not a logarithmic sweep
                return AbscissaScale::LINEAR;
            }
        }
        // compute the decade points per interval
        const long decade_steps = std::lround(1.0 / reference_ratio);
        // compute the octave points per interval
        const long octave_steps = std::lround(std::log10(2.0) / reference_ratio);
        // decade residual, degenerate step counts are ineligible
        const double decade_residual = decade_steps >= 2 ? std::abs(reference_ratio - 1.0 / static_cast<double>(decade_steps)) : std::numeric_limits<double>::max();
        // octave residual, degenerate step counts are ineligible
        const double octave_residual = octave_steps >= 2 ? std::abs(reference_ratio - std::log10(2.0) / static_cast<double>(octave_steps)) : std::numeric_limits<double>::max();
        // best candidate residual
        const double best_residual = std::min(decade_residual, octave_residual);
        // check the best candidate is close to an integer step count
        if (best_residual > SWEEP_RESIDUAL_TOLERANCE) {
            // neither a decade nor an octave sweep
            return AbscissaScale::LINEAR;
        }
        // return the winning candidate
        return decade_residual <= octave_residual ? AbscissaScale::DECADE : AbscissaScale::OCTAVE;
    }

    // temporary variable struct for accumulator
    struct TempVariable
    {
        bool is_complex;
        std::string name;
        std::variant<std::vector<View<double>>, std::vector<View<std::complex<double>>>> steps;
        VariableType variable_type;
    };
} // namespace

std::optional<std::shared_ptr<XyceOutputFile>> xyce_raw_file_parser(const std::filesystem::path& filename) {
    // check if file exists
    if (!std::filesystem::exists(filename))
        return {};
    // record start time
    auto start_time = std::chrono::steady_clock::now();
    // log information
    spdlog::info("Parsing Xyce RAW file: {}", filename.string());
    // map the payload without prefetching, because a raw file can exceed memory
    auto mapped_file = std::make_shared<MappedFile>(filename);
    if (!mapped_file->is_valid())
        return {};
    // get data pointer and length
    const auto data = mapped_file->data();
    const size_t length = mapped_file->size();
    if (!data || length == 0)
        return {};
    // initialize blocks list
    std::vector<BlockHeaderScanResult> blocks;
    // initialize step keys
    std::vector<std::string> step_keys;
    // initialize step values
    std::vector<std::vector<double>> step_values;
    // initialize scan position
    size_t pos = 0;
    // loop until no more blocks
    while (true) {
        // scan next block header
        auto block_result = scan_block_header(data, length, pos);
        if (!block_result)
            break;
        // assign data offset
        size_t data_offset = block_result->data_offset;
        // assign ascii status
        bool is_ascii = block_result->is_ascii;
        // number of variables in this block
        const size_t num_variables = block_result->variables.size();
        // check ascii file
        if (is_ascii) {
            // parse ascii values
            if (!parse_ascii_variables(data, length, data_offset, block_result->variables, block_result->is_complex, block_result->num_points))
                break;
            // ascii blocks are parsed from the remaining text section
            pos = length;
        }
        else {
            // parse binary file
            if (!parse_binary_variables(data, length, data_offset, block_result->variables, block_result->is_complex, block_result->num_points, mapped_file))
                break;
            // compute bytes per point
            const size_t bytes_per_point = block_result->is_complex ? num_variables * sizeof(std::complex<double>) : num_variables * sizeof(double);
            // an inferred count covers the complete payload, so the trailing partial point ends the scan
            pos = block_result->points_inferred ? length : data_offset + block_result->num_points * bytes_per_point;
        }
        // append parsed block
        blocks.push_back(std::move(*block_result));
        // process plotname
        if (!blocks.back().plotname.empty()) {
            // initialize regex
            std::regex pair_re(R"(name\s*=\s*(\S+)\s+value\s*=\s*([\d.eE+-]+))");
            // initialize name list
            std::vector<std::string> param_names;
            // initialize value list
            std::vector<double> param_values;
            // get regex iterators
            auto begin = std::sregex_iterator(blocks.back().plotname.begin(), blocks.back().plotname.end(), pair_re);
            // get end iterator
            auto end = std::sregex_iterator();
            // loop matches
            for (auto i = begin; i != end; ++i) {
                // get match
                const std::smatch& match = *i;
                // append parsed name
                param_names.push_back(match[1].str());
                // append parsed value
                param_values.push_back(std::stod(match[2].str()));
            }
            if (!param_names.empty()) {
                // assign step keys
                step_keys = std::move(param_names);
                // append step values
                step_values.push_back(std::move(param_values));
            }
        }
        if (pos >= length) {
            // stop loop
            break;
        }
    }
    // check we found blocks in file
    if (blocks.empty())
        return {};
    // get first block reference
    auto& first_block = blocks[0];
    // get step count
    const size_t step_count = blocks.size();
    // step related data
    std::vector<std::pair<size_t, size_t>> abscissa_indices;
    std::vector<std::pair<double, double>> abscissa_value_ranges;
    // reserve memory for steps
    abscissa_indices.reserve(step_count);
    abscissa_value_ranges.reserve(step_count);
    // classify the plot type from the first block plotname
    const PlotType plot_type = classify_plot_type(first_block.plotname);
    // assign scale
    AbscissaScale abscissa_scale = AbscissaScale::LINEAR;
    // logarithmic sweeps are restricted to AC, noise, and DC analyses
    if ((plot_type == PlotType::AC || plot_type == PlotType::NOISE || plot_type == PlotType::DC) && !first_block.variables.empty()) {
        // check the abscissa is a real view
        if (std::holds_alternative<View<double>>(std::get<3>(first_block.variables[0]))) {
            // get the abscissa view
            const auto& abscissa_view = std::get<View<double>>(std::get<3>(first_block.variables[0]));
            // cap the probe so a huge sweep never reads its whole payload at open
            constexpr size_t ABSCISSA_PROBE_POINTS = 1024;
            // bytes the scale probe may read
            constexpr size_t ABSCISSA_PROBE_BYTES = 4 * 1024 * 1024;
            // bytes one abscissa row occupies
            const size_t row_bytes = abscissa_view.stride() * sizeof(double);
            // samples the byte budget allows
            const size_t budget_samples = row_bytes > 0 ? std::max<size_t>(3, ABSCISSA_PROBE_BYTES / row_bytes) : 3;
            // samples the scale probe reads
            const size_t probe_count = std::min(abscissa_view.size(), std::min(ABSCISSA_PROBE_POINTS, budget_samples));
            // build a view over the probed prefix
            std::vector<View<double>> probe_steps;
            probe_steps.emplace_back(abscissa_view.data(), probe_count, abscissa_view.stride(), nullptr, abscissa_view.reader(), abscissa_view.source_offset());
            // materialize the probed prefix through the backing reader
            Expression<double> probe("abscissa", std::move(probe_steps), "");
            // detect the scale from the abscissa prefix
            abscissa_scale = detect_abscissa_scale(probe.data());
        }
    }
    // check first block number of points in expressions
    if (first_block.num_points > 0) {
        // get abscissa variable
        const auto& abscissa_view = std::get<View<double>>(std::get<3>(first_block.variables[0]));
        // get first & last values
        double first_val = abscissa_view[0];
        double last_val = abscissa_view[abscissa_view.size() - 1];
        // append first indices and range
        abscissa_indices.emplace_back(0, first_block.num_points);
        abscissa_value_ranges.emplace_back(first_val, last_val);
    }
    else {
        // append empty range
        abscissa_indices.emplace_back(0, 0);
        abscissa_value_ranges.emplace_back(0.0, 0.0);
    }
    // initialize temporary variables list
    std::vector<TempVariable> temp_variables;
    // allocate it
    temp_variables.reserve(first_block.variables.size());
    // loop first block variables
    for (auto& [idx, name, variable_type, view] : first_block.variables) {
        // check view type
        if (std::holds_alternative<View<double>>(view)) {
            // create vector
            std::vector<View<double>> steps;
            // allocate memory
            steps.reserve(step_count);
            // append first value
            steps.push_back(std::move(std::get<View<double>>(view)));
            // append variable
            temp_variables.emplace_back(false, name, std::move(steps), variable_type);
            // next
            continue;
        }
        // check view type
        if (std::holds_alternative<View<std::complex<double>>>(view)) {
            // create vector
            std::vector<View<std::complex<double>>> steps;
            // allocate memory
            steps.reserve(step_count);
            // append first value
            steps.push_back(std::move(std::get<View<std::complex<double>>>(view)));
            // append variable
            temp_variables.emplace_back(true, name, std::move(steps), variable_type);
        }
    }
    // initialize abscissa offset
    size_t abscissa_index_offset = first_block.num_points;
    // loop from second block
    for (size_t b = 1; b < blocks.size(); ++b) {
        // get block reference
        auto& block = blocks[b];
        // capture abscissa range before views are moved into the accumulator
        if (block.num_points > 0) {
            // get abscissa variable
            const auto& abscissa_view = std::get<View<double>>(std::get<3>(block.variables[0]));
            // get first & last values
            double first_val = abscissa_view[0];
            double last_val = abscissa_view[abscissa_view.size() - 1];
            // append first range
            abscissa_value_ranges.emplace_back(first_val, last_val);
        }
        else {
            // append empty range
            abscissa_value_ranges.emplace_back(0.0, 0.0);
        }
        // loop variables
        for (auto& [idx, name, variable_type, view] : block.variables) {
            // a negative index cannot name a variable, which the tuple type still allows
            if (idx < 0)
                return {};
            // the index names a slot in the first step, which is a count once the check has accepted it
            const size_t variable_index = static_cast<size_t>(idx);
            // validate variable index and metadata consistency across steps
            if (variable_index >= temp_variables.size() || temp_variables[variable_index].name != name || temp_variables[variable_index].variable_type != variable_type) {
                return {};
            }
            // variable at index
            auto& variable = temp_variables[variable_index];
            // check it is a complex variable
            if (variable.is_complex) {
                // append view to steps
                std::get<std::vector<View<std::complex<double>>>>(variable.steps).push_back(std::move(std::get<View<std::complex<double>>>(view)));
            }
            else {
                // append view to steps
                std::get<std::vector<View<double>>>(variable.steps).push_back(std::move(std::get<View<double>>(view)));
            }
        }
        // append index pair
        abscissa_indices.emplace_back(abscissa_index_offset, abscissa_index_offset + block.num_points);
        // advance offset
        abscissa_index_offset += block.num_points;
    }
    // create step information
    StepInformation step_information(std::move(step_keys), std::move(step_values), std::move(abscissa_value_ranges));
    // initialize expressions list
    std::vector<AnyExpression> expressions;
    // reserve memory
    expressions.reserve(temp_variables.size());
    // loop variables
    for (auto&& [idx, name, steps, variable_type] : temp_variables) {
        // extract the measurement unit for the variable
        auto unit = get_variable_unit(variable_type);
        // create expressions
        auto l = [&expressions, &name, &unit]<typename T0>(T0& s) {
            // actual parameter type
            using TX = std::decay_t<T0>;
            // double
            if constexpr (std::is_same_v<TX, std::vector<View<double>>>)
                expressions.emplace_back(Expression<double>(name, std::move(s), unit));
            // complex
            if constexpr (std::is_same_v<TX, std::vector<View<std::complex<double>>>>)
                expressions.emplace_back(Expression<std::complex<double>>(name, std::move(s), unit));
        };
        // process list
        std::visit(l, steps);
    }
    // create expression manager
    ExpressionManager expression_manager(expressions, abscissa_indices);
    // return file
    auto xyce_file = std::make_shared<XyceOutputFile>(filename, first_block.title, first_block.is_complex, std::move(step_information), plot_type, abscissa_scale, std::move(expression_manager), std::move(mapped_file));
    // log information
    spdlog::info("Successfully parsed Xyce RAW file: {}, variables: {}, elapsed time: {}ms", filename.string(), expressions.size(), std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start_time).count());
    // return file
    return xyce_file;
}
