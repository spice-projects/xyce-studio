#include "presenters/main_window_presenter.h"

#include <algorithm>
#include <exception>
#include <optional>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>

#include <spdlog/spdlog.h>

#include "config/plugin_config.h"
#include "core/util.h"
#include "io/temp_output_directory.h"
#include "netlist/editor_netlist_source.h"
#include "netlist/netlist.h"
#include "simulation/option_editor.h"
#include "simulation/plot_parameters.h"
#include "simulation/print_parameters.h"

namespace
{
    // how many log lines the duplicate check remembers, which covers each repeated copy
    constexpr std::size_t RECENT_LOG_LINES = 64;

    // load the source netlist and report a failure through the status bar instead of throwing
    std::optional<std::tuple<bool, std::string>> load_netlist_or_report(NetlistSource& source, studio::MainWindowViewDef& view, const std::string_view failure_prefix) {
        try {
            // hand back the load result when the source succeeds
            return source.load_netlist();
        }
        catch (const std::exception& error) {
            // log the failure with its diagnostic
            spdlog::error("{}: {}", failure_prefix, error.what());
            // surface the failure prefix and diagnostic in the status bar
            view.set_status_text(std::string(failure_prefix) + ": " + error.what());
            // tell the caller to keep the previous state
            return std::nullopt;
        }
    }

    // remove FILE= from every .PRINT directive, continuations included, so Xyce writes its output in the run directory
    std::string strip_print_file_options(const std::string_view content) {
        // the transformed netlist
        std::string result;
        // reserve the original size, which the strip only shrinks
        result.reserve(content.size());
        // the current physical line start
        std::size_t start = 0;
        // the first line is the netlist title, which is never a directive
        bool first_line = true;
        // a .DATA block carries data lines, not directives
        bool in_data = false;
        // the netlist body ends at .END
        bool ended = false;
        // walk the netlist line by line
        while (start < content.size()) {
            // the current line end, or the end of the content
            std::size_t end = content.find('\n', start);
            // the line without its terminator
            const std::string_view line = content.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
            // the trimmed upper case line the markers are recognized by
            const std::string upper = to_upper(trim(line));
            // a line after .END is data, not a directive
            if (ended) {
                // pass the line through
                result.append(line);
            }
            // a data block keeps its lines verbatim
            else if (in_data) {
                // pass the data line through
                result.append(line);
                // the block ends with .ENDDATA
                if (upper.starts_with(".ENDDATA"))
                    in_data = false;
            }
            // the .END marker ends the directive section
            else if (upper == ".END" || upper.starts_with(".END ")) {
                // pass the marker through
                result.append(line);
                // the remaining lines are not directives
                ended = true;
            }
            // a .DATA block starts after its directive
            else if (upper == ".DATA" || upper.starts_with(".DATA ")) {
                // pass the directive through
                result.append(line);
                // the following lines are data
                in_data = true;
            }
            // a print directive owns the continuation lines that follow it
            else if (!first_line && upper.starts_with(".PRINT")) {
                // the logical statement the physical lines form
                std::string statement(trim(line));
                // consume every + continuation line so a FILE= split across lines is still removed
                while (end != std::string_view::npos) {
                    // the next physical line start
                    const std::size_t next_start = end + 1;
                    // a statement that ends at the content end has no continuation
                    if (next_start >= content.size())
                        break;
                    // the next physical line end
                    const std::size_t next_end = content.find('\n', next_start);
                    // the next line without its terminator
                    const std::string_view next = content.substr(next_start, next_end == std::string_view::npos ? std::string_view::npos : next_end - next_start);
                    // the trimmed continuation body
                    const std::string next_trimmed = trim(next);
                    // only a + line continues the directive
                    if (next_trimmed.empty() || next_trimmed.front() != '+')
                        break;
                    // join the continuation into the logical statement
                    statement += ' ';
                    statement += trim(next_trimmed.substr(1));
                    // continue after the consumed continuation
                    end = next_end;
                }
                // write the directive without its FILE= option as one logical line
                result += strip_print_file_option(statement);
            }
            // every other line passes through unchanged
            else {
                // pass the line through
                result.append(line);
            }
            // the title line is behind the walk
            first_line = false;
            // a line that ended at the content end has no newline to keep
            if (end == std::string_view::npos)
                break;
            // keep the line break
            result.push_back('\n');
            // continue after the line break
            start = end + 1;
        }
        // hand out the transformed netlist
        return result;
    }

