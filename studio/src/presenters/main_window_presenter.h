#pragma once

#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "netlist/netlist.h"
#include "netlist/netlist_source.h"
#include "presenters/run_output.h"
#include "simulation/option_parameters.h"
#include "simulation/print_parameters.h"
#include "simulation/simulation_config.h"
#include "simulation/xyce_log_parser.h"
#include "views/main_window/main_window_view_def.h"

class PluginConfig;
class TempOutputDirectory;

namespace studio
{
    // owns the netlist lifecycle of the shell: open, save, the unsaved marker and the run
    class MainWindowPresenter final : public MainWindowViewEvents
    {
    public:
        // the callback the open action reaches for an output file the charts load
        using DatasetFileHandler = std::function<bool(const std::filesystem::path&, std::shared_ptr<TempOutputDirectory>)>;

        // the callback a finished run reaches with its configuration, paths and directory lease
        using RunOutputHandler = std::function<RunOutputResult(const RunOutput&, std::shared_ptr<TempOutputDirectory>)>;

        // the callback a run reaches before the process starts
        using RunStartedHandler = std::function<void()>;

        // the callback a new netlist document reaches, which closes the previous output tabs
        using NetlistOpenedHandler = std::function<void()>;

        // the shell and configuration outlive the presenter; a plugin session may supply the schematic source
        MainWindowPresenter(MainWindowViewDef& view, const PluginConfig& plugin_config, std::unique_ptr<NetlistSource> netlist_source = nullptr, bool schematic = false);

        MainWindowPresenter(const MainWindowPresenter&) = delete;

        MainWindowPresenter& operator=(const MainWindowPresenter&) = delete;

        // install the callback that adopts an output file the charts can plot
        void set_dataset_file_handler(DatasetFileHandler handler);

        // install the callback a finished run reaches with its resolved output configuration
        void set_run_output_handler(RunOutputHandler handler);

        // install the callback a run reaches before the process starts
        void set_run_started_handler(RunStartedHandler handler);

        // install the callback a run reaches when the netlist declares no analysis, which opens the parameters dialog
        void set_on_run_needs_configuration(std::function<void()> handler);

        // install the callback a new netlist document reaches
        void set_on_netlist_opened(NetlistOpenedHandler handler);

        // reload the current netlist source in place, which a schematic edit does
        void reload_netlist_source();

        // seed the editor and the title from the schematic the plugin session exports
        void load_schematic();

        // the user picked a file in the open panel, which the view resolved
        void on_open_file(const std::filesystem::path& path) override;

        // the user asked to save the netlist
        void on_save() override;

        // the user edited the netlist text
        void on_netlist_edited() override;

        // the user pressed the run action, which starts or stops the simulation
        void on_run_clicked() override;

        // the user closed the simulation output panel
        void on_output_close() override;

        // one console line the simulation process wrote on its standard output
        void on_simulation_stdout(const std::string& line) override;

        // one diagnostic line the simulation process wrote on its error stream
        void on_simulation_stderr(const std::string& line) override;

        // the simulation process ended, either by itself or through a cancel
        void on_simulation_finished(int exit_code, bool was_canceled) override;

        // parse the current netlist and hand out the configuration the parameters dialog opens with
        [[nodiscard]] const SimulationConfig& prepare_simulation_parameters();

        // store the accepted configuration and rewrite the managed directives in the editor
        void on_simulation_parameters_accepted(const SimulationConfig& config);

        // parse the current netlist and hand out the options the options editor opens with
        [[nodiscard]] const OptionParameters& prepare_options();

        // store the accepted options and rewrite the managed directives in the editor
        void on_options_accepted(const OptionParameters& options);

        // drop the run that waited for an analysis, which the dialog cancellation reports
        void on_simulation_parameters_cancelled();

    private:
        // start a simulation run over the current netlist content
        void run_simulation();

        // launch the simulation once the parallel capability check passed
        void start_simulation_run();

        // build the command line for a netlist run, adding the MPI launcher when parallel is enabled
        [[nodiscard]] std::vector<std::string> build_simulation_argv(const std::filesystem::path& netlist_path) const;

        // copy one produced .PRINT file to the destination the original directive named
        bool copy_output_to_destination(const PrintOutputCopy& copy) const;

