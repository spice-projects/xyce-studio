#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "albor/commands/command.h"
#include "albor/core/constraints.h"
#include "albor/core/paint.h"
#include "albor/input/input_controller.h"
#include "albor/layout/column_layout.h"
#include "albor/render/draw_command.h"
#include "albor/render/picture_resource.h"
#include "albor/render/shaped_run.h"
#include "albor/runtime/binding_engine.h"
#include "albor/style/theme.h"
#include "albor/text/text_engine.h"
#include "albor/widgets/menu.h"
#include "albor/widgets/menu_item.h"
#include "albor/window/popup_host.h"
#include "albor/window/window_handle.h"
#include "charts/chart_palette.h"
#include "views/charts/chart_view.h"

namespace
{
    // the text engine double shapes one glyph per character
    class FakeTextEngine final : public albor::TextEngine
    {
    public:
        albor::TextLayout measure(const std::string_view text, const float max_width) const override {
            // the unbounded measure delegates to the explicit size overload
            return measure(text, max_width, DEFAULT_FONT_SIZE);
        }

        albor::TextLayout measure(const std::string_view text, const float max_width, const float font_size) const override {
            // ignore the ceiling, because chart labels are single line
            (void)max_width;
            // build the line the run hands to the renderer
            albor::ShapedRun::Line line;
            // place the baseline below the run origin
            line.origin = albor::Point{.x = 0.0f, .y = font_size * 0.8f};
            // give the run one glyph per character so it is not empty
            for (std::size_t index = 0; index < text.size(); ++index)
                line.glyphs.push_back(albor::ShapedGlyph{.id = static_cast<std::uint32_t>(index), .position = albor::Point{.x = static_cast<float>(index) * 6.0f, .y = 0.0f}});
            // wrap the line in an immutable shaped run
            std::shared_ptr<const albor::ShapedRun> run = albor::ShapedRun::make({std::move(line)}, font_size);
            // return a deterministic run whose extent grows with the text
            return albor::TextLayout{.run = std::move(run), .size = albor::Size{.width = static_cast<float>(text.size()) * 6.0f, .height = font_size}, .ascent = font_size * 0.8f, .descent = font_size * 0.2f};
        }

        [[nodiscard]] bool ready() const override { return true; }
    };

    // the popup host double, which records the surfaces a control opens and releases
    class RecordingPopupHost final : public albor::PopupHost
    {
    public:
        // install the host as the process wide popup host while the double lives
        RecordingPopupHost() :
            m_previous(albor::window_popup_host()) {
            albor::set_window_popup_host(this);
        }

        // restore the previous popup host when the double leaves
        ~RecordingPopupHost() override { albor::set_window_popup_host(m_previous); }

        RecordingPopupHost(const RecordingPopupHost&) = delete;

        RecordingPopupHost& operator=(const RecordingPopupHost&) = delete;

        [[nodiscard]] albor::WindowHandle open_popup(const albor::UiNode&, const albor::Rect, const albor::Size, albor::PopupRootBuilder, const albor::Color, std::function<void()>) override {
            // a popup requested without an inset still counts as one opening
            opens++;
            // the surface is named by a unique handle the caller may release
            return albor::WindowHandle::from_id(m_next_handle++);
        }

        [[nodiscard]] albor::WindowHandle open_popup_with_inset(const albor::UiNode& anchor_node, const albor::Rect anchor_bounds, const albor::Size surface_size, albor::PopupRootBuilder root_builder, const albor::Color clear, std::function<void()> closed, const float inset) override {
            // the request records everything the control asked the native surface for
            opens++;
            anchor = &anchor_node;
            anchor_rect = anchor_bounds;
            size = surface_size;
            background = clear;
            builder = std::move(root_builder);
            on_closed = std::move(closed);
            content_inset = inset;
            // the surface is named by a unique handle the caller may release
            return albor::WindowHandle::from_id(m_next_handle++);
        }

        void close_popup(albor::WindowHandle) override {
            // a hide keeps the surface alive, which the owner releases later
            closes++;
        }

        void show_popup(albor::WindowHandle) override {
            // a reuse through show is what the fresh surface contract forbids
            shows++;
        }

        void destroy_popup(albor::WindowHandle) override {
            // a destruction releases the surface and its tree
            destroys++;
        }

        // the anchor the last opening named
        const albor::UiNode* anchor = nullptr;

        // the trigger rectangle the last opening named
        albor::Rect anchor_rect{};

        // the surface extent the last opening named
        albor::Size size{};

        // the clear colour the last opening named
        albor::Color background{};

        // the tree builder the last opening received
        albor::PopupRootBuilder builder;

        // the dismissal work the last opening installed
        std::function<void()> on_closed;

        // the cast margin the last opening requested
        float content_inset = 0.0f;

        // how many openings arrived
        std::size_t opens = 0;

        // how many hides arrived
        std::size_t closes = 0;

        // how many shows arrived
        std::size_t shows = 0;

        // how many destructions arrived
        std::size_t destroys = 0;

    private:
        // the host installed before this double took the slot
        albor::PopupHost* m_previous = nullptr;

        // the next surface identifier the double hands out
        std::uint64_t m_next_handle = 1000;
    };
} // namespace

TEST(StudioChartViewChecks, the_background_covers_the_arranged_panel) {
    // arrange: a chart view arranged over a known panel
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    view.set_palette(CHART_PALETTE_DARK);
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 10.0f, .y = 20.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    // act: paint the background step
    albor::PictureRecorder recorder;
    view.paint_content(recorder);
    // assert: one background rectangle covers the arranged panel
    const std::vector<albor::DrawCommand> commands = recorder.commands();
    ASSERT_EQ(commands.size(), 1U);
    EXPECT_EQ(commands.front().kind(), albor::DrawCommandKind::Rect);
    EXPECT_FLOAT_EQ(commands.front().rect_geometry().rect.x, 10.0f);
    EXPECT_FLOAT_EQ(commands.front().rect_geometry().rect.y, 20.0f);
    EXPECT_FLOAT_EQ(commands.front().rect_geometry().rect.width, 400.0f);
    EXPECT_FLOAT_EQ(commands.front().rect_geometry().rect.height, 300.0f);
}

TEST(StudioChartViewChecks, the_semantic_node_names_the_chart_surface) {
    // arrange: a chart view with the published dataset summary
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    view.set_accessible_summary("1 line chart");
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 10.0f, .y = 20.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    // act: build the semantic node
    const albor::SemanticNode node = view.semantic_node();
    // assert: the panel is the charts canvas with the published summary
    EXPECT_EQ(node.role(), albor::SemanticRole::Canvas);
    EXPECT_EQ(node.explicit_id(), "charts_view");
    EXPECT_EQ(node.name(), "1 line chart");
    EXPECT_FLOAT_EQ(node.bounds().x, 10.0f);
    EXPECT_FLOAT_EQ(node.bounds().y, 20.0f);
}

TEST(StudioChartViewChecks, one_white_plot_rectangle_is_painted_per_chart) {
    // arrange: one chart frame with a known plot rect
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 20.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 240.0f;
    view.set_frames({frame});
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    // act: paint the background and the plot rectangle
    albor::PictureRecorder recorder;
    view.paint_content(recorder);
    const std::vector<albor::DrawCommand> commands = recorder.commands();
    // assert: the background, the plot fill and the border are painted
    ASSERT_EQ(commands.size(), 3U);
    EXPECT_EQ(commands[0].kind(), albor::DrawCommandKind::Rect);
    EXPECT_FLOAT_EQ(commands[0].rect_geometry().rect.width, 400.0f);
    EXPECT_FLOAT_EQ(commands[1].rect_geometry().rect.x, 50.0f);
    EXPECT_FLOAT_EQ(commands[1].rect_geometry().rect.y, 20.0f);
    EXPECT_FLOAT_EQ(commands[1].rect_geometry().rect.width, 300.0f);
    EXPECT_FLOAT_EQ(commands[1].rect_geometry().rect.height, 240.0f);
}

TEST(StudioChartViewChecks, charts_share_the_content_height_equally) {
    // arrange: two frames with the plot geometry of a half-height slot
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    ChartFrame first;
    first.frame_w = 400.0f;
    first.frame_h = 150.0f;
    first.plot_x = 50.0f;
    first.plot_y = 10.0f;
    first.plot_w = 300.0f;
    first.plot_h = 120.0f;
    ChartFrame second = first;
    view.set_frames({first, second});
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    // act: paint the two slots
    albor::PictureRecorder recorder;
    view.paint_content(recorder);
    const std::vector<albor::DrawCommand> commands = recorder.commands();
    // assert: the second base layer is placed one slot below the first
    ASSERT_GE(commands.size(), 5U);
    EXPECT_FLOAT_EQ(commands[1].rect_geometry().rect.y, 10.0f);
    EXPECT_FLOAT_EQ(commands[1].transform().translate_y, 0.0f);
    EXPECT_FLOAT_EQ(commands[3].rect_geometry().rect.y, 10.0f);
    EXPECT_FLOAT_EQ(commands[3].transform().translate_y, 150.0f);
    EXPECT_FLOAT_EQ(commands[1].rect_geometry().rect.x, 50.0f);
    EXPECT_FLOAT_EQ(commands[3].rect_geometry().rect.x, 50.0f);
    EXPECT_FLOAT_EQ(commands[1].rect_geometry().rect.width, 300.0f);
    EXPECT_FLOAT_EQ(commands[3].rect_geometry().rect.width, 300.0f);
}

