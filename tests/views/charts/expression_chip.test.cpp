#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>

#include <gtest/gtest.h>

#include "albor/application/tooltip_controller.h"
#include "albor/core/paint.h"
#include "albor/render/shaped_run.h"
#include "albor/runtime/binding_engine.h"
#include "albor/text/text_engine.h"
#include "albor/ui/tooltip_view.h"
#include "albor/ui/ui_node.h"
#include "views/charts/add_plot_widgets.h"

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
            // ignore the ceiling, because chip labels are single line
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
} // namespace

TEST(StudioExpressionChipChecks, a_cell_narrower_than_the_ellipsis_elides_a_multibyte_label) {
    // arrange: a chip whose label starts with a two-byte character and no room for the ellipsis
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ExpressionChip chip(&engine, &text, "\u00B5V(out)", "V(out)", albor::Color::rgba(0.4f, 0.6f, 0.9f, 1.0f), true, "chip");
    // act: arrange the chip into a cell that leaves less room than the ellipsis needs
    chip.arrange(albor::Rect::from_origin_size(albor::Point{}, albor::Size{.width = 55.0f, .height = 32.0f}));
    // assert: the chip keeps its cell and the fit terminates
    EXPECT_FLOAT_EQ(chip.bounds().width, 55.0f);
}

TEST(StudioExpressionChipChecks, a_chip_tooltip_carries_the_full_expression_name) {
    // arrange: a chip whose visible label is scope-relative while the full name carries the scope path
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ExpressionChip chip(&engine, &text, "V(1)", "V(XU1:1)", albor::Color::rgba(0.4f, 0.6f, 0.9f, 1.0f), true, "chip");
    // act: arrange the chip into a cell that elides the label
    chip.arrange(albor::Rect::from_origin_size(albor::Point{}, albor::Size{.width = 55.0f, .height = 32.0f}));
    // assert: the tooltip still reveals the full expression name
    EXPECT_EQ(chip.tooltip(), "V(XU1:1)");
}

TEST(StudioExpressionChipChecks, a_chip_without_a_full_name_uses_its_label_as_the_tooltip) {
    // arrange: a chip built without a full expression name
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ExpressionChip chip(&engine, &text, "V(1)", "", albor::Color::rgba(0.4f, 0.6f, 0.9f, 1.0f), false, "chip");
    // act: read the hover text the chip carries
    const std::string& tooltip = chip.tooltip();
    // assert: the visible label becomes the tooltip
    EXPECT_EQ(tooltip, "V(1)");
}

TEST(StudioExpressionChipChecks, a_flat_chip_keeps_its_name_as_the_tooltip) {
    // arrange: a chip whose visible label is already the full expression name
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ExpressionChip chip(&engine, &text, "V(1) * 2", "V(1) * 2", albor::Color::rgba(0.4f, 0.6f, 0.9f, 1.0f), false, "chip");
    // act: read the hover text the chip carries
    const std::string& tooltip = chip.tooltip();
    // assert: the tooltip carries the full expression name
    EXPECT_EQ(tooltip, "V(1) * 2");
}

TEST(StudioExpressionChipChecks, hovering_an_elided_chip_presents_the_full_expression_name) {
    // arrange: an elided chip mounted under a viewport-sized root with its tooltip controller
    albor::BindingEngine engine;
    FakeTextEngine text;
    albor::UiNode root;
    root.arrange(albor::Rect::from_origin_size(albor::Point{}, albor::Size{.width = 300.0f, .height = 200.0f}));
    root.add_child(std::make_unique<studio::ExpressionChip>(&engine, &text, "V(SOME_VERY_LONG_NAME)", "V(XU1:SOME_VERY_LONG_NAME)", albor::Color::rgba(0.4f, 0.6f, 0.9f, 1.0f), true, "chip"));
    auto* chip = dynamic_cast<studio::ExpressionChip*>(root.child_at(0));
    ASSERT_NE(chip, nullptr);
    chip->arrange(albor::Rect::from_origin_size(albor::Point{.x = 10.0f, .y = 10.0f}, albor::Size{.width = 120.0f, .height = 32.0f}));
    albor::TooltipController tips(root, text);
    // act: hover the chip and run the tooltip arm delay
    tips.set_target(chip);
    tips.advance(albor::TooltipController::ARM_DELAY);
    // assert: the presented bubble carries the full expression name
    ASSERT_EQ(root.overlays().size(), 1U);
    const auto* view = dynamic_cast<const albor::TooltipView*>(root.overlays().front().get());
    ASSERT_NE(view, nullptr);
    EXPECT_EQ(view->text(), "V(XU1:SOME_VERY_LONG_NAME)");
}

TEST(StudioScopeChipChecks, a_scope_chip_tooltip_names_the_scope_and_count) {
    // arrange: a scope chip that drills into a subcircuit holding three expressions
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ScopeChip chip(&engine, &text, "XU1", "subcircuit", 3, "chip");
    // act: read the hover text the chip carries
    const std::string& tooltip = chip.tooltip();
    // assert: the tooltip names the scope and how many expressions it holds
    EXPECT_EQ(tooltip, "Open XU1 (3 expressions)");
}