    // insert the managed directives before the last top-level .END line, or append them with a new marker
    std::string insert_run_directives(std::string body, const std::vector<std::string>& directives, const std::vector<std::string>& passthrough) {
        // the block the directives form
        std::string block;
        // append every directive in order
        for (const std::string& directive : directives) {
            if (!block.empty())
                block.push_back('\n');
            block += directive;
        }
        // append every passthrough directive in order
        for (const std::string& directive : passthrough) {
            if (!block.empty())
                block.push_back('\n');
            block += directive;
        }
        // a body without directives stays unchanged
        if (block.empty())
            return body;
        // the last line that is exactly the end marker
        std::size_t end_start = std::string::npos;
        // the current line start
        std::size_t pos = 0;
        // walk the body line by line
        while (pos <= body.size()) {
            // the current line end, or the end of the body
            const std::size_t line_end = body.find('\n', pos);
            // the line without its terminator
            const std::string_view line = std::string_view(body).substr(pos, line_end == std::string::npos ? std::string::npos : line_end - pos);
            // a top-level end marker is the insertion point
            if (to_upper(trim(line)) == ".END")
                end_start = pos;
            // a body that ended at the content end has no next line
            if (line_end == std::string::npos)
                break;
            // continue after the line break
            pos = line_end + 1;
        }
        // a body without an end marker gains one after the directives
        if (end_start == std::string::npos) {
            // end the last line before the block
            if (!body.empty() && body.back() != '\n')
                body.push_back('\n');
            // append the directives and the marker
            body += block + "\n.END\n";
            // hand out the assembled netlist
            return body;
        }
        // insert the block before the end marker
        body.insert(end_start, block + "\n");
        // hand out the assembled netlist
        return body;
    }

    // pin the run directory when it holds an unreadable produced output
    void retain_unreadable_output(TempOutputDirectory& artifacts, const std::filesystem::path& netlist_path) {
        // the directory walk reports its errors through this code
        std::error_code error;
        // walk the produced files
        for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(artifacts.path(), error)) {
            // only a regular file can be an output
            if (!entry.is_regular_file(error))
                continue;
            // the run netlist is not a produced output
            if (entry.path() == netlist_path)
                continue;
            // keep the directory so the refused output survives this process
            artifacts.pin();
            // surface the retained source path in the log
            spdlog::warn("Retained temporary run directory after an unreadable output: {}", artifacts.path().string());
            // the directory is retained
            return;
        }
    }
} // namespace

studio::MainWindowPresenter::MainWindowPresenter(MainWindowViewDef& view, const PluginConfig& plugin_config, std::unique_ptr<NetlistSource> netlist_source, const bool schematic) :
    m_view(&view),
    // a plugin session supplies its own source; standalone starts from an untitled editor source
    m_netlist_source(netlist_source != nullptr ? std::move(netlist_source) : std::make_unique<EditorNetlistSource>([this]() { return m_view->netlist_text(); }, std::filesystem::path{})),
    m_schematic(schematic),
    m_plugin_config(plugin_config) {
    // initialize the toolbar action states before the window is shown
    refresh_action_states();
}

void studio::MainWindowPresenter::set_dataset_file_handler(DatasetFileHandler handler) { m_dataset_file_handler = std::move(handler); }

void studio::MainWindowPresenter::set_run_output_handler(RunOutputHandler handler) { m_run_output_handler = std::move(handler); }

void studio::MainWindowPresenter::set_run_started_handler(RunStartedHandler handler) { m_run_started_handler = std::move(handler); }

void studio::MainWindowPresenter::set_on_run_needs_configuration(std::function<void()> handler) { m_on_run_needs_configuration = std::move(handler); }

void studio::MainWindowPresenter::set_on_netlist_opened(NetlistOpenedHandler handler) { m_on_netlist_opened = std::move(handler); }

void studio::MainWindowPresenter::load_schematic() {
    // the schematic owns the netlist, so the editor refuses edits while it is shown
    m_view->set_netlist_read_only(true);
    // the source exports the schematic on demand
    const auto loaded = load_netlist_or_report(*m_netlist_source, *m_view, "Schematic netlist export failed");
    // a successful export becomes the editor content and the title
    if (loaded) {
        const auto [reloaded, content] = *loaded;
        // the export is the content the shell shows whether or not it reported a change
        (void)reloaded;
        // the editor follows the exported netlist
        update_netlist_editor_content(content, false);
        // the title names the schematic the netlist came from
        set_base_title(m_netlist_source->title());
    }
    // the plugin mode locks the file actions whatever the content reports
    refresh_action_states();
}

void studio::MainWindowPresenter::reload_netlist_source() {
    // a presenter without a source has nothing to reload
    if (m_netlist_source == nullptr)
        return;
    // the plugin source re-exports only when the schematic changed
    const auto loaded = load_netlist_or_report(*m_netlist_source, *m_view, "Schematic netlist export failed");
    // a failed export leaves the editor and the tabs untouched
    if (!loaded)
        return;
    // the reloaded source carries whether the schematic changed and its exported content
    const auto [reloaded, exported] = *loaded;
    // an unchanged schematic leaves the editor and the tabs untouched
    if (!reloaded)
        return;
    // the new export replaces the editor body, keeping the accepted directives
    seed_from_source(exported);
    // the title and the read only flag follow the source
    set_base_title(m_netlist_source->title());
    m_view->set_netlist_read_only(m_netlist_source->is_read_only());
    // the toolbar follows the new content
    refresh_action_states();
}

