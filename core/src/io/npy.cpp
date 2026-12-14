#include "io/npy.h"

#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <string>

namespace
{
    // the magic every npy payload starts with
    constexpr std::array<unsigned char, 6> MAGIC = {0x93, 'N', 'U', 'M', 'P', 'Y'};

    // the alignment the npy header pads to
    constexpr std::size_t ALIGNMENT = 64;

    // append one little-endian 16-bit value
    void append_u16(std::vector<std::byte>& target, const std::uint16_t value) {
        // the low byte comes first in the little-endian header
        target.push_back(static_cast<std::byte>(value & 0xff));
        // the high byte follows
        target.push_back(static_cast<std::byte>((value >> 8) & 0xff));
    }

    // build the header dictionary for one array
    std::string header_dictionary(const std::string_view descriptor, const std::size_t count) {
        // the dictionary names the type, the order and the one-dimensional shape
        std::string dictionary = std::string("{'descr': '") + std::string(descriptor) + "', 'fortran_order': False, 'shape': (" + std::to_string(count) + ",), }";
        // the header length includes the ten byte prefix and the trailing newline
        const std::size_t occupied = 10 + dictionary.size() + 1;
        // pad with spaces so the whole header is a multiple of the alignment
        const std::size_t padding = (ALIGNMENT - (occupied % ALIGNMENT)) % ALIGNMENT;
        // append the padding
        dictionary.append(padding, ' ');
        // the dictionary ends with a newline
        dictionary += '\n';
        // hand out the padded dictionary
        return dictionary;
    }

    // append the npy prefix and header for one array
    std::vector<std::byte> begin_payload(const std::string_view descriptor, const std::size_t count, const std::size_t bytes) {
        // the result starts with the magic and version
        std::vector<std::byte> payload;
        // reserve the prefix, the header and the values
        payload.reserve(10 + 128 + bytes);
        // append the magic
        for (const unsigned char byte : MAGIC)
            payload.push_back(static_cast<std::byte>(byte));
        // append the version 1.0 bytes
        payload.push_back(std::byte{1});
        payload.push_back(std::byte{0});
        // build the padded dictionary
        const std::string dictionary = header_dictionary(descriptor, count);
        // append the dictionary length
        append_u16(payload, static_cast<std::uint16_t>(dictionary.size()));
        // append the dictionary
        payload.insert(payload.end(), reinterpret_cast<const std::byte*>(dictionary.data()), reinterpret_cast<const std::byte*>(dictionary.data() + dictionary.size()));
        // hand out the prefix
        return payload;
    }

    // append one double in the byte order the descriptor names, which only a big-endian host calls
    [[maybe_unused]] void append_double(std::vector<std::byte>& target, const double value) {
        // the bytes of the value
        std::array<std::byte, sizeof(double)> bytes{};
        // copy the native representation
        std::memcpy(bytes.data(), &value, sizeof(double));
        // a little-endian host writes the bytes as they are
        if constexpr (std::endian::native == std::endian::little) {
            // append the native bytes
            target.insert(target.end(), bytes.begin(), bytes.end());
        }
        else {
            // append the bytes in reverse order
            for (auto it = bytes.rbegin(); it != bytes.rend(); ++it)
                target.push_back(*it);
        }
    }
} // namespace

std::vector<std::byte> npy::encode(const std::span<const double> values) {
    // the descriptor states the byte order and the element type
    const std::string_view descriptor = std::endian::native == std::endian::little ? "<f8" : ">f8";
    // start the payload with the header
    std::vector<std::byte> payload = begin_payload(descriptor, values.size(), values.size() * sizeof(double));
    // reserve the value bytes
    payload.reserve(payload.size() + values.size() * sizeof(double));
    // a little-endian host copies the contiguous values directly
    if constexpr (std::endian::native == std::endian::little) {
        // an empty array carries no values
        if (!values.empty())
            payload.insert(payload.end(), reinterpret_cast<const std::byte*>(values.data()), reinterpret_cast<const std::byte*>(values.data() + values.size()));
    }
    else {
        // append every value in the descriptor byte order
        for (const double value : values)
            append_double(payload, value);
    }
    // hand out the payload
    return payload;
}

std::vector<std::byte> npy::encode(const std::span<const std::complex<double>> values) {
    // the descriptor states the byte order and the element type
    const std::string_view descriptor = std::endian::native == std::endian::little ? "<c16" : ">c16";
    // the payload size is two doubles per element
    const std::size_t bytes = values.size() * sizeof(std::complex<double>);
    // start the payload with the header
    std::vector<std::byte> payload = begin_payload(descriptor, values.size(), bytes);
    // reserve the value bytes
    payload.reserve(payload.size() + bytes);
    // a little-endian host copies the contiguous complex values directly
    if constexpr (std::endian::native == std::endian::little) {
        // an empty array carries no values
        if (!values.empty())
            payload.insert(payload.end(), reinterpret_cast<const std::byte*>(values.data()), reinterpret_cast<const std::byte*>(values.data() + values.size()));
    }
    else {
        // append the real and imaginary parts of every value
        for (const std::complex<double> value : values) {
            // append the real part in the descriptor byte order
            append_double(payload, value.real());
            // append the imaginary part in the descriptor byte order
            append_double(payload, value.imag());
        }
    }
    // hand out the payload
    return payload;
}
