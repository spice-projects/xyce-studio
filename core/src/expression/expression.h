#pragma once

#include <algorithm>
#include <chrono>
#include <complex>
#include <cstddef>
#include <cstring>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include <spdlog/spdlog.h>

#include "core/view.h"

class ExpressionBatch;

template <typename T>
class Expression
{
public:
    Expression() = delete;

    Expression(const Expression&) = delete;

    Expression(Expression&&) noexcept = default;

    Expression(std::string name, std::vector<View<T>>&& steps, std::string unit, std::string source = "", std::vector<std::unordered_map<std::string, std::string>> metadata = {}) :
        m_name(std::move(name)), m_steps(std::move(steps)), m_unit(std::move(unit)), m_source(std::move(source)), m_metadata(std::move(metadata)) {}

    Expression(std::string name, std::vector<T>&& data, std::vector<std::span<const T>>&& steps, std::string unit, std::string source = "", std::vector<std::unordered_map<std::string, std::string>> metadata = {}) :
        m_name(std::move(name)), m_steps(std::move(steps)), m_unit(std::move(unit)), m_source(std::move(source)), m_cached_data(std::move(data)), m_metadata(std::move(metadata)) {}

    Expression(std::string name, std::vector<T>&& data, const std::vector<std::pair<size_t, size_t>>& step_slices, std::string unit, std::string source = "", std::vector<std::unordered_map<std::string, std::string>> metadata = {}) :
        m_name(std::move(name)), m_unit(std::move(unit)), m_source(std::move(source)), m_cached_data(std::move(data)), m_metadata(std::move(metadata)) {
        // steps
        std::vector<std::span<const T>> steps;
        // reserve space for steps
        steps.reserve(step_slices.size());
        // data pointer
        auto ptr = std::get<std::vector<T>>(m_cached_data).data();
        // populate steps from slices
        for (const auto& [start, end] : step_slices)
            steps.emplace_back(ptr + start, end - start);
        // assign steps
        m_steps = std::move(steps);
    }

    Expression(std::string name, View<T>&& view, const std::vector<std::pair<size_t, size_t>>& step_slices, std::string unit, std::string source = "", std::vector<std::unordered_map<std::string, std::string>> metadata = {}) :
        m_name(std::move(name)), m_unit(std::move(unit)), m_source(std::move(source)), m_metadata(std::move(metadata)) {
        // check view does not own data
        if (view.m_data.empty()) {
            // data vector
            std::vector<T> data;
            // reserve space for data
            data.reserve(view.size());
            // copy data from view to internal vector
            for (auto it = view.begin(); it != view.end(); ++it)
                data.push_back(*it);
            // move data
            m_cached_data = std::move(data);
        }
        else {
            // move data from view to internal vector
            m_cached_data = std::move(view.m_data);
        }
        // steps
        std::vector<std::span<const T>> steps;
        // reserve space for steps
        steps.reserve(step_slices.size());
        // data pointer
        auto ptr = std::get<std::vector<T>>(m_cached_data).data();
        // populate steps from slices
        for (const auto& [start, end] : step_slices)
            steps.emplace_back(ptr + start, end - start);
        // assign steps
        m_steps = std::move(steps);
    }

    ~Expression() = default;

    Expression& operator=(const Expression&) = delete;

    Expression& operator=(Expression&&) noexcept = default;

    [[nodiscard]] const std::string& name() const { return m_name; }

    [[nodiscard]] const std::string& unit() const { return m_unit; }

    [[nodiscard]] const std::string& source() const { return m_source; }

    [[nodiscard]] const std::vector<std::unordered_map<std::string, std::string>>& metadata() const { return m_metadata; }

    [[nodiscard]] size_t step_count() const {
        return std::visit([](auto&& v) { return v.size(); }, m_steps);
    }

    const std::span<const T>& step_data(size_t step_index) {
        // check data has been initialized for this expression
        if (std::holds_alternative<std::monostate>(m_cached_data)) {
            // initialize expression
            initialize_expression_data();
        }
        // at this point only span is available
        const auto& steps = std::get<std::vector<std::span<const T>>>(m_steps);
        // return step at index
        return steps.at(step_index);
    }

