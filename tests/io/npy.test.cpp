#include <gtest/gtest.h>

#include <bit>
#include <complex>
#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

#include "io/npy.h"

TEST(NpyChecks, encodes_a_real_array) {
    // arrange: a real array the encoder turns into an npy payload
    const std::vector<double> values{1.0, 2.5, -3.0};
    // act: encode the array
    const std::vector<std::byte> payload = npy::encode(values);
    // assert: the magic and version open the payload
    ASSERT_GE(payload.size(), 10U);
    EXPECT_EQ(static_cast<unsigned char>(payload[0]), 0x93U);
    EXPECT_EQ(static_cast<char>(payload[1]), 'N');
    EXPECT_EQ(static_cast<char>(payload[5]), 'Y');
    EXPECT_EQ(static_cast<unsigned char>(payload[6]), 1U);
    EXPECT_EQ(static_cast<unsigned char>(payload[7]), 0U);
    // assert: the header names a one-dimensional real array
    const std::size_t header_length = static_cast<std::size_t>(payload[8]) | (static_cast<std::size_t>(payload[9]) << 8);
    const std::string header(reinterpret_cast<const char*>(payload.data() + 10), header_length);
    EXPECT_NE(header.find(std::endian::native == std::endian::little ? "'<f8'" : "'>f8'"), std::string::npos);
    EXPECT_NE(header.find("'fortran_order': False"), std::string::npos);
    EXPECT_NE(header.find("'shape': (3,)"), std::string::npos);
    EXPECT_EQ(header.back(), '\n');
    // assert: the payload carries the native values
    const std::size_t offset = 10 + header_length;
    ASSERT_EQ(payload.size(), offset + values.size() * sizeof(double));
    EXPECT_EQ(std::memcmp(payload.data() + offset, values.data(), values.size() * sizeof(double)), 0);
}

TEST(NpyChecks, encodes_a_complex_array) {
    // arrange: a complex array the encoder turns into an npy payload
    const std::vector<std::complex<double>> values{{1.0, -2.0}, {0.5, 4.0}};
    // act: encode the array
    const std::vector<std::byte> payload = npy::encode(values);
    // assert: the header names a one-dimensional complex array
    const std::size_t header_length = static_cast<std::size_t>(payload[8]) | (static_cast<std::size_t>(payload[9]) << 8);
    const std::string header(reinterpret_cast<const char*>(payload.data() + 10), header_length);
    EXPECT_NE(header.find(std::endian::native == std::endian::little ? "'<c16'" : "'>c16'"), std::string::npos);
    EXPECT_NE(header.find("'shape': (2,)"), std::string::npos);
    // assert: the payload carries both components in native order
    const std::size_t offset = 10 + header_length;
    ASSERT_EQ(payload.size(), offset + values.size() * sizeof(std::complex<double>));
    EXPECT_EQ(std::memcmp(payload.data() + offset, values.data(), values.size() * sizeof(std::complex<double>)), 0);
}

TEST(NpyChecks, encodes_an_empty_array) {
    // arrange: an empty real array
    const std::vector<double> values;
    // act: encode the array
    const std::vector<std::byte> payload = npy::encode(values);
    // assert: the header names an empty shape and carries no values
    const std::size_t header_length = static_cast<std::size_t>(payload[8]) | (static_cast<std::size_t>(payload[9]) << 8);
    const std::string header(reinterpret_cast<const char*>(payload.data() + 10), header_length);
    EXPECT_NE(header.find("'shape': (0,)"), std::string::npos);
    EXPECT_EQ(payload.size(), 10 + header_length);
}

TEST(NpyChecks, pads_the_header_to_the_alignment) {
    // arrange: a one-value array
    const std::vector<double> values{1.0};
    // act: encode the array
    const std::vector<std::byte> payload = npy::encode(values);
    // assert: the header prefix and dictionary are a multiple of sixty four bytes
    const std::size_t header_length = static_cast<std::size_t>(payload[8]) | (static_cast<std::size_t>(payload[9]) << 8);
    EXPECT_EQ((10 + header_length) % 64, 0U);
}
