#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstring>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "charts/chart_layout.h"
#include "charts/smith_chart.h"
#include "core/step_information.h"
#include "expression/expression.h"
#include "expression/expression_manager.h"
namespace
{
    // build a smith chart engine over a frequency-swept complex expression
    struct SmithFixture
    {
        std::vector<std::complex<double>> s11_data;
        std::vector<std::pair<size_t, size_t>> step_slices;
        std::vector<AnyExpression> expressions;
        std::unique_ptr<ExpressionManager> expression_manager;
        StepInformation step_information;
        std::unique_ptr<ChartEngine> engine;

        explicit SmithFixture(std::vector<std::complex<double>> s11) :
            s11_data(std::move(s11)), step_slices{{0, s11_data.size()}}, step_information({"frequency"}, {{}}, {{1.0, 2.0}}) {
            // abscissa frequencies
            std::vector<double> abscissa_data(s11_data.size());
            for (size_t i = 0; i < abscissa_data.size(); ++i)
                abscissa_data[i] = static_cast<double>(i + 1);
            // frequency abscissa and the complex s11 expression
            std::unordered_map<std::string, std::string> s11_metadata{{"reference_impedance", "50.000000"}};
            expressions.emplace_back(Expression<double>("frequency", std::move(abscissa_data), step_slices, "Hz"));
            expressions.emplace_back(Expression<std::complex<double>>("S11", std::move(s11_data), step_slices, "", "", std::vector<std::unordered_map<std::string, std::string>>{std::move(s11_metadata)}));
            expression_manager = std::make_unique<ExpressionManager>(expressions, step_slices);
            engine = std::make_unique<ChartEngine>(expression_manager.get(), &step_information, AbscissaScale::LINEAR, 1000, ChartKind::SMITH);
        }
    };
} // namespace
TEST(SmithChartEngineChecks, complex_expressions_plot_as_gamma_traces) {
    // arrange
    SmithFixture fixture({std::complex<double>(0.5, 0.1), std::complex<double>(0.2, 0.0)});
    // act
    fixture.engine->plot_series({fixture.expression_manager->expressions()[1]});
    // assert
    ASSERT_EQ(fixture.engine->series().size(), 1u);
    const auto& ordinate_series = fixture.engine->series().at("S11");
    // rendered views carry the gamma-plane coordinates (gamma = S for s-parameters)
    const auto& views = std::get<2>(ordinate_series).begin()->second;
    const auto& [gamma_r, gamma_i] = views;
    ASSERT_EQ(gamma_r.size(), 2u);
    EXPECT_DOUBLE_EQ(gamma_r[0], 0.5);
    EXPECT_DOUBLE_EQ(gamma_i[0], 0.1);
    EXPECT_DOUBLE_EQ(gamma_r[1], 0.2);
    EXPECT_DOUBLE_EQ(gamma_i[1], 0.0);
    // no y axis is assigned on smith charts
    EXPECT_EQ(std::get<1>(ordinate_series), -1);
}

TEST(SmithChartEngineChecks, real_expressions_are_rejected_on_smith_charts) {
    // arrange
    SmithFixture fixture({std::complex<double>(0.5, 0.1)});
    // act
    fixture.engine->plot_series({fixture.expression_manager->expressions()[0], fixture.expression_manager->expressions()[1]});
    // assert
    ASSERT_EQ(fixture.engine->series().size(), 1u);
    EXPECT_EQ(fixture.engine->series().count("frequency"), 0u);
}

TEST(SmithChartEngineChecks, smith_charts_ignore_zoom_windows) {
    // arrange
    SmithFixture fixture({std::complex<double>(0.5, 0.1), std::complex<double>(0.2, 0.0)});
    fixture.engine->plot_series({fixture.expression_manager->expressions()[1]});
    // act
    fixture.engine->update_zoom_window(0.25, 0.75, 0.25, 0.75);
    fixture.engine->reset_zoom_window(true, true);
    // assert
    const auto& views = std::get<2>(fixture.engine->series().at("S11")).begin()->second;
    EXPECT_EQ(std::get<0>(views).size(), 2u);
}

TEST(SmithChartEngineChecks, hover_reports_the_nearest_trace_point) {
    // arrange
    SmithFixture fixture({std::complex<double>(0.5, 0.1), std::complex<double>(0.2, 0.0)});
    fixture.engine->plot_series({fixture.expression_manager->expressions()[1]});
    // act
    const std::string text = fixture.engine->hovered_smith_text(0.5, 0.1);
    // assert
    EXPECT_NE(text.find("frequency=1"), std::string::npos);
    EXPECT_NE(text.find("S11"), std::string::npos);
    EXPECT_NE(text.find("|Γ|"), std::string::npos);
    EXPECT_NE(text.find("Z="), std::string::npos);
    EXPECT_NE(text.find("VSWR="), std::string::npos);
    EXPECT_NE(text.find("RL="), std::string::npos);
}