TEST(StudioChartViewChecks, tick_marks_are_painted_inside_the_centred_plot) {
    // arrange: one abscissa and one ordinate tick on a known plot rect
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 20.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 240.0f;
    frame.x_ticks.push_back({.value = 5.0, .pixel_pos = 200.0f, .major = true, .show_label = true, .label = "5", .label_width = 6.0f});
    frame.y_axes[0].enabled = true;
    frame.y_axes[0].ticks.push_back({.value = 1.0, .pixel_pos = 140.0f, .major = true, .show_label = true, .label = "1", .label_width = 6.0f});
    view.set_frames({frame});
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    // act: paint the border and the two tick marks
    albor::PictureRecorder recorder;
    view.paint_content(recorder);
    const std::vector<albor::DrawCommand> commands = recorder.commands();
    // assert: the abscissa tick hangs below the shared plot
    ASSERT_EQ(commands.size(), 7U);
    EXPECT_FLOAT_EQ(commands[3].rect_geometry().rect.x, 200.0f);
    EXPECT_FLOAT_EQ(commands[3].rect_geometry().rect.y, 260.0f);
    EXPECT_FLOAT_EQ(commands[3].rect_geometry().rect.height, 4.0f);
    // assert: the west tick grows inward from the left edge
    EXPECT_FLOAT_EQ(commands[4].rect_geometry().rect.x, 50.0f);
    EXPECT_FLOAT_EQ(commands[4].rect_geometry().rect.y, 138.0f);
    EXPECT_FLOAT_EQ(commands[4].rect_geometry().rect.width, 4.0f);
    // assert: the abscissa label centres under the tick
    EXPECT_EQ(commands[5].kind(), albor::DrawCommandKind::Text);
    EXPECT_FLOAT_EQ(commands[5].text_geometry().origin.x, 197.0f);
    EXPECT_FLOAT_EQ(commands[5].text_geometry().origin.y, 266.0f);
    // assert: the west label right aligns against the plot
    EXPECT_EQ(commands[6].kind(), albor::DrawCommandKind::Text);
    EXPECT_FLOAT_EQ(commands[6].text_geometry().origin.x, 38.0f);
}

TEST(StudioChartViewChecks, grid_lines_are_mapped_into_the_shared_plot) {
    // arrange: one major abscissa line plus one major and one minor ordinate line
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 20.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 240.0f;
    frame.x_grid.push_back({.pixel_pos = 200.0f, .major = true, .alpha = 1.0f});
    frame.y_axes[0].enabled = true;
    frame.y_axes[0].grid_lines.push_back({.pixel_pos = 140.0f, .major = true, .alpha = 1.0f});
    frame.y_axes[0].grid_lines.push_back({.pixel_pos = 80.0f, .major = false, .alpha = 0.5f});
    view.set_frames({frame});
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    // act: paint the plot with its grid
    albor::PictureRecorder recorder;
    view.paint_content(recorder);
    const std::vector<albor::DrawCommand> commands = recorder.commands();
    // assert: the abscissa line spans the mapped plot height
    ASSERT_EQ(commands.size(), 6U);
    EXPECT_FLOAT_EQ(commands[2].rect_geometry().rect.x, 200.0f);
    EXPECT_FLOAT_EQ(commands[2].rect_geometry().rect.y, 20.0f);
    EXPECT_FLOAT_EQ(commands[2].rect_geometry().rect.height, 240.0f);
    // assert: the ordinate lines map into the plot and the minor line keeps its alpha
    EXPECT_FLOAT_EQ(commands[3].rect_geometry().rect.y, 140.0f);
    EXPECT_FLOAT_EQ(commands[3].rect_geometry().rect.width, 300.0f);
    EXPECT_FLOAT_EQ(commands[4].rect_geometry().rect.y, 80.0f);
    EXPECT_NEAR(commands[4].paint().fill.alpha, CHART_PALETTE_LIGHT.grid.a * 0.5f, 0.001f);
}

TEST(StudioChartViewChecks, a_second_paint_reuses_the_base_layer) {
    // arrange: a chart with one labelled y axis
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 20.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 240.0f;
    frame.y_axes[0].enabled = true;
    frame.y_axes[0].ticks.push_back({.value = 1.0, .pixel_pos = 140.0f, .major = true, .show_label = true, .label = "1", .label_width = 6.0f});
    view.set_frames({frame});
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    albor::PictureRecorder first;
    view.paint_content(first);
    ASSERT_EQ(view.base_record_count(), 1U);
    // act: paint the same chart again
    albor::PictureRecorder second;
    view.paint_content(second);
    // assert: the retained base picture is reused
    EXPECT_EQ(view.base_record_count(), 1U);
}

TEST(StudioChartViewChecks, a_series_change_reuses_the_base_layer) {
    // arrange: a chart with one labelled y axis and no series
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 20.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 240.0f;
    frame.y_axes[0].enabled = true;
    frame.y_axes[0].ticks.push_back({.value = 1.0, .pixel_pos = 140.0f, .major = true, .show_label = true, .label = "1", .label_width = 6.0f});
    view.set_frames({frame});
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    albor::PictureRecorder first;
    view.paint_content(first);
    ASSERT_EQ(view.base_record_count(), 1U);
    // act: add a series to the same chart
    ChartSeriesFrame series;
    series.name = "V(out)";
    series.points = {{60.0f, 180.0f}, {200.0f, 80.0f}};
    frame.series.push_back(series);
    view.set_frames({frame});
    albor::PictureRecorder second;
    view.paint_content(second);
    // assert: adding a plot does not re-record the base
    EXPECT_EQ(view.base_record_count(), 1U);
    // assert: the new series is recorded in its own layer
    EXPECT_EQ(view.series_record_count(), 1U);
}

TEST(StudioChartViewChecks, an_axis_change_rebuilds_the_base_layer) {
    // arrange: a chart with one labelled y axis
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 20.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 240.0f;
    frame.y_axes[0].enabled = true;
    frame.y_axes[0].ticks.push_back({.value = 1.0, .pixel_pos = 140.0f, .major = true, .show_label = true, .label = "1", .label_width = 6.0f});
    view.set_frames({frame});
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    albor::PictureRecorder first;
    view.paint_content(first);
    ASSERT_EQ(view.base_record_count(), 1U);
    // act: move and rename the axis tick
    frame.y_axes[0].ticks[0].pixel_pos = 150.0f;
    frame.y_axes[0].ticks[0].label = "2";
    view.set_frames({frame});
    albor::PictureRecorder second;
    view.paint_content(second);
    // assert: the changed axis re-records the base
    EXPECT_EQ(view.base_record_count(), 2U);
}

TEST(StudioChartViewChecks, a_series_change_rebuilds_only_the_series_layer) {
    // arrange: a chart with one series
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 20.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 240.0f;
    frame.y_axes[0].enabled = true;
    frame.y_axes[0].ticks.push_back({.value = 1.0, .pixel_pos = 140.0f, .major = true, .show_label = true, .label = "1", .label_width = 6.0f});
    ChartSeriesFrame series;
    series.name = "V(out)";
    series.points = {{60.0f, 180.0f}, {200.0f, 80.0f}};
    frame.series.push_back(series);
    view.set_frames({frame});
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    albor::PictureRecorder first;
    view.paint_content(first);
    ASSERT_EQ(view.base_record_count(), 1U);
    ASSERT_EQ(view.series_record_count(), 1U);
    // act: move one series sample
    frame.series[0].points[0].y += 10.0f;
    view.set_frames({frame});
    albor::PictureRecorder second;
    view.paint_content(second);
    // assert: only the series layer is rebuilt
    EXPECT_EQ(view.base_record_count(), 1U);
    EXPECT_EQ(view.series_record_count(), 2U);
}

TEST(StudioChartViewChecks, an_axis_change_rebuilds_the_base_but_reuses_the_series) {
    // arrange: a chart with one series and one labelled y axis
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 20.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 240.0f;
    frame.y_axes[0].enabled = true;
    frame.y_axes[0].ticks.push_back({.value = 1.0, .pixel_pos = 140.0f, .major = true, .show_label = true, .label = "1", .label_width = 6.0f});
    ChartSeriesFrame series;
    series.name = "V(out)";
    series.points = {{60.0f, 180.0f}, {200.0f, 80.0f}};
    frame.series.push_back(series);
    view.set_frames({frame});
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    albor::PictureRecorder first;
    view.paint_content(first);
    ASSERT_EQ(view.base_record_count(), 1U);
    ASSERT_EQ(view.series_record_count(), 1U);
    // act: change the y tick label without moving the plot
    frame.y_axes[0].ticks[0].label = "2";
    view.set_frames({frame});
    albor::PictureRecorder second;
    view.paint_content(second);
    // assert: the base is rebuilt and the series picture is reused
    EXPECT_EQ(view.base_record_count(), 2U);
    EXPECT_EQ(view.series_record_count(), 1U);
}

TEST(StudioChartViewChecks, a_series_is_painted_above_the_base) {
    // arrange: a chart with one two-point series
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 20.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 240.0f;
    ChartSeriesFrame series;
    series.name = "V(out)";
    series.color = ChartColor{.r = 0.0f, .g = 0.48f, .b = 1.0f, .a = 1.0f};
    series.points = {{50.0f, 20.0f}, {350.0f, 260.0f}};
    frame.series.push_back(series);
    view.set_frames({frame});
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    // act: paint the base and the series
    albor::PictureRecorder recorder;
    view.paint_content(recorder);
    const std::vector<albor::DrawCommand> commands = recorder.commands();
    // assert: the series is one clipped polyline after the base
    std::size_t polylines = 0;
    for (const albor::DrawCommand& command : commands)
        if (command.kind() == albor::DrawCommandKind::Polyline)
            polylines++;
    EXPECT_EQ(polylines, 1U);
}

TEST(StudioChartViewChecks, a_legend_is_painted_above_the_series) {
    // arrange: a chart with one legend entry
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 20.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 240.0f;
    frame.legend.push_back({.name = "V(out)", .color = {.r = 0.0f, .g = 0.48f, .b = 1.0f, .a = 1.0f}});
    frame.legend_x = 150.0f;
    frame.legend_y = 260.0f;
    frame.legend_w = 100.0f;
    frame.legend_h = 22.0f;
    view.set_frames({frame});
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    // act: paint the base and the legend
    albor::PictureRecorder recorder;
    view.paint_content(recorder);
    const std::vector<albor::DrawCommand> commands = recorder.commands();
    // assert: the legend swatch and label follow the base
    ASSERT_EQ(commands.size(), 5U);
    EXPECT_EQ(commands[3].kind(), albor::DrawCommandKind::Rect);
    EXPECT_EQ(commands[4].kind(), albor::DrawCommandKind::Text);
    EXPECT_FLOAT_EQ(commands[3].transform().translate_x, 150.0f);
    EXPECT_FLOAT_EQ(commands[3].transform().translate_y, 260.0f);
}

