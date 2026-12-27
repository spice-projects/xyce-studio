#pragma once

#include <cstddef>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "albor/application/lifetime_token.h"
#include "albor/commands/command_registry.h"
#include "albor/render/image_resource.h"
#include "albor/window/window_handle.h"
#include "charts/chart_palette.h"
#include "config/capability_probe_runner.h"
#include "runner/simulation_runner.h"
#include "views/main_window/main_window_view_def.h"

namespace albor
{
    class Application;
    class Button;
    class MainWindow;
    class ThemeController;
    struct TextDecoration;
} // namespace albor

namespace studio
{
    class ChartView;
    class DocumentTabs;
    class FourierResultsView;

    // the Albor shell window; it implements the surface the presenter drives and owns the run
    class MainWindowView final : public MainWindowViewDef
    {
    public:
        explicit MainWindowView(albor::Application& application);

        MainWindowView(const MainWindowView&) = delete;

        MainWindowView& operator=(const MainWindowView&) = delete;

        ~MainWindowView() override;

        // create and show the shell window, returning false when the platform refused it
        [[nodiscard]] bool create();

        // hand out the window handle the dialog parent is resolved from
        [[nodiscard]] albor::WindowHandle handle() const;

        // drop the presenter and stop the simulation runner before the borrowed facade dies
        void detach();

        // install the handler the plugin settings action reaches
        void set_on_plugin_settings(std::function<void()> handler);

        // install the handler the simulation parameters action reaches
        void set_on_configure_simulation(std::function<void()> handler);

        // install the handler the options action reaches
        void set_on_edit_options(std::function<void()> handler);

        // install the handler a light or dark scheme flip reaches
        void set_on_scheme_changed(std::function<void(bool)> handler);

        // report whether the installed theme is the dark scheme
        [[nodiscard]] bool is_dark() const;

        // swap the body between the netlist editor and the waveform panel
        void set_charts_visible(bool visible);

        // swap the waveform body between the chart canvas and the Fourier results table
        void set_fourier_results_visible(bool visible);

        // hand out the native chart view the presenter drives, null before the window is created
        [[nodiscard]] ChartView* chart_view() const;

        // hand out the native Fourier results view the presenter drives, null before the window is created
        [[nodiscard]] FourierResultsView* fourier_results_view() const;

        // hand out the document strip the shell presenter drives, null before the window is created
        [[nodiscard]] DocumentTabs* document_tabs() const;

        // replace the document strip palette, which follows the color scheme
        void set_document_tabs_palette(const ChartPalette& palette);

        // clear the borrowed facade when the application reports the window is gone
        void on_window_closed(albor::WindowHandle handle);

        // apply a completed launch capability probe on the ui thread
        void apply_capability_probe_outcome(const CapabilityProbeOutcome& outcome);

        // install the presenter that receives the shell interactions; null clears it
        void set_event_handler(MainWindowViewEvents* handler) override;

        // replace the netlist text the editor edits, which seeds the surface without reporting an edit
        void set_netlist_text(std::string_view content) override;

        // hand out the netlist text the editor currently edits
        [[nodiscard]] std::string netlist_text() const override;

        // set or clear the editor read only state
        void set_netlist_read_only(bool read_only) override;

        // replace the one line status the shell reports
        void set_status_text(std::string_view text) override;

        // replace the window title, which the presenter drives from the netlist state
        void set_title(std::string_view title) override;

        // enable or disable the open action
        void set_open_enabled(bool enabled) override;

        // enable or disable the save action
        void set_save_enabled(bool enabled) override;

        // enable or disable the run action
        void set_run_enabled(bool enabled) override;

        // enable or disable the simulation parameters action
        void set_configure_enabled(bool enabled) override;

        // swap the run action label between run and stop
        void set_simulation_running(bool running) override;

        // render the live run state in the status bar and the output header
        void set_simulation_progress(const SimulationProgress& progress) override;

        // reveal the simulation output panel over the lower part of the shell
        void show_output_panel() override;

        // hide the simulation output panel
        void hide_output_panel() override;

        // drop every buffered output line, which a new run starts from
        void clear_output() override;

        // append one console line to the output log, styled by its severity
        void append_output_line(std::string_view line, LogSeverity severity) override;

        // hand out how many lines the output log holds
        [[nodiscard]] std::size_t output_line_count() const override;

