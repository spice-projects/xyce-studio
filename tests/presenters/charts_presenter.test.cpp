#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <gtest/gtest.h>

#include "albor/render/shaped_run.h"
#include "albor/runtime/binding_engine.h"
#include "albor/text/text_engine.h"
#include "charts/chart_engine.h"
#include "charts/fft_selection.h"
#include "io/xyce_output_file.h"
#include "presenters/charts_presenter.h"
#include "presenters/run_output.h"
#include "views/charts/chart_view.h"
#include "views/charts/fourier_results_view.h"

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
} // namespace

TEST(StudioChartsPresenterChecks, an_empty_presenter_reports_no_dataset) {
    // arrange: a presenter over a chart view with no dataset
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    // assert: the empty presenter reports nothing to select or close
    EXPECT_FALSE(presenter.has_dataset());
    EXPECT_EQ(presenter.dataset_count(), 0U);
    EXPECT_EQ(presenter.active_dataset(), 0U);
    EXPECT_EQ(presenter.active_dataset_id(), -1);
    EXPECT_EQ(presenter.chart_count(), 0U);
}

TEST(StudioChartsPresenterChecks, dataset_accessors_are_empty_past_the_last_tab) {
    // arrange: a presenter with no dataset
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    // assert: a tab past the set has no title and no close affordance
    EXPECT_TRUE(presenter.dataset_title(0).empty());
    EXPECT_TRUE(presenter.dataset_title(7).empty());
    EXPECT_FALSE(presenter.dataset_closable(0));
    EXPECT_FALSE(presenter.dataset_closable(7));
    EXPECT_TRUE(presenter.title().empty());
}

TEST(StudioChartsPresenterChecks, closing_a_missing_dataset_does_nothing) {
    // arrange: a presenter with no dataset
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    // act: close a tab that does not exist
    presenter.close_dataset(0);
    // assert: the empty state is untouched
    EXPECT_FALSE(presenter.has_dataset());
    EXPECT_EQ(presenter.dataset_count(), 0U);
    EXPECT_EQ(presenter.active_dataset(), 0U);
}

TEST(StudioChartsPresenterChecks, activating_a_missing_dataset_does_nothing) {
    // arrange: a presenter with no dataset
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    // act: select a tab that does not exist
    presenter.activate_dataset(3);
    // assert: the empty state is untouched
    EXPECT_FALSE(presenter.has_dataset());
    EXPECT_EQ(presenter.active_dataset(), 0U);
    EXPECT_EQ(presenter.active_dataset_id(), -1);
}