void studio::MainWindowPresenter::on_open_file(const std::filesystem::path& path) {
    // a file opened from inside a live run directory outlives the run lease
    TempOutputDirectory::pin_path(path);
    // a non netlist file is offered to the charts before it is ignored
    if (to_lower(path.extension().string()) != ".cir") {
        // a chart dataset consumes the file and the editor keeps its content
        if (m_dataset_file_handler && m_dataset_file_handler(path, nullptr))
            return;
        // an unsupported file leaves the shell untouched
        return;
    }
    // create an editor netlist source backed by the selected file, reading live editor text
    auto source = std::make_unique<EditorNetlistSource>([this]() { return m_view->netlist_text(); }, path);
    // load the netlist content and report a failure without replacing the document
    const auto loaded = load_netlist_or_report(*source, *m_view, "Netlist load failed");
    // a failed load leaves the current document untouched
    if (!loaded)
        return;
    // adopt the loaded file as the current source
    m_netlist_source = std::move(source);
    // update the window title from the source
    set_base_title(m_netlist_source->title());
    // the netlist editor is now editable
    m_view->set_netlist_read_only(false);
    // the load result carries the content the editor receives
    const auto [reloaded, content] = *loaded;
    // the reload flag is not used by opening a fresh document
    (void)reloaded;
    // set the editor content to the loaded netlist
    update_netlist_editor_content(content, false);
    // a new document starts from the configuration it declares, not the previous file's
    m_simulation_config = SimulationConfig::from_xyce_directives({});
    // the accepted directives and the pending run belong to the document that was open
    m_directives_accepted = false;
    m_run_pending = false;
    // the stripped body and the topology belong to the document that was open
    m_sanitized_netlist.clear();
    m_pending_topology = NetlistTopology{};
    m_pending_original_netlist.clear();
    // refresh toolbar/menu states
    refresh_action_states();
    // a new document closes the output tabs the previous netlist produced
    if (m_on_netlist_opened)
        m_on_netlist_opened();
}

void studio::MainWindowPresenter::on_save() {
    // an untitled netlist has no file behind it: ask the user for a location and filename before anything can be written
    if (!m_netlist_source->has_backing_file()) {
        // run the save-as flow through the view (native dialog)
        const auto path = m_view->request_netlist_save_path();
        // user canceled: the netlist stays dirty for the next save attempt
        if (!path.has_value())
            return;
        // default to the netlist format when the chosen name carries no extension
        std::filesystem::path target = path.value();
        if (target.extension().empty())
            target += ".cir";
        // build the replacement source for the chosen file
        auto source = std::make_unique<EditorNetlistSource>([this]() { return m_view->netlist_text(); }, target);
        // consume the file seed now, which the first load would otherwise take instead of later edits
        const auto loaded = load_netlist_or_report(*source, *m_view, "Netlist load failed");
        // a failed load leaves the document and source unchanged
        if (!loaded)
            return;
        // rebind the source to the chosen file so later saves write in place
        m_netlist_source = std::move(source);
        // the chosen file becomes the window title (clears the dirty marker)
        set_base_title(m_netlist_source->title());
    }
    // save content in the netlist source
    m_netlist_source->save_netlist();
    // reset the dirty flag and refresh states, which set_base_title may have already cleared
    set_netlist_editor_dirty(false);
    refresh_action_states();
}

void studio::MainWindowPresenter::on_netlist_edited() {
    // track whether the editor still holds content
    m_netlist_has_content = !m_view->netlist_text().empty();
    // mark the editor dirty and refresh states when the flag changed
    if (set_netlist_editor_dirty(true))
        refresh_action_states();
}

void studio::MainWindowPresenter::on_run_clicked() {
    // the run action doubles as the stop action while a simulation runs
    if (m_simulation_running) {
        // request a graceful shutdown through the view
        m_view->cancel_simulation_process();
        // exit
        return;
    }
    // start a simulation run over the current netlist content
    run_simulation();
}