    std::span<const T> data() {
        // check data has been initialized for this expression
        if (std::holds_alternative<std::monostate>(m_cached_data)) {
            // initialize expression
            initialize_expression_data();
        }
        // return data (create a span over the whole vector)
        return std::span<const T>(std::get<std::vector<T>>(m_cached_data));
    }

    [[nodiscard]] std::vector<std::pair<size_t, size_t>> step_indices() const {
        // result
        std::vector<std::pair<size_t, size_t>> result;
        // lambda
        auto l = [&result](auto& steps) -> void {
            // reserve capacity
            result.reserve(steps.size());
            // offset
            size_t offset = 0;
            // loop steps
            for (auto& step : steps) {
                // end index for step
                size_t end = offset + step.size();
                // append slice
                result.emplace_back(offset, end);
                // update offset
                offset = end;
            }
        };
        // compute step slices
        std::visit(l, m_steps);
        // return slices
        return result;
    }

    void transform(const std::function<T(T)>& f) {
        // check data has been initialized for this expression
        if (std::holds_alternative<std::monostate>(m_cached_data)) {
            // initialize expression
            initialize_expression_data();
        }
        // at this moment vector contains data
        auto& data = std::get<std::vector<T>>(m_cached_data);
        // transform data in-place
        std::ranges::transform(data, data.begin(), f);
    }

private:
    friend class ExpressionBatch;

    std::string m_name;
    std::variant<std::vector<View<T>>, std::vector<std::span<const T>>> m_steps;
    std::string m_unit;
    std::string m_source;
    std::variant<std::monostate, std::vector<T>> m_cached_data;
    std::vector<std::unordered_map<std::string, std::string>> m_metadata;