TEST(SmithChartEngineChecks, hover_far_from_the_trace_reports_the_nearest_point) {
    // arrange
    SmithFixture fixture({std::complex<double>(0.2, 0.0)});
    fixture.engine->plot_series({fixture.expression_manager->expressions()[1]});
    // act
    const std::string text = fixture.engine->hovered_smith_text(-0.8, -0.8);
    // assert
    EXPECT_NE(text.find("frequency=1"), std::string::npos);
    EXPECT_NE(text.find("S11"), std::string::npos);
    EXPECT_NE(text.find("Z="), std::string::npos);
}

TEST(SmithChartLayoutChecks, smith_frames_use_a_square_plot_rect) {
    // arrange
    SmithFixture fixture({std::complex<double>(0.5, 0.1)});
    fixture.engine->plot_series({fixture.expression_manager->expressions()[1]});
    ChartLayout layout([](const std::string& text) { return static_cast<float>(text.size()) * 7.0f; });
    // act
    const ChartFrame frame = layout.build(*fixture.engine, 800.0f, 600.0f);
    // assert
    EXPECT_TRUE(frame.smith);
    EXPECT_NEAR(frame.plot_w, frame.plot_h, 1e-6);
    EXPECT_NEAR(frame.plot_x, (800.0f - frame.plot_w) * 0.5f, 1e-6);
    // the legend reserves space below the plot
    ASSERT_EQ(frame.legend.size(), 1u);
    EXPECT_NEAR(frame.legend_y + frame.legend_h, 600.0f - 10.0f, 1e-6);
}

TEST(SmithChartLayoutChecks, smith_frames_carry_the_grid_paths) {
    // arrange
    SmithFixture fixture({std::complex<double>(0.5, 0.1)});
    ChartLayout layout([](const std::string& text) { return static_cast<float>(text.size()) * 7.0f; });
    // act
    const ChartFrame frame = layout.build(*fixture.engine, 800.0f, 600.0f);
    // assert
    ASSERT_EQ(frame.smith_grid.size(), 18u);
    EXPECT_TRUE(frame.smith_grid[0].boundary);
    for (size_t g = 1; g < frame.smith_grid.size() - 2; ++g)
        EXPECT_FALSE(frame.smith_grid[g].boundary);
    EXPECT_TRUE(frame.smith_grid[frame.smith_grid.size() - 2].boundary);
    EXPECT_TRUE(frame.smith_grid[frame.smith_grid.size() - 1].boundary);
    // the last two runs are the real and imaginary axis diameters
    const auto& real_axis = frame.smith_grid[frame.smith_grid.size() - 2].points;
    const auto& imaginary_axis = frame.smith_grid[frame.smith_grid.size() - 1].points;
    ASSERT_EQ(real_axis.size(), 2u);
    EXPECT_NEAR(real_axis.front().y, real_axis.back().y, 1e-6);
    EXPECT_NEAR(real_axis.front().x, frame.plot_x, 1e-6);
    EXPECT_NEAR(real_axis.back().x, frame.plot_x + frame.plot_w, 1e-6);
    ASSERT_EQ(imaginary_axis.size(), 2u);
    EXPECT_NEAR(imaginary_axis.front().x, imaginary_axis.back().x, 1e-6);
    EXPECT_NEAR(imaginary_axis.front().y, frame.plot_y, 1e-6);
    EXPECT_NEAR(imaginary_axis.back().y, frame.plot_y + frame.plot_h, 1e-6);
    // every grid sample maps inside the square plot rect
    for (const auto& run : frame.smith_grid) {
        for (const auto& point : run.points) {
            EXPECT_GE(point.x, frame.plot_x - 1e-6);
            EXPECT_LE(point.x, frame.plot_x + frame.plot_w + 1e-6);
            EXPECT_GE(point.y, frame.plot_y - 1e-6);
            EXPECT_LE(point.y, frame.plot_y + frame.plot_h + 1e-6);
        }
    }
    // the unit circle boundary touches the plot edges
    const auto& unit_circle = frame.smith_grid[0].points;
    ASSERT_GE(unit_circle.size(), 64u);
    const auto right = std::max_element(unit_circle.begin(), unit_circle.end(), [](const ChartPoint& a, const ChartPoint& b) { return a.x < b.x; });
    EXPECT_NEAR(right->x, frame.plot_x + frame.plot_w, 1e-3);
}

