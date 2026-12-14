#include <chrono>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <optional>
#include <string>

#include "io/xyce_res_file.h"

TEST(XyceResFileParserTest, parses_list_sweep) {
    // arrange
    const std::filesystem::path path = std::filesystem::temp_directory_path() / ("xyce_res_list_" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count()) + ".res");
    {
        std::ofstream out(path, std::ios::binary);
        out << "STEP R1\n0 1.0\n1 2.0\nEnd of Xyce(TM) Parameter Sweep\n";
    }
    // act
    const std::optional<ParameterSweepInformation> result = xyce_res_file_parser(path);
    // assert
    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(result->keys.size(), 1);
    ASSERT_EQ(result->keys.front(), "R1");
    ASSERT_EQ(result->values.size(), 2);
    ASSERT_DOUBLE_EQ(result->values[0][0], 1.0);
    ASSERT_DOUBLE_EQ(result->values[1][0], 2.0);
    // cleanup
    std::filesystem::remove(path);
}

TEST(XyceResFileParserTest, parses_padded_fixed_width_rows) {
    // arrange
    const std::filesystem::path path = std::filesystem::temp_directory_path() / ("xyce_res_padded_" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count()) + ".res");
    {
        std::ofstream out(path, std::ios::binary);
        out << "STEP                   R1\n"
               "0          1.00000000e+03      \n"
               "1          2.00000000e+03      \n"
               "End of Xyce(TM) Parameter Sweep\n";
    }
    // act
    const std::optional<ParameterSweepInformation> result = xyce_res_file_parser(path);
    // assert
    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(result->keys.size(), 1);
    ASSERT_EQ(result->keys.front(), "R1");
    ASSERT_EQ(result->values.size(), 2);
    ASSERT_DOUBLE_EQ(result->values[0][0], 1000.0);
    ASSERT_DOUBLE_EQ(result->values[1][0], 2000.0);
    // cleanup
    std::filesystem::remove(path);
}

TEST(XyceResFileParserTest, parses_negative_values) {
    // arrange
    const std::filesystem::path path = std::filesystem::temp_directory_path() / ("xyce_res_negative_" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count()) + ".res");
    {
        std::ofstream out(path, std::ios::binary);
        out << "STEP V1\n0 -2\n1 -1\n2 0\nEnd of Xyce(TM) Parameter Sweep\n";
    }
    // act
    const std::optional<ParameterSweepInformation> result = xyce_res_file_parser(path);
    // assert
    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(result->values.size(), 3);
    ASSERT_DOUBLE_EQ(result->values[0][0], -2.0);
    ASSERT_DOUBLE_EQ(result->values[1][0], -1.0);
    ASSERT_DOUBLE_EQ(result->values[2][0], 0.0);
    // cleanup
    std::filesystem::remove(path);
}

TEST(XyceResFileParserTest, parses_nested_sweep) {
    // arrange
    const std::filesystem::path path = std::filesystem::temp_directory_path() / ("xyce_res_nested_" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count()) + ".res");
    {
        std::ofstream out(path, std::ios::binary);
        out << "STEP R1 C1\n0 1000 1.0e-06\n1 2000 1.0e-06\n2 1000 2.0e-06\n3 2000 2.0e-06\nEnd of Xyce(TM) Parameter Sweep\n";
    }
    // act
    const std::optional<ParameterSweepInformation> result = xyce_res_file_parser(path);
    // assert
    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(result->keys.size(), 2);
    ASSERT_EQ(result->keys[0], "R1");
    ASSERT_EQ(result->keys[1], "C1");
    ASSERT_EQ(result->values.size(), 4);
    ASSERT_DOUBLE_EQ(result->values[2][0], 1000.0);
    ASSERT_DOUBLE_EQ(result->values[2][1], 2.0e-06);
    // cleanup
    std::filesystem::remove(path);
}

TEST(XyceResFileParserTest, ignores_result_columns) {
    // arrange
    const std::filesystem::path path = std::filesystem::temp_directory_path() / ("xyce_res_result_" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count()) + ".res");
    {
        std::ofstream out(path, std::ios::binary);
        out << "STEP R1 {V(1) + V(1)} {V(2)}\n0 1.0 2.0 3.0\n1 2.0 4.0 6.0\nEnd of Xyce(TM) Parameter Sweep\n";
    }
    // act
    const std::optional<ParameterSweepInformation> result = xyce_res_file_parser(path);
    // assert
    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(result->keys.size(), 1);
    ASSERT_EQ(result->keys.front(), "R1");
    ASSERT_EQ(result->values.size(), 2);
    ASSERT_DOUBLE_EQ(result->values[0][0], 1.0);
    ASSERT_DOUBLE_EQ(result->values[1][0], 2.0);
    // cleanup
    std::filesystem::remove(path);
}

