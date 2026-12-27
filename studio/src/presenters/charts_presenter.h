#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "albor/text/text_engine.h"
#include "charts/chart_commands.h"
#include "charts/chart_text_measurer.h"
#include "charts/charts_controller.h"
#include "charts/fft_selection.h"
#include "charts/fourier_results.h"
#include "charts/plot_selection.h"
#include "charts/step_tool.h"
#include "ipc/live_data.h"
#include "presenters/run_output.h"

class XyceOutputFile;
class TempOutputDirectory;
class PrintParameters;

namespace studio
{
    class ChartView;
    class FourierResultsView;

    // loads output datasets and publishes their chart state to the native view
    class ChartsPresenter final
    {
    public:
        // build the presenter over the charts canvas, the Fourier results table and the engine its labels shape with
        ChartsPresenter(ChartView& view, FourierResultsView& results, albor::TextEngine& text);

        ChartsPresenter(const ChartsPresenter&) = delete;

        ChartsPresenter& operator=(const ChartsPresenter&) = delete;

        ~ChartsPresenter();

        // parse an output file and add it as a closable dataset tab, returning false when the format is unsupported
        bool show_file(const std::filesystem::path& path, std::shared_ptr<TempOutputDirectory> artifacts = nullptr);

        // resolve the analysis and companion files a finished run produced and show them as tabs
        RunOutputResult show_run_output(const RunOutput& output, std::shared_ptr<TempOutputDirectory> artifacts);

        // drop the previous run's companion tabs before a new run rewrites their files
        void discard_run_companions();

        // tell the layout the panel was resized to
        void set_viewport(float width, float height);

        // install the callback the shell status bar uses for the hover readout
        void set_on_hover(std::function<void(const std::string&)> handler);

        // install the callback a dataset tab change reaches, which the shell uses to enable or hide the panel
        void set_on_tabs_changed(std::function<void()> handler);

        // select the light or dark chart palette and republish the scene
        void set_dark_mode(bool dark);

        // drop the view the presenter drives, which the window teardown calls before the tree dies
        void detach();

        // cancel the live drag and hover the active dataset owns
        void cancel_interaction();

        // report whether a dataset is loaded
        [[nodiscard]] bool has_dataset() const;

        // hand out how many dataset tabs are open
        [[nodiscard]] std::size_t dataset_count() const;

        // hand out the active dataset index, clamped to the open tabs
        [[nodiscard]] std::size_t active_dataset() const;

        // hand out the active dataset identity, or -1 when no dataset is open
        [[nodiscard]] int active_dataset_id() const;

        // hand out one dataset title, or an empty string past the end
        [[nodiscard]] const std::string& dataset_title(std::size_t index) const;

        // report whether one dataset tab carries a close affordance
        [[nodiscard]] bool dataset_closable(std::size_t index) const;

        // select a dataset tab
        void activate_dataset(std::size_t index);

        // close a closable dataset tab
        void close_dataset(std::size_t index);

        // close every dataset, which a new netlist document does
        void close_all_datasets();

        // run one chart context menu command on the chart at an index
        void run_chart_command(ChartCommand command, std::size_t chart_index);

        // install the callback the add/remove plots command reaches
        void set_on_add_remove_plots(std::function<void(std::size_t)> handler);

        // install the callback the step tool command reaches
        void set_on_step_tool(std::function<void(std::size_t)> handler);

        // install the callback the calculate FFT command reaches
        void set_on_calculate_fft(std::function<void(std::size_t)> handler);

        // install the callback the new window command reaches, which opens over the dataset, kind and title it hands over
        void set_on_new_window(std::function<void(std::shared_ptr<XyceOutputFile>, ChartKind, std::string)> handler);

        // show a dataset another window already parsed as a closable tab, which shares its expressions with the caller
        bool adopt_file(std::shared_ptr<XyceOutputFile> file, ChartKind kind, std::string title);

        // hand out the expressions and rules the add/remove plots dialog opens with
        [[nodiscard]] std::optional<PlotSelectionState> plot_selection(std::size_t chart_index) const;

        // resolve a custom expression against the active dataset, nothing when it does not parse
        [[nodiscard]] std::optional<PlotExpression> resolve_plot_expression(std::size_t chart_index, const std::string& expression);

        // apply the accepted expression names to one chart, returning false when a name does not resolve
        bool apply_plot_selection(std::size_t chart_index, const std::vector<std::string>& names);

        // hand out the steps and keys the step tool opens with
        [[nodiscard]] std::optional<StepToolState> step_tool_state(std::size_t chart_index) const;

        // apply the accepted step indexes to one chart
        void apply_step_selection(std::size_t chart_index, std::set<std::size_t> steps);

        // hand out the expressions and range the FFT dialog opens with
        [[nodiscard]] std::optional<FftSelectionState> fft_selection(std::size_t chart_index) const;

        // compute the accepted transform and append it as a new dataset
        void apply_fft(const FftRequest& request);

        // report whether the active dataset presents its Fourier results table instead of charts
        [[nodiscard]] bool fourier_active() const;

        // hand out how many charts the active dataset holds
        [[nodiscard]] std::size_t chart_count() const;

        // hand out the revision of the active charts, which a dialog compares before it applies a result
        [[nodiscard]] std::uint64_t chart_revision() const;

        // hand out the dataset title the shell may show
        [[nodiscard]] const std::string& title() const;

        // list the open datasets as the live bridge describes them
        [[nodiscard]] std::vector<LiveDatasetDescriptor> live_datasets() const;

        // materialize one dataset at the revision the bridge read
        [[nodiscard]] std::optional<LiveDatasetSnapshot> live_dataset_snapshot(int dataset_id, std::uint64_t revision);