void studio::MainWindowPresenter::run_simulation() {
    // ignore a repeated run click while the capability probe is pending
    if (m_parallel_capability_pending)
        return;
    // validate the plugin configuration before launching
    if (!m_plugin_config.is_xyce_executable_valid()) {
        // update the statusbar with an error
        m_view->set_status_text("Configured Xyce executable path is invalid");
        // exit
        return;
    }
    // a parallel run needs a launcher that can actually start several processes
    if (!m_plugin_config.is_parallel_configuration_valid()) {
        // update the statusbar with an error
        m_view->set_status_text("Parallel execution is enabled but the MPI launcher configuration is invalid");
        // exit
        return;
    }
    // a parallel run probes the binary off the ui thread before launching
    if (m_plugin_config.parallel_enabled()) {
        // mark the probe pending and show what the run is waiting for
        m_parallel_capability_pending = true;
        m_view->set_status_text("Checking Xyce MPI support...");
        // ask the view to classify the binary and resume on the ui thread
        m_view->probe_xyce_parallel_capability(m_plugin_config.xyce_executable_path(), [this](const bool capable) {
            // the probe settled
            m_parallel_capability_pending = false;
            // refuse a binary that does not report MPI support
            if (!capable) {
                // update the statusbar with an error
                m_view->set_status_text("Configured Xyce executable does not report MPI support");
                // exit
                return;
            }
            // launch over the verified parallel binary
            start_simulation_run();
        });
        // the continuation launches the run
        return;
    }
    // serial runs launch immediately
    start_simulation_run();
}

void studio::MainWindowPresenter::start_simulation_run() {
    // load the source, reporting a failed export instead of ending the process
    const auto loaded = load_netlist_or_report(*m_netlist_source, *m_view, "Schematic netlist export failed");
    // a failed export refuses the run without launching
    if (!loaded)
        return;
    // the load result carries whether a reload happened and the exported content
    const auto [reloaded, exported] = *loaded;
    // a reloaded export replaces the editor body before the run describes it
    if (reloaded)
        seed_from_source(exported);
    // the editor is the document the user configured, so accepted directives reach the run
    const std::string content = document_text(exported);
    // guard against an editor that holds no netlist content
    if (content.empty()) {
        // update the statusbar
        m_view->set_status_text("No netlist content to simulate");
        // exit
        return;
    }
    // the workspace the simulator runs in, which resolves relative FILE= destinations
    const std::filesystem::path working_directory = m_netlist_source->working_directory();
    // parse the netlist once, so the run and the output resolution share the configuration it declares
    const auto [sanitized, topology] = parse_netlist(content);
    // remember the configuration and the paths a finished run resolves its datasets from
    m_run_config = SimulationConfig::from_xyce_directives(topology.m_directives);
    // remember the charts the netlist's .PLOT directives declare
    m_run_suggested_plots = plot_chart_groups(topology.m_plot_directives);
    // the plotted quantities join the analysis print, so a chart can read a quantity the netlist only plotted
    m_run_config.augment_analysis_print_variables(plot_output_variables(m_run_suggested_plots), true);
    m_run_num_ports = std::max(1, static_cast<int>(std::count_if(topology.m_devices.begin(), topology.m_devices.end(), [](const Device& device) { return device.m_type_letter == "P"; })));
    m_run_working_directory = working_directory;
    // a netlist without an analysis needs one before the run can start
    if (std::holds_alternative<std::monostate>(m_run_config.analysis)) {
        // the run resumes once the dialog accepts an analysis
        m_run_pending = true;
        // clear the launch status while the parameters dialog is open
        m_view->set_status_text("");
        // the shell opens the parameters dialog over the configuration the netlist describes
        if (m_on_run_needs_configuration) {
            m_on_run_needs_configuration();
            // the launch waits for the accepted analysis
            return;
        }
        // a shell without a dialog cannot resume the pending run
        m_run_pending = false;
        // exit
        return;
    }
    // create the private directory every output of this run writes into
    const auto run_artifacts = TempOutputDirectory::create();
    // check the run directory was created
    if (!run_artifacts) {
        // update the statusbar with an error
        m_view->set_status_text("Failed to create temporary output directory");
        // exit
        return;
    }
    // build the temporary netlist path inside the run directory
    const auto temp_path = run_artifacts->netlist_path();
    // remember the private netlist the produced file names derive from
    m_run_netlist_path = temp_path;
    // remember the title the finished run's tab shows, which the live source may no longer own
    m_run_title = m_netlist_source->title().empty() ? "Simulation" : m_netlist_source->title();
    // record the FILE= destination of every .PRINT directive with the default file the run produces for it
    m_run_output_copies = collect_print_file_copies(topology.m_directives, temp_path, working_directory);
    // the directives the simulator reads, which carry the augmented print and no chart-only directive
    const std::vector<std::string> run_directives = m_run_config.to_xyce_directives(topology);
    // rebuild the netlist without the chart-only directives, which the simulator must not see
    const std::string run_netlist = insert_run_directives(sanitized, run_directives, topology.m_passthrough_directives);
    // remove every FILE= destination so the produced files stay in the private run directory
    if (!run_artifacts->write_netlist(strip_print_file_options(run_netlist))) {
        // update the statusbar with an error
        m_view->set_status_text("Failed to create temporary netlist file");
        // exit and let the run directory owner remove the empty directory
        return;
    }
    // keep the run directory alive until the run finishes, which no dataset references yet
    m_active_run_artifacts = run_artifacts;
    // mark the simulation as running
    m_simulation_running = true;
    // drop the distilled state and the remembered log of the previous run
    m_log_parser.reset();
    m_recent_log_lines.clear();
    // reset the output log for this run
    m_view->clear_output();
    // the fresh log starts hidden and surfaces on a diagnostic
    m_view->hide_output_panel();
    // a new run reveals the panel on its first diagnostic
    m_output_revealed = false;
    // release the previous run's companions before the simulator rewrites any external file they map
    if (m_run_started_handler)
        m_run_started_handler();
    // launch the simulation through the view, which wires the runner
    m_view->start_simulation_process(build_simulation_argv(temp_path), working_directory);
    // refresh toolbar/menu states
    refresh_action_states();
    // reveal the run indicator from the first line the parser sees
    publish_simulation_progress();
    // clear the statusbar message, the output panel already reports the run
    m_view->set_status_text("");
}