TEST(StudioChartsPresenterChecks, closing_every_dataset_releases_the_tabs) {
    // arrange: a parsed csv dataset
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-close-all";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    const std::filesystem::path dataset = root / "run.csv";
    {
        std::ofstream file(dataset);
        file << "TIME,V(1)\n0,0\n1,1\n2,2\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    ASSERT_TRUE(presenter.show_file(dataset));
    ASSERT_EQ(presenter.dataset_count(), 1U);
    int changed = 0;
    presenter.set_on_tabs_changed([&] { changed++; });
    // act: a new netlist document closes every output tab
    presenter.close_all_datasets();
    // assert: the dataset, its identity and its charts are gone
    EXPECT_EQ(presenter.dataset_count(), 0U);
    EXPECT_FALSE(presenter.has_dataset());
    EXPECT_EQ(presenter.active_dataset_id(), -1);
    EXPECT_EQ(presenter.chart_count(), 0U);
    EXPECT_GE(changed, 1);
    // release the scratch file
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, the_fft_selection_offers_the_chart_series_and_apply_appends_a_dataset) {
    // arrange: a transient csv with one real signal
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-fft";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    const std::filesystem::path dataset = root / "tran-fft.csv";
    {
        std::ofstream file(dataset);
        file << "TIME,V(1)\n";
        for (int index = 0; index < 16; ++index)
            file << index * 0.001 << "," << (index % 2 == 0 ? 1.0 : 0.0) << "\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    ASSERT_TRUE(presenter.show_file(dataset));
    // act: read the transform the dialog would open with
    const std::optional<studio::FftSelectionState> selection = presenter.fft_selection(0);
    // assert: the chart's real series is offered over the dataset range
    ASSERT_TRUE(selection.has_value());
    ASSERT_EQ(selection->expressions.size(), 1U);
    EXPECT_EQ(selection->expressions[0].name, "V(1)");
    EXPECT_DOUBLE_EQ(selection->all_from, 0.0);
    EXPECT_DOUBLE_EQ(selection->all_to, 0.015);
    // act: apply a small rectangular transform
    studio::FftRequest request;
    request.expressions = {"V(1)"};
    request.from = 0.0;
    request.to = 0.015;
    request.points = 8;
    request.window = fft::WindowFunction::RECTANGULAR;
    presenter.apply_fft(request);
    // assert: the transform joins the tab set as its own dataset
    ASSERT_EQ(presenter.dataset_count(), 2U);
    EXPECT_NE(presenter.dataset_title(1).rfind("FFT: Rectangular", 0), std::string::npos);
    EXPECT_EQ(presenter.active_dataset(), 1U);
    // release the scratch file
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, a_fourier_output_opens_as_its_results_table) {
    // arrange: a Fourier analysis file carrying one signal and two harmonics
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-fourier";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    const std::filesystem::path dataset = root / "run.four0";
    {
        std::ofstream file(dataset);
        file << "Fourier analysis for V(1):\n";
        file << "  No. Harmonics: 2, THD: 4.356800e+01, Gridsize: 200, Interpolation Type: Cubic Spline\n";
        file << "    Harmonic       Frequency       Magnitude           Phase       Norm. Mag     Norm. Phase\n";
        file << "           0    0.000000e+00    3.125000e-01    0.000000e+00    0.000000e+00    0.000000e+00\n";
        file << "           1    1.000000e+03    5.000000e+00    0.000000e+00    1.000000e+00    0.000000e+00\n";
        file << "\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    // act: open the Fourier analysis output
    ASSERT_TRUE(presenter.show_file(dataset));
    // assert: the dataset is active and presented as a table, which builds no chart
    ASSERT_EQ(presenter.dataset_count(), 1U);
    EXPECT_EQ(presenter.active_dataset(), 0U);
    EXPECT_TRUE(presenter.fourier_active());
    EXPECT_EQ(presenter.chart_count(), 0U);
    EXPECT_EQ(presenter.dataset_title(0), "FOUR: 1000 Hz");
    // assert: the table lists the blocks the file carries
    EXPECT_EQ(results.block_count(), 1U);
    // assert: the live bridge lists the dataset and serves its Fourier tables
    const std::vector<studio::LiveDatasetDescriptor> descriptors = presenter.live_datasets();
    ASSERT_EQ(descriptors.size(), 1U);
    EXPECT_TRUE(descriptors[0].fourier_available);
    const std::optional<std::vector<fourier::SignalTable>> tables = presenter.live_fourier_tables(descriptors[0].id);
    ASSERT_TRUE(tables.has_value());
    ASSERT_EQ(tables->size(), 1U);
    EXPECT_EQ(tables->front().signal, "V(1)");
    // act: close the dataset
    presenter.close_dataset(0);
    // assert: the table surface is no longer active and holds no block
    EXPECT_FALSE(presenter.fourier_active());
    EXPECT_EQ(results.block_count(), 0U);
    // release the scratch file
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, a_loaded_dataset_is_listed_with_its_signals) {
    // arrange: a parsed csv dataset with one signal
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-live-list";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    const std::filesystem::path dataset = root / "run.csv";
    {
        std::ofstream file(dataset);
        file << "TIME,V(1)\n0,0\n1,1\n2,2\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    ASSERT_TRUE(presenter.show_file(dataset));
    // act: list the datasets the live bridge serves
    const std::vector<studio::LiveDatasetDescriptor> descriptors = presenter.live_datasets();
    // assert: the listing names the dataset, its abscissa and its signal
    ASSERT_EQ(descriptors.size(), 1U);
    EXPECT_EQ(descriptors[0].id, presenter.active_dataset_id());
    EXPECT_EQ(descriptors[0].title, "run");
    EXPECT_EQ(descriptors[0].revision, 1U);
    EXPECT_EQ(descriptors[0].abscissa.name, "TIME");
    EXPECT_EQ(descriptors[0].abscissa.unit, "s");
    EXPECT_EQ(descriptors[0].abscissa.samples, 3U);
    ASSERT_EQ(descriptors[0].expressions.size(), 1U);
    EXPECT_EQ(descriptors[0].expressions[0].name, "V(1)");
    EXPECT_EQ(descriptors[0].expressions[0].unit, "V");
    EXPECT_FALSE(descriptors[0].expressions[0].complex);
    EXPECT_EQ(descriptors[0].expressions[0].samples, 3U);
    EXPECT_EQ(descriptors[0].step_count, 1U);
    ASSERT_EQ(descriptors[0].charts.size(), 1U);
    EXPECT_EQ(descriptors[0].charts[0].steps, std::vector<std::size_t>{0});
    // release the scratch file
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, live_measure_computes_rms_over_the_selected_range) {
    // arrange: a parsed csv dataset with a three-sample ramp
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-live-measure";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    const std::filesystem::path dataset = root / "run.csv";
    {
        std::ofstream file(dataset);
        file << "TIME,V(1)\n0,0\n1,1\n2,2\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    ASSERT_TRUE(presenter.show_file(dataset));
    const std::vector<studio::LiveDatasetDescriptor> descriptors = presenter.live_datasets();
    ASSERT_EQ(descriptors.size(), 1U);
    // arrange: a range measurement request over the active dataset
    studio::LiveMeasureRequest request;
    request.dataset_id = descriptors[0].id;
    request.expression = "V(1)";
    request.operation = "rms";
    request.revision = descriptors[0].revision;
    request.from = 1.0;
    request.to = 2.0;
    // act: measure the expression
    const studio::LiveMeasureResult result = presenter.live_measure(request);
    // assert: the range RMS and its metadata are returned
    EXPECT_EQ(result.status, studio::LiveMeasureResult::Status::Ok);
    EXPECT_DOUBLE_EQ(result.value, std::sqrt(2.5));
    EXPECT_EQ(result.unit, "V");
    EXPECT_FALSE(result.analysis.empty());
    EXPECT_EQ(result.revision, descriptors[0].revision);
    EXPECT_EQ(result.formatted, "1.58V");
    // act / assert: a stale revision, unknown expression and unsupported operation fail
    studio::LiveMeasureRequest stale = request;
    stale.revision = descriptors[0].revision + 1;
    EXPECT_EQ(presenter.live_measure(stale).status, studio::LiveMeasureResult::Status::Stale);
    studio::LiveMeasureRequest unknown = request;
    unknown.expression = "V(9)";
    EXPECT_EQ(presenter.live_measure(unknown).status, studio::LiveMeasureResult::Status::InvalidExpression);
    studio::LiveMeasureRequest unsupported = request;
    unsupported.operation = "avg";
    EXPECT_EQ(presenter.live_measure(unsupported).status, studio::LiveMeasureResult::Status::UnsupportedOperation);
    studio::LiveMeasureRequest missing = request;
    missing.dataset_id = 99;
    EXPECT_EQ(presenter.live_measure(missing).status, studio::LiveMeasureResult::Status::NotFound);
    // act / assert: a complex derived expression uses its squared magnitude
    studio::LiveMeasureRequest complex = request;
    complex.expression = "V(1) * j";
    complex.from = std::nullopt;
    complex.to = std::nullopt;
    complex.revision = presenter.live_datasets()[0].revision;
    const studio::LiveMeasureResult complex_result = presenter.live_measure(complex);
    EXPECT_EQ(complex_result.status, studio::LiveMeasureResult::Status::Ok);
    EXPECT_DOUBLE_EQ(complex_result.value, std::sqrt(5.0 / 3.0));
    // act / assert: a small scaled value formats with an SI prefix
    studio::LiveMeasureRequest scaled = request;
    scaled.expression = "V(1) * 0.003";
    scaled.from = std::nullopt;
    scaled.to = std::nullopt;
    scaled.revision = presenter.live_datasets()[0].revision;
    const studio::LiveMeasureResult scaled_result = presenter.live_measure(scaled);
    EXPECT_EQ(scaled_result.status, studio::LiveMeasureResult::Status::Ok);
    EXPECT_EQ(scaled_result.formatted, "3.87mV");
    // act / assert: an out-of-range step is refused
    studio::LiveMeasureRequest step = request;
    step.step = 1;
    step.revision = presenter.live_datasets()[0].revision;
    EXPECT_EQ(presenter.live_measure(step).status, studio::LiveMeasureResult::Status::Failed);
    // release the scratch file
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, live_plot_adds_a_chart_and_rejects_stale_revisions) {
    // arrange: a parsed csv dataset with a three-sample ramp
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-live-plot";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    const std::filesystem::path dataset = root / "run.csv";
    {
        std::ofstream file(dataset);
        file << "TIME,V(1)\n0,0\n1,1\n2,2\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    ASSERT_TRUE(presenter.show_file(dataset));
    const std::vector<studio::LiveDatasetDescriptor> before = presenter.live_datasets();
    ASSERT_EQ(before.size(), 1U);
    const std::size_t charts_before = presenter.chart_count();
    // arrange: a plot request for a new derived expression
    studio::LivePlotRequest request;
    request.dataset_id = before[0].id;
    request.expressions = {"V(1) * 2"};
    request.mode = "new_chart";
    request.revision = before[0].revision;
    // act: create the chart
    const studio::LivePlotResult result = presenter.live_plot(request);
    // assert: the chart was added and the derived expression was recorded
    EXPECT_EQ(result.status, studio::LivePlotResult::Status::Ok);
    EXPECT_EQ(result.chart.kind, ChartKind::XY);
    EXPECT_EQ(result.chart.expressions, std::vector<std::string>{"V(1) * 2"});
    EXPECT_EQ(presenter.chart_count(), charts_before + 1);
    const std::vector<studio::LiveDatasetDescriptor> after = presenter.live_datasets();
    ASSERT_EQ(after.size(), 1U);
    EXPECT_NE(after[0].revision, before[0].revision);
    EXPECT_EQ(after[0].expressions.size(), 2U);
    // act / assert: a stale request is rejected without another chart
    studio::LivePlotRequest stale = request;
    stale.revision = before[0].revision;
    EXPECT_EQ(presenter.live_plot(stale).status, studio::LivePlotResult::Status::Stale);
    EXPECT_EQ(presenter.chart_count(), charts_before + 1);
    // act / assert: an invalid expression and unsupported mode are refused
    studio::LivePlotRequest invalid = request;
    invalid.revision = after[0].revision;
    invalid.expressions = {"bad("};
    EXPECT_EQ(presenter.live_plot(invalid).status, studio::LivePlotResult::Status::InvalidExpression);
    studio::LivePlotRequest unsupported = request;
    unsupported.revision = after[0].revision;
    unsupported.mode = "replace";
    EXPECT_EQ(presenter.live_plot(unsupported).status, studio::LivePlotResult::Status::UnsupportedOperation);
    // act: fail a multi-expression plot after one valid new expression
    const std::vector<studio::LiveDatasetDescriptor> current = presenter.live_datasets();
    studio::LivePlotRequest partial = request;
    partial.revision = current[0].revision;
    partial.expressions = {"V(1) * 3", "bad("};
    EXPECT_EQ(presenter.live_plot(partial).status, studio::LivePlotResult::Status::InvalidExpression);
    // assert: the appended expression still bumps the revision and adds no chart
    const std::vector<studio::LiveDatasetDescriptor> failed = presenter.live_datasets();
    ASSERT_EQ(failed.size(), 1U);
    EXPECT_NE(failed[0].revision, current[0].revision);
    EXPECT_EQ(failed[0].expressions.size(), current[0].expressions.size() + 1U);
    EXPECT_EQ(presenter.chart_count(), charts_before + 1);
    // release the scratch file
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, live_plot_add_mode_reuses_the_existing_chart) {
    // arrange: a parsed csv dataset whose initial chart can accept probe traces
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-live-plot-add";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    const std::filesystem::path dataset = root / "run.csv";
    {
        std::ofstream file(dataset);
        file << "TIME,V(1),V(2)\n0,0,1\n1,1,2\n2,2,3\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    ASSERT_TRUE(presenter.show_file(dataset));
    const std::vector<studio::LiveDatasetDescriptor> descriptors = presenter.live_datasets();
    ASSERT_EQ(descriptors.size(), 1U);
    const std::size_t charts_before = presenter.chart_count();
    ASSERT_EQ(charts_before, 1U);
    // act: add two probe expressions through the default add mode
    studio::LivePlotRequest request;
    request.dataset_id = descriptors[0].id;
    request.expressions = {"V(1) * 2"};
    request.revision = descriptors[0].revision;
    const studio::LivePlotResult first = presenter.live_plot(request);
    const std::vector<studio::LiveDatasetDescriptor> after_first = presenter.live_datasets();
    request.revision = after_first[0].revision;
    request.expressions = {"V(2) * 3"};
    const studio::LivePlotResult second = presenter.live_plot(request);
    // assert: both expressions share the existing chart without adding another
    EXPECT_EQ(first.status, studio::LivePlotResult::Status::Ok);
    EXPECT_EQ(second.status, studio::LivePlotResult::Status::Ok);
    EXPECT_EQ(presenter.chart_count(), charts_before);
    EXPECT_EQ(first.chart_index, 0U);
    EXPECT_EQ(second.chart_index, 0U);
    const std::vector<studio::LiveDatasetDescriptor> after = presenter.live_datasets();
    ASSERT_EQ(after.size(), 1U);
    ASSERT_EQ(after[0].charts.size(), 1U);
    EXPECT_EQ(after[0].charts[0].expressions.size(), 2U);
    // act: repeat the first expression and verify it is not duplicated
    request.revision = after[0].revision;
    request.expressions = {"V(1) * 2"};
    EXPECT_EQ(presenter.live_plot(request).status, studio::LivePlotResult::Status::Ok);
    EXPECT_EQ(presenter.chart_count(), charts_before);
    const std::vector<studio::LiveDatasetDescriptor> repeated = presenter.live_datasets();
    ASSERT_EQ(repeated.size(), 1U);
    ASSERT_EQ(repeated[0].charts.size(), 1U);
    EXPECT_EQ(repeated[0].charts[0].expressions.size(), 2U);
    // release the scratch file
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, the_live_snapshot_materializes_the_values) {
    // arrange: a parsed csv dataset with one signal
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-live-snapshot";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    const std::filesystem::path dataset = root / "run.csv";
    {
        std::ofstream file(dataset);
        file << "TIME,V(1)\n0,0\n1,1\n2,2\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    ASSERT_TRUE(presenter.show_file(dataset));
    const std::vector<studio::LiveDatasetDescriptor> descriptors = presenter.live_datasets();
    ASSERT_EQ(descriptors.size(), 1U);
    // act: materialize the dataset at the revision the listing read
    const std::optional<studio::LiveDatasetSnapshot> snapshot = presenter.live_dataset_snapshot(descriptors[0].id, descriptors[0].revision);
    // assert: the snapshot carries the abscissa and signal values
    ASSERT_TRUE(snapshot.has_value());
    ASSERT_EQ(snapshot->expressions.size(), 1U);
    const std::span<const double> abscissa = std::get<std::span<const double>>(snapshot->abscissa.values);
    const std::span<const double> signal = std::get<std::span<const double>>(snapshot->expressions[0].values);
    ASSERT_EQ(abscissa.size(), 3U);
    ASSERT_EQ(signal.size(), 3U);
    EXPECT_DOUBLE_EQ(abscissa[2], 2.0);
    EXPECT_DOUBLE_EQ(signal[2], 2.0);
    // assert: a stale revision names no snapshot
    EXPECT_FALSE(presenter.live_dataset_snapshot(descriptors[0].id, descriptors[0].revision + 1).has_value());
    // act: close the dataset while the snapshot is still read
    presenter.close_dataset(0);
    // assert: the snapshot keeps the materialized values alive
    EXPECT_DOUBLE_EQ(signal[2], 2.0);
    // release the scratch file
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, a_new_expression_bumps_the_dataset_revision) {
    // arrange: a parsed dataset whose chart resolves a new expression
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-live-expression";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    const std::filesystem::path dataset = root / "run.csv";
    {
        std::ofstream file(dataset);
        file << "TIME,V(1),V(2)\n0,0,1\n1,1,2\n2,2,3\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    ASSERT_TRUE(presenter.show_file(dataset));
    const std::vector<studio::LiveDatasetDescriptor> before = presenter.live_datasets();
    ASSERT_EQ(before.size(), 1U);
    const int dataset_id = before[0].id;
    const std::uint64_t revision = before[0].revision;
    ASSERT_EQ(before[0].expressions.size(), 2U);
    // act: resolve a custom expression, which the manager appends
    const std::optional<studio::PlotExpression> resolved = presenter.resolve_plot_expression(0, "V(1) * 2");
    // assert: the expression is listed and the revision changed
    ASSERT_TRUE(resolved.has_value());
    const std::vector<studio::LiveDatasetDescriptor> after = presenter.live_datasets();
    ASSERT_EQ(after.size(), 1U);
    ASSERT_EQ(after[0].expressions.size(), 3U);
    EXPECT_EQ(after[0].expressions[2].name, resolved->name);
    EXPECT_NE(after[0].revision, revision);
    // assert: the old snapshot no longer matches and the fresh one lists the expression
    EXPECT_FALSE(presenter.live_dataset_snapshot(dataset_id, revision).has_value());
    const std::optional<studio::LiveDatasetSnapshot> snapshot = presenter.live_dataset_snapshot(dataset_id, after[0].revision);
    ASSERT_TRUE(snapshot.has_value());
    EXPECT_EQ(snapshot->expressions.size(), 3U);
    // act: apply a second new expression through the plot selection
    ASSERT_TRUE(presenter.apply_plot_selection(0, {"V(1) * 3", "V(2)"}));
    // assert: the applied expression bumps the revision and rejects the previous snapshot
    const std::vector<studio::LiveDatasetDescriptor> selected = presenter.live_datasets();
    ASSERT_EQ(selected.size(), 1U);
    ASSERT_EQ(selected[0].expressions.size(), 4U);
    EXPECT_NE(selected[0].revision, after[0].revision);
    EXPECT_FALSE(presenter.live_dataset_snapshot(dataset_id, after[0].revision).has_value());
    // act: apply a valid expression followed by a refused one
    EXPECT_FALSE(presenter.apply_plot_selection(0, {"V(1) * 4", "bad("}));
    // assert: the expression the failed selection appended still bumps the revision
    const std::vector<studio::LiveDatasetDescriptor> failed = presenter.live_datasets();
    ASSERT_EQ(failed.size(), 1U);
    EXPECT_EQ(failed[0].expressions.size(), 5U);
    EXPECT_NE(failed[0].revision, selected[0].revision);
    // release the scratch file
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, a_scheme_flip_keeps_the_table_scrolled) {
    // arrange: a Fourier analysis output whose table is scrolled down
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-fourier-scheme";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    const std::filesystem::path dataset = root / "run.four0";
    {
        std::ofstream file(dataset);
        file << "Fourier analysis for V(1):\n";
        file << "  No. Harmonics: 6, THD: 4.356800e+01, Gridsize: 200, Interpolation Type: Cubic Spline\n";
        file << "    Harmonic       Frequency       Magnitude           Phase       Norm. Mag     Norm. Phase\n";
        for (int harmonic = 0; harmonic < 6; ++harmonic)
            file << "           " << harmonic << "    " << harmonic << ".000000e+03    5.000000e+00    0.000000e+00    1.000000e+00    0.000000e+00\n";
        file << "\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    ASSERT_TRUE(presenter.show_file(dataset));
    // the table fills a short page the test arranges
    results.arrange(albor::Rect::from_origin_size(albor::Point{.x = 0.0f, .y = 0.0f}, albor::Size{.width = 600.0f, .height = 160.0f}));
    ASSERT_GT(results.maximum_offset(), 0.0f);
    ASSERT_TRUE(results.scroll_to(30.0f));
    // act: the scheme flips to dark while the table is shown
    presenter.set_dark_mode(true);
    // assert: the repaint keeps the reader where they were
    EXPECT_FLOAT_EQ(results.offset(), 30.0f);
    // release the scratch file
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, switching_tabs_swaps_the_table_and_the_charts) {
    // arrange: a Fourier analysis output and a transient csv in one tab set
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-fourier-switch";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    const std::filesystem::path four_dataset = root / "run.four0";
    {
        std::ofstream file(four_dataset);
        file << "Fourier analysis for V(1):\n";
        file << "  No. Harmonics: 2, THD: 1.000000e+00, Gridsize: 200, Interpolation Type: Cubic Spline\n";
        file << "    Harmonic       Frequency       Magnitude           Phase       Norm. Mag     Norm. Phase\n";
        file << "           0    0.000000e+00    3.125000e-01    0.000000e+00    0.000000e+00    0.000000e+00\n";
        file << "           1    1.000000e+03    5.000000e+00    0.000000e+00    1.000000e+00    0.000000e+00\n";
        file << "\n";
    }
    const std::filesystem::path chart_dataset = root / "tran.csv";
    {
        std::ofstream file(chart_dataset);
        file << "TIME,V(1)\n0,0\n1,1\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    ASSERT_TRUE(presenter.show_file(four_dataset));
    ASSERT_TRUE(presenter.show_file(chart_dataset));
    // assert: the chart dataset of the second tab owns the canvas
    EXPECT_FALSE(presenter.fourier_active());
    EXPECT_EQ(presenter.chart_count(), 1U);
    // act: select the Fourier tab again
    presenter.activate_dataset(0);
    // assert: the table shows the blocks of the Fourier dataset again
    EXPECT_TRUE(presenter.fourier_active());
    EXPECT_EQ(results.block_count(), 1U);
    // act: select the chart tab again
    presenter.activate_dataset(1);
    // assert: the charts describe the chart dataset
    EXPECT_FALSE(presenter.fourier_active());
    EXPECT_EQ(presenter.chart_count(), 1U);
    // release the scratch files
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, discarding_run_companions_keeps_the_active_user_tab) {
    // arrange: a run that produced a primary and a Fourier companion, plus two user datasets
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-run-roles";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    {
        std::ofstream primary(root / "run.cir.csv");
        primary << "TIME,V(1)\n0,0\n1,1\n";
    }
    {
        std::ofstream four(root / "run.cir.four0");
        four << "Fourier analysis for V(1):\n";
        four << "  No. Harmonics: 2, THD: 1.000000e+00, Gridsize: 200, Interpolation Type: Cubic Spline\n";
        four << "    Harmonic       Frequency       Magnitude           Phase       Norm. Mag     Norm. Phase\n";
        four << "           0    0.000000e+00    3.125000e-01    0.000000e+00    0.000000e+00    0.000000e+00\n";
        four << "           1    1.000000e+03    5.000000e+00    0.000000e+00    1.000000e+00    0.000000e+00\n";
        four << "\n";
    }
    // the two user files the shell opened by hand
    const std::filesystem::path user_a = root / "user-a.csv";
    const std::filesystem::path user_b = root / "user-b.csv";
    {
        std::ofstream file(user_a);
        file << "TIME,V(1)\n0,0\n1,1\n";
    }
    {
        std::ofstream file(user_b);
        file << "TIME,V(1)\n0,0\n1,2\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    // the run configuration that produced both files
    studio::RunOutput output;
    output.config = SimulationConfig::from_xyce_directives({".TRAN 0 10m 1m", ".PRINT TRAN FORMAT=CSV V(1)", ".FOUR 1k V(1)"});
    output.netlist_path = root / "run.cir";
    output.working_directory = root;
    output.title = "run";
    const studio::RunOutputResult shown = presenter.show_run_output(output, nullptr);
    ASSERT_EQ(shown.outcome, studio::RunOutputOutcome::Primary);
    ASSERT_EQ(presenter.dataset_count(), 2U);
    ASSERT_TRUE(presenter.show_file(user_a));
    ASSERT_TRUE(presenter.show_file(user_b));
    ASSERT_EQ(presenter.dataset_count(), 4U);
    // the first user file is the tab the reader is looking at
    presenter.activate_dataset(2);
    const std::string active_title = presenter.dataset_title(presenter.active_dataset());
    // act: the next run discards the previous run's companion
    presenter.discard_run_companions();
    // assert: the erase sat before the active tab, which keeps the selection it had
    ASSERT_EQ(presenter.dataset_count(), 3U);
    EXPECT_EQ(presenter.active_dataset(), 1U);
    EXPECT_EQ(presenter.dataset_title(presenter.active_dataset()), active_title);
    // release the scratch files
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, a_new_window_request_hands_the_dataset_to_the_shell) {
    // arrange: a parsed csv dataset
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-new-window";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    const std::filesystem::path dataset = root / "run.csv";
    {
        std::ofstream file(dataset);
        file << "TIME,V(1)\n0,0\n1,1\n2,2\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    ASSERT_TRUE(presenter.show_file(dataset));
    // the shell records the dataset it is asked to open in a window
    std::shared_ptr<XyceOutputFile> handed;
    ChartKind handed_kind = ChartKind::SMITH;
    std::string handed_title;
    int requests = 0;
    presenter.set_on_new_window([&](std::shared_ptr<XyceOutputFile> file, const ChartKind kind, std::string title) {
        handed = std::move(file);
        handed_kind = kind;
        handed_title = std::move(title);
        requests++;
    });
    // act: run the command on the chart the menu targets
    presenter.run_chart_command(studio::ChartCommand::NewWindow, 0);
    // assert: the shell receives the dataset that was already parsed, with the kind and title of the tab
    ASSERT_NE(handed, nullptr);
    EXPECT_EQ(handed->filename(), dataset);
    EXPECT_EQ(handed_kind, ChartKind::XY);
    EXPECT_EQ(handed_title, presenter.dataset_title(0));
    EXPECT_EQ(requests, 1);
    // assert: the window that asked keeps its own tab
    EXPECT_EQ(presenter.dataset_count(), 1U);
    // act: run the command on a chart that does not exist
    presenter.run_chart_command(studio::ChartCommand::NewWindow, 7);
    // assert: a missing chart opens nothing
    EXPECT_EQ(requests, 1);
    // release the scratch file
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, an_adopted_dataset_opens_in_a_second_window) {
    // arrange: a csv dataset the first shell parsed
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-adopt";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    const std::filesystem::path dataset = root / "run.csv";
    {
        std::ofstream file(dataset);
        file << "TIME,V(1)\n0,0\n1,1\n2,2\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    ASSERT_TRUE(presenter.show_file(dataset));
    std::shared_ptr<XyceOutputFile> handed;
    ChartKind handed_kind = ChartKind::SMITH;
    std::string handed_title;
    presenter.set_on_new_window([&](std::shared_ptr<XyceOutputFile> file, const ChartKind kind, std::string title) {
        handed = std::move(file);
        handed_kind = kind;
        handed_title = std::move(title);
    });
    presenter.run_chart_command(studio::ChartCommand::NewWindow, 0);
    ASSERT_NE(handed, nullptr);
    // the second shell over its own surfaces
    albor::BindingEngine second_engine;
    FakeTextEngine second_text;
    studio::ChartView second_view(&second_engine, &second_text);
    studio::FourierResultsView second_results(&second_engine, &second_text);
    studio::ChartsPresenter second(second_view, second_results, second_text);
    // act: the second shell adopts the dataset the first handed over
    ASSERT_TRUE(second.adopt_file(handed, handed_kind, handed_title));
    // assert: the adopted dataset is the tab the second window shows
    EXPECT_EQ(second.dataset_count(), 1U);
    EXPECT_TRUE(second.has_dataset());
    EXPECT_EQ(second.active_dataset(), 0U);
    EXPECT_TRUE(second.dataset_closable(0));
    EXPECT_EQ(second.dataset_title(0), presenter.dataset_title(0));
    // assert: the fresh window opens one empty chart over the shared dataset
    EXPECT_EQ(second.chart_count(), 1U);
    const auto adopted = second.plot_selection(0);
    ASSERT_TRUE(adopted.has_value());
    EXPECT_TRUE(std::none_of(adopted->expressions.begin(), adopted->expressions.end(), [](const studio::PlotExpression& expression) { return expression.selected; }));
    // assert: both windows share the parsed file instead of reading it twice
    EXPECT_GE(handed.use_count(), 2L);
    // act: adopt a missing dataset
    EXPECT_FALSE(second.adopt_file(nullptr, ChartKind::XY, {}));
    // assert: a missing dataset adds no tab
    EXPECT_EQ(second.dataset_count(), 1U);
    // release the scratch file
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, an_adopted_touchstone_dataset_plots_on_the_smith_plane) {
    // arrange: a one frequency touchstone dataset
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-adopt-smith";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    const std::filesystem::path dataset = root / "lin.s2p";
    {
        std::ofstream file(dataset);
        file << "[Version] 2.0\n";
        file << "# Hz S RI R 50\n";
        file << "[Number of Ports] 2\n";
        file << "[Two-Port Data Order] 12_21\n";
        file << "[Number of Frequencies] 1\n";
        file << "[Reference] 50\n";
        file << "[Network Data]\n";
        file << "1.0e8 0.1 0.0 0.2 0.0 0.2 0.0 -0.1 0.0\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    ASSERT_TRUE(presenter.show_file(dataset));
    std::shared_ptr<XyceOutputFile> handed;
    ChartKind handed_kind = ChartKind::XY;
    std::string handed_title;
    presenter.set_on_new_window([&](std::shared_ptr<XyceOutputFile> file, const ChartKind kind, std::string title) {
        handed = std::move(file);
        handed_kind = kind;
        handed_title = std::move(title);
    });
    presenter.run_chart_command(studio::ChartCommand::NewWindow, 0);
    ASSERT_NE(handed, nullptr);
    // the second shell over its own surfaces
    albor::BindingEngine second_engine;
    FakeTextEngine second_text;
    studio::ChartView second_view(&second_engine, &second_text);
    studio::FourierResultsView second_results(&second_engine, &second_text);
    studio::ChartsPresenter second(second_view, second_results, second_text);
    // act: the second shell adopts the touchstone dataset
    ASSERT_TRUE(second.adopt_file(handed, handed_kind, handed_title));
    // assert: the adopted dataset keeps the fixed smith plane of its format
    const std::optional<studio::PlotSelectionState> selection = second.plot_selection(0);
    ASSERT_TRUE(selection.has_value());
    EXPECT_TRUE(selection->smith);
    // release the scratch file
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, a_new_window_request_without_a_sink_is_ignored) {
    // arrange: a parsed csv dataset and a shell that installed no window sink
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-new-window-sink";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    const std::filesystem::path dataset = root / "run.csv";
    {
        std::ofstream file(dataset);
        file << "TIME,V(1)\n0,0\n1,1\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    ASSERT_TRUE(presenter.show_file(dataset));
    // act: run the command without a shell to hand the dataset to
    presenter.run_chart_command(studio::ChartCommand::NewWindow, 0);
    // assert: the tab set and the scene are untouched
    EXPECT_EQ(presenter.dataset_count(), 1U);
    EXPECT_EQ(presenter.chart_count(), 1U);
    // release the scratch file
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, an_adopted_run_tab_keeps_the_title_it_was_handed) {
    // arrange: a parsed csv dataset and the title its source tab carries
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-adopt-title";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    const std::filesystem::path dataset = root / "run.csv";
    {
        std::ofstream file(dataset);
        file << "TIME,V(1)\n0,0\n1,1\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    ASSERT_TRUE(presenter.show_file(dataset));
    std::shared_ptr<XyceOutputFile> handed;
    presenter.set_on_new_window([&](std::shared_ptr<XyceOutputFile> file, ChartKind, std::string) { handed = std::move(file); });
    presenter.run_chart_command(studio::ChartCommand::NewWindow, 0);
    ASSERT_NE(handed, nullptr);
    // the second shell over its own surfaces
    albor::BindingEngine second_engine;
    FakeTextEngine second_text;
    studio::ChartView second_view(&second_engine, &second_text);
    studio::FourierResultsView second_results(&second_engine, &second_text);
    studio::ChartsPresenter second(second_view, second_results, second_text);
    // act: the second shell adopts the dataset under the title the run gave its tab
    ASSERT_TRUE(second.adopt_file(handed, ChartKind::XY, "mysim.cir"));
    // assert: the spawned tab reads the run title, not the analysis title the parser carries
    EXPECT_EQ(second.dataset_title(0), "mysim.cir");
    // release the scratch file
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, an_adopted_touchstone_dataset_on_the_line_plane_keeps_the_xy_kind) {
    // arrange: a touchstone dataset the shell offers on the line plane
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-adopt-line";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    const std::filesystem::path dataset = root / "lin.s2p";
    {
        std::ofstream file(dataset);
        file << "[Version] 2.0\n";
        file << "# Hz S RI R 50\n";
        file << "[Number of Ports] 2\n";
        file << "[Two-Port Data Order] 12_21\n";
        file << "[Number of Frequencies] 1\n";
        file << "[Reference] 50\n";
        file << "[Network Data]\n";
        file << "1.0e8 0.1 0.0 0.2 0.0 0.2 0.0 -0.1 0.0\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    ASSERT_TRUE(presenter.show_file(dataset));
    std::shared_ptr<XyceOutputFile> handed;
    presenter.set_on_new_window([&](std::shared_ptr<XyceOutputFile> file, ChartKind, std::string) { handed = std::move(file); });
    presenter.run_chart_command(studio::ChartCommand::NewWindow, 0);
    ASSERT_NE(handed, nullptr);
    // the second shell over its own surfaces
    albor::BindingEngine second_engine;
    FakeTextEngine second_text;
    studio::ChartView second_view(&second_engine, &second_text);
    studio::FourierResultsView second_results(&second_engine, &second_text);
    studio::ChartsPresenter second(second_view, second_results, second_text);
    // act: the second shell adopts the file with the line kind its tab was showing
    ASSERT_TRUE(second.adopt_file(handed, ChartKind::XY, {}));
    // assert: the kind the caller hands over wins over the extension the file carries
    const std::optional<studio::PlotSelectionState> selection = second.plot_selection(0);
    ASSERT_TRUE(selection.has_value());
    EXPECT_FALSE(selection->smith);
    // release the scratch file
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, adopting_a_dataset_after_a_detach_reports_failure) {
    // arrange: a parsed csv dataset and a presenter that already lost its surfaces
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-adopt-detached";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    const std::filesystem::path dataset = root / "run.csv";
    {
        std::ofstream file(dataset);
        file << "TIME,V(1)\n0,0\n1,1\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    ASSERT_TRUE(presenter.show_file(dataset));
    std::shared_ptr<XyceOutputFile> handed;
    presenter.set_on_new_window([&](std::shared_ptr<XyceOutputFile> file, ChartKind, std::string) { handed = std::move(file); });
    presenter.run_chart_command(studio::ChartCommand::NewWindow, 0);
    ASSERT_NE(handed, nullptr);
    // act: the shell detaches the presenter before its views die
    presenter.detach();
    // assert: a detached shell adopts nothing
    EXPECT_FALSE(presenter.adopt_file(handed, ChartKind::XY, {}));
    EXPECT_EQ(presenter.dataset_count(), 1U);
    // release the scratch file
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, a_magnitude_only_plot_does_not_select_the_complex_source) {
    // arrange: an AC dataset whose current is a complex column pair
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-complex-magnitude";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    const std::filesystem::path dataset = root / "ac.csv";
    {
        std::ofstream file(dataset);
        file << "FREQ,Re(I(L1)),Im(I(L1))\n";
        file << "1.0,0.1,0.2\n";
        file << "2.0,0.2,0.3\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    ASSERT_TRUE(presenter.show_file(dataset));
    // act: plot only the magnitude the .PLOT directive names
    ASSERT_TRUE(presenter.apply_plot_selection(0, {"db(I(L1))"}));
    // assert: the derived magnitude is selected and its complex source is not
    const std::optional<studio::PlotSelectionState> selection = presenter.plot_selection(0);
    ASSERT_TRUE(selection.has_value());
    bool magnitude = false;
    bool source = false;
    for (const studio::PlotExpression& expression : selection->expressions) {
        // the magnitude the chart plots
        if (expression.name == "db(I(L1))") {
            magnitude = true;
            EXPECT_TRUE(expression.selected);
        }
        // the complex source the magnitude was derived from
        if (expression.name == "I(L1)") {
            source = true;
            EXPECT_FALSE(expression.selected);
        }
    }
    EXPECT_TRUE(magnitude);
    EXPECT_TRUE(source);
    // release the scratch file
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, selecting_a_complex_source_shows_its_derived_series) {
    // arrange: an AC dataset whose current is a complex column pair
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-complex-source";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    const std::filesystem::path dataset = root / "ac.csv";
    {
        std::ofstream file(dataset);
        file << "FREQ,Re(I(L1)),Im(I(L1))\n";
        file << "1.0,0.1,0.2\n";
        file << "2.0,0.2,0.3\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    ASSERT_TRUE(presenter.show_file(dataset));
    // act: the dialog selects the complex source itself
    ASSERT_TRUE(presenter.apply_plot_selection(0, {"I(L1)"}));
    // assert: both derived series are selected and the source row is not
    const std::optional<studio::PlotSelectionState> selection = presenter.plot_selection(0);
    ASSERT_TRUE(selection.has_value());
    for (const studio::PlotExpression& expression : selection->expressions) {
        if (expression.name == "db(I(L1))" || expression.name == "phase(I(L1))") {
            // the two series the chart plots for a complex source
            EXPECT_TRUE(expression.selected) << expression.name;
        }
        if (expression.name == "I(L1)") {
            // the source row stays unselected because the chart plots its derived series
            EXPECT_FALSE(expression.selected);
        }
    }
    // release the scratch file
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, a_run_dataset_with_a_plain_file_name_offers_the_fft) {
    // arrange: a transient run whose produced file carries no analysis marker in its name
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-run-fft";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    {
        std::ofstream file(root / "netlist.cir.csv");
        file << "TIME,V(1)\n0,0\n1,1\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    // the run configuration whose print names the analysis
    studio::RunOutput output;
    output.config = SimulationConfig::from_xyce_directives({".TRAN 0 10m 1m", ".PRINT TRAN FORMAT=CSV V(1)"});
    output.netlist_path = root / "netlist.cir";
    output.working_directory = root;
    output.title = "netlist";
    // act: adopt the produced dataset
    const studio::RunOutputResult shown = presenter.show_run_output(output, nullptr);
    // assert: the configured analysis names the time domain the file name cannot
    ASSERT_EQ(shown.outcome, studio::RunOutputOutcome::Primary);
    EXPECT_TRUE(presenter.fft_selection(0).has_value());
    // release the scratch files
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, a_time_domain_file_offers_the_fft_without_an_analysis_marker) {
    // arrange: a plain-named dataset whose abscissa is time, and one whose abscissa is frequency
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-fft-abscissa";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    const std::filesystem::path timed = root / "data.prn";
    {
        std::ofstream file(timed);
        file << "Index TIME V(1)\n0 0 0\n1 1 1\n";
    }
    const std::filesystem::path frequency = root / "sweep.prn";
    {
        std::ofstream file(frequency);
        file << "Index FREQ V(1)\n0 1 0\n1 2 1\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    // act: open the time domain dataset
    ASSERT_TRUE(presenter.show_file(timed));
    // assert: the time abscissa makes the transform available
    EXPECT_TRUE(presenter.fft_selection(0).has_value());
    // act: open the frequency domain dataset
    ASSERT_TRUE(presenter.show_file(frequency));
    // assert: a frequency abscissa has no transform
    EXPECT_FALSE(presenter.fft_selection(0).has_value());
    // release the scratch files
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, a_disk_loaded_print_file_opens_an_empty_chart) {
    // arrange: a csv whose columns carry two signals
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-empty-disk-chart";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    const std::filesystem::path dataset = root / "tran.csv";
    {
        std::ofstream file(dataset);
        file << "TIME,V(1),V(2)\n0,1,2\n1,2,3\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    // act: open the output file from disk
    ASSERT_TRUE(presenter.show_file(dataset));
    // assert: one chart waits for the user's expressions
    ASSERT_EQ(presenter.chart_count(), 1U);
    const auto selection = presenter.plot_selection(0);
    ASSERT_TRUE(selection.has_value());
    EXPECT_TRUE(std::none_of(selection->expressions.begin(), selection->expressions.end(), [](const studio::PlotExpression& expression) { return expression.selected; }));
    // release the scratch files
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, a_first_run_without_plot_directives_opens_an_empty_chart_and_keeps_the_selection_on_a_rerun) {
    // arrange: a print with two signals and a netlist that declares no chart
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-empty-rerun";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    const std::filesystem::path produced = root / "netlist.cir.csv";
    {
        std::ofstream file(produced);
        file << "TIME,V(1),V(2)\n0,1,2\n1,2,3\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    studio::RunOutput output;
    output.config = SimulationConfig::from_xyce_directives({".TRAN 0 10m 1m", ".PRINT TRAN FORMAT=CSV V(1) V(2)"});
    output.netlist_path = root / "netlist.cir";
    output.working_directory = root;
    output.title = "netlist";
    // act: show the first run
    ASSERT_EQ(presenter.show_run_output(output, nullptr).outcome, studio::RunOutputOutcome::Primary);
    // assert: the primary opens one empty chart
    ASSERT_EQ(presenter.chart_count(), 1U);
    const auto first = presenter.plot_selection(0);
    ASSERT_TRUE(first.has_value());
    EXPECT_TRUE(std::none_of(first->expressions.begin(), first->expressions.end(), [](const studio::PlotExpression& expression) { return expression.selected; }));
    const int dataset_id = presenter.active_dataset_id();
    const std::optional<std::uint64_t> first_revision = presenter.live_dataset_revision(dataset_id);
    ASSERT_TRUE(first_revision.has_value());
    // act: choose a signal the way the plot dialog does
    ASSERT_TRUE(presenter.apply_plot_selection(0, {"V(1)"}));
    // act: replace the produced file with a second run's data
    {
        std::ofstream file(produced);
        file << "TIME,V(1),V(2)\n0,10,20\n1,11,21\n";
    }
    // act: show the second run
    ASSERT_EQ(presenter.show_run_output(output, nullptr).outcome, studio::RunOutputOutcome::Primary);
    // assert: the adopted primary carries a new revision the old snapshot cannot satisfy
    const std::optional<std::uint64_t> second_revision = presenter.live_dataset_revision(dataset_id);
    ASSERT_TRUE(second_revision.has_value());
    EXPECT_NE(*second_revision, *first_revision);
    EXPECT_FALSE(presenter.live_dataset_snapshot(dataset_id, *first_revision).has_value());
    // assert: the chosen signal survives on the same single chart
    ASSERT_EQ(presenter.chart_count(), 1U);
    const auto second = presenter.plot_selection(0);
    ASSERT_TRUE(second.has_value());
    const auto chosen = std::find_if(second->expressions.begin(), second->expressions.end(), [](const studio::PlotExpression& expression) { return expression.name == "V(1)"; });
    ASSERT_NE(chosen, second->expressions.end());
    EXPECT_TRUE(chosen->selected);
    const auto other = std::find_if(second->expressions.begin(), second->expressions.end(), [](const studio::PlotExpression& expression) { return expression.name == "V(2)"; });
    ASSERT_NE(other, second->expressions.end());
    EXPECT_FALSE(other->selected);
    // release the scratch files
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, an_added_empty_chart_survives_a_rerun_without_plot_directives) {
    // arrange: a print with two signals and no chart directive
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-empty-chart-rerun";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    {
        std::ofstream file(root / "netlist.cir.csv");
        file << "TIME,V(1),V(2)\n0,1,2\n1,2,3\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    studio::RunOutput output;
    output.config = SimulationConfig::from_xyce_directives({".TRAN 0 10m 1m", ".PRINT TRAN FORMAT=CSV V(1) V(2)"});
    output.netlist_path = root / "netlist.cir";
    output.working_directory = root;
    output.title = "netlist";
    // act: show the first run and arrange two charts
    ASSERT_EQ(presenter.show_run_output(output, nullptr).outcome, studio::RunOutputOutcome::Primary);
    presenter.run_chart_command(studio::ChartCommand::AddChart, 0);
    ASSERT_TRUE(presenter.apply_plot_selection(0, {"V(1)"}));
    ASSERT_EQ(presenter.chart_count(), 2U);
    // act: show the second run
    ASSERT_EQ(presenter.show_run_output(output, nullptr).outcome, studio::RunOutputOutcome::Primary);
    // assert: both the plotted chart and the empty one survived
    ASSERT_EQ(presenter.chart_count(), 2U);
    const auto plotted = presenter.plot_selection(0);
    ASSERT_TRUE(plotted.has_value());
    const auto chosen = std::find_if(plotted->expressions.begin(), plotted->expressions.end(), [](const studio::PlotExpression& expression) { return expression.name == "V(1)"; });
    ASSERT_NE(chosen, plotted->expressions.end());
    EXPECT_TRUE(chosen->selected);
    const auto empty = presenter.plot_selection(1);
    ASSERT_TRUE(empty.has_value());
    EXPECT_TRUE(std::none_of(empty->expressions.begin(), empty->expressions.end(), [](const studio::PlotExpression& expression) { return expression.selected; }));
    // release the scratch files
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, user_edits_survive_a_rerun_with_unchanged_plot_directives) {
    // arrange: a run whose netlist declares the first chart
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-kept-edits";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    {
        std::ofstream file(root / "netlist.cir.csv");
        file << "TIME,V(1),V(2)\n0,1,2\n1,2,3\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    studio::RunOutput output;
    output.config = SimulationConfig::from_xyce_directives({".TRAN 0 10m 1m", ".PRINT TRAN FORMAT=CSV V(1) V(2)"});
    output.netlist_path = root / "netlist.cir";
    output.working_directory = root;
    output.title = "netlist";
    output.suggested_plots = {{"V(1)"}};
    // act: show the first run and add a chart the netlist did not declare
    ASSERT_EQ(presenter.show_run_output(output, nullptr).outcome, studio::RunOutputOutcome::Primary);
    presenter.run_chart_command(studio::ChartCommand::AddChart, 0);
    ASSERT_TRUE(presenter.apply_plot_selection(1, {"V(2)"}));
    ASSERT_EQ(presenter.chart_count(), 2U);
    // act: show the second run over the unchanged directives
    ASSERT_EQ(presenter.show_run_output(output, nullptr).outcome, studio::RunOutputOutcome::Primary);
    // assert: the user's two charts are still there with their expressions
    ASSERT_EQ(presenter.chart_count(), 2U);
    const auto first = presenter.plot_selection(0);
    ASSERT_TRUE(first.has_value());
    const auto declared = std::find_if(first->expressions.begin(), first->expressions.end(), [](const studio::PlotExpression& expression) { return expression.name == "V(1)"; });
    ASSERT_NE(declared, first->expressions.end());
    EXPECT_TRUE(declared->selected);
    const auto second = presenter.plot_selection(1);
    ASSERT_TRUE(second.has_value());
    const auto added = std::find_if(second->expressions.begin(), second->expressions.end(), [](const studio::PlotExpression& expression) { return expression.name == "V(2)"; });
    ASSERT_NE(added, second->expressions.end());
    EXPECT_TRUE(added->selected);
    // release the scratch files
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, edited_plot_directives_rebuild_the_charts_and_removing_them_keeps_the_user_charts) {
    // arrange: a run whose netlist declares one chart
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-directive-changes";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    {
        std::ofstream file(root / "netlist.cir.csv");
        file << "TIME,V(1),V(2)\n0,1,2\n1,2,3\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    studio::RunOutput output;
    output.config = SimulationConfig::from_xyce_directives({".TRAN 0 10m 1m", ".PRINT TRAN FORMAT=CSV V(1) V(2)"});
    output.netlist_path = root / "netlist.cir";
    output.working_directory = root;
    output.title = "netlist";
    output.suggested_plots = {{"V(1)"}};
    // act: show the first run and add a chart the netlist did not declare
    ASSERT_EQ(presenter.show_run_output(output, nullptr).outcome, studio::RunOutputOutcome::Primary);
    presenter.run_chart_command(studio::ChartCommand::AddChart, 0);
    ASSERT_TRUE(presenter.apply_plot_selection(1, {"V(2)"}));
    ASSERT_EQ(presenter.chart_count(), 2U);
    // act: rerun after editing the directive to name another signal
    output.suggested_plots = {{"V(2)"}};
    ASSERT_EQ(presenter.show_run_output(output, nullptr).outcome, studio::RunOutputOutcome::Primary);
    // assert: the edited directive replaces the user's chart stack
    ASSERT_EQ(presenter.chart_count(), 1U);
    const auto rebuilt = presenter.plot_selection(0);
    ASSERT_TRUE(rebuilt.has_value());
    const auto declared = std::find_if(rebuilt->expressions.begin(), rebuilt->expressions.end(), [](const studio::PlotExpression& expression) { return expression.name == "V(2)"; });
    ASSERT_NE(declared, rebuilt->expressions.end());
    EXPECT_TRUE(declared->selected);
    // act: rerun after removing every directive
    output.suggested_plots = {};
    ASSERT_EQ(presenter.show_run_output(output, nullptr).outcome, studio::RunOutputOutcome::Primary);
    // assert: the chart stays with the signal the user last saw
    ASSERT_EQ(presenter.chart_count(), 1U);
    const auto kept = presenter.plot_selection(0);
    ASSERT_TRUE(kept.has_value());
    const auto survivor = std::find_if(kept->expressions.begin(), kept->expressions.end(), [](const studio::PlotExpression& expression) { return expression.name == "V(2)"; });
    ASSERT_NE(survivor, kept->expressions.end());
    EXPECT_TRUE(survivor->selected);
    // release the scratch files
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, a_rerun_dropping_one_plotted_signal_keeps_the_other_charts) {
    // arrange: a print whose first run carries two signals
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-dropped-signal";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    const std::filesystem::path produced = root / "netlist.cir.csv";
    {
        std::ofstream file(produced);
        file << "TIME,V(1),V(2)\n0,1,2\n1,2,3\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    studio::RunOutput output;
    output.config = SimulationConfig::from_xyce_directives({".TRAN 0 10m 1m", ".PRINT TRAN FORMAT=CSV V(1) V(2)"});
    output.netlist_path = root / "netlist.cir";
    output.working_directory = root;
    output.title = "netlist";
    // act: plot one signal on each of two charts
    ASSERT_EQ(presenter.show_run_output(output, nullptr).outcome, studio::RunOutputOutcome::Primary);
    presenter.run_chart_command(studio::ChartCommand::AddChart, 0);
    ASSERT_TRUE(presenter.apply_plot_selection(0, {"V(1)"}));
    ASSERT_TRUE(presenter.apply_plot_selection(1, {"V(2)"}));
    ASSERT_EQ(presenter.chart_count(), 2U);
    // act: rerun with only the first signal in the output
    {
        std::ofstream file(produced);
        file << "TIME,V(1)\n0,10\n1,11\n";
    }
    ASSERT_EQ(presenter.show_run_output(output, nullptr).outcome, studio::RunOutputOutcome::Primary);
    // assert: both charts survive, and only the unavailable trace disappears
    ASSERT_EQ(presenter.chart_count(), 2U);
    const auto first = presenter.plot_selection(0);
    ASSERT_TRUE(first.has_value());
    const auto kept = std::find_if(first->expressions.begin(), first->expressions.end(), [](const studio::PlotExpression& expression) { return expression.name == "V(1)"; });
    ASSERT_NE(kept, first->expressions.end());
    EXPECT_TRUE(kept->selected);
    const auto second = presenter.plot_selection(1);
    ASSERT_TRUE(second.has_value());
    EXPECT_TRUE(std::none_of(second->expressions.begin(), second->expressions.end(), [](const studio::PlotExpression& expression) { return expression.selected; }));
    // release the scratch files
    std::filesystem::remove_all(root, error);
}

TEST(StudioChartsPresenterChecks, a_plot_directive_naming_a_missing_signal_builds_an_empty_chart) {
    // arrange: a print that carries one signal while the directive names another
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "presenter-missing-directive";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    {
        std::ofstream file(root / "netlist.cir.csv");
        file << "TIME,V(1)\n0,1\n1,2\n";
    }
    albor::BindingEngine engine;
    FakeTextEngine text;
    studio::ChartView view(&engine, &text);
    studio::FourierResultsView results(&engine, &text);
    studio::ChartsPresenter presenter(view, results, text);
    studio::RunOutput output;
    output.config = SimulationConfig::from_xyce_directives({".TRAN 0 10m 1m", ".PRINT TRAN FORMAT=CSV V(1)"});
    output.netlist_path = root / "netlist.cir";
    output.working_directory = root;
    output.title = "netlist";
    output.suggested_plots = {{"V(2)"}};
    // act: show the produced dataset
    ASSERT_EQ(presenter.show_run_output(output, nullptr).outcome, studio::RunOutputOutcome::Primary);
    // assert: the declared chart exists but has no resolved series
    ASSERT_EQ(presenter.chart_count(), 1U);
    const auto selection = presenter.plot_selection(0);
    ASSERT_TRUE(selection.has_value());
    EXPECT_TRUE(std::none_of(selection->expressions.begin(), selection->expressions.end(), [](const studio::PlotExpression& expression) { return expression.selected; }));
    // release the scratch files
    std::filesystem::remove_all(root, error);
}