        // hand out the current content revision of one dataset
        [[nodiscard]] std::optional<std::uint64_t> live_dataset_revision(int dataset_id) const;

        // hand out the Fourier tables of one dataset
        [[nodiscard]] std::optional<std::vector<fourier::SignalTable>> live_fourier_tables(int dataset_id) const;

        // measure one expression on one dataset
        [[nodiscard]] LiveMeasureResult live_measure(const LiveMeasureRequest& request);

        // add one chart to one dataset
        [[nodiscard]] LivePlotResult live_plot(const LivePlotRequest& request);

    private:
        // the role a dataset plays in the tab set
        enum class DatasetRole
        {
            // a file the user opened, which stays until the user closes it
            User,
            // the analysis output of the latest run, which a rerun repoints in place
            Primary,
            // a companion output of the latest run, which the next run replaces
            Companion
        };

        // one loaded dataset and the chart state that belongs to it
        struct DatasetState
        {
            // the stable dataset identity
            int id = 0;

            // the role the dataset plays in the tab set
            DatasetRole role = DatasetRole::User;

            // the chart kind the controllers were built for
            ChartKind kind = ChartKind::XY;

            // the file that owns the expressions and step information
            std::shared_ptr<XyceOutputFile> file;

            // the chart engines and hit-test state of this dataset
            std::unique_ptr<ChartsController> controller;

            // the charts the dataset was built with
            std::vector<std::vector<std::string>> plot_groups;

            // whether the dataset presents its Fourier results table instead of charts
            bool fourier = false;

            // the per-signal and per-step Fourier blocks the table lists
            std::vector<fourier::SignalTable> fourier_tables;

            // the revision of the blocks, which the table follows so a republish keeps its scroll
            std::uint64_t fourier_revision = 0;

            // the title the tab shows
            std::string title;

            // the content revision the live bridge reads snapshots at
            std::uint64_t content_revision = 0;

            // whether the tab carries a close affordance
            bool closable = true;
        };

        // report whether the active dataset is a time-domain run, which the FFT needs
        [[nodiscard]] bool fft_available() const;

        // hand out the active dataset record, or null when no dataset is open
        [[nodiscard]] DatasetState* active_state();

        [[nodiscard]] const DatasetState* active_state() const;

        // add a dataset tab at the end and make it active
        DatasetState& append_dataset(std::shared_ptr<XyceOutputFile> file, ChartKind kind, DatasetRole role, std::string title);

        // adopt the run's analysis output, repointing the previous primary in place
        void adopt_primary(std::shared_ptr<XyceOutputFile> file, ChartKind kind, const std::string& title);

        // drop every dataset of one role
        void remove_role(DatasetRole role);

        // resolve the analysis or touchstone file the run produced
        [[nodiscard]] std::optional<std::filesystem::path> resolve_primary(const RunOutput& output) const;

        // resolve a deterministic fallback when the configuration names no produced file
        [[nodiscard]] std::optional<std::filesystem::path> fallback_primary(const std::filesystem::path& directory, const std::filesystem::path* exclude = nullptr) const;

        // parse a file with the parser its extension selects
        [[nodiscard]] std::optional<std::pair<std::shared_ptr<XyceOutputFile>, ChartKind>> parse_file(const std::filesystem::path& path) const;

        // make a title unique among the open tabs
        [[nodiscard]] std::string unique_title(const std::string& base, const DatasetState* exclude = nullptr) const;

        // describe one dataset as the live bridge lists it
        [[nodiscard]] LiveDatasetDescriptor live_dataset_descriptor(const DatasetState& state) const;

        // publish the active dataset summary and palette to the view
        void publish_scene();

        // publish the transient zoom selection to the view
        void publish_zoom_selection();

        // build the charts the dataset suggests, or one empty chart the user fills
        void build_charts(ChartsController& controller, XyceOutputFile& file, ChartKind kind);

        // publish the Fourier blocks the dataset carries to the results table
        void publish_fourier(DatasetState& state);

        // tell the shell that the tab set or selection changed
        void notify_tabs_changed();

        // the label measurer the chart layout and scene builder share
        AlborChartTextMeasurer m_text;

        // the native view the summary and future layers are published to
        ChartView* m_view;

        // the native table a Fourier analysis output is presented in
        FourierResultsView* m_results;

        // the datasets shown as tabs, in first-open order
        std::vector<std::unique_ptr<DatasetState>> m_datasets;

        // the index of the active dataset
        std::size_t m_active_dataset = 0;

        // the next dataset identity
        int m_next_dataset_id = 1;

        // the next content revision the live bridge observes
        std::uint64_t m_next_content_revision = 0;

        // the logical panel size the active scene was laid out for
        float m_view_width = 800.0f;

        float m_view_height = 600.0f;

        // the shell status bar sink for the hover readout
        std::function<void(const std::string&)> m_on_hover;

        // the shell sink for a dataset tab change
        std::function<void()> m_on_tabs_changed;

        // the shell sink for the add/remove plots command
        std::function<void(std::size_t)> m_on_add_remove_plots;

        // the shell sink for the step tool command
        std::function<void(std::size_t)> m_on_step_tool;

        // the shell sink for the calculate FFT command
        std::function<void(std::size_t)> m_on_calculate_fft;

        // the shell sink for the new window command, which receives the dataset, kind and title to show
        std::function<void(std::shared_ptr<XyceOutputFile>, ChartKind, std::string)> m_on_new_window;

        // the dataset whose Fourier blocks the table currently shows, zero while none
        int m_published_fourier_id = 0;

        // the revision of the blocks the table currently shows
        std::uint64_t m_published_fourier_revision = 0;

        // whether the dark chart palette is active
        bool m_dark_mode = false;
    };
} // namespace studio