TEST(SmithChartLayoutChecks, smith_frames_keep_a_margin_around_the_plot) {
    // arrange
    SmithFixture fixture({std::complex<double>(0.5, 0.1)});
    ChartLayout layout([](const std::string& text) { return static_cast<float>(text.size()) * 7.0f; });
    // act
    const ChartFrame frame = layout.build(*fixture.engine, 800.0f, 600.0f);
    // assert
    EXPECT_GE(frame.plot_x, 26.0f);
    EXPECT_GE(frame.plot_y, 26.0f);
    EXPECT_LE(frame.plot_x + frame.plot_w, 800.0f - 26.0f);
    EXPECT_LE(frame.plot_y + frame.plot_h, 600.0f - 26.0f);
}

TEST(SmithChartLayoutChecks, smith_frames_carry_the_resistance_and_reactance_tick_labels) {
    // arrange
    SmithFixture fixture({std::complex<double>(0.5, 0.1)});
    ChartLayout layout([](const std::string& text) { return static_cast<float>(text.size()) * 7.0f; });
    // act
    const ChartFrame frame = layout.build(*fixture.engine, 800.0f, 600.0f);
    // assert
    ASSERT_EQ(frame.smith_labels.size(), 15u);
    // the resistance labels sit slightly below the horizontal axis, the
    const float center_x = frame.plot_x + frame.plot_w * 0.5f;
    const float axis_y = frame.plot_y + frame.plot_h * 0.5f;
    size_t resistance_labels = 0;
    size_t reactance_labels = 0;
    for (const auto& label : frame.smith_labels) {
        // offset from the horizontal axis
        const float dy = label.y - axis_y;
        if (std::abs(dy) <= 15.0f) {
            // resistance label: between the plot edges on the real axis
            EXPECT_GT(label.x, frame.plot_x);
            EXPECT_LT(label.x, frame.plot_x + frame.plot_w);
            EXPECT_GT(dy, 0.0f);
            resistance_labels++;
        }
        else {
            // reactance label: outside the unit circle boundary
            const float dx = label.x - center_x;
            EXPECT_GT(std::sqrt(dx * dx + dy * dy), frame.plot_w * 0.5f);
            reactance_labels++;
        }
    }
    EXPECT_EQ(resistance_labels, 5u);
    EXPECT_EQ(reactance_labels, 10u);
}

TEST(SmithChartLayoutChecks, smith_series_map_the_gamma_plane) {
    // arrange
    SmithFixture fixture({std::complex<double>(0.5, 0.1), std::complex<double>(0.2, 0.0)});
    fixture.engine->plot_series({fixture.expression_manager->expressions()[1]});
    ChartLayout layout([](const std::string& text) { return static_cast<float>(text.size()) * 7.0f; });
    // act
    const ChartFrame frame = layout.build(*fixture.engine, 800.0f, 600.0f);
    // assert
    ASSERT_EQ(frame.series.size(), 1u);
    const ChartSeriesFrame& run = frame.series[0];
    ASSERT_EQ(run.name, "S11");
    ASSERT_EQ(run.points.size(), 2u);
    // gamma (0.5, 0.1) maps to the middle right of the plane
    const float expected_x = frame.plot_x + (0.5f + 1.0f) * 0.5f * frame.plot_w;
    const float expected_y = frame.plot_y + frame.plot_h - (0.1f + 1.0f) * 0.5f * frame.plot_h;
    EXPECT_NEAR(run.points[0].x, expected_x, 1e-3);
    EXPECT_NEAR(run.points[0].y, expected_y, 1e-3);
    // gamma (0.2, 0.0) maps to its matching position
    const float expected_x2 = frame.plot_x + (0.2f + 1.0f) * 0.5f * frame.plot_w;
    EXPECT_NEAR(run.points[1].x, expected_x2, 1e-3);
}