TEST(StudioChartViewChecks, a_series_change_reuses_the_legend_layer) {
    // arrange: a chart with one series and one legend entry
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 20.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 240.0f;
    ChartSeriesFrame series;
    series.name = "V(out)";
    series.points = {{60.0f, 180.0f}, {200.0f, 80.0f}};
    frame.series.push_back(series);
    frame.legend.push_back({.name = "V(out)", .color = {.r = 0.0f, .g = 0.48f, .b = 1.0f, .a = 1.0f}});
    frame.legend_x = 150.0f;
    frame.legend_y = 260.0f;
    frame.legend_w = 100.0f;
    frame.legend_h = 22.0f;
    view.set_frames({frame});
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    albor::PictureRecorder first;
    view.paint_content(first);
    ASSERT_EQ(view.base_record_count(), 1U);
    ASSERT_EQ(view.series_record_count(), 1U);
    ASSERT_EQ(view.legend_record_count(), 1U);
    // act: move one series sample
    frame.series[0].points[0].y += 10.0f;
    view.set_frames({frame});
    albor::PictureRecorder second;
    view.paint_content(second);
    // assert: the base and legend are reused, only the series changes
    EXPECT_EQ(view.base_record_count(), 1U);
    EXPECT_EQ(view.series_record_count(), 2U);
    EXPECT_EQ(view.legend_record_count(), 1U);
}

TEST(StudioChartViewChecks, a_legend_change_rebuilds_only_the_legend_layer) {
    // arrange: a chart with one series and one legend entry
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 20.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 240.0f;
    ChartSeriesFrame series;
    series.name = "V(out)";
    series.points = {{60.0f, 180.0f}, {200.0f, 80.0f}};
    frame.series.push_back(series);
    frame.legend.push_back({.name = "V(out)", .color = {.r = 0.0f, .g = 0.48f, .b = 1.0f, .a = 1.0f}});
    frame.legend_x = 150.0f;
    frame.legend_y = 260.0f;
    frame.legend_w = 100.0f;
    frame.legend_h = 22.0f;
    view.set_frames({frame});
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    albor::PictureRecorder first;
    view.paint_content(first);
    ASSERT_EQ(view.base_record_count(), 1U);
    ASSERT_EQ(view.series_record_count(), 1U);
    ASSERT_EQ(view.legend_record_count(), 1U);
    // act: rename the legend entry
    frame.legend[0].name = "I(out)";
    view.set_frames({frame});
    albor::PictureRecorder second;
    view.paint_content(second);
    // assert: only the legend layer is rebuilt
    EXPECT_EQ(view.base_record_count(), 1U);
    EXPECT_EQ(view.series_record_count(), 1U);
    EXPECT_EQ(view.legend_record_count(), 2U);
}

TEST(StudioChartViewChecks, a_smith_frame_paints_the_gamma_grid_and_trace) {
    // arrange: a smith frame with a boundary, a grid run, one trace and one label
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    frame.plot_x = 100.0f;
    frame.plot_y = 50.0f;
    frame.plot_w = 200.0f;
    frame.plot_h = 200.0f;
    frame.smith = true;
    frame.smith_padding = 26.0f;
    ChartSeriesFrame boundary;
    boundary.name = "boundary";
    boundary.boundary = true;
    boundary.points = {{100.0f, 50.0f}, {300.0f, 250.0f}};
    frame.smith_grid.push_back(boundary);
    ChartSeriesFrame grid;
    grid.name = "grid";
    grid.boundary = false;
    grid.points = {{150.0f, 100.0f}, {250.0f, 200.0f}};
    frame.smith_grid.push_back(grid);
    ChartSeriesFrame trace;
    trace.name = "S11";
    trace.points = {{180.0f, 120.0f}, {220.0f, 160.0f}};
    frame.series.push_back(trace);
    frame.smith_labels.push_back({.label = "1", .x = 200.0f, .y = 150.0f});
    view.set_frames({frame});
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    // act: paint the smith base and trace
    albor::PictureRecorder recorder;
    view.paint_content(recorder);
    const std::vector<albor::DrawCommand> commands = recorder.commands();
    // assert: the boundary, grid and trace are three polylines
    std::size_t polylines = 0;
    for (const albor::DrawCommand& command : commands)
        if (command.kind() == albor::DrawCommandKind::Polyline)
            polylines++;
    EXPECT_EQ(polylines, 3U);
    EXPECT_EQ(view.base_record_count(), 1U);
    EXPECT_EQ(view.series_record_count(), 1U);
}

TEST(StudioChartViewChecks, a_zoom_selection_paints_above_the_chart) {
    // arrange: a chart with a transient selection in chart coordinates
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 20.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 240.0f;
    view.set_frames({frame});
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 10.0f, .y = 20.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    view.set_zoom_selection(albor::Rect::from_origin_size(albor::Point{.x = 60.0f, .y = 30.0f}, albor::Size{.width = 100.0f, .height = 80.0f}));
    // act: paint the chart and the selection
    albor::PictureRecorder recorder;
    view.paint_content(recorder);
    const std::vector<albor::DrawCommand> commands = recorder.commands();
    // assert: the wash sits offset by the panel origin
    int washes = 0;
    for (const albor::DrawCommand& command : commands) {
        // only the selection rectangles carry the selection extent
        if (command.kind() != albor::DrawCommandKind::Rect || command.rect_geometry().rect.width != 100.0f || command.rect_geometry().rect.height != 80.0f)
            continue;
        // the selection lands after the panel origin
        EXPECT_FLOAT_EQ(command.rect_geometry().rect.x, 70.0f);
        EXPECT_FLOAT_EQ(command.rect_geometry().rect.y, 50.0f);
        // the wash and its border are both recorded
        washes++;
    }
    EXPECT_EQ(washes, 2);
}

TEST(StudioChartViewChecks, a_pointer_cancel_ends_the_drag_without_a_zoom) {
    // arrange: a view with recording drag callbacks
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    int started = 0;
    int moved = 0;
    int ended = 0;
    int canceled = 0;
    view.set_on_zoom_drag_started([&](float, float) { started++; });
    view.set_on_zoom_drag_moved([&](float, float) { moved++; });
    view.set_on_zoom_drag_ended([&] { ended++; });
    view.set_on_zoom_drag_canceled([&] { canceled++; });
    albor::Event press;
    press.kind = albor::EventKind::PointerDown;
    press.position = albor::Point{.x = 100.0f, .y = 120.0f};
    view.dispatch_event(press);
    ASSERT_EQ(started, 1);
    // act: the input layer aborts the capture
    albor::Event cancel;
    cancel.kind = albor::EventKind::PointerCancel;
    cancel.position = albor::Point{.x = 150.0f, .y = 150.0f};
    view.dispatch_event(cancel);
    // assert: the drag is dropped once and never applied
    EXPECT_EQ(canceled, 1);
    EXPECT_EQ(ended, 0);
    // act: a later move must not keep driving the selection
    albor::Event move;
    move.kind = albor::EventKind::PointerMove;
    move.position = albor::Point{.x = 160.0f, .y = 160.0f};
    view.dispatch_event(move);
    // assert: the canceled gesture no longer reports
    EXPECT_EQ(moved, 0);
}

TEST(StudioChartViewChecks, a_pointer_leave_keeps_a_captured_drag) {
    // arrange: a live drag over the chart
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    int moved = 0;
    int canceled = 0;
    int ended = 0;
    view.set_on_zoom_drag_moved([&](float, float) { moved++; });
    view.set_on_zoom_drag_canceled([&] { canceled++; });
    view.set_on_zoom_drag_ended([&] { ended++; });
    albor::Event press;
    press.kind = albor::EventKind::PointerDown;
    press.position = albor::Point{.x = 100.0f, .y = 120.0f};
    view.dispatch_event(press);
    // act: the pointer crosses the panel edge while the capture keeps it
    albor::Event leave;
    leave.kind = albor::EventKind::PointerLeave;
    leave.position = albor::Point{.x = 420.0f, .y = 120.0f};
    view.dispatch_event(leave);
    // assert: the drag survives the leave
    EXPECT_EQ(canceled, 0);
    // act: the capture still delivers the moving corner
    albor::Event move;
    move.kind = albor::EventKind::PointerMove;
    move.position = albor::Point{.x = 150.0f, .y = 150.0f};
    view.dispatch_event(move);
    // assert: the move extends the live drag
    EXPECT_EQ(moved, 1);
    EXPECT_EQ(ended, 0);
}

TEST(StudioChartViewChecks, an_idle_escape_is_left_to_the_shell) {
    // arrange: a view with no live drag
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    int canceled = 0;
    view.set_on_zoom_drag_canceled([&] { canceled++; });
    // act: press escape without a drag
    albor::Event key;
    key.kind = albor::EventKind::KeyDown;
    key.key = albor::Key::Escape;
    view.dispatch_event(key);
    // assert: the key stays available to the rest of the shell
    EXPECT_FALSE(key.handled);
    EXPECT_EQ(canceled, 0);
}

TEST(StudioChartViewChecks, a_escape_aborts_a_live_drag) {
    // arrange: a live drag over the chart
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    int canceled = 0;
    view.set_on_zoom_drag_canceled([&] { canceled++; });
    albor::Event press;
    press.kind = albor::EventKind::PointerDown;
    press.position = albor::Point{.x = 100.0f, .y = 120.0f};
    view.dispatch_event(press);
    // act: press escape while the drag is live
    albor::Event key;
    key.kind = albor::EventKind::KeyDown;
    key.key = albor::Key::Escape;
    view.dispatch_event(key);
    // assert: the drag is canceled once and the key is consumed
    EXPECT_TRUE(key.handled);
    EXPECT_EQ(canceled, 1);
}