std::vector<std::string> studio::MainWindowPresenter::build_simulation_argv(const std::filesystem::path& netlist_path) const {
    // a serial run invokes the configured Xyce binary directly
    if (!m_plugin_config.parallel_enabled()) {
        // log the resolved command line
        spdlog::info("Xyce simulation command: {} {}", m_plugin_config.xyce_executable_path(), netlist_path.string());
        return {m_plugin_config.xyce_executable_path(), netlist_path.string()};
    }
    // the command being assembled for a parallel run
    std::vector<std::string> argv;
    // the launcher wraps the simulator, so it has to come first
    argv.push_back(m_plugin_config.mpi_launcher_path());
    // the launcher options the user typed, tokenized on whitespace
    for (const auto& argument : tokenize_owned(m_plugin_config.mpi_launcher_arguments()))
        argv.push_back(argument);
    // the launcher starts this many copies of the simulator
    argv.push_back("-np");
    // the process count the configuration carries
    argv.push_back(std::to_string(m_plugin_config.process_count()));
    // the parallel-capable Xyce binary every one of those copies runs
    argv.push_back(m_plugin_config.xyce_executable_path());
    // the netlist is always the final argument
    argv.push_back(netlist_path.string());
    // join the command so the log records one readable line
    std::string joined;
    for (const auto& argument : argv) {
        // separate the arguments with a space
        if (!joined.empty())
            joined += " ";
        joined += argument;
    }
    // log the resolved command line
    spdlog::info("Parallel Xyce simulation command: {}", joined);
    return argv;
}

void studio::MainWindowPresenter::on_output_close() {
    // hide the output panel, which the run leaves closed until its next diagnostic
    m_view->hide_output_panel();
}

void studio::MainWindowPresenter::on_simulation_stdout(const std::string& line) {
    // classify the line, append it to the output log and refresh the progress
    handle_simulation_log_line(line, false);
}

void studio::MainWindowPresenter::on_simulation_stderr(const std::string& line) {
    // classify the line, append it to the output log and refresh the progress
    handle_simulation_log_line(line, true);
}

void studio::MainWindowPresenter::handle_simulation_log_line(const std::string& line, const bool from_stderr) {
    // drop the copy of a line the other stream already delivered, Xyce writes every message to both
    if (is_cross_stream_duplicate(line, from_stderr))
        return;
    // remember the line so the copy arriving on the other stream is recognized
    m_recent_log_lines.push_back(RememberedLogLine{.line = line, .from_stderr = from_stderr});
    // drop the oldest line once the tail is full
    if (m_recent_log_lines.size() > RECENT_LOG_LINES)
        m_recent_log_lines.pop_front();
    // the row the line is appended at, the parser records it for the first warning and error
    const std::size_t row = m_view->output_line_count();
    // classify the line by the report prefix Xyce wrote it with
    const LogSeverity severity = m_log_parser.feed(line, row);
    // forward the line to the view for display
    m_view->append_output_line(line, severity);
    // the first diagnostic of a run surfaces the panel, which stays hidden for a quiet log
    if (m_simulation_running && !m_output_revealed && (severity == LogSeverity::warning || severity == LogSeverity::error)) {
        m_output_revealed = true;
        m_view->show_output_panel();
    }
    // hand the refreshed progress to the view
    publish_simulation_progress();
}

void studio::MainWindowPresenter::publish_simulation_progress() {
    // the parser distills the percentage, the estimate, the phase and the counts
    const XyceLogState& state = m_log_parser.state();
    SimulationProgress progress;
    progress.running = m_simulation_running;
    progress.determinate = state.percentage.has_value();
    progress.percentage = state.percentage.value_or(0.0);
    progress.eta = state.eta;
    progress.phase = state.phase;
    progress.warnings = state.warnings;
    progress.errors = state.errors;
    // hand the refreshed run state to the status bar and the output header
    m_view->set_simulation_progress(progress);
}

