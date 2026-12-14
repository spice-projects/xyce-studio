#pragma once

#include <complex>
#include <cstddef>
#include <span>
#include <vector>

// encodes arrays into the NumPy .npy v1.0 container
namespace npy
{
    // encode one real array as a little-endian float64 .npy payload
    [[nodiscard]] std::vector<std::byte> encode(std::span<const double> values);

    // encode one complex array as a complex128 .npy payload
    [[nodiscard]] std::vector<std::byte> encode(std::span<const std::complex<double>> values);
} // namespace npy