TEST(XyceResFileParserTest, parses_one_row) {
    // arrange
    const std::filesystem::path path = std::filesystem::temp_directory_path() / ("xyce_res_one_row_" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count()) + ".res");
    {
        std::ofstream out(path, std::ios::binary);
        out << "STEP R1\n0 1000\nEnd of Xyce(TM) Parameter Sweep\n";
    }
    // act
    const std::optional<ParameterSweepInformation> result = xyce_res_file_parser(path);
    // assert
    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(result->values.size(), 1);
    ASSERT_DOUBLE_EQ(result->values[0][0], 1000.0);
    // cleanup
    std::filesystem::remove(path);
}

TEST(XyceResFileParserTest, returns_nullopt_without_footer) {
    // arrange
    const std::filesystem::path path = std::filesystem::temp_directory_path() / ("xyce_res_no_footer_" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count()) + ".res");
    {
        std::ofstream out(path, std::ios::binary);
        out << "STEP R1\n0 1.0\n";
    }
    // act
    const std::optional<ParameterSweepInformation> result = xyce_res_file_parser(path);
    // assert
    ASSERT_FALSE(result.has_value());
    // cleanup
    std::filesystem::remove(path);
}

TEST(XyceResFileParserTest, returns_nullopt_when_indices_skip) {
    // arrange
    const std::filesystem::path path = std::filesystem::temp_directory_path() / ("xyce_res_skip_" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count()) + ".res");
    {
        std::ofstream out(path, std::ios::binary);
        out << "STEP R1\n0 1.0\n2 2.0\nEnd of Xyce(TM) Parameter Sweep\n";
    }
    // act
    const std::optional<ParameterSweepInformation> result = xyce_res_file_parser(path);
    // assert
    ASSERT_FALSE(result.has_value());
    // cleanup
    std::filesystem::remove(path);
}

TEST(XyceResFileParserTest, returns_nullopt_when_value_is_missing) {
    // arrange
    const std::filesystem::path path = std::filesystem::temp_directory_path() / ("xyce_res_missing_" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count()) + ".res");
    {
        std::ofstream out(path, std::ios::binary);
        out << "STEP R1 R2\n0 1.0\nEnd of Xyce(TM) Parameter Sweep\n";
    }
    // act
    const std::optional<ParameterSweepInformation> result = xyce_res_file_parser(path);
    // assert
    ASSERT_FALSE(result.has_value());
    // cleanup
    std::filesystem::remove(path);
}

TEST(XyceResFileParserTest, derives_sidecar_paths_from_prn_suffixes) {
    // arrange
    const std::filesystem::path directory = std::filesystem::temp_directory_path() / ("xyce_res_paths_" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    const std::filesystem::path sidecar = directory / "netlist.cir.res";
    {
        std::ofstream out(sidecar, std::ios::binary);
        out << "STEP R1\n0 1.0\nEnd of Xyce(TM) Parameter Sweep\n";
    }
    // act
    const std::optional<std::filesystem::path> plain = xyce_res_file_path(directory / "netlist.cir.prn");
    const std::optional<std::filesystem::path> frequency = xyce_res_file_path(directory / "netlist.cir.FD.prn");
    const std::optional<std::filesystem::path> noise = xyce_res_file_path(directory / "netlist.cir.NOISE.prn");
    const std::optional<std::filesystem::path> sensitivity = xyce_res_file_path(directory / "netlist.cir.FD.SENS.prn");
    const std::optional<std::filesystem::path> adjoint = xyce_res_file_path(directory / "netlist.cir.TRADJ.prn");
    const std::optional<std::filesystem::path> harmonic = xyce_res_file_path(directory / "netlist.cir.HB.FD.prn");
    const std::optional<std::filesystem::path> missing = xyce_res_file_path(directory / "other.prn");
    // assert
    ASSERT_TRUE(plain.has_value());
    ASSERT_TRUE(frequency.has_value());
    ASSERT_TRUE(noise.has_value());
    ASSERT_TRUE(sensitivity.has_value());
    ASSERT_TRUE(adjoint.has_value());
    ASSERT_TRUE(harmonic.has_value());
    ASSERT_FALSE(missing.has_value());
    EXPECT_EQ(*plain, sidecar);
    EXPECT_EQ(*frequency, sidecar);
    EXPECT_EQ(*noise, sidecar);
    EXPECT_EQ(*sensitivity, sidecar);
    EXPECT_EQ(*adjoint, sidecar);
    EXPECT_EQ(*harmonic, sidecar);
    // cleanup
    std::filesystem::remove_all(directory);
}