bool studio::MainWindowPresenter::is_cross_stream_duplicate(const std::string& line, const bool from_stderr) const {
    // look for an identical line the other stream already delivered; a repeated line stays visible
    return std::any_of(m_recent_log_lines.begin(), m_recent_log_lines.end(), [&line, from_stderr](const RememberedLogLine& remembered) { return remembered.from_stderr != from_stderr && remembered.line == line; });
}

void studio::MainWindowPresenter::on_simulation_finished(const int exit_code, const bool was_canceled) {
    // a duplicate or late finish belongs to no live run
    if (!m_simulation_running)
        return;
    // mark the simulation as no longer running
    m_simulation_running = false;
    // refresh states so the run action reads Run again
    refresh_action_states();
    // fold the indicator away while the log keeps the final counts
    publish_simulation_progress();
    // handle canceled simulations
    if (was_canceled) {
        // update the statusbar
        m_view->set_status_text("Simulation canceled");
        // reveal the log a cancelled run left behind
        m_view->show_output_panel();
        // release the canceled run directory, no dataset references its outputs
        m_active_run_artifacts.reset();
        // exit
        return;
    }
    // a successful run offers its outputs to the charts before the directory lease is dropped
    if (exit_code == 0) {
        // the run directory that owns the produced files
        std::shared_ptr<TempOutputDirectory> artifacts = m_active_run_artifacts;
        // describe the finished run so the charts resolve every produced dataset from one configuration
        const RunOutput output{.config = m_run_config, .netlist_path = m_run_netlist_path, .working_directory = m_run_working_directory, .num_ports = m_run_num_ports, .suggested_plots = m_run_suggested_plots, .title = m_run_title};
        // a run output handler adopts the datasets and the directory lease together
        const bool handler_called = artifacts != nullptr && m_run_output_handler;
        // the handler reports the datasets it adopted
        const RunOutputResult result = handler_called ? m_run_output_handler(output, artifacts) : RunOutputResult{};
        // the analysis file itself decides whether its user copy may be replaced
        const bool primary_loaded = result.analysis_loaded;
        // resolve the analysis print file so a failed parse does not overwrite any user copy sharing its produced file
        std::filesystem::path analysis_output_path;
        if (const auto analysis_print = m_run_config.analysis_print_parameters())
            analysis_output_path = default_print_output_file(*analysis_print, m_run_netlist_path);
        // copy every recorded FILE= destination from the default file the run produced
        bool copy_failed = false;
        for (const PrintOutputCopy& copy : m_run_output_copies) {
            // preserve the user copy of the analysis file when no dataset could read the produced file
            if (!primary_loaded && !analysis_output_path.empty() && copy.produced_file == analysis_output_path)
                continue;
            // remember a failed destination copy so its produced file is not deleted
            if (!copy_output_to_destination(copy))
                copy_failed = true;
        }
        // retain the run directory when a copy failed, the produced file is the only remaining source
        if (copy_failed && artifacts != nullptr) {
            // pin the directory so its files survive this process
            artifacts->pin();
            // surface the retained source path in the log
            spdlog::warn("Retained temporary run directory after a failed destination copy: {}", artifacts->path().string());
        }
        // a run that expected output but produced none is reported as such, so stale charts are not mistaken for results
        const auto produced = m_run_config.produced_measurements();
        const bool expected_output = m_run_config.analysis_print_parameters().has_value() || produced.s_parameters || produced.fft || produced.fourier || produced.pce;
        // retain an unreadable produced output so the user can inspect the file the charts refused
        if (handler_called && result.outcome == RunOutputOutcome::None && expected_output && artifacts != nullptr)
            retain_unreadable_output(*artifacts, m_run_netlist_path);
        // the datasets keep the run directory alive until their tabs close
        m_active_run_artifacts.reset();
        // report the outcome, which names a missing output or a failed copy instead of a plain success
        if (handler_called && result.outcome == RunOutputOutcome::None && expected_output)
            m_view->set_status_text("Simulation finished but output file could not be found");
        else if (copy_failed)
            m_view->set_status_text("Simulation finished but output copy failed");
        else
            m_view->set_status_text("Simulation finished");
        // a produced result replaces the log; a run without one keeps the panel so the log stays readable
        if (handler_called && result.outcome != RunOutputOutcome::None)
            m_view->hide_output_panel();
        else
            m_view->show_output_panel();
        // exit
        return;
    }
    // a failed run releases the run directory, no dataset references its outputs
    m_active_run_artifacts.reset();
    // report the failure
    m_view->set_status_text("Simulation failed with exit code " + std::to_string(exit_code));
    // reveal the log a failed run left behind
    m_view->show_output_panel();
}

