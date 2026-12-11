#pragma once

#include <cstddef>
#include <span>

// reads a byte range from a backing store without touching a memory mapping
class DataReader
{
public:
    DataReader() = default;

    virtual ~DataReader() = default;

    DataReader(const DataReader&) = delete;

    DataReader& operator=(const DataReader&) = delete;

    DataReader(DataReader&&) = delete;

    DataReader& operator=(DataReader&&) = delete;

    [[nodiscard]] virtual std::size_t read(std::span<std::byte> destination, std::size_t offset) const = 0;
};