TEST(StudioChartViewChecks, the_semantic_node_exposes_the_chart_commands) {
    // arrange: one cartesian chart and a command sink
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 20.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 240.0f;
    view.set_frames({frame});
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    studio::ChartCommand command = studio::ChartCommand::DeleteChart;
    std::size_t index = 99;
    view.set_on_chart_command([&](const studio::ChartCommand value, const std::size_t chart_index) {
        command = value;
        index = chart_index;
    });
    // act: invoke the semantic chart action
    const albor::SemanticNode node = view.semantic_node();
    ASSERT_TRUE(node.has_action("chart-0-zoom-to-fit"));
    EXPECT_TRUE(node.invoke("chart-0-zoom-to-fit"));
    // assert: the action reaches the chart command sink
    EXPECT_EQ(command, studio::ChartCommand::ZoomToFit);
    EXPECT_EQ(index, 0U);
}

TEST(StudioChartViewChecks, a_drag_reports_the_chart_coordinates) {
    // arrange: a view with recording callbacks
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    float started_x = -1.0f;
    float started_y = -1.0f;
    float moved_x = -1.0f;
    float moved_y = -1.0f;
    int ended = 0;
    int canceled = 0;
    view.set_on_zoom_drag_started([&](const float x, const float y) {
        started_x = x;
        started_y = y;
    });
    view.set_on_zoom_drag_moved([&](const float x, const float y) {
        moved_x = x;
        moved_y = y;
    });
    view.set_on_zoom_drag_ended([&] { ended++; });
    view.set_on_zoom_drag_canceled([&] { canceled++; });
    // act: press, move and release inside the chart canvas
    albor::Event press;
    press.kind = albor::EventKind::PointerDown;
    press.position = albor::Point{.x = 100.0f, .y = 120.0f};
    view.dispatch_event(press);
    albor::Event move;
    move.kind = albor::EventKind::PointerMove;
    move.position = albor::Point{.x = 150.0f, .y = 180.0f};
    view.dispatch_event(move);
    albor::Event release;
    release.kind = albor::EventKind::PointerUp;
    release.position = albor::Point{.x = 150.0f, .y = 180.0f};
    view.dispatch_event(release);
    // assert: the coordinates are relative to the chart canvas
    EXPECT_TRUE(press.handled);
    EXPECT_FLOAT_EQ(started_x, 100.0f);
    EXPECT_FLOAT_EQ(started_y, 120.0f);
    EXPECT_FLOAT_EQ(moved_x, 150.0f);
    EXPECT_FLOAT_EQ(moved_y, 180.0f);
    EXPECT_EQ(ended, 1);
    EXPECT_EQ(canceled, 0);
}

TEST(StudioChartViewChecks, a_resize_reports_the_settled_extent_once) {
    // arrange: a view whose clock only moves when the test moves it
    albor::BindingEngine engine;
    FakeTextEngine text;
    auto now = std::make_shared<std::chrono::steady_clock::time_point>();
    albor::TimerScheduler timers([now] { return *now; });
    studio::ChartView view(&engine, &text, &timers);
    std::vector<albor::Size> reports;
    view.set_on_resize_settled([&](const float width, const float height) { reports.push_back(albor::Size{.width = width, .height = height}); });
    // act: arrange a changed extent and let the settle delay pass
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    // assert: the arrange alone reports nothing
    EXPECT_TRUE(reports.empty());
    *now += std::chrono::milliseconds(50);
    timers.fire_due();
    // assert: the settled extent reaches the presenter once
    ASSERT_EQ(reports.size(), 1U);
    EXPECT_FLOAT_EQ(reports[0].width, 400.0f);
    EXPECT_FLOAT_EQ(reports[0].height, 300.0f);
}

TEST(StudioChartViewChecks, a_resize_in_flight_restarts_the_settle_timer) {
    // arrange: a view over a deterministic timer registry
    albor::BindingEngine engine;
    FakeTextEngine text;
    auto now = std::make_shared<std::chrono::steady_clock::time_point>();
    albor::TimerScheduler timers([now] { return *now; });
    studio::ChartView view(&engine, &text, &timers);
    std::vector<albor::Size> reports;
    view.set_on_resize_settled([&](const float width, const float height) { reports.push_back(albor::Size{.width = width, .height = height}); });
    // act: resize twice inside the settle window
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    *now += std::chrono::milliseconds(30);
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 500.0f, .height = 300.0f}));
    *now += std::chrono::milliseconds(30);
    // assert: the first settle was replaced, so the panel is still quiet
    timers.fire_due();
    EXPECT_TRUE(reports.empty());
    // act: let the second settle come due
    *now += std::chrono::milliseconds(20);
    timers.fire_due();
    // assert: only the final extent is reported
    ASSERT_EQ(reports.size(), 1U);
    EXPECT_FLOAT_EQ(reports[0].width, 500.0f);
    EXPECT_FLOAT_EQ(reports[0].height, 300.0f);
}

TEST(StudioChartViewChecks, the_destructor_cancels_a_pending_settle) {
    // arrange: a view destroyed while its settle is still armed
    albor::BindingEngine engine;
    FakeTextEngine text;
    auto now = std::make_shared<std::chrono::steady_clock::time_point>();
    albor::TimerScheduler timers([now] { return *now; });
    int reports = 0;
    {
        // the settle is armed against the view that dies at the scope end
        studio::ChartView view(&engine, &text, &timers);
        view.set_on_resize_settled([&](float, float) { reports++; });
        view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
        EXPECT_EQ(timers.size(), 1U);
    }
    // act: let the cancelled settle come due
    *now += std::chrono::milliseconds(50);
    timers.fire_due();
    // assert: the destroyed view is never called and the timer is gone
    EXPECT_EQ(reports, 0);
    EXPECT_EQ(timers.size(), 0U);
}

TEST(StudioChartViewChecks, a_chart_handle_is_only_shown_when_the_stack_has_two_charts) {
    // arrange: one frame over a slot
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 150.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 10.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 120.0f;
    view.set_frames({frame});
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    // assert: a single chart has nothing to reorder
    EXPECT_TRUE(view.chart_drag_handle(0).empty());
    // act: add the second chart
    view.set_frames({frame, frame});
    // assert: both handles sit inside the top right corner of their slot
    const albor::Rect first = view.chart_drag_handle(0);
    const albor::Rect second = view.chart_drag_handle(1);
    EXPECT_FLOAT_EQ(first.x, 314.0f);
    EXPECT_FLOAT_EQ(first.y, 16.0f);
    EXPECT_FLOAT_EQ(first.width, 28.0f);
    EXPECT_FLOAT_EQ(first.height, 18.0f);
    EXPECT_FLOAT_EQ(second.y, 166.0f);
}

TEST(StudioChartViewChecks, the_chart_handles_are_painted_above_the_layers) {
    // arrange: two charts with no series
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 150.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 10.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 120.0f;
    view.set_frames({frame, frame});
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    // act: paint the panel
    albor::PictureRecorder recorder;
    view.paint_content(recorder);
    const std::vector<albor::DrawCommand> commands = recorder.commands();
    // assert: one 28x18 handle plate is painted at each slot corner
    int plates = 0;
    for (const albor::DrawCommand& command : commands) {
        // only the handle plates carry the handle extent
        if (command.kind() != albor::DrawCommandKind::Rect || command.rect_geometry().rect.width != 28.0f || command.rect_geometry().rect.height != 18.0f)
            continue;
        // the first plate sits on the first slot, the second one below it
        EXPECT_FLOAT_EQ(command.rect_geometry().rect.x, 314.0f);
        EXPECT_TRUE(command.rect_geometry().rect.y == 16.0f || command.rect_geometry().rect.y == 166.0f);
        // count the plates
        plates++;
    }
    EXPECT_EQ(plates, 2);
}

TEST(StudioChartViewChecks, dragging_a_chart_handle_reorders_the_stack) {
    // arrange: two charts and a recording reorder callback
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 150.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 10.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 120.0f;
    view.set_frames({frame, frame});
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    int from = -1;
    int to = -1;
    int zoom_started = 0;
    view.set_on_chart_reordered([&](const int start, const int target) {
        from = start;
        to = target;
    });
    view.set_on_zoom_drag_started([&](float, float) { zoom_started++; });
    // act: grab the first handle and drop it at the bottom slot
    albor::Event press;
    press.kind = albor::EventKind::PointerDown;
    press.position = albor::Point{.x = 322.0f, .y = 25.0f};
    view.dispatch_event(press);
    albor::Event move;
    move.kind = albor::EventKind::PointerMove;
    move.position = albor::Point{.x = 322.0f, .y = 250.0f};
    view.dispatch_event(move);
    albor::Event release;
    release.kind = albor::EventKind::PointerUp;
    release.position = albor::Point{.x = 322.0f, .y = 250.0f};
    view.dispatch_event(release);
    // assert: the grab reorders instead of zooming
    EXPECT_TRUE(press.handled);
    EXPECT_EQ(zoom_started, 0);
    EXPECT_EQ(from, 0);
    EXPECT_EQ(to, 1);
}

TEST(StudioChartViewChecks, a_handle_release_in_place_keeps_the_order) {
    // arrange: two charts and a recording reorder callback
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 150.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 10.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 120.0f;
    view.set_frames({frame, frame});
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    int reordered = 0;
    view.set_on_chart_reordered([&](int, int) { reordered++; });
    // act: press and release on the same handle
    albor::Event press;
    press.kind = albor::EventKind::PointerDown;
    press.position = albor::Point{.x = 322.0f, .y = 25.0f};
    view.dispatch_event(press);
    albor::Event release;
    release.kind = albor::EventKind::PointerUp;
    release.position = albor::Point{.x = 322.0f, .y = 25.0f};
    view.dispatch_event(release);
    // assert: a plain grab moves nothing
    EXPECT_EQ(reordered, 0);
}