bool studio::MainWindowPresenter::copy_output_to_destination(const PrintOutputCopy& copy) const {
    // no copy is needed when the destination is the produced file itself
    if (copy.destination_file == copy.produced_file)
        return true;
    // a missing produced file leaves no source to copy, which is not a failed copy
    std::error_code error;
    if (!std::filesystem::exists(copy.produced_file, error))
        return true;
    // create the destination parent directory when it is missing
    std::filesystem::create_directories(copy.destination_file.parent_path(), error);
    // write the copy beside the destination so an open mapping keeps the previous inode
    std::filesystem::path staging = copy.destination_file;
    staging += ".studio-copy";
    // copy the produced file into the staging path
    std::filesystem::copy_file(copy.produced_file, staging, std::filesystem::copy_options::overwrite_existing, error);
    // only a completed staging copy may replace the destination
    if (!error) {
        // replace the destination with the completed copy
        std::filesystem::rename(staging, copy.destination_file, error);
        // a platform that refuses to replace an open destination retries after removing it
        if (error) {
            // remove the destination so the second rename can place the copy
            std::error_code remove_error;
            std::filesystem::remove(copy.destination_file, remove_error);
            // retry the rename with the destination gone
            error.clear();
            std::filesystem::rename(staging, copy.destination_file, error);
        }
    }
    // drop a staging file the failed copy left behind
    if (error) {
        // remove the partial staging copy
        std::error_code remove_error;
        std::filesystem::remove(staging, remove_error);
        // log the destination that could not be updated and the source that is retained
        spdlog::warn("Failed to copy output file to '{}' from '{}': {}", copy.destination_file.string(), copy.produced_file.string(), error.message());
        // report the failure
        return false;
    }
    // report the successful copy
    return true;
}

const SimulationConfig& studio::MainWindowPresenter::prepare_simulation_parameters() {
    // load the source, reporting a failed export instead of throwing into the dialog callback
    const auto loaded = load_netlist_or_report(*m_netlist_source, *m_view, "Schematic netlist export failed");
    // the exported content the dialog falls back to when the source did not load
    std::string exported;
    // a successful load replaces the editor body before the dialog reads it
    if (loaded) {
        const auto [reloaded, exported_content] = *loaded;
        // remember the exported netlist the dialog describes
        exported = exported_content;
        // a reloaded export replaces the editor body before the dialog reads it
        if (reloaded)
            seed_from_source(exported_content);
    }
    // the editor is the document the dialog describes, so accepted directives survive a source that did not reload
    const std::string content = document_text(exported);
    // split the managed directives out of the netlist body, which the accepted configuration rebuilds
    const auto [sanitized_netlist, topology] = parse_netlist(content);
    // remember the parse result so the accepted configuration can rebuild the netlist
    m_sanitized_netlist = sanitized_netlist;
    m_pending_topology = topology;
    m_pending_original_netlist = content;
    // build the configuration the netlist directives describe
    SimulationConfig parsed = SimulationConfig::from_xyce_directives(topology.m_directives);
    // a netlist that declares an analysis replaces the analysis and top-level directives
    if (!std::holds_alternative<std::monostate>(parsed.analysis))
        m_simulation_config = std::move(parsed);
    // a netlist without an analysis still updates the top-level directives while keeping any prior accepted analysis
    else {
        m_simulation_config.steps = std::move(parsed.steps);
        m_simulation_config.data_blocks = std::move(parsed.data_blocks);
        m_simulation_config.options = std::move(parsed.options);
        m_simulation_config.unassociated_prints = std::move(parsed.unassociated_prints);
        m_simulation_config.replace_ground = parsed.replace_ground;
        m_simulation_config.ic_parameters = std::move(parsed.ic_parameters);
        m_simulation_config.remove_unused = std::move(parsed.remove_unused);
        m_simulation_config.add_resistors = std::move(parsed.add_resistors);
        m_simulation_config.measures = std::move(parsed.measures);
        m_simulation_config.nodeset_parameters = std::move(parsed.nodeset_parameters);
    }
    // hand the dialog the configuration it edits
    return m_simulation_config;
}

void studio::MainWindowPresenter::on_simulation_parameters_accepted(const SimulationConfig& config) {
    // a configuration accepted before the netlist was parsed describes the current editor content
    if (m_pending_original_netlist.empty() && m_sanitized_netlist.empty())
        static_cast<void>(prepare_simulation_parameters());
    // store the configuration the dialog accepted, which is what a later run serializes
    m_simulation_config = config;
    // a schematic re-export must keep the directives the dialog set
    m_directives_accepted = true;
    // render the accepted directives into the netlist
    rewrite_managed_directives();
    // a run that waited for an analysis starts once the dialog accepted one
    if (m_run_pending) {
        // this accept settles the pending run
        m_run_pending = false;
        // the rewritten netlist is the one the run describes
        run_simulation();
    }
}

void studio::MainWindowPresenter::on_simulation_parameters_cancelled() {
    m_run_pending = false;
    // clear any launch status left behind when the dialog opened
    m_view->set_status_text("");
}