    void initialize_expression_data() {
        // record start time
        auto start = std::chrono::steady_clock::now();
        // steps
        const auto& steps = std::get<std::vector<View<T>>>(m_steps);
        // total vector size & step count
        size_t total_size = 0;
        size_t step_count = steps.size();
        // loop steps
        for (const auto& step : steps) {
            // accumulate size
            total_size += step.size();
        }
        // create data & step vectors
        std::vector<T> concatenated;
        std::vector<std::span<const T>> spans;
        // samples actually appended for every step
        std::vector<size_t> appended_sizes;
        // allocate vectors
        concatenated.reserve(total_size);
        // reserve one appended size per step
        appended_sizes.reserve(steps.size());
        // scratch buffer for blocked extraction of strided steps
        std::vector<T> block;
        // loop steps
        for (const View<T>& step : steps) {
            // data pointer and layout
            const T* base = step.data();
            const size_t stride = step.stride();
            const size_t count = step.size();
            // empty steps have no elements
            if (count == 0) {
                // record the empty step
                appended_sizes.push_back(0);
                // next step
                continue;
            }
            // a zero stride cannot advance between samples
            if (stride == 0) {
                // record the unusable step
                appended_sizes.push_back(0);
                // next step
                continue;
            }
            // file backed steps read sequentially so the mapping never faults per sample
            if (step.reader() != nullptr) {
                // samples appended from this step
                size_t appended = 0;
                // bytes one sample row occupies
                const size_t row_bytes = stride * sizeof(T);
                // bytes one read covers
                constexpr size_t READ_BYTES = 4 * 1024 * 1024;
                // samples one read covers
                const size_t samples_per_read = std::max<size_t>(1, READ_BYTES / row_bytes);
                // scratch buffer for the contiguous read
                std::vector<std::byte> buffer(samples_per_read * row_bytes);
                // read the step in sample batches
                for (size_t first_sample = 0; first_sample < count; first_sample += samples_per_read) {
                    // samples this batch carries
                    const size_t samples = std::min(samples_per_read, count - first_sample);
                    // bytes up to the last sample of this batch
                    const size_t length = (samples - 1) * row_bytes + sizeof(T);
                    // read the batch from the backing store
                    const size_t read_bytes = step.reader()->read(std::span<std::byte>(buffer.data(), length), step.source_offset() + first_sample * row_bytes);
                    // stop on a truncated read
                    if (read_bytes < length)
                        break;
                    // append every sample of the batch
                    for (size_t index = 0; index < samples; ++index) {
                        // sample value copied out of the read buffer
                        T value;
                        std::memcpy(&value, buffer.data() + index * row_bytes, sizeof(T));
                        concatenated.emplace_back(value);
                        // account for the appended sample
                        appended++;
                    }
                }
                // record the samples this step contributed
                appended_sizes.push_back(appended);
                // next step
                continue;
            }
            // contiguous steps are copied directly
            if (stride == 1) {
                // append step data to buffer
                concatenated.insert(concatenated.end(), base, base + count);
                // record the appended step
                appended_sizes.push_back(count);
                // next step
                continue;
            }
            // tile size in elements
            constexpr size_t BLOCK = 8192;
            // large strides never share a tile, copy directly instead
            if (stride >= BLOCK) {
                // loop step data, append it to buffer
                for (size_t j = 0; j < count; ++j)
                    concatenated.emplace_back(base[j * stride]);
                // record the appended step
                appended_sizes.push_back(count);
                // next step
                continue;
            }
            // allocate the scratch buffer on first use
            if (block.empty())
                block.resize(BLOCK);
            // clamp the span to the last valid element so the final block never reads past the mapping (issue #219)
            const size_t span = (count - 1) * stride + 1;
            // copy each contiguous tile into the scratch buffer, then pull the strided column out of it
            for (size_t offset = 0; offset < span; offset += BLOCK) {
                // tile length
                const size_t length = std::min(BLOCK, span - offset);
                // copy the contiguous tile into the scratch buffer
                std::copy_n(base + offset, length, block.data());
                // first and last step element indexes inside this tile
                const size_t j_first = (offset + stride - 1) / stride;
                const size_t j_last = (offset + length + stride - 1) / stride;
                // append the step elements extracted from the tile
                for (size_t j = j_first; j < j_last; ++j)
                    concatenated.emplace_back(block[j * stride - offset]);
            }
            // record the appended step
            appended_sizes.push_back(count);
        }
        // data pointer and offset
        const T* pointer = concatenated.data();
        size_t offset = 0;
        // allocate spans
        spans.reserve(appended_sizes.size());
        // loop the appended sizes
        for (const size_t length : appended_sizes) {
            // point the span at the cached samples
            spans.emplace_back(pointer + offset, length);
            // move offset
            offset += length;
        }
        // update cache field (at the end of the processing since this moves the data into the field)
        m_cached_data = std::move(concatenated);
        // update steps with views on the contiguous memory data
        m_steps = std::move(spans);
        // log information
        spdlog::debug("Expression data for '{}' initialized with {} points across {} steps, elapsed time: {} ms", m_name, total_size, step_count, std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
    }
};

// batches file backed columns over a shared row layout into one sequential read
class ExpressionBatch
{
public:
    // add an expression to the batch, materializing it alone when it cannot share a read
    template <typename T>
    void add(Expression<T>& expression) {
        // an expression that already holds data needs no read
        if (!std::holds_alternative<std::monostate>(expression.m_cached_data))
            return;
        // only a single step can share one row read
        const auto& views = std::get<std::vector<View<T>>>(expression.m_steps);
        // an expression without a file backed step materializes on its own
        if (views.size() != 1 || views.front().reader() == nullptr) {
            expression.initialize_expression_data();
            return;
        }
        // the step this expression materializes
        const View<T>& view = views.front();
        // one column target for the batch
        Column column;
        column.reader = view.reader();
        column.count = view.size();
        column.row_bytes = view.stride() * sizeof(T);
        column.source_offset = view.source_offset();
        column.element_bytes = sizeof(T);
        column.expression = &expression;
        // keep the column for the shared read
        m_columns.push_back(std::move(column));
    }