TEST(StudioChartViewChecks, a_pointer_cancel_aborts_a_reorder) {
    // arrange: a reorder drag in flight
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 150.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 10.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 120.0f;
    view.set_frames({frame, frame});
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    int reordered = 0;
    view.set_on_chart_reordered([&](int, int) { reordered++; });
    albor::Event press;
    press.kind = albor::EventKind::PointerDown;
    press.position = albor::Point{.x = 322.0f, .y = 25.0f};
    view.dispatch_event(press);
    // act: the input layer aborts the capture
    albor::Event cancel;
    cancel.kind = albor::EventKind::PointerCancel;
    cancel.position = albor::Point{.x = 322.0f, .y = 250.0f};
    view.dispatch_event(cancel);
    // act: the release that never arrives must not reorder
    albor::Event release;
    release.kind = albor::EventKind::PointerUp;
    release.position = albor::Point{.x = 322.0f, .y = 250.0f};
    view.dispatch_event(release);
    // assert: the canceled gesture moved nothing
    EXPECT_EQ(reordered, 0);
}

TEST(StudioChartViewChecks, the_semantic_node_offers_move_actions_inside_the_stack) {
    // arrange: two charts
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 150.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 10.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 120.0f;
    view.set_frames({frame, frame});
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    // act: read the semantic node
    const albor::SemanticNode node = view.semantic_node();
    // assert: both moves stay reachable at every position of the stack
    EXPECT_TRUE(node.has_action("chart-0-move-chart-up"));
    EXPECT_TRUE(node.has_action("chart-0-move-chart-down"));
    EXPECT_TRUE(node.has_action("chart-1-move-chart-up"));
    EXPECT_TRUE(node.has_action("chart-1-move-chart-down"));
}

TEST(StudioChartViewChecks, the_step_tool_action_follows_the_dataset_steps) {
    // arrange: one cartesian chart of a single step dataset
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 20.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 240.0f;
    view.set_frames({frame});
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    // assert: a single step dataset offers no step tool
    EXPECT_FALSE(view.semantic_node().has_action("chart-0-step-tool"));
    // act: the presenter reports a stepped dataset
    view.set_step_tool_available(true);
    // assert: the command joins the chart actions
    EXPECT_TRUE(view.semantic_node().has_action("chart-0-step-tool"));
}

TEST(StudioChartViewChecks, a_middle_press_opens_no_gesture) {
    // arrange: a view arranged over a known panel with recording callbacks
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    int started = 0;
    view.set_on_zoom_drag_started([&](float, float) { started++; });
    // act: press the middle button inside the chart
    albor::Event press;
    press.kind = albor::EventKind::PointerDown;
    press.button = albor::PointerButton::Middle;
    press.position = albor::Point{.x = 100.0f, .y = 120.0f};
    view.dispatch_event(press);
    // assert: only the primary button starts the zoom drag
    EXPECT_EQ(started, 0);
    EXPECT_FALSE(press.handled);
}

TEST(StudioChartViewChecks, a_second_press_while_a_drag_is_live_is_ignored) {
    // arrange: a live zoom drag over the chart
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    int started = 0;
    view.set_on_zoom_drag_started([&](float, float) { started++; });
    albor::Event press;
    press.kind = albor::EventKind::PointerDown;
    press.position = albor::Point{.x = 100.0f, .y = 120.0f};
    view.dispatch_event(press);
    ASSERT_EQ(started, 1);
    // act: press again while the first press still owns the pointer
    albor::Event second;
    second.kind = albor::EventKind::PointerDown;
    second.position = albor::Point{.x = 200.0f, .y = 220.0f};
    view.dispatch_event(second);
    // assert: the live drag keeps the pointer, so no second drag starts
    EXPECT_EQ(started, 1);
    EXPECT_FALSE(second.handled);
}

TEST(StudioChartViewChecks, a_hidden_view_still_cancels_a_captured_drag) {
    // arrange: a live drag the shell then hides
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    int canceled = 0;
    view.set_on_zoom_drag_canceled([&] { canceled++; });
    albor::Event press;
    press.kind = albor::EventKind::PointerDown;
    press.position = albor::Point{.x = 100.0f, .y = 120.0f};
    view.dispatch_event(press);
    view.set_visible(false);
    // act: the input layer aborts the capture of the hidden view
    albor::Event cancel;
    cancel.kind = albor::EventKind::PointerCancel;
    cancel.position = albor::Point{.x = 150.0f, .y = 150.0f};
    view.dispatch_event(cancel);
    // assert: the gesture is dropped even though the view is hidden
    EXPECT_EQ(canceled, 1);
    EXPECT_TRUE(cancel.handled);
}

TEST(StudioChartViewChecks, the_hover_callbacks_follow_the_pointer) {
    // arrange: a view with recording hover callbacks
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 10.0f, .y = 20.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    float hovered_x = -1.0f;
    float hovered_y = -1.0f;
    int ended = 0;
    view.set_on_hover_moved([&](const float x, const float y) {
        hovered_x = x;
        hovered_y = y;
    });
    view.set_on_hover_ended([&] { ended++; });
    // act: move over the chart and then leave it
    albor::Event move;
    move.kind = albor::EventKind::PointerMove;
    move.position = albor::Point{.x = 110.0f, .y = 120.0f};
    view.dispatch_event(move);
    // assert: the readout reports chart-local coordinates
    EXPECT_FLOAT_EQ(hovered_x, 100.0f);
    EXPECT_FLOAT_EQ(hovered_y, 100.0f);
    albor::Event leave;
    leave.kind = albor::EventKind::PointerLeave;
    leave.position = albor::Point{.x = 500.0f, .y = 400.0f};
    view.dispatch_event(leave);
    // assert: leaving clears the readout once
    EXPECT_EQ(ended, 1);
}

TEST(StudioChartViewChecks, a_cartesian_chart_offers_a_new_window_command) {
    // arrange: a view over one cartesian chart
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    view.set_frames({frame});
    // act: build the context menu the popup presents
    const std::unique_ptr<albor::Menu> menu = view.build_context_menu(engine, text, 0);
    // find the new window row the top level ends with
    albor::MenuItem* new_window = nullptr;
    for (const auto& child : menu->children()) {
        // only rows carry labels and commands
        auto* item = dynamic_cast<albor::MenuItem*>(child.get());
        // a separator or submenu container is not a row
        if (item == nullptr)
            continue;
        // the new window row carries its stable identity
        if (item->identity().explicit_id == "chart_menu_new_window")
            new_window = item;
    }
    // assert: the last row opens the dataset in a window of its own
    ASSERT_NE(new_window, nullptr);
    EXPECT_EQ(new_window->label(), "New Window");
    ASSERT_NE(new_window->command(), nullptr);
    EXPECT_EQ(new_window->command()->explicit_id(), "chart.new_window");
    EXPECT_EQ(menu->children().back().get(), static_cast<albor::UiNode*>(new_window));
    // assert: a separator groups the window command away from the chart stack
    ASSERT_GE(menu->child_count(), 2U);
    EXPECT_NE(dynamic_cast<albor::MenuSeparator*>(menu->child_at(menu->child_count() - 2)), nullptr);
    // the command the automation runs for the same chart
    studio::ChartCommand invoked = studio::ChartCommand::ZoomToFit;
    std::size_t invoked_index = 99;
    view.set_on_chart_command([&](const studio::ChartCommand command, const std::size_t index) {
        invoked = command;
        invoked_index = index;
    });
    // act: the automation invokes the action the menu row offers
    const albor::SemanticNode node = view.semantic_node();
    ASSERT_TRUE(node.has_action("chart-0-new-window"));
    EXPECT_TRUE(node.invoke("chart-0-new-window"));
    // assert: the action routes the window command to the presenter with the chart it named
    EXPECT_EQ(invoked, studio::ChartCommand::NewWindow);
    EXPECT_EQ(invoked_index, 0U);
}

TEST(StudioChartViewChecks, a_smith_chart_offers_no_new_window_command) {
    // arrange: a view over one fixed smith chart
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    frame.smith = true;
    view.set_frames({frame});
    // act: build the context menu the popup presents
    const std::unique_ptr<albor::Menu> menu = view.build_context_menu(engine, text, 0);
    // scan the top level rows for the groups a smith chart keeps or omits
    bool has_new_window = false;
    bool has_zoom = false;
    bool has_submenu = false;
    bool has_add_remove = false;
    for (const auto& child : menu->children()) {
        // only rows carry labels and commands
        const auto* item = dynamic_cast<const albor::MenuItem*>(child.get());
        // a separator or submenu container is not a row
        if (item == nullptr)
            continue;
        // the stable row identity names the group each row belongs to
        const std::string& id = item->identity().explicit_id;
        // the cartesian groups stay absent on the fixed plane
        has_new_window = has_new_window || id == "chart_menu_new_window";
        has_zoom = has_zoom || id == "chart_menu_zoom_to_fit";
        has_submenu = has_submenu || item->has_submenu();
        // the plot dialog applies to both chart kinds
        has_add_remove = has_add_remove || id == "chart_menu_add_remove_plots";
    }
    // assert: the smith plane keeps the plot commands only
    EXPECT_FALSE(has_new_window);
    EXPECT_FALSE(has_zoom);
    EXPECT_FALSE(has_submenu);
    EXPECT_TRUE(has_add_remove);
    // assert: the plot dialog still applies to the fixed plane
    EXPECT_TRUE(view.semantic_node().has_action("chart-0-add-remove-plots"));
    // assert: the automation exposes no window action for the fixed plane
    EXPECT_FALSE(view.semantic_node().has_action("chart-0-new-window"));
}