        // classify one console line, append it to the output log and refresh the progress
        void handle_simulation_log_line(const std::string& line, bool from_stderr);

        // re-render the one line status from the log parser state
        void publish_simulation_progress();

        // check whether the same line already arrived on the other stream, which Xyce writes twice
        bool is_cross_stream_duplicate(const std::string& line, bool from_stderr) const;

        // one remembered log line with the stream it arrived on
        struct RememberedLogLine
        {
            std::string line;
            bool from_stderr = false;
        };

        // re-apply the toolbar action enablement for the current state
        void refresh_action_states();

        // store the dirty state and re-render the title with the marker
        bool set_netlist_editor_dirty(bool flag);

        // store the clean title and re-render the title
        void set_base_title(const std::string& title);

        // set the editor content and the tracked dirty flag
        bool update_netlist_editor_content(const std::string& content, bool dirty_flag);

        // the shell surface the presenter drives
        MainWindowViewDef* m_view;

        // the source the netlist loads from and saves into
        std::unique_ptr<NetlistSource> m_netlist_source;

        // the callback that adopts an output file the charts load
        DatasetFileHandler m_dataset_file_handler;

        // the callback a finished run hands its output configuration to
        RunOutputHandler m_run_output_handler;

        // the callback a run reaches before the process starts
        RunStartedHandler m_run_started_handler;

        // the callback a run reaches when it needs an analysis first
        std::function<void()> m_on_run_needs_configuration;

        // the callback a new netlist document reaches
        NetlistOpenedHandler m_on_netlist_opened;

        // the configuration the run netlist described
        SimulationConfig m_run_config = SimulationConfig::from_xyce_directives({});

        // the private netlist the run simulates
        std::filesystem::path m_run_netlist_path;

        // the title the finished run's tab shows
        std::string m_run_title;

        // the .PLOT groups the run netlist declared
        std::vector<std::vector<std::string>> m_run_suggested_plots;

        // the working directory the simulator runs in
        std::filesystem::path m_run_working_directory;

        // the number of ports the run netlist declares
        int m_run_num_ports = 2;

        // the FILE= destinations the run netlist named, with the default files the run produces
        std::vector<PrintOutputCopy> m_run_output_copies;

        // whether the shell displays a schematic netlist, which locks the file actions
        bool m_schematic = false;

        // whether a dialog accepted directives this session, which a schematic re-export must keep
        bool m_directives_accepted = false;

        // the plugin configuration the Xyce executable path is read from
        const PluginConfig& m_plugin_config;

        // the clean title without the unsaved changes marker
        std::string m_base_title;

        // whether the editor holds unsaved changes
        bool m_netlist_editor_dirty = false;

        // whether the editor holds content
        bool m_netlist_has_content = false;

        // whether a simulation process is live
        bool m_simulation_running = false;

        // whether the launch-time capability probe is still pending
        bool m_parallel_capability_pending = false;

        // whether the run already surfaced the output panel for a diagnostic
        bool m_output_revealed = false;

        // the parser that distills the Xyce console log into a run state
        XyceLogParser m_log_parser;

        // the configuration the parameters dialog edits and the run serializes
        SimulationConfig m_simulation_config = SimulationConfig::from_xyce_directives({});

        // replace the editor body with a source that reloaded and re-render the accepted directives over it
        void seed_from_source(const std::string& content);

        // the document text the dialogs and the run describe, which falls back to the source before the editor is seeded
        [[nodiscard]] std::string document_text(const std::string& exported) const;

        // re-render the managed directives into the sanitized netlist and hand the result to the editor
        void rewrite_managed_directives();

        // whether a run is waiting for the parameters dialog to accept an analysis
        bool m_run_pending = false;

        // the netlist with its managed directives stripped, which the accepted configuration rebuilds
        std::string m_sanitized_netlist;

        // the topology the sanitized netlist was parsed into, which directive serialization expands
        NetlistTopology m_pending_topology;

        // the editor content the sanitized netlist came from, which the rewrite compares against
        std::string m_pending_original_netlist;

        // the tail of log lines remembered for the cross stream duplicate check
        std::deque<RememberedLogLine> m_recent_log_lines;

        // the private run directory the live simulation writes its outputs into
        std::shared_ptr<TempOutputDirectory> m_active_run_artifacts;
    };
} // namespace studio
