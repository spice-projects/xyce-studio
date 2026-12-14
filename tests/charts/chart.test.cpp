#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "charts/chart_engine.h"
#include "core/step_information.h"
#include "expression/expression.h"
#include "expression/expression_manager.h"

TEST(ChartRatioTest, linear_ratio_interpolates_linearly) {
    // arrange
    std::vector<double> abscissa_data = {0.0, 2.0, 4.0, 6.0, 8.0, 10.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 6}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("time", std::move(abscissa_data), step_slices, "s"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"time"}, {{}}, {{0.0, 10.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    // act
    const double value = chart.ratio_to_abscissa_value(0.5);
    // assert
    ASSERT_NEAR(value, 5.0, 1e-9);
}

TEST(ChartRatioTest, decade_ratio_interpolates_geometrically) {
    // arrange
    std::vector<double> abscissa_data = {1.0, 10.0, 100.0, 1000.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 4}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("sweep", std::move(abscissa_data), step_slices, "V"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"sweep"}, {{}}, {{1.0, 1000.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::DECADE, 1000);
    // act
    const double value = chart.ratio_to_abscissa_value(0.5);
    // assert
    ASSERT_NEAR(value, std::sqrt(1000.0), 1e-9);
}

TEST(ChartRatioTest, decade_ratio_endpoints_match_range) {
    // arrange
    std::vector<double> abscissa_data = {1.0, 10.0, 100.0, 1000.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 4}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("sweep", std::move(abscissa_data), step_slices, "V"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"sweep"}, {{}}, {{1.0, 1000.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::DECADE, 1000);
    // act
    const double left_value = chart.ratio_to_abscissa_value(0.0);
    const double right_value = chart.ratio_to_abscissa_value(1.0);
    // assert
    ASSERT_NEAR(left_value, 1.0, 1e-9);
    ASSERT_NEAR(right_value, 1000.0, 1e-9);
}

TEST(ChartRatioTest, decade_equal_ratios_produce_equal_log_ratios) {
    // arrange
    std::vector<double> abscissa_data = {1.0, 10.0, 100.0, 1000.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 4}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("sweep", std::move(abscissa_data), step_slices, "V"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"sweep"}, {{}}, {{1.0, 1000.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::DECADE, 1000);
    // act
    const double first = chart.ratio_to_abscissa_value(0.25) / chart.ratio_to_abscissa_value(0.0);
    const double second = chart.ratio_to_abscissa_value(0.5) / chart.ratio_to_abscissa_value(0.25);
    // assert
    ASSERT_NEAR(first, second, 1e-9);
}

TEST(ChartRatioTest, octave_ratio_interpolates_geometrically) {
    // arrange
    std::vector<double> abscissa_data = {1.0, 2.0, 4.0, 8.0, 16.0, 32.0, 64.0, 128.0, 256.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 9}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("sweep", std::move(abscissa_data), step_slices, "V"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"sweep"}, {{}}, {{1.0, 256.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::OCTAVE, 1000);
    // act
    const double value = chart.ratio_to_abscissa_value(0.5);
    // assert
    ASSERT_NEAR(value, 16.0, 1e-9);
}

TEST(ChartRatioTest, logarithmic_ratio_with_non_positive_range_clamps_into_the_log_domain) {
    // arrange
    std::vector<double> abscissa_data = {-1.0, 0.0, 1.0, 10.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 4}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("sweep", std::move(abscissa_data), step_slices, "V"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"sweep"}, {{}}, {{-1.0, 10.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::DECADE, 1000);
    // act
    const double value = chart.ratio_to_abscissa_value(0.5);
    // assert
    ASSERT_TRUE(std::isfinite(value));
    ASSERT_NEAR(value, 1e-5 * std::pow(10.0 / 1e-5, 0.5), 1e-9);
}

TEST(ChartRatioTest, decade_plot_ratio_interpolates_geometrically_over_visible_range) {
    // arrange
    std::vector<double> abscissa_data = {1.0, 10.0, 100.0, 1000.0, 10000.0, 100000.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 6}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("sweep", std::move(abscissa_data), step_slices, "V"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"sweep"}, {{}}, {{1.0, 100000.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::DECADE, 1000);
    // set the visible abscissa range as when a chart is first created
    chart.plot_series({});
    // act
    const double value_at_10 = chart.plot_ratio_to_abscissa_value(0.2);
    const double value_at_100 = chart.plot_ratio_to_abscissa_value(0.4);
    // assert
    ASSERT_NEAR(value_at_10, 10.0, 1e-9);
    ASSERT_NEAR(value_at_100, 100.0, 1e-9);
}

TEST(ChartRatioTest, linear_plot_ratio_interpolates_linearly_over_visible_range) {
    // arrange
    std::vector<double> abscissa_data = {0.0, 2.0, 4.0, 6.0, 8.0, 10.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 6}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("time", std::move(abscissa_data), step_slices, "s"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"time"}, {{}}, {{0.0, 10.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    // set the visible abscissa range as when a chart is first created
    chart.plot_series({});
    // act
    const double value = chart.plot_ratio_to_abscissa_value(0.5);
    // assert
    ASSERT_NEAR(value, 5.0, 1e-9);
}

TEST(ChartRatioTest, hovered_series_text_avoids_scientific_prefix_overflow) {
    // arrange
    std::vector<double> abscissa_data = {0.0, 1.0, 2.0, 3.0};
    // series is 1 mA, slightly below the milli divider so the mantissa would overflow to 1e+03uA
    std::vector<double> current_data = {0.0009999, 0.0009999, 0.0009999, 0.0009999};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 4}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("time", std::move(abscissa_data), step_slices, "s"));
    expressions.emplace_back(Expression<double>("I(R1)", std::move(current_data), step_slices, "A"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"time"}, {{}}, {{0.0, 3.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    // plot the current series
    chart.plot_series({expression_manager.expressions()[1]});
    // act
    const std::string text = chart.hovered_series_text(1.5);
    // assert
    EXPECT_NE(text.find("I(R1)=1 mA"), std::string::npos);
    EXPECT_EQ(text.find("1e+03"), std::string::npos);
}

TEST(ChartRatioTest, hovered_series_text_after_zoom) {
    // arrange
    std::vector<double> abscissa_data = {0.0, 1.0, 2.0, 3.0, 4.0, 5.0};
    std::vector<double> current_data = {1.0, 2.0, 3.0, 4.0, 5.0, 6.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 6}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("time", std::move(abscissa_data), step_slices, "s"));
    expressions.emplace_back(Expression<double>("V(out)", std::move(current_data), step_slices, "V"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"time"}, {{}}, {{0.0, 5.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    chart.plot_series({expression_manager.expressions()[1]});
    // act
    chart.update_zoom_window(0.24, 0.36, 0.0, 1.0);
    const double hovered_x = chart.plot_ratio_to_abscissa_value(0.5);
    const std::string text = chart.hovered_series_text(hovered_x);
    // assert
    EXPECT_NE(text.find("V(out)="), std::string::npos);
}

TEST(ChartFormatTest, metric_places_space_before_unit) {
    // si format: value + space + prefix + unit
    EXPECT_EQ(ChartEngine::format_metric(0.001, "A"), "1 mA");
    EXPECT_EQ(ChartEngine::format_metric(1.5, "A"), "1.5 A");
    EXPECT_EQ(ChartEngine::format_metric(12.345, "A"), "12.3 A");
    EXPECT_EQ(ChartEngine::format_metric(123.4, "A"), "123 A");
    EXPECT_EQ(ChartEngine::format_metric(1000.0, "A"), "1 kA");
}

TEST(ChartFormatTest, metric_uses_three_significant_digits) {
    EXPECT_EQ(ChartEngine::format_metric(1.2333, "A"), "1.23 A");
    EXPECT_EQ(ChartEngine::format_metric(1.678, "A"), "1.68 A");
}

TEST(ChartFormatTest, metric_bumps_mantissa_to_next_prefix) {
    EXPECT_EQ(ChartEngine::format_metric(0.0009995, "A"), "1 mA");
    EXPECT_EQ(ChartEngine::format_metric(0.0009999, "A"), "1 mA");
    EXPECT_EQ(ChartEngine::format_metric(0.9999999, "V"), "1 V");
    // no scientific notation overflow like 1e+03uA for a mA value
    EXPECT_EQ(ChartEngine::format_metric(0.0009999, "A").find("e+"), std::string::npos);
}

TEST(ChartFormatTest, metric_zero_threshold_drops_prefix_and_separator) {
    // values below the 1e-12 threshold render as bare zero
    EXPECT_EQ(ChartEngine::format_metric(1e-13, "V"), "0V");
    EXPECT_EQ(ChartEngine::format_metric(1e-15, "V"), "0V");
    // the threshold itself still gets the pico prefix
    EXPECT_EQ(ChartEngine::format_metric(1e-12, "V"), "1 pV");
}

TEST(ChartFormatTest, metric_uses_micro_sign) {
    EXPECT_EQ(ChartEngine::format_metric(1e-6, "A"), "1 µA");
    // the former ASCII 'u' prefix is no longer emitted
    EXPECT_EQ(ChartEngine::format_metric(1e-6, "A").find("uA"), std::string::npos);
}

TEST(ChartFormatTest, metric_covers_all_si_scales) {
    EXPECT_EQ(ChartEngine::format_metric(1e9, "V"), "1 GV");
    EXPECT_EQ(ChartEngine::format_metric(2.5e6, "V"), "2.5 MV");
    EXPECT_EQ(ChartEngine::format_metric(1e-9, "V"), "1 nV");
    EXPECT_EQ(ChartEngine::format_metric(2.5e-12, "V"), "2.5 pV");
}

TEST(ChartFormatTest, metric_formats_negative_values) {
    EXPECT_EQ(ChartEngine::format_metric(-0.001, "A"), "-1 mA");
    EXPECT_EQ(ChartEngine::format_metric(-1500.0, "V"), "-1.5 kV");
}

TEST(ChartFormatTest, metric_bumps_kilo_mantissa_to_mega) {
    // 999.5 kV rounds up to the next prefix instead of overflowing the mantissa
    EXPECT_EQ(ChartEngine::format_metric(999500.0, "V"), "1 MV");
    EXPECT_EQ(ChartEngine::format_metric(1e10, "V"), "10 GV");
}

// ratio clamping and zoom window handling

TEST(ChartZoomTest, ratio_clamps_to_unit_interval) {
    // arrange
    std::vector<double> abscissa_data = {0.0, 2.0, 4.0, 6.0, 8.0, 10.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 6}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("time", std::move(abscissa_data), step_slices, "s"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"time"}, {{}}, {{0.0, 10.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    // act
    const double below = chart.ratio_to_abscissa_value(-0.5);
    const double above = chart.ratio_to_abscissa_value(1.5);
    // assert
    ASSERT_NEAR(below, 0.0, 1e-9);
    ASSERT_NEAR(above, 10.0, 1e-9);
}

TEST(ChartZoomTest, update_zoom_window_stores_ratios) {
    // arrange
    std::vector<double> abscissa_data = {0.0, 1.0, 2.0, 3.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 4}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("time", std::move(abscissa_data), step_slices, "s"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"time"}, {{}}, {{0.0, 3.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    // act
    chart.update_zoom_window(0.2, 0.4, 0.3, 0.7);
    // assert
    const auto& zoom = chart.zoom_window();
    ASSERT_NEAR(std::get<0>(zoom), 0.2, 1e-9);
    ASSERT_NEAR(std::get<1>(zoom), 0.3, 1e-9);
    ASSERT_NEAR(std::get<2>(zoom), 0.4, 1e-9);
    ASSERT_NEAR(std::get<3>(zoom), 0.7, 1e-9);
}

TEST(ChartZoomTest, update_zoom_window_without_ratios_keeps_window) {
    // arrange
    std::vector<double> abscissa_data = {0.0, 1.0, 2.0, 3.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 4}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("time", std::move(abscissa_data), step_slices, "s"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"time"}, {{}}, {{0.0, 3.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    chart.update_zoom_window(0.2, 0.4, -1.0, -1.0);
    // act
    chart.update_zoom_window(-1.0, -1.0, -1.0, -1.0);
    // assert
    const auto& zoom = chart.zoom_window();
    ASSERT_NEAR(std::get<0>(zoom), 0.2, 1e-9);
    ASSERT_NEAR(std::get<2>(zoom), 0.4, 1e-9);
}

TEST(ChartZoomTest, reset_zoom_window_restores_full_range) {
    // arrange
    std::vector<double> abscissa_data = {0.0, 1.0, 2.0, 3.0, 4.0, 5.0};
    std::vector<double> voltage_data = {0.0, 1.0, 2.0, 3.0, 4.0, 5.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 6}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("time", std::move(abscissa_data), step_slices, "s"));
    expressions.emplace_back(Expression<double>("V(out)", std::move(voltage_data), step_slices, "V"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"time"}, {{}}, {{0.0, 5.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    chart.plot_series({expression_manager.expressions()[1]});
    chart.update_zoom_window(0.2, 0.4, -1.0, -1.0);
    // act
    chart.reset_zoom_window(true, false);
    // assert
    ASSERT_NEAR(chart.plot_ratio_to_abscissa_value(0.0), 0.0, 1e-9);
    ASSERT_NEAR(chart.plot_ratio_to_abscissa_value(1.0), 5.0, 1e-9);
}

// series and step management

TEST(ChartSeriesTest, selected_expressions_returns_plotted_expressions) {
    // arrange
    std::vector<double> abscissa_data = {0.0, 1.0, 2.0, 3.0};
    std::vector<double> voltage_data = {1.0, 2.0, 3.0, 4.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 4}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("time", std::move(abscissa_data), step_slices, "s"));
    expressions.emplace_back(Expression<double>("V(out)", std::move(voltage_data), step_slices, "V"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"time"}, {{}}, {{0.0, 3.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    // act
    chart.plot_series({expression_manager.expressions()[1]});
    const auto selected = chart.selected_expressions();
    // assert
    ASSERT_EQ(selected.size(), 1);
    EXPECT_EQ(&std::get<Expression<double>>(*selected[0]), &std::get<Expression<double>>(*expression_manager.expressions()[1]));
}

TEST(ChartSeriesTest, file_backed_series_share_one_row_read) {
    // arrange
    const std::vector<double> source = {0, 10, 100, 1, 11, 101, 2, 12, 102};
    const std::string bytes(reinterpret_cast<const char*>(source.data()), source.size() * sizeof(double));
    class BufferReader final : public DataReader
    {
    public:
        explicit BufferReader(std::string content) :
            m_content(std::move(content)) {}

        std::size_t read(const std::span<std::byte> destination, const std::size_t offset) const override {
            // reject a read past the end
            if (offset >= m_content.size())
                return 0;
            // clamp the read to the content
            const std::size_t length = std::min(destination.size(), m_content.size() - offset);
            // copy the requested range
            std::memcpy(destination.data(), m_content.data() + offset, length);
            // account for the bytes read
            m_bytes += length;
            // return the bytes read
            return length;
        }

        [[nodiscard]] std::size_t bytes() const { return m_bytes; }

    private:
        std::string m_content;

        mutable std::size_t m_bytes = 0;
    };
    auto reader = std::make_shared<BufferReader>(bytes);
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 3}};
    std::vector<AnyExpression> expressions;
    std::vector<View<double>> time_steps;
    time_steps.emplace_back(source.data(), 3, 3, nullptr, reader, 0);
    expressions.emplace_back(Expression<double>("time", std::move(time_steps), "s"));
    std::vector<View<double>> first_steps;
    first_steps.emplace_back(source.data() + 1, 3, 3, nullptr, reader, sizeof(double));
    expressions.emplace_back(Expression<double>("V1", std::move(first_steps), "V"));
    std::vector<View<double>> second_steps;
    second_steps.emplace_back(source.data() + 2, 3, 3, nullptr, reader, 2 * sizeof(double));
    expressions.emplace_back(Expression<double>("V2", std::move(second_steps), "V"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"time"}, {{}}, {{0.0, 2.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    // act
    chart.plot_series({expression_manager.evaluate("V1"), expression_manager.evaluate("V2")});
    // assert
    EXPECT_EQ(reader->bytes(), 72);
    ASSERT_EQ(chart.series().size(), 2);
    const auto& first_views = std::get<2>(chart.series().at("V1")).at(0);
    ASSERT_EQ(first_views.second.size(), 3);
    EXPECT_EQ(first_views.second[0], 10.0);
    EXPECT_EQ(first_views.second[1], 11.0);
    EXPECT_EQ(first_views.second[2], 12.0);
}

TEST(ChartSeriesTest, a_complex_file_backed_series_is_read_once) {
    // arrange
    const std::vector<std::complex<double>> source = {{0, 0}, {1, 0}, {1, 0}, {10, 0}, {2, 0}, {100, 0}};
    const std::string bytes(reinterpret_cast<const char*>(source.data()), source.size() * sizeof(std::complex<double>));
    class BufferReader final : public DataReader
    {
    public:
        explicit BufferReader(std::string content) :
            m_content(std::move(content)) {}

        std::size_t read(const std::span<std::byte> destination, const std::size_t offset) const override {
            // reject a read past the end
            if (offset >= m_content.size())
                return 0;
            // clamp the read to the content
            const std::size_t length = std::min(destination.size(), m_content.size() - offset);
            // copy the requested range
            std::memcpy(destination.data(), m_content.data() + offset, length);
            // account for the bytes read
            m_bytes += length;
            // return the bytes read
            return length;
        }

        [[nodiscard]] std::size_t bytes() const { return m_bytes; }

    private:
        std::string m_content;

        mutable std::size_t m_bytes = 0;
    };
    auto reader = std::make_shared<BufferReader>(bytes);
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 3}};
    std::vector<AnyExpression> expressions;
    std::vector<View<double>> time_steps;
    time_steps.emplace_back(reinterpret_cast<const double*>(source.data()), 3, 4, nullptr, reader, 0);
    expressions.emplace_back(Expression<double>("time", std::move(time_steps), "s"));
    std::vector<View<std::complex<double>>> signal_steps;
    signal_steps.emplace_back(source.data() + 1, 3, 2, nullptr, reader, sizeof(std::complex<double>));
    expressions.emplace_back(Expression<std::complex<double>>("S11", std::move(signal_steps), ""));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"time"}, {{}}, {{0.0, 2.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    // act
    chart.plot_series({expression_manager.evaluate("S11")});
    // assert
    EXPECT_EQ(reader->bytes(), 96);
    ASSERT_EQ(chart.series().size(), 2);
    const auto& db_views = std::get<2>(chart.series().at("db(S11)")).at(0);
    ASSERT_EQ(db_views.second.size(), 3);
    EXPECT_NEAR(db_views.second[0], 0.0, 1e-9);
    EXPECT_NEAR(db_views.second[1], 20.0, 1e-9);
    EXPECT_NEAR(db_views.second[2], 40.0, 1e-9);
}

TEST(ChartSeriesTest, a_complex_series_with_no_selected_steps_reads_nothing) {
    // arrange
    const std::vector<std::complex<double>> source = {{0, 0}, {1, 0}, {1, 0}, {10, 0}, {2, 0}, {100, 0}};
    const std::string bytes(reinterpret_cast<const char*>(source.data()), source.size() * sizeof(std::complex<double>));
    class BufferReader final : public DataReader
    {
    public:
        explicit BufferReader(std::string content) :
            m_content(std::move(content)) {}

        std::size_t read(const std::span<std::byte> destination, const std::size_t offset) const override {
            // reject a read past the end
            if (offset >= m_content.size())
                return 0;
            // clamp the read to the content
            const std::size_t length = std::min(destination.size(), m_content.size() - offset);
            // copy the requested range
            std::memcpy(destination.data(), m_content.data() + offset, length);
            // account for the bytes read
            m_bytes += length;
            // return the bytes read
            return length;
        }

        [[nodiscard]] std::size_t bytes() const { return m_bytes; }

    private:
        std::string m_content;

        mutable std::size_t m_bytes = 0;
    };
    auto reader = std::make_shared<BufferReader>(bytes);
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 3}};
    std::vector<AnyExpression> expressions;
    std::vector<View<double>> time_steps;
    time_steps.emplace_back(reinterpret_cast<const double*>(source.data()), 3, 4, nullptr, reader, 0);
    expressions.emplace_back(Expression<double>("time", std::move(time_steps), "s"));
    std::vector<View<std::complex<double>>> signal_steps;
    signal_steps.emplace_back(source.data() + 1, 3, 2, nullptr, reader, sizeof(std::complex<double>));
    expressions.emplace_back(Expression<std::complex<double>>("S11", std::move(signal_steps), ""));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"time"}, {{}}, {{0.0, 2.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    chart.set_selected_steps({});
    // act
    chart.plot_series({expression_manager.evaluate("S11")});
    // assert
    EXPECT_EQ(reader->bytes(), 0);
    const auto selected = chart.selected_expressions();
    ASSERT_EQ(selected.size(), 1);
    EXPECT_EQ(selected.front(), expression_manager.evaluate("S11"));
    // act
    chart.set_selected_steps({0});
    // assert
    EXPECT_EQ(reader->bytes(), 96);
    ASSERT_EQ(chart.series().size(), 2);
}

TEST(ChartSeriesTest, an_empty_step_selection_reads_no_file_backed_data) {
    // arrange
    const std::vector<double> source = {0, 10, 1, 11, 2, 12};
    const std::string bytes(reinterpret_cast<const char*>(source.data()), source.size() * sizeof(double));
    class BufferReader final : public DataReader
    {
    public:
        explicit BufferReader(std::string content) :
            m_content(std::move(content)) {}

        std::size_t read(const std::span<std::byte> destination, const std::size_t offset) const override {
            // reject a read past the end
            if (offset >= m_content.size())
                return 0;
            // clamp the read to the content
            const std::size_t length = std::min(destination.size(), m_content.size() - offset);
            // copy the requested range
            std::memcpy(destination.data(), m_content.data() + offset, length);
            // account for the bytes read
            m_bytes += length;
            // return the bytes read
            return length;
        }

        [[nodiscard]] std::size_t bytes() const { return m_bytes; }

    private:
        std::string m_content;

        mutable std::size_t m_bytes = 0;
    };
    auto reader = std::make_shared<BufferReader>(bytes);
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 3}};
    std::vector<AnyExpression> expressions;
    std::vector<View<double>> time_steps;
    time_steps.emplace_back(source.data(), 3, 2, nullptr, reader, 0);
    expressions.emplace_back(Expression<double>("time", std::move(time_steps), "s"));
    std::vector<View<double>> signal_steps;
    signal_steps.emplace_back(source.data() + 1, 3, 2, nullptr, reader, sizeof(double));
    expressions.emplace_back(Expression<double>("V1", std::move(signal_steps), "V"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"time"}, {{}}, {{0.0, 2.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    chart.set_selected_steps({});
    // act
    chart.plot_series({expression_manager.evaluate("V1")});
    // assert
    EXPECT_EQ(reader->bytes(), 0);
    const auto selected = chart.selected_expressions();
    ASSERT_EQ(selected.size(), 1);
    EXPECT_EQ(selected.front(), expression_manager.evaluate("V1"));
    // act
    chart.set_selected_steps({0});
    // assert
    EXPECT_EQ(reader->bytes(), 48);
    ASSERT_EQ(chart.series().size(), 1);
    const auto& views = std::get<2>(chart.series().at("V1")).at(0);
    ASSERT_EQ(views.second.size(), 3);
    EXPECT_EQ(views.second[0], 10.0);
    EXPECT_EQ(views.second[1], 11.0);
    EXPECT_EQ(views.second[2], 12.0);
}

TEST(ChartSeriesTest, plotting_empty_set_removes_existing_series) {
    // arrange
    std::vector<double> abscissa_data = {0.0, 1.0, 2.0, 3.0};
    std::vector<double> voltage_data = {1.0, 2.0, 3.0, 4.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 4}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("time", std::move(abscissa_data), step_slices, "s"));
    expressions.emplace_back(Expression<double>("V(out)", std::move(voltage_data), step_slices, "V"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"time"}, {{}}, {{0.0, 3.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    chart.plot_series({expression_manager.expressions()[1]});
    // act
    chart.plot_series({});
    // assert
    EXPECT_TRUE(chart.selected_expressions().empty());
}

TEST(ChartSeriesTest, clear_removes_all_series) {
    // arrange
    std::vector<double> abscissa_data = {0.0, 1.0, 2.0, 3.0};
    std::vector<double> voltage_data = {1.0, 2.0, 3.0, 4.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 4}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("time", std::move(abscissa_data), step_slices, "s"));
    expressions.emplace_back(Expression<double>("V(out)", std::move(voltage_data), step_slices, "V"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"time"}, {{}}, {{0.0, 3.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    chart.plot_series({expression_manager.expressions()[1]});
    // act
    chart.clear();
    // assert
    EXPECT_TRUE(chart.selected_expressions().empty());
}

TEST(ChartSeriesTest, selected_steps_default_to_all_steps) {
    // arrange
    std::vector<double> abscissa_data = {0.0, 1.0, 2.0, 3.0, 0.0, 1.0, 2.0, 3.0};
    std::vector<double> voltage_data = {1.0, 2.0, 3.0, 4.0, 2.0, 3.0, 4.0, 5.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 4}, {4, 8}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("time", std::move(abscissa_data), step_slices, "s"));
    expressions.emplace_back(Expression<double>("V(out)", std::move(voltage_data), step_slices, "V"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"R1"}, {{1000.0, 2000.0}}, {{0.0, 3.0}, {0.0, 3.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    // act
    const auto& steps = chart.selected_steps();
    // assert
    ASSERT_EQ(steps.size(), 2);
    EXPECT_NE(steps.find(0u), steps.end());
    EXPECT_NE(steps.find(1u), steps.end());
}

TEST(ChartSeriesTest, update_preserves_step_selection_and_replots_from_new_data) {
    // arrange
    std::vector<double> abscissa_data = {0.0, 1.0, 2.0, 3.0, 0.0, 1.0, 2.0, 3.0};
    std::vector<double> voltage_data = {1.0, 2.0, 3.0, 4.0, 2.0, 3.0, 4.0, 5.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 4}, {4, 8}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("time", std::move(abscissa_data), step_slices, "s"));
    expressions.emplace_back(Expression<double>("V(out)", std::move(voltage_data), step_slices, "V"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"R1"}, {{1000.0, 2000.0}}, {{0.0, 3.0}, {0.0, 3.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    std::set<size_t> first_step = {0};
    chart.set_selected_steps(first_step);
    chart.plot_series({expression_manager.expressions()[1]});
    // act
    std::vector<double> new_abscissa_data = {0.0, 1.0, 2.0, 3.0, 0.0, 1.0, 2.0, 3.0};
    std::vector<double> new_voltage_data = {10.0, 20.0, 30.0, 40.0, 20.0, 30.0, 40.0, 50.0};
    std::vector<std::pair<size_t, size_t>> new_step_slices = {{0, 4}, {4, 8}};
    std::vector<AnyExpression> new_expressions;
    new_expressions.emplace_back(Expression<double>("time", std::move(new_abscissa_data), new_step_slices, "s"));
    new_expressions.emplace_back(Expression<double>("V(out)", std::move(new_voltage_data), new_step_slices, "V"));
    ExpressionManager new_expression_manager(new_expressions, new_step_slices);
    StepInformation new_step_information({"R1"}, {{1000.0, 2000.0}}, {{0.0, 3.0}, {0.0, 3.0}});
    chart.update(&new_expression_manager, &new_step_information, AbscissaScale::LINEAR);
    // assert
    ASSERT_EQ(chart.selected_steps().size(), 1);
    EXPECT_EQ(*chart.selected_steps().begin(), 0u);
    // the restored series points into the new data, not the previous run
    const auto restored = chart.selected_expressions();
    ASSERT_EQ(restored.size(), 1);
    EXPECT_EQ(&std::get<Expression<double>>(*restored[0]), &std::get<Expression<double>>(*new_expression_manager.expressions()[1]));
    // hovering reads values from the new run (step 0 interpolates to 25 V at 1.5 s)
    const std::string text = chart.hovered_series_text(1.5);
    EXPECT_NE(text.find("V(out)=25 V"), std::string::npos);
}

TEST(ChartSeriesTest, update_restores_a_pending_complex_selection_without_steps) {
    // arrange
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 3}};
    std::vector<double> time_data = {0.0, 1.0, 2.0};
    std::vector<std::complex<double>> s11_data = {{1, 0}, {10, 0}, {100, 0}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("time", std::move(time_data), step_slices, "s"));
    expressions.emplace_back(Expression<std::complex<double>>("S11", std::move(s11_data), step_slices, ""));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"time"}, {{}}, {{0.0, 2.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    chart.set_selected_steps({});
    chart.plot_series({expression_manager.evaluate("S11")});
    // act
    std::vector<std::pair<size_t, size_t>> new_step_slices = {{0, 3}};
    std::vector<double> new_time_data = {0.0, 1.0, 2.0};
    std::vector<std::complex<double>> new_s11_data = {{2, 0}, {20, 0}, {200, 0}};
    std::vector<AnyExpression> new_expressions;
    new_expressions.emplace_back(Expression<double>("time", std::move(new_time_data), new_step_slices, "s"));
    new_expressions.emplace_back(Expression<std::complex<double>>("S11", std::move(new_s11_data), new_step_slices, ""));
    ExpressionManager new_expression_manager(new_expressions, new_step_slices);
    StepInformation new_step_information({"time"}, {{}}, {{0.0, 2.0}});
    chart.update(&new_expression_manager, &new_step_information, AbscissaScale::LINEAR);
    // assert
    const auto restored = chart.selected_expressions();
    ASSERT_EQ(restored.size(), 1);
    EXPECT_EQ(restored.front(), new_expression_manager.evaluate("S11"));
    // act
    chart.set_selected_steps({0});
    // assert
    ASSERT_EQ(chart.series().size(), 2);
    const auto& db_views = std::get<2>(chart.series().at("db(S11)")).at(0);
    ASSERT_EQ(db_views.second.size(), 3);
    EXPECT_NEAR(db_views.second[0], 20.0 * std::log10(2.0), 1e-9);
    EXPECT_NEAR(db_views.second[1], 20.0 * std::log10(20.0), 1e-9);
    EXPECT_NEAR(db_views.second[2], 20.0 * std::log10(200.0), 1e-9);
}

TEST(ChartSeriesTest, update_drops_series_missing_from_new_data) {
    // arrange
    std::vector<double> abscissa_data = {0.0, 1.0, 2.0, 3.0};
    std::vector<double> voltage_data = {1.0, 2.0, 3.0, 4.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 4}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("time", std::move(abscissa_data), step_slices, "s"));
    expressions.emplace_back(Expression<double>("V(out)", std::move(voltage_data), step_slices, "V"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"time"}, {{}}, {{0.0, 3.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    chart.plot_series({expression_manager.expressions()[1]});
    // act
    std::vector<double> new_abscissa_data = {0.0, 1.0, 2.0, 3.0};
    std::vector<std::pair<size_t, size_t>> new_step_slices = {{0, 4}};
    std::vector<AnyExpression> new_expressions;
    new_expressions.emplace_back(Expression<double>("time", std::move(new_abscissa_data), new_step_slices, "s"));
    ExpressionManager new_expression_manager(new_expressions, new_step_slices);
    StepInformation new_step_information({"time"}, {{}}, {{0.0, 3.0}});
    chart.update(&new_expression_manager, &new_step_information, AbscissaScale::LINEAR);
    // assert
    EXPECT_TRUE(chart.selected_expressions().empty());
    EXPECT_EQ(chart.hovered_series_text(1.5), "");
}

TEST(ChartSeriesTest, set_selected_steps_drops_unselected_step_data) {
    // arrange
    std::vector<double> abscissa_data = {0.0, 1.0, 2.0, 3.0, 0.0, 1.0, 2.0, 3.0};
    std::vector<double> voltage_data = {1.0, 2.0, 3.0, 4.0, 2.0, 3.0, 4.0, 5.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 4}, {4, 8}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("time", std::move(abscissa_data), step_slices, "s"));
    expressions.emplace_back(Expression<double>("V(out)", std::move(voltage_data), step_slices, "V"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"R1"}, {{1000.0, 2000.0}}, {{0.0, 3.0}, {0.0, 3.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    // plot both steps first
    std::set<size_t> both_steps = {0, 1};
    chart.set_selected_steps(both_steps);
    chart.plot_series({expression_manager.expressions()[1]});
    // act
    std::set<size_t> second_step = {1};
    chart.set_selected_steps(second_step);
    // assert
    const std::string text = chart.hovered_series_text(1.5);
    EXPECT_NE(text.find("V(out)="), std::string::npos);
    EXPECT_EQ(text.find("V(out)="), text.rfind("V(out)="));
    EXPECT_EQ(text.find("["), std::string::npos);
}

// hover text edge cases

TEST(ChartHoverTest, hovered_series_text_is_empty_without_series) {
    // arrange
    std::vector<double> abscissa_data = {0.0, 1.0, 2.0, 3.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 4}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("time", std::move(abscissa_data), step_slices, "s"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"time"}, {{}}, {{0.0, 3.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    // act / assert
    EXPECT_EQ(chart.hovered_series_text(1.5), "");
}

TEST(ChartHoverTest, hovered_series_text_groups_multiple_steps) {
    // arrange
    std::vector<double> abscissa_data = {0.0, 1.0, 2.0, 3.0, 0.0, 1.0, 2.0, 3.0};
    std::vector<double> voltage_data = {1.0, 2.0, 3.0, 4.0, 2.0, 3.0, 4.0, 5.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 4}, {4, 8}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("time", std::move(abscissa_data), step_slices, "s"));
    expressions.emplace_back(Expression<double>("V(out)", std::move(voltage_data), step_slices, "V"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"R1"}, {{1000.0, 2000.0}}, {{0.0, 3.0}, {0.0, 3.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    std::set<size_t> both_steps = {0, 1};
    chart.set_selected_steps(both_steps);
    chart.plot_series({expression_manager.expressions()[1]});
    // act
    const std::string text = chart.hovered_series_text(1.5);
    // assert
    EXPECT_NE(text.find("V(out)=[2.5 V, 3.5 V]"), std::string::npos);
}

TEST(ChartZoomTest, new_chart_joins_the_shared_abscissa_zoom_window) {
    // arrange
    std::vector<double> abscissa_data = {0.0, 1.0, 2.0, 3.0, 4.0, 5.0};
    std::vector<double> voltage_data = {1.0, 2.0, 3.0, 4.0, 5.0, 6.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 6}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("time", std::move(abscissa_data), step_slices, "s"));
    expressions.emplace_back(Expression<double>("V(out)", std::move(voltage_data), step_slices, "V"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"time"}, {{}}, {{0.0, 5.0}});
    ChartEngine zoomed(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    zoomed.plot_series({expression_manager.expressions()[1]});
    // zoom the reference chart horizontally to the [1, 3] quarter of the range
    zoomed.update_zoom_window(0.25, 0.75, -1, -1);
    // act
    ChartEngine joined(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    const auto& shared = zoomed.zoom_window();
    joined.update_zoom_window(std::get<0>(shared), std::get<2>(shared), -1, -1);
    joined.plot_series({});
    // assert
    EXPECT_EQ(joined.abscissa_left_value(), zoomed.abscissa_left_value());
    EXPECT_EQ(joined.abscissa_right_value(), zoomed.abscissa_right_value());
    EXPECT_EQ(std::get<0>(joined.zoom_window()), std::get<0>(shared));
    EXPECT_EQ(std::get<2>(joined.zoom_window()), std::get<2>(shared));
    EXPECT_EQ(std::get<1>(joined.zoom_window()), -1.0);
    EXPECT_EQ(std::get<3>(joined.zoom_window()), -1.0);
}

TEST(ChartAxisTest, replotted_y1_series_does_not_increment_the_axis_refcount) {
    // arrange
    std::vector<double> abscissa_data = {0.0, 1.0, 2.0};
    std::vector<double> voltage_data = {1.0, 2.0, 3.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 3}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("time", std::move(abscissa_data), step_slices, "s"));
    expressions.emplace_back(Expression<double>("V(out)", std::move(voltage_data), step_slices, "V"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"time"}, {{}}, {{0.0, 2.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    chart.plot_series({expression_manager.expressions()[1]});
    ASSERT_EQ(chart.axes()[0].plots, 1);
    // act
    chart.plot_series({expression_manager.expressions()[1]});
    // assert
    EXPECT_EQ(chart.axes()[0].plots, 1);
    // act
    chart.plot_series({});
    // assert
    EXPECT_EQ(chart.axes()[0].plots, 0);
}

TEST(ChartAxisTest, empty_step_spans_are_ignored_without_out_of_bounds_reads) {
    // arrange
    std::vector<double> abscissa_data = {0.0, 1.0, 2.0};
    std::vector<double> voltage_data = {1.0, 2.0, 3.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 3}, {0, 0}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("time", std::move(abscissa_data), step_slices, "s"));
    expressions.emplace_back(Expression<double>("V(out)", std::move(voltage_data), step_slices, "V"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"time"}, {{}}, {{0.0, 2.0}, {0.0, 2.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    // act
    std::set<size_t> both_steps = {0, 1};
    chart.set_selected_steps(both_steps);
    chart.plot_series({expression_manager.expressions()[1]});
    // assert
    EXPECT_EQ(chart.axes()[0].min_value, 1.0);
    EXPECT_EQ(chart.axes()[0].max_value, 3.0);
    EXPECT_FALSE(chart.hovered_series_text(1.0).empty());
}

TEST(ChartExtremaTest, non_finite_samples_do_not_reach_the_axis_extrema) {
    // arrange
    std::vector<double> abscissa_data = {0.0, 1.0, 2.0, 3.0};
    std::vector<double> voltage_data = {std::nan(""), 3.0, 4.0, 5.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 4}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("time", std::move(abscissa_data), step_slices, "s"));
    expressions.emplace_back(Expression<double>("V(out)", std::move(voltage_data), step_slices, "V"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"time"}, {{}}, {{0.0, 3.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    // act
    chart.plot_series({expression_manager.expressions()[1]});
    // assert
    EXPECT_EQ(chart.axes()[0].min_value, 3.0);
    EXPECT_EQ(chart.axes()[0].max_value, 5.0);
    // the ordinate range stays finite through the padded autorange
    ASSERT_LT(chart.axes()[0].plot_min_value, chart.axes()[0].plot_max_value);
    EXPECT_TRUE(std::isfinite(chart.axes()[0].plot_min_value));
    EXPECT_TRUE(std::isfinite(chart.axes()[0].plot_max_value));
}

TEST(ChartExtremaTest, deselected_outlier_step_no_longer_stretches_the_axis) {
    // arrange
    std::vector<double> abscissa_data = {0.0, 1.0, 2.0, 0.0, 1.0, 2.0};
    std::vector<double> voltage_data = {1.0, 2.0, 3.0, 100.0, 110.0, 120.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 3}, {3, 6}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("time", std::move(abscissa_data), step_slices, "s"));
    expressions.emplace_back(Expression<double>("V(out)", std::move(voltage_data), step_slices, "V"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"time"}, {{}}, {{0.0, 2.0}, {0.0, 2.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    std::set<size_t> both_steps = {0, 1};
    chart.set_selected_steps(both_steps);
    chart.plot_series({expression_manager.expressions()[1]});
    ASSERT_EQ(chart.axes()[0].max_value, 120.0);
    // act
    std::set<size_t> first_only = {0};
    chart.set_selected_steps(first_only);
    // assert
    EXPECT_EQ(chart.axes()[0].min_value, 1.0);
    EXPECT_EQ(chart.axes()[0].max_value, 3.0);
    ASSERT_LT(chart.axes()[0].plot_min_value, chart.axes()[0].plot_max_value);
}

TEST(ChartExtremaTest, axis_falls_back_to_the_default_range_when_no_step_is_plotted) {
    // arrange
    std::vector<double> abscissa_data = {0.0, 1.0, 2.0};
    std::vector<double> voltage_data = {1.0, 2.0, 3.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 3}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("time", std::move(abscissa_data), step_slices, "s"));
    expressions.emplace_back(Expression<double>("V(out)", std::move(voltage_data), step_slices, "V"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"time"}, {{}}, {{0.0, 2.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    chart.plot_series({expression_manager.expressions()[1]});
    // act
    chart.set_selected_steps({});
    // assert
    EXPECT_EQ(chart.axes()[0].plot_min_value, 0.0);
    EXPECT_EQ(chart.axes()[0].plot_max_value, 1.0);
}

TEST(ChartUpdateTest, update_prunes_step_selections_beyond_the_new_dataset) {
    // arrange
    std::vector<double> abscissa_a = {0.0, 1.0, 0.0, 1.0, 0.0, 1.0};
    std::vector<double> voltage_a = {1.0, 2.0, 1.0, 2.0, 1.0, 2.0};
    std::vector<std::pair<size_t, size_t>> slices_a = {{0, 2}, {2, 4}, {4, 6}};
    std::vector<AnyExpression> expressions_a;
    expressions_a.emplace_back(Expression<double>("time", std::move(abscissa_a), slices_a, "s"));
    expressions_a.emplace_back(Expression<double>("V(out)", std::move(voltage_a), slices_a, "V"));
    ExpressionManager first_manager(expressions_a, slices_a);
    StepInformation first_information({"time"}, {{}}, {{0.0, 1.0}, {0.0, 1.0}, {0.0, 1.0}});
    ChartEngine chart(&first_manager, &first_information, AbscissaScale::LINEAR, 1000);
    chart.plot_series({first_manager.expressions()[1]});
    std::set<size_t> all_steps = {0, 1, 2};
    chart.set_selected_steps(all_steps);
    // arrange
    std::vector<double> abscissa_b = {0.0, 1.0};
    std::vector<double> voltage_b = {3.0, 4.0};
    std::vector<std::pair<size_t, size_t>> slices_b = {{0, 2}};
    std::vector<AnyExpression> expressions_b;
    expressions_b.emplace_back(Expression<double>("time", std::move(abscissa_b), slices_b, "s"));
    expressions_b.emplace_back(Expression<double>("V(out)", std::move(voltage_b), slices_b, "V"));
    ExpressionManager second_manager(expressions_b, slices_b);
    StepInformation second_information({"time"}, {{}}, {{0.0, 1.0}});
    // act
    chart.update(&second_manager, &second_information, AbscissaScale::LINEAR);
    // assert
    const auto& selected = chart.selected_steps();
    EXPECT_EQ(selected.size(), 1u);
    EXPECT_TRUE(selected.contains(0));
    EXPECT_EQ(chart.axes()[0].min_value, 3.0);
    EXPECT_EQ(chart.axes()[0].max_value, 4.0);
}

TEST(ChartExtremaTest, vertical_zoom_reset_keeps_a_finite_window_after_all_steps_are_deselected) {
    // arrange
    std::vector<double> abscissa_data = {0.0, 1.0, 2.0};
    std::vector<double> voltage_data = {1.0, 2.0, 3.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 3}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("time", std::move(abscissa_data), step_slices, "s"));
    expressions.emplace_back(Expression<double>("V(out)", std::move(voltage_data), step_slices, "V"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"time"}, {{}}, {{0.0, 2.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000);
    chart.plot_series({expression_manager.expressions()[1]});
    chart.set_selected_steps({});
    // act
    chart.reset_zoom_window(false, true);
    // assert
    ASSERT_LT(chart.axes()[0].plot_min_value, chart.axes()[0].plot_max_value);
    EXPECT_TRUE(std::isfinite(chart.axes()[0].plot_min_value));
    EXPECT_TRUE(std::isfinite(chart.axes()[0].plot_max_value));
}

TEST(ChartRatioTest, descending_log_range_keeps_the_sweep_direction_when_clamped) {
    // arrange
    std::vector<double> abscissa_data = {1.0, 0.5, -1.0};
    std::vector<std::pair<size_t, size_t>> step_slices = {{0, 3}};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("sweep", std::move(abscissa_data), step_slices, "V"));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"sweep"}, {{}}, {{1.0, -1.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::DECADE, 1000);
    // act
    const double at_start = chart.ratio_to_abscissa_value(0.0);
    const double at_end = chart.ratio_to_abscissa_value(1.0);
    // assert
    EXPECT_NEAR(at_start, 1.0, 1e-9);
    EXPECT_NEAR(at_end, 1e-6, 1e-15);
}