TEST(StudioChartViewChecks, the_chart_menu_rows_bind_commands_and_accelerators) {
    // arrange: a view over one cartesian chart
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 20.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 240.0f;
    view.set_frames({frame});
    // act: build the context menu for the chart
    const std::unique_ptr<albor::Menu> menu = view.build_context_menu(engine, text, 0);
    // find the accelerated rows and the two availability rows
    albor::MenuItem* zoom = nullptr;
    albor::MenuItem* autorange = nullptr;
    albor::MenuItem* abscissa = nullptr;
    albor::MenuItem* fft = nullptr;
    albor::MenuItem* step = nullptr;
    for (const auto& child : menu->children()) {
        // only rows carry labels and commands
        auto* item = dynamic_cast<albor::MenuItem*>(child.get());
        // a separator or submenu container is not a row
        if (item == nullptr)
            continue;
        // the stable row identity selects the row the test inspects
        const std::string& id = item->identity().explicit_id;
        // each row is recorded under the identity the automation addresses
        if (id == "chart_menu_zoom_to_fit")
            zoom = item;
        else if (id == "chart_menu_autorange")
            autorange = item;
        else if (id == "chart_menu_zoom_abscissa_extent")
            abscissa = item;
        else if (id == "chart_menu_calculate_fft")
            fft = item;
        else if (id == "chart_menu_step_tool")
            step = item;
    }
    // assert: the zoom rows carry their commands, labels and table-sourced accelerators
    ASSERT_NE(zoom, nullptr);
    ASSERT_NE(zoom->command(), nullptr);
    EXPECT_EQ(zoom->label(), "Zoom to Fit");
    EXPECT_EQ(zoom->command()->explicit_id(), "chart.zoom_to_fit");
#if defined(__APPLE__)
    EXPECT_EQ(zoom->shortcut_text(), "Cmd+1");
#else
    EXPECT_EQ(zoom->shortcut_text(), "Ctrl+1");
#endif
    ASSERT_NE(autorange, nullptr);
    ASSERT_NE(autorange->command(), nullptr);
#if defined(__APPLE__)
    EXPECT_EQ(autorange->shortcut_text(), "Cmd+2");
#else
    EXPECT_EQ(autorange->shortcut_text(), "Ctrl+2");
#endif
    ASSERT_NE(abscissa, nullptr);
    ASSERT_NE(abscissa->command(), nullptr);
#if defined(__APPLE__)
    EXPECT_EQ(abscissa->shortcut_text(), "Cmd+0");
#else
    EXPECT_EQ(abscissa->shortcut_text(), "Ctrl+0");
#endif
    // assert: the unavailable commands stay in the shared set while their rows hide
    ASSERT_NE(fft, nullptr);
    ASSERT_NE(fft->command(), nullptr);
    EXPECT_EQ(fft->command()->explicit_id(), "chart.calculate_fft");
    EXPECT_FALSE(fft->visible());
    ASSERT_NE(step, nullptr);
    ASSERT_NE(step->command(), nullptr);
    EXPECT_EQ(step->command()->explicit_id(), "chart.step_tool");
    EXPECT_FALSE(step->visible());
    // act: the presenter reports the availability of both commands
    view.set_fft_available(true);
    view.set_step_tool_available(true);
    // assert: the shared commands become visible and the bound rows follow
    EXPECT_TRUE(fft->visible());
    EXPECT_TRUE(step->visible());
    // act: the presenter withdraws the FFT availability again
    view.set_fft_available(false);
    // assert: the hidden command hides its row without leaving the shared command set
    EXPECT_FALSE(fft->visible());
    EXPECT_FALSE(fft->command()->state().visible);
}

TEST(StudioChartViewChecks, the_chart_menu_keeps_move_rows_disabled_at_stack_edges) {
    // arrange: a view over a single cartesian chart with a command sink
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 20.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 240.0f;
    view.set_frames({frame});
    int commands = 0;
    view.set_on_chart_command([&commands](studio::ChartCommand, std::size_t) {
        // the sink counts every command that reaches the presenter path
        commands++;
    });
    // act: build the context menu for the only chart
    const std::unique_ptr<albor::Menu> menu = view.build_context_menu(engine, text, 0);
    // find the chart submenu row
    albor::MenuItem* chart_row = nullptr;
    for (const auto& child : menu->children()) {
        // only rows carry submenus at the top level
        auto* item = dynamic_cast<albor::MenuItem*>(child.get());
        // the chart stack row is the one that opens the nested menu
        if (item != nullptr && item->identity().explicit_id == "chart_menu_chart")
            chart_row = item;
    }
    ASSERT_NE(chart_row, nullptr);
    ASSERT_NE(chart_row->submenu(), nullptr);
    // find both move rows inside the chart submenu
    albor::MenuItem* move_up = nullptr;
    albor::MenuItem* move_down = nullptr;
    for (const auto& child : chart_row->submenu()->children()) {
        // only rows carry commands inside the stack submenu
        auto* item = dynamic_cast<albor::MenuItem*>(child.get());
        // the move rows stay in place at every stack edge
        if (item != nullptr && item->identity().explicit_id == "chart_menu_move_chart_up")
            move_up = item;
        if (item != nullptr && item->identity().explicit_id == "chart_menu_move_chart_down")
            move_down = item;
    }
    // assert: both move rows stay visible and disabled on a single chart
    ASSERT_NE(move_up, nullptr);
    ASSERT_NE(move_down, nullptr);
    EXPECT_TRUE(move_up->visible());
    EXPECT_TRUE(move_down->visible());
    EXPECT_TRUE(move_up->disabled());
    EXPECT_TRUE(move_down->disabled());
    // assert: the command state refuses the activation and the presenter sink never runs
    EXPECT_FALSE(move_up->semantic_node().invoke("activate"));
    EXPECT_FALSE(move_down->semantic_node().invoke("activate"));
    EXPECT_EQ(commands, 0);
    // act: the panel receives a second chart while the same menu targets the first one
    view.set_frames({frame, frame});
    // assert: the live rows follow the command state of the first chart
    EXPECT_TRUE(move_up->disabled());
    EXPECT_FALSE(move_down->disabled());
    // act: a later menu opens over the last chart
    const std::unique_ptr<albor::Menu> last = view.build_context_menu(engine, text, 1);
    ASSERT_NE(last, nullptr);
    // assert: the shared command state disables the move down on the last chart
    EXPECT_FALSE(move_up->disabled());
    EXPECT_TRUE(move_down->disabled());
    // act: the stack shrinks below the target the menu last named
    view.set_frames({frame});
    // assert: the target clamps to the remaining chart and both moves disable at the edges
    EXPECT_TRUE(move_up->disabled());
    EXPECT_TRUE(move_down->disabled());
}

TEST(StudioChartViewChecks, the_chart_menu_skips_disabled_move_rows_in_traversal_and_hits) {
    // arrange: a view over one cartesian chart
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    view.set_frames({frame});
    // arrange: the menu sits inside a wider root, which is the cascade's space
    albor::ColumnLayout root;
    auto menu = view.build_context_menu(engine, text, 0);
    albor::Menu* menu_ptr = menu.get();
    root.add_child(std::move(menu));
    root.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 300.0f, .height = 200.0f}));
    albor::Size measured{};
    menu_ptr->measure(albor::SizeConstraints::unconstrained(), measured);
    menu_ptr->arrange(albor::Rect::from_origin_size(albor::Point{.x = 10.0f, .y = 10.0f}, albor::Size{.width = 120.0f, .height = 160.0f}));
    // find the chart stack submenu row
    albor::MenuItem* chart_row = nullptr;
    for (const auto& child : menu_ptr->children()) {
        // only rows carry submenus at the top level
        auto* item = dynamic_cast<albor::MenuItem*>(child.get());
        // the chart stack row is the one that opens the nested menu
        if (item != nullptr && item->identity().explicit_id == "chart_menu_chart")
            chart_row = item;
    }
    ASSERT_NE(chart_row, nullptr);
    ASSERT_NE(chart_row->submenu(), nullptr);
    // act: open the chart submenu which the row owns
    chart_row->open_submenu();
    // find the enabled and disabled rows inside the chart submenu
    albor::MenuItem* add_chart = nullptr;
    albor::MenuItem* move_up = nullptr;
    albor::MenuItem* move_down = nullptr;
    albor::MenuItem* delete_chart = nullptr;
    for (const auto& child : chart_row->submenu()->children()) {
        // only rows carry commands inside the stack submenu
        auto* item = dynamic_cast<albor::MenuItem*>(child.get());
        // each row is recorded under the identity the automation addresses
        if (item == nullptr)
            continue;
        const std::string& id = item->identity().explicit_id;
        if (id == "chart_menu_add_chart")
            add_chart = item;
        else if (id == "chart_menu_move_chart_up")
            move_up = item;
        else if (id == "chart_menu_move_chart_down")
            move_down = item;
        else if (id == "chart_menu_delete_chart")
            delete_chart = item;
    }
    ASSERT_NE(add_chart, nullptr);
    ASSERT_NE(move_up, nullptr);
    ASSERT_NE(move_down, nullptr);
    ASSERT_NE(delete_chart, nullptr);
    // assert: the disabled move rows reject the pointer while the enabled rows accept it
    const albor::Point move_up_center{.x = move_up->bounds().x + move_up->bounds().width * 0.5f, .y = move_up->bounds().y + move_up->bounds().height * 0.5f};
    const albor::Point move_down_center{.x = move_down->bounds().x + move_down->bounds().width * 0.5f, .y = move_down->bounds().y + move_down->bounds().height * 0.5f};
    const albor::Point add_chart_center{.x = add_chart->bounds().x + add_chart->bounds().width * 0.5f, .y = add_chart->bounds().y + add_chart->bounds().height * 0.5f};
    const albor::Point delete_chart_center{.x = delete_chart->bounds().x + delete_chart->bounds().width * 0.5f, .y = delete_chart->bounds().y + delete_chart->bounds().height * 0.5f};
    EXPECT_FALSE(move_up->hit_test(move_up_center));
    EXPECT_FALSE(move_down->hit_test(move_down_center));
    EXPECT_TRUE(add_chart->hit_test(add_chart_center));
    EXPECT_TRUE(delete_chart->hit_test(delete_chart_center));
    // assert: the submenu opens on its first enabled row
    EXPECT_TRUE(chart_row->expanded());
    EXPECT_TRUE(add_chart->focused());
    // act: the down arrow walks to the next enabled row
    albor::Event down{.kind = albor::EventKind::KeyDown, .key = albor::Key::ArrowDown};
    menu_ptr->dispatch_event(down);
    // assert: the disabled move rows are skipped and the delete row takes the focus
    EXPECT_TRUE(down.handled);
    EXPECT_TRUE(delete_chart->focused());
    EXPECT_FALSE(move_up->focused());
    EXPECT_FALSE(move_down->focused());
    // act: the up arrow walks back to the first enabled row
    albor::Event up{.kind = albor::EventKind::KeyDown, .key = albor::Key::ArrowUp};
    menu_ptr->dispatch_event(up);
    // assert: the disabled move rows are skipped again and the add row takes the focus
    EXPECT_TRUE(up.handled);
    EXPECT_TRUE(add_chart->focused());
    EXPECT_FALSE(move_up->focused());
    EXPECT_FALSE(move_down->focused());
}