TEST(SmithChartEngineChecks, file_backed_traces_share_one_row_read) {
    // arrange
    const std::vector<std::complex<double>> source = {{0, 0}, {0.5, 0.1}, {0.1, 0.0}, {1, 0}, {0.2, 0.0}, {0.2, 0.1}, {2, 0}, {0.3, -0.1}, {0.3, 0.2}};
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
    std::vector<double> frequencies = {0.0, 1.0, 2.0};
    std::vector<AnyExpression> expressions;
    expressions.emplace_back(Expression<double>("frequency", std::move(frequencies), step_slices, "Hz"));
    std::vector<View<std::complex<double>>> s11_steps;
    s11_steps.emplace_back(source.data() + 1, 3, 3, nullptr, reader, sizeof(std::complex<double>));
    expressions.emplace_back(Expression<std::complex<double>>("S11", std::move(s11_steps), ""));
    std::vector<View<std::complex<double>>> s21_steps;
    s21_steps.emplace_back(source.data() + 2, 3, 3, nullptr, reader, 2 * sizeof(std::complex<double>));
    expressions.emplace_back(Expression<std::complex<double>>("S21", std::move(s21_steps), ""));
    ExpressionManager expression_manager(expressions, step_slices);
    StepInformation step_information({"frequency"}, {{}}, {{0.0, 2.0}});
    ChartEngine chart(&expression_manager, &step_information, AbscissaScale::LINEAR, 1000, ChartKind::SMITH);
    // act
    chart.plot_series({expression_manager.evaluate("S11"), expression_manager.evaluate("S21")});
    // assert
    EXPECT_EQ(reader->bytes(), 128);
    ASSERT_EQ(chart.series().size(), 2);
    const auto& s11_views = std::get<2>(chart.series().at("S11")).at(0);
    ASSERT_EQ(s11_views.first.size(), 3);
    EXPECT_DOUBLE_EQ(s11_views.first[0], 0.5);
    EXPECT_DOUBLE_EQ(s11_views.second[0], 0.1);
    EXPECT_DOUBLE_EQ(s11_views.first[1], 0.2);
    EXPECT_DOUBLE_EQ(s11_views.second[1], 0.0);
    EXPECT_DOUBLE_EQ(s11_views.first[2], 0.3);
    EXPECT_DOUBLE_EQ(s11_views.second[2], -0.1);
}

TEST(SmithChartEngineChecks, empty_step_selection_drops_the_trace_and_keeps_the_selection) {
    // arrange
    SmithFixture fixture({std::complex<double>(0.5, 0.1), std::complex<double>(0.2, 0.0)});
    fixture.engine->plot_series({fixture.expression_manager->expressions()[1]});
    ASSERT_EQ(fixture.engine->series().size(), 1u);
    // act
    fixture.engine->set_selected_steps({});
    // assert
    EXPECT_TRUE(fixture.engine->series().empty());
    EXPECT_EQ(fixture.engine->hovered_smith_text(0.5, 0.1), "");
    const auto selected = fixture.engine->selected_expressions();
    ASSERT_EQ(selected.size(), 1u);
    EXPECT_EQ(selected.front(), fixture.expression_manager->expressions()[1]);
    // act
    fixture.engine->set_selected_steps({0});
    // assert
    ASSERT_EQ(fixture.engine->series().size(), 1u);
    const auto& views = std::get<2>(fixture.engine->series().at("S11")).begin()->second;
    EXPECT_DOUBLE_EQ(views.first[0], 0.5);
    EXPECT_DOUBLE_EQ(views.second[0], 0.1);
}

TEST(SmithChartEngineChecks, update_restores_a_pending_selection_without_steps) {
    // arrange
    SmithFixture fixture({std::complex<double>(0.5, 0.1), std::complex<double>(0.2, 0.0)});
    fixture.engine->plot_series({fixture.expression_manager->expressions()[1]});
    fixture.engine->set_selected_steps({});
    // act
    std::vector<std::pair<size_t, size_t>> new_slices = {{0, 2}};
    std::vector<double> new_frequencies = {1.0, 2.0};
    std::vector<std::complex<double>> new_s11 = {{0.4, 0.0}, {0.1, 0.0}};
    std::vector<AnyExpression> new_expressions;
    new_expressions.emplace_back(Expression<double>("frequency", std::move(new_frequencies), new_slices, "Hz"));
    new_expressions.emplace_back(Expression<std::complex<double>>("S11", std::move(new_s11), new_slices, ""));
    ExpressionManager new_manager(new_expressions, new_slices);
    StepInformation new_steps({"frequency"}, {{}}, {{1.0, 2.0}});
    fixture.engine->update(&new_manager, &new_steps, AbscissaScale::LINEAR);
    // assert
    EXPECT_TRUE(fixture.engine->series().empty());
    const auto restored = fixture.engine->selected_expressions();
    ASSERT_EQ(restored.size(), 1u);
    EXPECT_EQ(restored.front(), new_manager.evaluate("S11"));
    // act
    fixture.engine->set_selected_steps({0});
    // assert
    ASSERT_EQ(fixture.engine->series().size(), 1u);
    const auto& views = std::get<2>(fixture.engine->series().at("S11")).begin()->second;
    EXPECT_DOUBLE_EQ(views.first[0], 0.4);
    EXPECT_DOUBLE_EQ(views.second[0], 0.0);
}