    // materialize every collected column, reading each shared row once
    void materialize() {
        // the column materializer shared by the fallback paths
        const auto materialize_individual = [](Column& column) {
            // materialize the expression on its own
            std::visit([](auto* expression) { expression->initialize_expression_data(); }, column.expression);
        };
        // order the columns so every group starts at its lowest file offset
        std::ranges::sort(m_columns, [](const Column& lhs, const Column& rhs) {
            // group the columns of one backing store together
            if (lhs.reader.get() != rhs.reader.get())
                return std::less<const DataReader*>{}(lhs.reader.get(), rhs.reader.get());
            // group the columns sharing a sample count
            if (lhs.count != rhs.count)
                return lhs.count < rhs.count;
            // group the columns sharing a row layout
            if (lhs.row_bytes != rhs.row_bytes)
                return lhs.row_bytes < rhs.row_bytes;
            // seed every group from its lowest column offset
            return lhs.source_offset < rhs.source_offset;
        });
        // one shared sequential read group
        struct Group
        {
            std::shared_ptr<const DataReader> reader;
            std::size_t count = 0;
            std::size_t row_bytes = 0;
            std::size_t row_offset = 0;
            std::size_t max_column_end = 0;
            std::vector<std::size_t> members;
        };
        // groups collected from the ordered columns
        std::vector<Group> groups;
        // loop the ordered columns
        for (std::size_t index = 0; index < m_columns.size(); ++index) {
            // the column this iteration adds
            const Column& column = m_columns[index];
            // a changed layout or a distant offset starts a new group
            if (groups.empty() || groups.back().reader.get() != column.reader.get() || groups.back().count != column.count || groups.back().row_bytes != column.row_bytes || column.source_offset - groups.back().row_offset >= groups.back().row_bytes) {
                // the group that starts with this column
                Group group;
                group.reader = column.reader;
                group.count = column.count;
                group.row_bytes = column.row_bytes;
                group.row_offset = column.source_offset;
                groups.push_back(std::move(group));
            }
            // byte offset of the column inside the row
            std::size_t column_offset = column.source_offset - groups.back().row_offset;
            // a column crossing the row boundary cannot share the row read
            if (!groups.back().members.empty() && column_offset + column.element_bytes > groups.back().row_bytes) {
                // the group that starts with this column
                Group group;
                group.reader = column.reader;
                group.count = column.count;
                group.row_bytes = column.row_bytes;
                group.row_offset = column.source_offset;
                groups.push_back(std::move(group));
                // the new group starts at this column
                column_offset = 0;
            }
            // byte offset of the column end inside the row
            const std::size_t column_end = column_offset + column.element_bytes;
            // widen the row span to the column end
            groups.back().max_column_end = std::max(groups.back().max_column_end, column_end);
            // keep the column in the group
            groups.back().members.push_back(index);
        }
        // materialize every group with one sequential read
        for (Group& group : groups) {
            // a single column has nothing to share
            if (group.members.size() == 1) {
                // materialize the single column on its own
                materialize_individual(m_columns[group.members.front()]);
                continue;
            }
            // bytes one read covers
            constexpr std::size_t READ_BYTES = 4 * 1024 * 1024;
            // samples one read covers
            const std::size_t samples_per_read = std::max<std::size_t>(1, READ_BYTES / group.row_bytes);
            // scratch buffer for the contiguous read
            std::vector<std::byte> buffer(samples_per_read * group.row_bytes);
            // one materialized column per member
            std::vector<std::variant<std::vector<double>, std::vector<std::complex<double>>>> outputs;
            // allocate every member column
            outputs.reserve(group.members.size());
            // loop the member columns
            for (const std::size_t member : group.members) {
                // the column this output belongs to
                const Column& column = m_columns[member];
                // a real column holds doubles
                if (std::holds_alternative<Expression<double>*>(column.expression))
                    outputs.emplace_back(std::vector<double>(group.count));
                // a complex column holds complex numbers
                else
                    outputs.emplace_back(std::vector<std::complex<double>>(group.count));
            }
            // whether every sample was read
            bool complete = true;
            // read the rows in sample batches
            for (std::size_t first_sample = 0; first_sample < group.count; first_sample += samples_per_read) {
                // samples this batch carries
                const std::size_t samples = std::min(samples_per_read, group.count - first_sample);
                // bytes up to the widest column end of the last sample
                const std::size_t length = (samples - 1) * group.row_bytes + group.max_column_end;
                // read the batch from the backing store
                const std::size_t read_bytes = group.reader->read(std::span<std::byte>(buffer.data(), length), group.row_offset + first_sample * group.row_bytes);
                // stop on a truncated read
                if (read_bytes < length) {
                    // the group falls back to individual reads
                    complete = false;
                    break;
                }
                // fill every member column from the batch
                for (std::size_t member = 0; member < group.members.size(); ++member) {
                    // the column this output belongs to
                    const Column& column = m_columns[group.members[member]];
                    // byte offset of the column inside a row
                    const std::size_t column_offset = column.source_offset - group.row_offset;
                    // a real column copies doubles
                    if (std::holds_alternative<Expression<double>*>(column.expression)) {
                        // the real column under construction
                        auto& values = std::get<std::vector<double>>(outputs[member]);
                        // copy every sample of the batch
                        for (std::size_t index = 0; index < samples; ++index)
                            std::memcpy(&values[first_sample + index], buffer.data() + index * group.row_bytes + column_offset, sizeof(double));
                    }
                    // a complex column copies complex numbers
                    else {
                        // the complex column under construction
                        auto& values = std::get<std::vector<std::complex<double>>>(outputs[member]);
                        // copy every sample of the batch
                        for (std::size_t index = 0; index < samples; ++index)
                            std::memcpy(&values[first_sample + index], buffer.data() + index * group.row_bytes + column_offset, sizeof(std::complex<double>));
                    }
                }
            }
            // a truncated read leaves the group to the individual path
            if (!complete) {
                // materialize every member on its own
                for (const std::size_t member : group.members)
                    materialize_individual(m_columns[member]);
                continue;
            }
            // move each materialized column into its expression
            for (std::size_t member = 0; member < group.members.size(); ++member) {
                // the column this output belongs to
                Column& column = m_columns[group.members[member]];
                // a real column caches a double vector
                if (auto* real = std::get_if<Expression<double>*>(&column.expression)) {
                    // cache the real column
                    (*real)->m_cached_data = std::move(std::get<std::vector<double>>(outputs[member]));
                    // point the step at the cached column
                    const double* pointer = std::get<std::vector<double>>((*real)->m_cached_data).data();
                    (*real)->m_steps = std::vector<std::span<const double>>{{pointer, group.count}};
                }
                // a complex column caches a complex vector
                else {
                    // the complex expression this column belongs to
                    auto* complex = std::get_if<Expression<std::complex<double>>*>(&column.expression);
                    // cache the complex column
                    (*complex)->m_cached_data = std::move(std::get<std::vector<std::complex<double>>>(outputs[member]));
                    // point the step at the cached column
                    const std::complex<double>* pointer = std::get<std::vector<std::complex<double>>>((*complex)->m_cached_data).data();
                    (*complex)->m_steps = std::vector<std::span<const std::complex<double>>>{{pointer, group.count}};
                }
            }
        }
    }

private:
    // one file backed column waiting for data
    struct Column
    {
        std::shared_ptr<const DataReader> reader;
        std::size_t count = 0;
        std::size_t row_bytes = 0;
        std::size_t source_offset = 0;
        std::size_t element_bytes = 0;
        std::variant<Expression<double>*, Expression<std::complex<double>>*> expression;
    };

    // the columns collected by add
    std::vector<Column> m_columns;
};

using AnyExpression = std::variant<Expression<double>, Expression<std::complex<double>>>;