TEST(StudioChartViewChecks, the_chart_stack_submenu_carries_stable_ids_and_command_state) {
    // arrange: a view over two cartesian charts
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 150.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 10.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 120.0f;
    view.set_frames({frame, frame});
    // act: build the context menu for the first chart
    const std::unique_ptr<albor::Menu> menu = view.build_context_menu(engine, text, 0);
    // find the chart stack submenu row
    albor::MenuItem* chart_row = nullptr;
    for (const auto& child : menu->children()) {
        // a submenu row carries the branch
        auto* item = dynamic_cast<albor::MenuItem*>(child.get());
        // the chart stack branch owns the stable row id
        if (item != nullptr && item->identity().explicit_id == "chart_menu_chart")
            chart_row = item;
    }
    // assert: the chart branch opens the nested submenu the framework places
    ASSERT_NE(chart_row, nullptr);
    EXPECT_EQ(chart_row->label(), "Chart");
    ASSERT_NE(chart_row->submenu(), nullptr);
    EXPECT_EQ(chart_row->submenu()->identity().explicit_id, "chart_menu_chart_menu");
    // find the child rows the chart branch presents
    albor::MenuItem* add_chart = nullptr;
    albor::MenuItem* move_up = nullptr;
    albor::MenuItem* move_down = nullptr;
    albor::MenuItem* delete_chart = nullptr;
    for (const auto& child : chart_row->submenu()->children()) {
        // only rows carry the stack commands
        auto* item = dynamic_cast<albor::MenuItem*>(child.get());
        // the stable id names each row the menu exposes
        if (item == nullptr)
            continue;
        // each row is recorded under the identity the automation addresses
        const std::string& id = item->identity().explicit_id;
        if (id == "chart_menu_add_chart")
            add_chart = item;
        else if (id == "chart_menu_move_chart_up")
            move_up = item;
        else if (id == "chart_menu_move_chart_down")
            move_down = item;
        else if (id == "chart_menu_delete_chart")
            delete_chart = item;
    }
    // assert: every stack row carries its stable id, label and bound command
    ASSERT_NE(add_chart, nullptr);
    ASSERT_NE(add_chart->command(), nullptr);
    EXPECT_EQ(add_chart->label(), "Add Chart");
    EXPECT_EQ(add_chart->command()->explicit_id(), "chart.add_chart");
    ASSERT_NE(move_up, nullptr);
    ASSERT_NE(move_up->command(), nullptr);
    EXPECT_EQ(move_up->label(), "Move Chart Up");
    EXPECT_EQ(move_up->command()->explicit_id(), "chart.move_chart_up");
    ASSERT_NE(move_down, nullptr);
    ASSERT_NE(move_down->command(), nullptr);
    EXPECT_EQ(move_down->label(), "Move Chart Down");
    EXPECT_EQ(move_down->command()->explicit_id(), "chart.move_chart_down");
    ASSERT_NE(delete_chart, nullptr);
    ASSERT_NE(delete_chart->command(), nullptr);
    EXPECT_EQ(delete_chart->label(), "Delete Chart");
    EXPECT_EQ(delete_chart->command()->explicit_id(), "chart.delete_chart");
    // assert: the command state enables the applicable moves for the first chart
    EXPECT_TRUE(move_up->disabled());
    EXPECT_FALSE(move_down->disabled());
    EXPECT_FALSE(add_chart->disabled());
    EXPECT_FALSE(delete_chart->disabled());
}

TEST(StudioChartViewChecks, the_chart_menu_card_resolves_from_the_installed_theme) {
    // arrange: a themed view over one cartesian chart
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    albor::Theme theme;
    theme.set_panel_background(albor::Color::rgb(0.2f, 0.3f, 0.4f));
    theme.set_panel_radius(9.0f);
    theme.set_panel_border_width(2.0f);
    theme.set_panel_border(albor::Color::rgb(0.4f, 0.5f, 0.6f));
    const albor::Shadow cast{albor::Color::rgba(0.0f, 0.0f, 0.0f, 0.3f), albor::Point{.x = 0.0f, .y = 3.0f}, 7.0f};
    theme.set_panel_shadow(cast);
    view.set_theme(&theme);
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    view.set_frames({frame});
    // act: build the context menu over the installed theme
    const std::unique_ptr<albor::Menu> menu = view.build_context_menu(engine, text, 0);
    // assert: every card token resolves from the theme rather than an authored plate
    EXPECT_EQ(menu->theme(), &theme);
    EXPECT_EQ(menu->background(), albor::Color::rgb(0.2f, 0.3f, 0.4f));
    EXPECT_FLOAT_EQ(menu->corner_radius(), 9.0f);
    EXPECT_FLOAT_EQ(menu->border_width(), 2.0f);
    EXPECT_EQ(menu->border_color(), albor::Color::rgb(0.4f, 0.5f, 0.6f));
    EXPECT_EQ(menu->shadow(), cast);
    EXPECT_FLOAT_EQ(menu->shadow_reach(), cast.reach());
    // act: the theme changes its panel face after the menu was built
    theme.set_panel_background(albor::Color::rgb(0.5f, 0.6f, 0.7f));
    // assert: the card follows the theme, which proves no authored face replaced it
    EXPECT_EQ(menu->background(), albor::Color::rgb(0.5f, 0.6f, 0.7f));
}

TEST(StudioChartViewChecks, a_shortcut_table_command_reaches_the_presenter_path) {
    // arrange: a view over two cartesian charts with a command sink
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    view.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 150.0f;
    view.set_frames({frame, frame});
    studio::ChartCommand invoked = studio::ChartCommand::DeleteChart;
    std::size_t invoked_index = 99;
    int calls = 0;
    view.set_on_chart_command([&](const studio::ChartCommand command, const std::size_t index) {
        // the sink records the command and the chart index the presenter would receive
        invoked = command;
        invoked_index = index;
        calls++;
    });
    // act: build the menu for the second chart and bind its zoom row
    const std::unique_ptr<albor::Menu> menu = view.build_context_menu(engine, text, 1);
    albor::MenuItem* zoom = nullptr;
    for (const auto& child : menu->children()) {
        // only rows carry labels and commands
        auto* item = dynamic_cast<albor::MenuItem*>(child.get());
        // the accelerated zoom row is the one the test drives
        if (item != nullptr && item->identity().explicit_id == "chart_menu_zoom_to_fit")
            zoom = item;
    }
    ASSERT_NE(zoom, nullptr);
    ASSERT_NE(zoom->command(), nullptr);
#if defined(__APPLE__)
    EXPECT_EQ(zoom->shortcut_text(), "Cmd+1");
#else
    EXPECT_EQ(zoom->shortcut_text(), "Ctrl+1");
#endif
    // act: the semantic activation of the row runs its command on the targeted chart
    EXPECT_TRUE(zoom->semantic_node().invoke("activate"));
    // assert: the row route reaches the presenter path with the targeted chart
    EXPECT_EQ(invoked, studio::ChartCommand::ZoomToFit);
    EXPECT_EQ(invoked_index, 1U);
    EXPECT_EQ(calls, 1);
    // act: the command itself is the shortcut route the table binds
    EXPECT_EQ(zoom->command()->invoke(), albor::InvocationOutcome::Invoked);
    // assert: the shortcut route reaches the same presenter path
    EXPECT_EQ(invoked, studio::ChartCommand::ZoomToFit);
    EXPECT_EQ(invoked_index, 1U);
    EXPECT_EQ(calls, 2);
}

TEST(StudioChartViewChecks, a_chart_shortcut_routes_through_the_window_registry) {
    // arrange: a view in a tree whose input controller borrows the chart registry
    albor::BindingEngine engine;
    FakeTextEngine text;
    auto root = std::make_unique<albor::ColumnLayout>();
    auto charts = std::make_unique<studio::ChartView>(&engine, &text);
    studio::ChartView* view = charts.get();
    root->add_child(std::move(charts));
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 20.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 240.0f;
    view->set_frames({frame});
    albor::Size measured{};
    root->measure(albor::SizeConstraints::unconstrained(), measured);
    root->arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    studio::ChartCommand invoked = studio::ChartCommand::DeleteChart;
    std::size_t invoked_index = 99;
    int calls = 0;
    view->set_on_chart_command([&](const studio::ChartCommand command, const std::size_t index) {
        // the sink records the command the accelerator routed
        invoked = command;
        invoked_index = index;
        calls++;
    });
    albor::InputController input;
    input.attach(*root);
    input.set_command_registry(&view->command_registry());
    // act: the primary accelerator arrives at the window, not at a menu row
#if defined(__APPLE__)
    albor::Event key{.kind = albor::EventKind::KeyDown, .key = albor::Key::One, .modifiers = albor::Modifiers{.command = true}};
#else
    albor::Event key{.kind = albor::EventKind::KeyDown, .key = albor::Key::One, .modifiers = albor::Modifiers{.control = true}};
#endif
    input.deliver(key);
    // assert: the controller claimed the accelerator and the command reached the presenter for the chart
    EXPECT_EQ(input.shortcut_invocations(), 1U);
    EXPECT_EQ(invoked, studio::ChartCommand::ZoomToFit);
    EXPECT_EQ(invoked_index, 0U);
    EXPECT_EQ(calls, 1);
    // assert: the registry exposes the same accelerator a menu row displays
    EXPECT_NE(view->command_registry().find_shortcut(albor::Shortcut{.key = albor::Key::One, .modifiers = albor::Modifiers{.command = true}}), nullptr);
}