        // probe whether the given Xyce executable reports MPI support
        void probe_xyce_parallel_capability(std::string xyce_executable_path, std::function<void(bool)> callback) override;

        // launch the command whose final argument is the netlist
        void start_simulation_process(const std::vector<std::string>& argv, const std::filesystem::path& working_directory) override;

        // request a graceful shutdown of the running simulation process
        void cancel_simulation_process() override;

        // ask the user for the save location and filename of an untitled netlist
        [[nodiscard]] std::optional<std::filesystem::path> request_netlist_save_path() override;

    private:
        // flush every buffered output line into the facade in one pass
        void flush_output();

        // rebuild the netlist token colours after a load, edit or theme change
        void rebuild_netlist_highlight();

        // queue one highlight rebuild per event loop iteration, which coalesces typing
        void schedule_netlist_highlight();

        // collect the toolbar actions whose icons follow the color scheme
        void register_toolbar_icons();

        // register one toolbar action with the dark variant its scheme swaps in
        void register_toolbar_icon(std::string_view id, std::shared_ptr<const albor::ImageResource> dark);

        // apply the icon variant the color scheme selects
        void apply_toolbar_icons(bool dark);

        // enable the output action only while a hidden log holds content
        void refresh_output_availability();

        // copy the log selection, or the whole log when nothing is selected
        void copy_output();

        // run the open panel and hand the chosen file to the presenter
        void handle_open();

        // run the open panel over the given options, reporting the choice or nothing
        [[nodiscard]] std::optional<std::filesystem::path> run_open_panel(const std::string& title);

        // the application that owns the window and its engines
        albor::Application* m_app = nullptr;

        // the shell window, invalid while it is closed
        albor::WindowHandle m_handle;

        // the borrowed generated facade
        albor::MainWindow* m_root = nullptr;

        // the presenter that receives the shell interactions, null while none is wired
        MainWindowViewEvents* m_events = nullptr;

        // the window command registry the stage and the chart view borrow
        albor::CommandRegistry m_command_registry;

        // the native chart view the tree owns after creation
        ChartView* m_chart_view = nullptr;

        // the native Fourier results view the tree owns after creation
        FourierResultsView* m_fourier_results = nullptr;

        // the document strip the tree owns after creation
        DocumentTabs* m_document_tabs = nullptr;

        // the handler a scheme flip reaches
        std::function<void(bool)> m_on_scheme_changed;

        // the theme bindings installed over the shell tree
        std::shared_ptr<albor::ThemeController> m_theme;

        // one toolbar action with the light and dark icon the scheme selects
        struct ToolbarIcon
        {
            std::string_view id;
            albor::Button* button = nullptr;
            std::shared_ptr<const albor::ImageResource> light;
            std::shared_ptr<const albor::ImageResource> dark;
        };

        // the toolbar actions whose icons follow the color scheme
        std::vector<ToolbarIcon> m_toolbar_icons;

        // the whole log as one string, one line per row
        std::string m_output_text;

        // the styled ranges over the log, one per warning or error line
        std::vector<albor::TextDecoration> m_output_decorations;

        // how many lines the log holds
        std::size_t m_output_line_count = 0;

        // the byte the kept log starts at, which the cap trim advances
        std::size_t m_output_trim_offset = 0;

        // the lines that arrived since the last flush, which coalesces the facade writes
        std::deque<std::pair<std::string, LogSeverity>> m_output_pending;

        // whether a flush task is already queued, which keeps one flush per batch
        bool m_output_flush_scheduled = false;

        // whether the output panel is currently mounted
        bool m_output_visible = false;

        // whether the run action currently reads stop
        bool m_simulation_running = false;

        // whether the status bar currently carries the run indicator
        bool m_progress_visible = false;

        // whether a highlight rebuild task is already queued, which coalesces typing
        bool m_netlist_highlight_scheduled = false;

        // the simulation process, recreated for every run
        std::unique_ptr<SimulationRunner> m_simulation_runner;

        // the shared target the launch capability probe callback checks before posting
        struct CapabilityProbeTarget;
        std::shared_ptr<CapabilityProbeTarget> m_capability_target;

        // the background probe that classifies the Xyce binary before a parallel launch
        CapabilityProbeRunner m_capability_probe;

        // the presenter callback waiting for the launch capability probe
        std::function<void(bool)> m_pending_capability_callback;

        // the guard a posted view task observes, so none outlives the view
        albor::LifetimeTokenSource m_lifetime;
    };
} // namespace studio