const OptionParameters& studio::MainWindowPresenter::prepare_options() {
    // parse the netlist the way the parameters dialog does, so the accepted options keep the analysis
    const SimulationConfig& parsed = prepare_simulation_parameters();
    // hand the dialog the options it edits
    return parsed.options;
}

void studio::MainWindowPresenter::on_options_accepted(const OptionParameters& options) {
    // an accept that changed nothing leaves the netlist exactly as the editor holds it
    if (options == m_simulation_config.options)
        return;
    // store the options the dialog accepted, which the next run serializes
    m_simulation_config.options = options;
    // a schematic re-export must keep the options the dialog set
    m_directives_accepted = true;
    // the content the editor holds, which the rewrite leaves otherwise untouched
    const std::string content = m_view->netlist_text();
    // replace only the .OPTIONS directives the editor owns
    const std::string final_netlist = option_editor::rewrite_directives(content, options);
    // an edit that changed the text marks the editor dirty, which the save action follows
    if (update_netlist_editor_content(final_netlist, m_netlist_editor_dirty || content != final_netlist))
        refresh_action_states();
    // the rewritten netlist is the content a later action operates on
    m_pending_original_netlist = final_netlist;
}

std::string studio::MainWindowPresenter::document_text(const std::string& exported) const {
    // the editor holds the document once it is seeded
    const std::string& editor = m_view->netlist_text();
    // a view that has not been seeded yet describes the source content instead
    return editor.empty() ? exported : editor;
}

void studio::MainWindowPresenter::seed_from_source(const std::string& content) {
    // the reloaded content replaces the editor body
    update_netlist_editor_content(content, false);
    // remember the body and the topology the accepted directives render into
    const auto [sanitized_netlist, topology] = parse_netlist(content);
    m_sanitized_netlist = sanitized_netlist;
    m_pending_topology = topology;
    m_pending_original_netlist = content;
    // a dialog accepted this session keeps its directives across the reload
    if (!m_directives_accepted)
        return;
    // render the accepted configuration over the fresh body
    rewrite_managed_directives();
}

void studio::MainWindowPresenter::rewrite_managed_directives() {
    // render the managed directives the configuration owns
    std::vector<std::string> directives = m_simulation_config.to_xyce_directives(m_pending_topology);
    // the .PLOT chart directives the parser extracted rejoin the block, which keeps them out of the simulator's hands
    directives.insert(directives.end(), m_pending_topology.m_plot_directives.begin(), m_pending_topology.m_plot_directives.end());
    // re-insert them before .END in the sanitized netlist
    const std::string final_netlist = build_final_netlist(m_sanitized_netlist, directives, m_pending_topology.m_passthrough_directives);
    // an edit that changed the rendered netlist marks the editor dirty, which the save action follows
    if (update_netlist_editor_content(final_netlist, m_netlist_editor_dirty || m_pending_original_netlist != final_netlist))
        refresh_action_states();
    // the rewritten netlist is the content a later action operates on
    m_pending_original_netlist = final_netlist;
}

void studio::MainWindowPresenter::refresh_action_states() {
    // a schematic owns the netlist, so the file actions stay off; standalone keeps open available
    m_view->set_open_enabled(!m_schematic);
    m_view->set_save_enabled(!m_schematic && m_netlist_editor_dirty && m_netlist_has_content && !m_netlist_source->is_read_only());
    // the run action reads Run once the editor holds netlist content and Stop while the simulation runs
    m_view->set_run_enabled(m_netlist_has_content);
    // the configure action needs a netlist to describe an analysis
    m_view->set_configure_enabled(m_netlist_has_content);
    m_view->set_simulation_running(m_simulation_running);
}

bool studio::MainWindowPresenter::set_netlist_editor_dirty(bool flag) {
    // previous dirty state
    const bool previous_dirty_state = m_netlist_editor_dirty;
    // a schematic cannot be saved, so it never reports unsaved changes
    m_netlist_editor_dirty = !m_schematic && flag;
    // prefix the base title while the editor holds unsaved changes
    m_view->set_title(m_netlist_editor_dirty ? "* " + m_base_title : m_base_title);
    // return true if the dirty state changed, false if it remained the same
    return previous_dirty_state != m_netlist_editor_dirty;
}

void studio::MainWindowPresenter::set_base_title(const std::string& title) {
    // store the clean base title
    m_base_title = title;
    // re-render the title with the current dirty marker preserved
    set_netlist_editor_dirty(m_netlist_editor_dirty);
}

bool studio::MainWindowPresenter::update_netlist_editor_content(const std::string& content, bool dirty_flag) {
    // set the editor content through the view
    m_view->set_netlist_text(content);
    // track whether the editor holds content
    m_netlist_has_content = !content.empty();
    // return whether the dirty state changed
    return set_netlist_editor_dirty(dirty_flag);
}