TEST(StudioChartViewChecks, pointer_hover_retargets_the_chart_shortcut) {
    // arrange: a view over two charts borrowing a window command registry
    albor::BindingEngine engine;
    FakeTextEngine text;
    albor::CommandRegistry registry;
    auto root = std::make_unique<albor::ColumnLayout>();
    auto charts = std::make_unique<studio::ChartView>(&engine, &text, nullptr, &registry);
    studio::ChartView* view = charts.get();
    root->add_child(std::move(charts));
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 20.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 240.0f;
    view->set_frames({frame, frame});
    view->arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    std::size_t invoked_index = 99;
    int calls = 0;
    view->set_on_chart_command([&](studio::ChartCommand, const std::size_t index) {
        // the sink records the chart the shortcut targeted
        invoked_index = index;
        calls++;
    });
    albor::InputController input;
    input.attach(*root);
    input.set_command_registry(&registry);
    // act: move the pointer over the second chart and press the zoom accelerator
    albor::Event move{.kind = albor::EventKind::PointerMove, .position = albor::Point{.x = 100.0f, .y = 225.0f}};
    view->dispatch_event(move);
#if defined(__APPLE__)
    albor::Event key{.kind = albor::EventKind::KeyDown, .key = albor::Key::One, .modifiers = albor::Modifiers{.command = true}};
#else
    albor::Event key{.kind = albor::EventKind::KeyDown, .key = albor::Key::One, .modifiers = albor::Modifiers{.control = true}};
#endif
    input.deliver(key);
    // assert: the borrowed registry routes the accelerator and the pointer retargeted it to the second chart
    EXPECT_EQ(&view->command_registry(), &registry);
    EXPECT_NE(registry.find_shortcut(albor::Shortcut{.key = albor::Key::One, .modifiers = albor::Modifiers{.command = true}}), nullptr);
    EXPECT_EQ(invoked_index, 1U);
    EXPECT_EQ(calls, 1);
}

TEST(StudioChartViewChecks, pointer_moves_outside_the_panel_clamp_the_chart_target) {
    // arrange: a view over two charts in a tree whose input controller borrows its registry
    albor::BindingEngine engine;
    FakeTextEngine text;
    auto root = std::make_unique<albor::ColumnLayout>();
    auto charts = std::make_unique<studio::ChartView>(&engine, &text);
    studio::ChartView* view = charts.get();
    root->add_child(std::move(charts));
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 20.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 240.0f;
    view->set_frames({frame, frame});
    view->arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    std::size_t invoked_index = 99;
    int calls = 0;
    view->set_on_chart_command([&](studio::ChartCommand, const std::size_t index) {
        // the sink records the chart the shortcut targeted
        invoked_index = index;
        calls++;
    });
    albor::InputController input;
    input.attach(*root);
    input.set_command_registry(&view->command_registry());
    // act: move above the panel and press the zoom accelerator
    albor::Event above{.kind = albor::EventKind::PointerMove, .position = albor::Point{.x = 100.0f, .y = -40.0f}};
    view->dispatch_event(above);
#if defined(__APPLE__)
    albor::Event first{.kind = albor::EventKind::KeyDown, .key = albor::Key::One, .modifiers = albor::Modifiers{.command = true}};
#else
    albor::Event first{.kind = albor::EventKind::KeyDown, .key = albor::Key::One, .modifiers = albor::Modifiers{.control = true}};
#endif
    input.deliver(first);
    // assert: the negative point clamps to the first chart
    EXPECT_EQ(invoked_index, 0U);
    EXPECT_EQ(calls, 1);
    // act: move below the panel and press the zoom accelerator again
    albor::Event below{.kind = albor::EventKind::PointerMove, .position = albor::Point{.x = 100.0f, .y = 340.0f}};
    view->dispatch_event(below);
#if defined(__APPLE__)
    albor::Event second{.kind = albor::EventKind::KeyDown, .key = albor::Key::One, .modifiers = albor::Modifiers{.command = true}};
#else
    albor::Event second{.kind = albor::EventKind::KeyDown, .key = albor::Key::One, .modifiers = albor::Modifiers{.control = true}};
#endif
    input.deliver(second);
    // assert: the point below the panel clamps to the last chart
    EXPECT_EQ(invoked_index, 1U);
    EXPECT_EQ(calls, 2);
}

TEST(StudioChartViewChecks, a_hidden_chart_panel_ignores_its_accelerator) {
    // arrange: a view over one chart in a tree whose input controller borrows its registry
    albor::BindingEngine engine;
    FakeTextEngine text;
    auto root = std::make_unique<albor::ColumnLayout>();
    auto charts = std::make_unique<studio::ChartView>(&engine, &text);
    studio::ChartView* view = charts.get();
    root->add_child(std::move(charts));
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    view->set_frames({frame});
    albor::Size measured{};
    root->measure(albor::SizeConstraints::unconstrained(), measured);
    root->arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    int calls = 0;
    view->set_on_chart_command([&calls](studio::ChartCommand, std::size_t) {
        // the sink counts every command that reaches the presenter path
        calls++;
    });
    albor::InputController input;
    input.attach(*root);
    input.set_command_registry(&view->command_registry());
    // act: the chart panel leaves the visible tree and the accelerator arrives
    view->set_visible(false);
#if defined(__APPLE__)
    albor::Event key{.kind = albor::EventKind::KeyDown, .key = albor::Key::One, .modifiers = albor::Modifiers{.command = true}};
#else
    albor::Event key{.kind = albor::EventKind::KeyDown, .key = albor::Key::One, .modifiers = albor::Modifiers{.control = true}};
#endif
    input.deliver(key);
    // assert: the controller claims the key while the hidden panel runs no command
    EXPECT_EQ(input.shortcut_invocations(), 1U);
    EXPECT_EQ(calls, 0);
}

TEST(StudioChartViewChecks, a_hidden_chart_panel_dismisses_its_open_menu_when_an_accelerator_arrives) {
    // arrange: a view whose context menu is open before the panel leaves the visible tree
    albor::BindingEngine engine;
    FakeTextEngine text;
    RecordingPopupHost host;
    auto view = std::make_unique<studio::ChartView>(&engine, &text);
    view->arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    view->set_frames({frame});
    int calls = 0;
    view->set_on_chart_command([&calls](studio::ChartCommand, std::size_t) {
        // the sink counts every command that reaches the presenter path
        calls++;
    });
    ASSERT_TRUE(view->request_context_menu(albor::Point{.x = 100.0f, .y = 100.0f}));
    view->set_visible(false);
    // act: the accelerator arrives while the hidden panel still owns an open menu
    albor::Command* command = view->command_registry().find_shortcut(albor::Shortcut{.key = albor::Key::One, .modifiers = albor::Modifiers{.command = true}});
    ASSERT_NE(command, nullptr);
    const albor::InvocationOutcome outcome = command->invoke();
    // assert: the menu hides while the hidden panel runs no chart command
    EXPECT_EQ(outcome, albor::InvocationOutcome::Invoked);
    EXPECT_EQ(host.closes, 1U);
    EXPECT_EQ(calls, 0);
    // step: release the view after the hidden accelerator dismissed its menu
    view.reset();
}

TEST(StudioChartViewChecks, the_chart_menu_opens_a_fresh_popup_with_the_card_cast_inset) {
    // arrange: a themed view over one cartesian chart and a recording popup host
    albor::BindingEngine engine;
    FakeTextEngine text;
    RecordingPopupHost host;
    auto view = std::make_unique<studio::ChartView>(&engine, &text);
    albor::Theme theme;
    theme.set_panel_background(albor::Color::rgb(0.2f, 0.3f, 0.4f));
    const albor::Shadow cast{albor::Color::rgba(0.0f, 0.0f, 0.0f, 0.3f), albor::Point{.x = 0.0f, .y = 3.0f}, 7.0f};
    theme.set_panel_shadow(cast);
    view->set_theme(&theme);
    view->arrange(albor::Rect::from_origin_size(albor::Point{.x = 10.0f, .y = 20.0f}, albor::Size{.width = 400.0f, .height = 300.0f}));
    ChartFrame frame;
    frame.frame_w = 400.0f;
    frame.frame_h = 300.0f;
    frame.plot_x = 50.0f;
    frame.plot_y = 20.0f;
    frame.plot_w = 300.0f;
    frame.plot_h = 240.0f;
    view->set_frames({frame});
    // act: ask the panel for the context menu at an owner window point
    ASSERT_TRUE(view->request_context_menu(albor::Point{.x = 110.0f, .y = 100.0f}));
    // assert: one popup opened through the cast inset path at a 1x1 anchor in owner space
    EXPECT_EQ(host.opens, 1U);
    EXPECT_EQ(host.anchor, view.get());
    EXPECT_FLOAT_EQ(host.anchor_rect.x, 110.0f);
    EXPECT_FLOAT_EQ(host.anchor_rect.y, 100.0f);
    EXPECT_FLOAT_EQ(host.anchor_rect.width, 1.0f);
    EXPECT_FLOAT_EQ(host.anchor_rect.height, 1.0f);
    EXPECT_FLOAT_EQ(host.content_inset, cast.reach());
    EXPECT_EQ(host.background, albor::Color::rgb(0.2f, 0.3f, 0.4f));
    ASSERT_TRUE(static_cast<bool>(host.builder));
    // act: build the popup tree the host would present
    std::unique_ptr<albor::UiNode> tree = host.builder(engine, text);
    // assert: the popup menu is the card the popup presents and keeps its stable identity
    auto* card = dynamic_cast<albor::Menu*>(tree.get());
    ASSERT_NE(card, nullptr);
    EXPECT_EQ(card->theme(), &theme);
    EXPECT_EQ(card->identity().explicit_id, "chart_menu");
    // act: a second request replaces the surface with a fresh popup
    ASSERT_TRUE(view->request_context_menu(albor::Point{.x = 210.0f, .y = 100.0f}));
    // assert: the first surface was destroyed and a fresh one opened without reusing a show
    EXPECT_EQ(host.opens, 2U);
    EXPECT_EQ(host.destroys, 1U);
    EXPECT_EQ(host.shows, 0U);
    EXPECT_FLOAT_EQ(host.anchor_rect.x, 210.0f);
    // step: release the popup tree before the view destroys its shared commands
    tree.reset();
    // step: destroy the view, which releases the popup it owns
    view.reset();
    // assert: the view destruction released the live popup surface
    EXPECT_EQ(host.destroys, 2U);
}
