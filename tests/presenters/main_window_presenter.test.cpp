#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "config/plugin_config.h"
#include "io/temp_output_directory.h"
#include "netlist/netlist_source.h"
#include "presenters/main_window_presenter.h"
#include "simulation/option_parameters.h"
#include "simulation/transient_simulation_parameters.h"
#include "views/main_window/main_window_view_def.h"

namespace
{
    // the view double records what the presenter asks the surface to do
    class FakeView final : public studio::MainWindowViewDef
    {
    public:
        void set_event_handler(studio::MainWindowViewEvents*) override {}

        void set_netlist_text(std::string_view content) override {
            editor_text = std::string(content);
            seeded_texts.emplace_back(editor_text);
        }

        [[nodiscard]] std::string netlist_text() const override {
            // a test can make the editor surface throw to exercise load failure handling
            if (throw_on_netlist_text)
                throw std::runtime_error("editor text unavailable");
            return editor_text;
        }

        void set_netlist_read_only(bool read_only) override {
            read_only_count++;
            read_only_last = read_only;
        }

        void set_status_text(std::string_view text) override { statuses.emplace_back(text); }

        void set_title(std::string_view title) override { titles.emplace_back(title); }

        void set_open_enabled(bool enabled) override { open_enabled = enabled; }

        void set_save_enabled(bool enabled) override { save_enabled = enabled; }

        void set_run_enabled(bool enabled) override { run_enabled = enabled; }

        void set_configure_enabled(bool enabled) override { configure_enabled = enabled; }

        void set_simulation_running(bool running) override { running_label = running; }

        void set_simulation_progress(const studio::SimulationProgress& progress) override {
            progress_count++;
            progress_last = progress;
        }

        void show_output_panel() override { output_panel_visible = true; }

        void hide_output_panel() override { output_panel_visible = false; }

        void clear_output() override {
            output_lines.clear();
            clear_count++;
        }

        void append_output_line(std::string_view line, LogSeverity severity) override { output_lines.emplace_back(std::string(line), severity); }

        [[nodiscard]] std::size_t output_line_count() const override { return output_lines.size(); }

        void probe_xyce_parallel_capability(std::string xyce_executable_path, std::function<void(bool)> callback) override {
            probe_count++;
            probe_path = std::move(xyce_executable_path);
            // a deferred double keeps the callback for the test to complete
            if (defer_capability_probe) {
                pending_capability_callback = std::move(callback);
                return;
            }
            // report the scripted classification synchronously like an immediate probe answer
            if (callback)
                callback(parallel_capability);
        }

        void start_simulation_process(const std::vector<std::string>& argv, const std::filesystem::path& working_directory) override {
            start_count++;
            start_argv = argv;
            // the program is the first argument of the command
            start_program = argv.empty() ? std::string{} : argv.front();
            // the netlist is the final argument of the command
            start_netlist_path = argv.empty() ? std::filesystem::path{} : std::filesystem::path(argv.back());
            start_working_directory = working_directory;
        }

        void cancel_simulation_process() override { cancel_count++; }

        [[nodiscard]] std::optional<std::filesystem::path> request_netlist_save_path() override {
            save_as_count++;
            // the scripted choice the test made, which an absent value reads as a cancelled panel
            return save_as_path;
        }

        // the text the editor currently edits
        std::string editor_text;

        // every seeded content the presenter pushed
        std::vector<std::string> seeded_texts;

        // every title the presenter rendered
        std::vector<std::string> titles;

        // every status the presenter reported
        std::vector<std::string> statuses;

        // the read only state the presenter last applied and how often it was set
        int read_only_count = 0;
        bool read_only_last = false;

        // the enablement the presenter last applied
        bool open_enabled = false;
        bool save_enabled = false;
        bool run_enabled = false;
        bool configure_enabled = false;
        bool running_label = false;

        // the run state the presenter last published
        int progress_count = 0;
        studio::SimulationProgress progress_last;

        // the output panel visibility and the log the presenter appended
        bool output_panel_visible = false;
        std::vector<std::pair<std::string, LogSeverity>> output_lines;
        int clear_count = 0;

        // the capability probe the presenter requested
        int probe_count = 0;
        std::string probe_path;
        bool parallel_capability = true;
        bool defer_capability_probe = false;
        std::function<void(bool)> pending_capability_callback;

        // the simulation process launches and cancels the presenter requested
        int start_count = 0;
        int cancel_count = 0;
        std::vector<std::string> start_argv;
        std::string start_program;
        std::filesystem::path start_netlist_path;
        std::filesystem::path start_working_directory;

        // whether reading the editor text throws
        bool throw_on_netlist_text = false;

        // the save-as flow the fake answers
        std::optional<std::filesystem::path> save_as_path;
        int save_as_count = 0;
    };

    // point the filesystem at a clean root for one test and remove it afterwards
    class ScratchDirectory
    {
    public:
        explicit ScratchDirectory(const std::filesystem::path& root) :
            m_root(root) {
            // start from a clean root, so a previous failed run cannot seed this one
            std::error_code ec;
            std::filesystem::remove_all(m_root, ec);
            std::filesystem::create_directories(m_root, ec);
        }

        ScratchDirectory(const ScratchDirectory&) = delete;

        ScratchDirectory& operator=(const ScratchDirectory&) = delete;

        ~ScratchDirectory() {
            // the root holds every file the test created
            std::error_code ec;
            std::filesystem::remove_all(m_root, ec);
        }

        // hand out the root the test writes into
        [[nodiscard]] const std::filesystem::path& path() const { return m_root; }

    private:
        // the root every artifact of the test lives under
        std::filesystem::path m_root;
    };

    // the netlist source double a plugin session supplies
    class FakeNetlistSource final : public NetlistSource
    {
    public:
        // the content the source reports as reloaded
        std::string content = "* reloaded schematic\nV1 in 0 1\n.END\n";

        // whether the load reports a reload
        bool reloaded = true;

        // whether the source reports itself read only
        bool read_only = true;

        // whether the exporter fails the load
        bool fail = false;

        // how many times the shell loaded and saved the source
        int loads = 0;

        int saves = 0;

        [[nodiscard]] std::string title() const override { return "schematic.kicad_sch"; }

        [[nodiscard]] bool is_read_only() const override { return read_only; }

        [[nodiscard]] bool has_backing_file() const override { return true; }

        [[nodiscard]] std::filesystem::path working_directory() const override { return {}; }

        [[nodiscard]] std::tuple<bool, std::string> load_netlist() override {
            // the shell asks the exporter for the current netlist
            loads++;
            // a failed export reports the way the KiCad exporter does
            if (fail)
                throw std::runtime_error("kicad-cli failed");
            return {reloaded, content};
        }

        void save_netlist(const std::string&) override { saves++; }
    };
} // namespace

TEST(StudioMainWindowPresenterChecks, startup_is_untitled_clean_and_save_disabled) {
    // arrange
    const PluginConfig config;
    FakeView view;
    // act
    studio::MainWindowPresenter presenter(view, config);
    // assert: the toolbar starts in the untitled state and no title was rendered
    EXPECT_TRUE(view.open_enabled);
    EXPECT_FALSE(view.save_enabled);
    EXPECT_FALSE(view.run_enabled);
    EXPECT_TRUE(view.titles.empty());
    EXPECT_EQ(view.read_only_count, 0);
}

TEST(StudioMainWindowPresenterChecks, open_loads_the_netlist_and_starts_clean) {
    // arrange: a netlist file with known content
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-open");
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        std::ofstream file(netlist);
        file << "* a simple tran netlist\nV1 in 0 1\n.END\n";
    }
    const PluginConfig config;
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    // act
    presenter.on_open_file(netlist);
    // assert: the file content is in the editor, the title carries the name and the state is clean
    EXPECT_EQ(view.editor_text, "* a simple tran netlist\nV1 in 0 1\n.END\n");
    EXPECT_EQ(view.titles.back(), "tran.cir");
    EXPECT_EQ(view.read_only_count, 1);
    EXPECT_FALSE(view.read_only_last);
    EXPECT_FALSE(view.save_enabled);
    EXPECT_TRUE(view.run_enabled);
}

TEST(StudioMainWindowPresenterChecks, open_ignores_non_netlist_extensions) {
    // arrange
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-ignore");
    const PluginConfig config;
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    // act
    presenter.on_open_file(scratch.path() / "run.raw");
    // assert: nothing was loaded and no title was rendered
    EXPECT_TRUE(view.seeded_texts.empty());
    EXPECT_TRUE(view.titles.empty());
    EXPECT_EQ(view.read_only_count, 0);
}

TEST(StudioMainWindowPresenterChecks, open_missing_file_shows_empty_editor) {
    // arrange: a path no file backs
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-missing");
    const PluginConfig config;
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    // act
    presenter.on_open_file(scratch.path() / "absent.cir");
    // assert: the load failed, so the editor holds nothing and save stays unreachable
    EXPECT_EQ(view.editor_text, "");
    EXPECT_EQ(view.titles.back(), "absent.cir");
    EXPECT_FALSE(view.save_enabled);
}

TEST(StudioMainWindowPresenterChecks, edit_marks_dirty_and_enables_save) {
    // arrange: a loaded netlist
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-edit");
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        std::ofstream file(netlist);
        file << ".END\n";
    }
    const PluginConfig config;
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    // act: the user types into the editor
    view.editor_text = ".END\n* typed\n";
    presenter.on_netlist_edited();
    // assert: the title carries the marker and save is available
    EXPECT_EQ(view.titles.back(), "* tran.cir");
    EXPECT_TRUE(view.save_enabled);
}

TEST(StudioMainWindowPresenterChecks, save_writes_the_backing_file_and_clears_dirty) {
    // arrange: a loaded netlist the user edited
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-save");
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        std::ofstream file(netlist);
        file << ".END\n";
    }
    const PluginConfig config;
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    view.editor_text = ".END\n* saved line\n";
    presenter.on_netlist_edited();
    // act
    presenter.on_save();
    // assert: the file received the edit, the marker is gone and save is disabled again
    std::ifstream file(netlist);
    const std::string saved((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    EXPECT_EQ(saved, ".END\n* saved line\n");
    EXPECT_EQ(view.titles.back(), "tran.cir");
    EXPECT_FALSE(view.save_enabled);
    EXPECT_EQ(view.save_as_count, 0);
}

TEST(StudioMainWindowPresenterChecks, untitled_save_runs_save_as_and_renames_the_title) {
    // arrange: an untitled netlist the user typed into
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-save-as");
    const PluginConfig config;
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    view.editor_text = "* typed from scratch\n.END\n";
    presenter.on_netlist_edited();
    view.save_as_path = scratch.path() / "newname";
    // act
    presenter.on_save();
    // assert: the missing extension defaulted to the netlist format and the file received the text
    std::ifstream file(scratch.path() / "newname.cir");
    const std::string saved((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    EXPECT_EQ(saved, "* typed from scratch\n.END\n");
    EXPECT_EQ(view.titles.back(), "newname.cir");
    EXPECT_FALSE(view.save_enabled);
    // assert: the rebound source writes in place without asking again
    view.editor_text = "* second edit\n";
    presenter.on_netlist_edited();
    EXPECT_TRUE(view.save_enabled);
    presenter.on_save();
    std::ifstream again(scratch.path() / "newname.cir");
    const std::string resaved((std::istreambuf_iterator<char>(again)), std::istreambuf_iterator<char>());
    EXPECT_EQ(resaved, "* second edit\n");
    EXPECT_EQ(view.save_as_count, 1);
}

TEST(StudioMainWindowPresenterChecks, cancelled_save_as_keeps_the_netlist_dirty) {
    // arrange: an untitled netlist the user typed into
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-save-cancel");
    const PluginConfig config;
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    view.editor_text = "* typed from scratch\n.END\n";
    presenter.on_netlist_edited();
    view.save_as_path = std::nullopt;
    // act
    presenter.on_save();
    // assert: the netlist stays dirty and no file was written
    EXPECT_EQ(view.titles.back(), "* ");
    EXPECT_TRUE(view.save_enabled);
    EXPECT_TRUE(std::filesystem::is_empty(scratch.path()));
}

TEST(StudioMainWindowPresenterChecks, run_refuses_an_invalid_xyce_executable) {
    // arrange: a netlist loaded and a configuration that names no executable
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-invalid");
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        std::ofstream file(netlist);
        file << "* tran\n.tran 1m 10m\n.END\n";
    }
    const PluginConfig config;
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    view.statuses.clear();
    // act
    presenter.on_run_clicked();
    // assert: the run was refused with the configuration error and no process started
    EXPECT_EQ(view.statuses.back(), "Configured Xyce executable path is invalid");
    EXPECT_EQ(view.start_count, 0);
    EXPECT_FALSE(view.running_label);
    EXPECT_FALSE(view.output_panel_visible);
}

TEST(StudioMainWindowPresenterChecks, run_refuses_an_empty_netlist) {
    // arrange: a valid executable and an editor that holds nothing
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-empty");
    const std::filesystem::path fake_exe = scratch.path() / "Xyce";
    {
        std::ofstream file(fake_exe);
        file << "#!/bin/sh\nexit 0\n";
    }
    std::filesystem::permissions(fake_exe, std::filesystem::perms::owner_all);
    const PluginConfig config(fake_exe.string());
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    view.statuses.clear();
    // act
    presenter.on_run_clicked();
    // assert: the run was refused with the content error and no process started
    EXPECT_EQ(view.statuses.back(), "No netlist content to simulate");
    EXPECT_EQ(view.start_count, 0);
    EXPECT_FALSE(view.output_panel_visible);
}

TEST(StudioMainWindowPresenterChecks, run_starts_the_process_and_streams_the_log) {
    // arrange: a valid executable and a loaded netlist
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-stream");
    const std::filesystem::path fake_exe = scratch.path() / "Xyce";
    {
        std::ofstream file(fake_exe);
        file << "#!/bin/sh\nexit 0\n";
    }
    std::filesystem::permissions(fake_exe, std::filesystem::perms::owner_all);
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        std::ofstream file(netlist);
        file << "* tran\n.tran 1m 10m\n.END\n";
    }
    const PluginConfig config(fake_exe.string());
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    view.statuses.clear();
    // act: start the run
    presenter.on_run_clicked();
    // assert: the process was launched with the configured executable over a private netlist copy
    EXPECT_EQ(view.start_count, 1);
    EXPECT_EQ(view.start_program, fake_exe.string());
    EXPECT_EQ(view.start_working_directory, scratch.path());
    std::ifstream temp_netlist(view.start_netlist_path);
    const std::string written((std::istreambuf_iterator<char>(temp_netlist)), std::istreambuf_iterator<char>());
    EXPECT_NE(written.find(".TRAN 1m 10m"), std::string::npos);
    EXPECT_NE(written.find(".END"), std::string::npos);
    // assert: the shell entered the running state with a reset log and a panel held back for diagnostics
    EXPECT_FALSE(view.output_panel_visible);
    EXPECT_EQ(view.clear_count, 1);
    EXPECT_TRUE(view.output_lines.empty());
    EXPECT_TRUE(view.running_label);
    EXPECT_TRUE(view.run_enabled);
    EXPECT_EQ(view.statuses.back(), "");
    // act: stream one stdout line, then the copy Xyce writes on the other stream
    presenter.on_simulation_stdout("Netlist warning in file tran.cir at or near line 1");
    presenter.on_simulation_stderr("Netlist warning in file tran.cir at or near line 1");
    presenter.on_simulation_stdout("***** Percent complete: 50 %");
    // assert: the duplicate copy was dropped, the other two lines were shown and the warning surfaced the panel
    EXPECT_TRUE(view.output_panel_visible);
    EXPECT_EQ(view.output_lines.size(), 2);
    EXPECT_EQ(view.output_lines[0].first, "Netlist warning in file tran.cir at or near line 1");
    EXPECT_EQ(view.output_lines[1].first, "***** Percent complete: 50 %");
    // act: the process ends by itself
    presenter.on_simulation_finished(0, false);
    // assert: the run is over, the log stays visible and the status reports success
    EXPECT_FALSE(view.running_label);
    EXPECT_TRUE(view.output_panel_visible);
    EXPECT_EQ(view.statuses.back(), "Simulation finished");
    EXPECT_EQ(view.cancel_count, 0);
}

TEST(StudioMainWindowPresenterChecks, a_failed_run_reports_the_exit_code) {
    // arrange: a valid executable, a loaded netlist and a started run
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-failed");
    const std::filesystem::path fake_exe = scratch.path() / "Xyce";
    {
        std::ofstream file(fake_exe);
        file << "#!/bin/sh\nexit 2\n";
    }
    std::filesystem::permissions(fake_exe, std::filesystem::perms::owner_all);
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        std::ofstream file(netlist);
        file << "* tran\n.tran 1m 10m\n.END\n";
    }
    const PluginConfig config(fake_exe.string());
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    presenter.on_run_clicked();
    view.statuses.clear();
    // act
    presenter.on_simulation_finished(2, false);
    // assert: the run is over and the status carries the exit code
    EXPECT_FALSE(view.running_label);
    EXPECT_EQ(view.statuses.back(), "Simulation failed with exit code 2");
    // assert: a failed run leaves its log visible so the exit code can be read
    EXPECT_TRUE(view.output_panel_visible);
}

TEST(StudioMainWindowPresenterChecks, a_second_run_click_cancels_and_the_run_reports_canceled) {
    // arrange: a valid executable, a loaded netlist and a started run
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-cancel");
    const std::filesystem::path fake_exe = scratch.path() / "Xyce";
    {
        std::ofstream file(fake_exe);
        file << "#!/bin/sh\nexit 0\n";
    }
    std::filesystem::permissions(fake_exe, std::filesystem::perms::owner_all);
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        std::ofstream file(netlist);
        file << "* tran\n.tran 1m 10m\n.END\n";
    }
    const PluginConfig config(fake_exe.string());
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    presenter.on_run_clicked();
    view.statuses.clear();
    // act: the run action doubles as the stop action while the simulation runs
    presenter.on_run_clicked();
    // assert: the presenter asked the view to stop the process
    EXPECT_EQ(view.cancel_count, 1);
    EXPECT_EQ(view.start_count, 1);
    // act: the process reports the cancel
    presenter.on_simulation_finished(0, true);
    // assert: the run is over, the status reports the cancel and the log stays readable
    EXPECT_FALSE(view.running_label);
    EXPECT_EQ(view.statuses.back(), "Simulation canceled");
    EXPECT_TRUE(view.output_panel_visible);
}

TEST(StudioMainWindowPresenterChecks, closing_the_output_panel_leaves_it_hidden_until_a_diagnostic) {
    // arrange: a valid executable, a loaded netlist and a started run
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-close");
    const std::filesystem::path fake_exe = scratch.path() / "Xyce";
    {
        std::ofstream file(fake_exe);
        file << "#!/bin/sh\nexit 0\n";
    }
    std::filesystem::permissions(fake_exe, std::filesystem::perms::owner_all);
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        std::ofstream file(netlist);
        file << "* tran\n.tran 1m 10m\n.END\n";
    }
    const PluginConfig config(fake_exe.string());
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    presenter.on_run_clicked();
    // finish the run without results, which leaves the log inspectable
    presenter.on_simulation_finished(0, false);
    // act: the user closes the output panel
    presenter.on_output_close();
    // assert: the panel is hidden
    EXPECT_FALSE(view.output_panel_visible);
    // act: a new run resets the log and keeps the panel hidden
    presenter.on_run_clicked();
    // assert: the panel waits for the first diagnostic of the new run
    EXPECT_FALSE(view.output_panel_visible);
    EXPECT_EQ(view.clear_count, 2);
    // act: the first diagnostic arrives
    presenter.on_simulation_stdout("Netlist warning in file tran.cir at or near line 1");
    // assert: the warning reveals the panel again
    EXPECT_TRUE(view.output_panel_visible);
}

TEST(StudioMainWindowPresenterChecks, a_quiet_run_keeps_the_output_panel_hidden) {
    // arrange: a valid executable, a loaded netlist and a started run
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-quiet");
    const std::filesystem::path fake_exe = scratch.path() / "Xyce";
    {
        std::ofstream file(fake_exe);
        file << "#!/bin/sh\nexit 0\n";
    }
    std::filesystem::permissions(fake_exe, std::filesystem::perms::owner_all);
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        std::ofstream file(netlist);
        file << "* tran\n.tran 1m 10m\n.END\n";
    }
    const PluginConfig config(fake_exe.string());
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    presenter.on_run_clicked();
    // act: stream the progress lines a quiet run writes
    presenter.on_simulation_stdout("*** Running Xyce simulation ***");
    presenter.on_simulation_stdout("***** Percent complete: 100");
    // assert: no diagnostic arrived, so the log stays hidden while the run advances
    EXPECT_FALSE(view.output_panel_visible);
}

TEST(StudioMainWindowPresenterChecks, a_warning_surfaces_the_panel_only_once_per_run) {
    // arrange: a valid executable, a loaded netlist and a started run
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-warning-once");
    const std::filesystem::path fake_exe = scratch.path() / "Xyce";
    {
        std::ofstream file(fake_exe);
        file << "#!/bin/sh\nexit 0\n";
    }
    std::filesystem::permissions(fake_exe, std::filesystem::perms::owner_all);
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        std::ofstream file(netlist);
        file << "* tran\n.tran 1m 10m\n.END\n";
    }
    const PluginConfig config(fake_exe.string());
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    presenter.on_run_clicked();
    // act: the first warning surfaces the panel
    presenter.on_simulation_stdout("Netlist warning in file tran.cir at or near line 1");
    // assert: the warning opened the log
    EXPECT_TRUE(view.output_panel_visible);
    // act: the user closes the panel while the run continues and a second warning arrives
    presenter.on_output_close();
    presenter.on_simulation_stdout("Netlist warning in file tran.cir at or near line 2");
    // assert: the run respects the close instead of reopening the log on every diagnostic
    EXPECT_FALSE(view.output_panel_visible);
}

TEST(StudioMainWindowPresenterChecks, a_successful_run_with_results_hides_the_output_panel) {
    // arrange: a netlist with a print statement and a handler that adopts the produced dataset
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-hide");
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        std::ofstream file(netlist);
        file << "R1 1 0 1k\n.TRAN 1m 10m\n.PRINT TRAN FORMAT=CSV V(1)\n.END\n";
    }
    // make the netlist stand in for the simulator, which only needs an executable path here
    std::filesystem::permissions(netlist, std::filesystem::perms::owner_all);
    // configure the run with that path
    const PluginConfig config(netlist.string());
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.set_run_output_handler([](const studio::RunOutput&, std::shared_ptr<TempOutputDirectory>) { return studio::RunOutputResult{.outcome = studio::RunOutputOutcome::Primary, .analysis_loaded = true}; });
    presenter.on_open_file(netlist);
    presenter.on_run_clicked();
    // act: a warning surfaces the panel during the run
    presenter.on_simulation_stdout("Netlist warning in file tran.cir at or near line 1");
    // assert: the warning opened the log
    EXPECT_TRUE(view.output_panel_visible);
    // act: the run finishes and produces a dataset
    presenter.on_simulation_finished(0, false);
    // assert: the results replace the log, which folds away
    EXPECT_FALSE(view.output_panel_visible);
    EXPECT_EQ(view.statuses.back(), "Simulation finished");
}

TEST(StudioMainWindowPresenterChecks, the_run_action_needs_netlist_content) {
    // arrange
    const PluginConfig config;
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    // assert: the run action starts disabled on the untitled shell
    EXPECT_FALSE(view.run_enabled);
    // act: the user types the first netlist content
    view.editor_text = ".END\n";
    presenter.on_netlist_edited();
    // assert: the run action is available once the editor holds content
    EXPECT_TRUE(view.run_enabled);
}

TEST(StudioMainWindowPresenterChecks, the_configure_action_needs_netlist_content) {
    // arrange
    const PluginConfig config;
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    // assert: the configure action starts disabled on the untitled shell
    EXPECT_FALSE(view.configure_enabled);
    // act: the user types the first netlist content
    view.editor_text = ".END\n";
    presenter.on_netlist_edited();
    // assert: the configure action is available once the editor holds content
    EXPECT_TRUE(view.configure_enabled);
}

TEST(StudioMainWindowPresenterChecks, prepare_reads_the_transient_directives) {
    // arrange: an editor holding one transient directive
    const PluginConfig config;
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    view.editor_text = "R1 1 0 1k\n.TRAN 1m 10m\n.END\n";
    // act
    const SimulationConfig& prepared = presenter.prepare_simulation_parameters();
    // assert: the dialog opens on the configuration the netlist declares
    EXPECT_EQ(prepared.analysis_type, "TRAN");
    ASSERT_TRUE(std::holds_alternative<TransientSimulationParameters>(prepared.analysis));
    const auto& transient = std::get<TransientSimulationParameters>(prepared.analysis);
    EXPECT_EQ(transient.initial_step_value, "1m");
    EXPECT_EQ(transient.final_time_value, "10m");
}

TEST(StudioMainWindowPresenterChecks, accepted_parameters_rewrite_the_editor_and_mark_it_dirty) {
    // arrange: an editor holding the original transient directive
    const PluginConfig config;
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    view.editor_text = "R1 1 0 1k\n.TRAN 1m 10m\n.END\n";
    static_cast<void>(presenter.prepare_simulation_parameters());
    // the configuration the dialog accepted carries a new final time
    SimulationConfig accepted = SimulationConfig::from_xyce_directives({});
    accepted.analysis_type = "TRAN";
    accepted.analysis = TransientSimulationParameters("2m", "20m", "", "", "", {}, std::nullopt, {}, {}, std::nullopt, std::nullopt);
    // act
    presenter.on_simulation_parameters_accepted(accepted);
    // assert: the editor carries the accepted directive instead of the old one
    EXPECT_NE(view.editor_text.find(".TRAN 2m 20m"), std::string::npos);
    EXPECT_EQ(view.editor_text.find(".TRAN 1m 10m"), std::string::npos);
    // assert: the rewrite marked the netlist dirty, which the save action follows
    EXPECT_TRUE(view.save_enabled);
    ASSERT_FALSE(view.titles.empty());
    EXPECT_EQ(view.titles.back().front(), '*');
}

TEST(StudioMainWindowPresenterChecks, accepted_parameters_reuse_the_sanitized_netlist_body) {
    // arrange: a netlist whose only managed directive is the transient analysis
    const PluginConfig config;
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    view.editor_text = "* matrix\nV1 1 0 5\nR1 1 0 1k\n.TRAN 1m 10m\n.END\n";
    static_cast<void>(presenter.prepare_simulation_parameters());
    // the configuration the dialog accepted carries a new initial step
    SimulationConfig accepted = SimulationConfig::from_xyce_directives({});
    accepted.analysis_type = "TRAN";
    accepted.analysis = TransientSimulationParameters("5m", "10m", "", "", "", {}, std::nullopt, {}, {}, std::nullopt, std::nullopt);
    // act
    presenter.on_simulation_parameters_accepted(accepted);
    // assert: the devices survive and exactly one transient directive remains
    EXPECT_NE(view.editor_text.find("V1 1 0 5"), std::string::npos);
    EXPECT_NE(view.editor_text.find("R1 1 0 1k"), std::string::npos);
    EXPECT_NE(view.editor_text.find(".TRAN 5m 10m"), std::string::npos);
    EXPECT_EQ(view.editor_text.find(".TRAN 1m 10m"), std::string::npos);
}

TEST(StudioMainWindowPresenterChecks, prepare_simulation_parameters_preserves_measures_when_no_analysis_is_declared) {
    // arrange
    const PluginConfig config;
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    view.editor_text = "R1 1 0 1k\n.IC V(1)=5\n.NODESET V(1)=5\n.STEP TEMP 0 100 25\n.DATA mydata\n+ r val\n+ 1 10\n.ENDDATA\n.PRINT DC V(1)\n.PREPROCESS REPLACEGROUND 0\n.PREPROCESS REMOVEUNUSED 1\n.PREPROCESS ADDRESISTORS ALL 1G\n.MEASURE TRAN vmax MAX V(1)\n.END\n";
    // act
    const SimulationConfig& prepared = presenter.prepare_simulation_parameters();
    // assert
    ASSERT_EQ(prepared.measures.size(), 1);
    EXPECT_EQ(prepared.measures[0], ".MEASURE TRAN vmax MAX V(1)");
    EXPECT_FALSE(prepared.ic_parameters.empty());
    ASSERT_EQ(prepared.nodeset_parameters.entries().size(), 1u);
    EXPECT_EQ(prepared.nodeset_parameters.entries()[0].node, "1");
    EXPECT_EQ(prepared.nodeset_parameters.entries()[0].voltage, "5");
    EXPECT_EQ(prepared.steps.size(), 1);
    EXPECT_EQ(prepared.data_blocks.size(), 1);
    EXPECT_EQ(prepared.unassociated_prints.size(), 1);
    EXPECT_FALSE(prepared.replace_ground);
    EXPECT_TRUE(prepared.remove_unused.has_value());
    EXPECT_EQ(prepared.add_resistors.size(), 1);
}

TEST(StudioMainWindowPresenterChecks, accepted_parameters_rewrite_edited_measure_into_netlist) {
    // arrange
    const PluginConfig config;
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    view.editor_text = "R1 1 0 1k\n.OP\n.TRAN 1m 10m\n.MEASURE TRAN vmax MAX V(1)\n.END\n";
    SimulationConfig prepared = presenter.prepare_simulation_parameters();
    prepared.measures = {".MEASURE TRAN vmax MAX V(out)"};
    // act
    presenter.on_simulation_parameters_accepted(prepared);
    // assert
    EXPECT_NE(view.editor_text.find(".MEASURE TRAN vmax MAX V(out)"), std::string::npos);
    EXPECT_EQ(view.editor_text.find(".MEASURE TRAN vmax MAX V(1)"), std::string::npos);
}

TEST(StudioMainWindowPresenterChecks, a_successful_run_offers_its_output_to_the_charts) {
    // arrange: a netlist with an explicit print destination the run must strip
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-auto-load");
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        // write a transient netlist with a print file the run keeps private
        std::ofstream file(netlist);
        file << "R1 1 0 1k\n.TRAN 1m 10m\n.PRINT TRAN FORMAT=CSV FILE=ignored.csv V(1)\n.END\n";
    }
    // make the netlist stand in for the simulator, which only needs an executable path here
    std::filesystem::permissions(netlist, std::filesystem::perms::owner_all);
    // configure the run with that path
    const PluginConfig config(netlist.string());
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    bool called = false;
    studio::RunOutput captured_output;
    std::shared_ptr<TempOutputDirectory> captured_artifacts;
    presenter.set_run_output_handler([&](const studio::RunOutput& output, std::shared_ptr<TempOutputDirectory> artifacts) {
        called = true;
        captured_output = output;
        captured_artifacts = std::move(artifacts);
        return studio::RunOutputResult{.outcome = studio::RunOutputOutcome::Primary, .analysis_loaded = true};
    });
    presenter.on_open_file(netlist);
    // act: launch the run and inspect the private netlist it wrote
    presenter.on_run_clicked();
    ASSERT_FALSE(view.start_netlist_path.empty());
    {
        // read the private netlist the runner was handed
        std::ifstream file(view.start_netlist_path);
        const std::string written((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        // assert: the FILE= destination is removed so the output stays in the run directory
        EXPECT_EQ(written.find("FILE="), std::string::npos);
    }
    // arrange: the fake run leaves an analysis output beside its private netlist
    const std::filesystem::path output = view.start_netlist_path.string() + ".csv";
    {
        // write the table the charts parse
        std::ofstream file(output);
        file << "TIME,V(1)\n0,0\n1,1\n2,2\n";
    }
    // act: report a successful run
    presenter.on_simulation_finished(0, false);
    // assert: the run handler received the configuration, paths and run lease
    EXPECT_TRUE(called);
    EXPECT_EQ(captured_output.netlist_path, view.start_netlist_path);
    EXPECT_EQ(captured_output.title, "tran.cir");
    EXPECT_NE(captured_artifacts, nullptr);
    EXPECT_TRUE(captured_artifacts->owns(captured_output.netlist_path));
    ASSERT_TRUE(captured_output.config.analysis_print_parameters().has_value());
    EXPECT_EQ(captured_output.config.analysis_print_parameters()->print_format, "CSV");
    EXPECT_EQ(view.statuses.back(), "Simulation finished");
}

TEST(StudioMainWindowPresenterChecks, a_print_file_option_on_a_continuation_line_is_removed_and_copied_back) {
    // arrange: a netlist whose print destination sits on a continuation line
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-print-continuation");
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        // write the split print directive
        std::ofstream file(netlist);
        file << "R1 1 0 1k\n.TRAN 1m 10m\n.PRINT TRAN FORMAT=CSV\n+ FILE=requested.csv V(1)\n.END\n";
    }
    // make the netlist stand in for the simulator, which only needs an executable path here
    std::filesystem::permissions(netlist, std::filesystem::perms::owner_all);
    // configure the run with that path
    const PluginConfig config(netlist.string());
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    bool called = false;
    presenter.set_run_output_handler([&](const studio::RunOutput&, std::shared_ptr<TempOutputDirectory>) {
        called = true;
        return studio::RunOutputResult{.outcome = studio::RunOutputOutcome::Primary, .analysis_loaded = true};
    });
    // act: launch the run and inspect the private netlist it wrote
    presenter.on_run_clicked();
    ASSERT_FALSE(view.start_netlist_path.empty());
    {
        // read the private netlist the runner was handed
        std::ifstream file(view.start_netlist_path);
        const std::string written((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        // assert: the continuation was joined and the FILE= destination removed
        EXPECT_EQ(written.find("FILE="), std::string::npos);
        EXPECT_NE(written.find("V(1)"), std::string::npos);
    }
    // arrange: the run writes the default csv file
    {
        // write the produced table
        std::ofstream file(view.start_netlist_path.string() + ".csv");
        file << "TIME,V(1)\n0,0\n1,1\n";
    }
    // act: report a successful run
    presenter.on_simulation_finished(0, false);
    // assert: the requested destination receives the produced file
    EXPECT_TRUE(called);
    std::ifstream copied(scratch.path() / "requested.csv");
    ASSERT_TRUE(copied.is_open());
    const std::string copied_text((std::istreambuf_iterator<char>(copied)), std::istreambuf_iterator<char>());
    EXPECT_EQ(copied_text, "TIME,V(1)\n0,0\n1,1\n");
    EXPECT_EQ(view.statuses.back(), "Simulation finished");
}

TEST(StudioMainWindowPresenterChecks, a_canceled_run_skips_the_run_output_handler) {
    // arrange: a started run
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-cancel-output");
    const std::filesystem::path fake_exe = scratch.path() / "Xyce";
    {
        // write a simulator that exits cleanly
        std::ofstream file(fake_exe);
        file << "#!/bin/sh\nexit 0\n";
    }
    std::filesystem::permissions(fake_exe, std::filesystem::perms::owner_all);
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        // write a transient netlist with a print
        std::ofstream file(netlist);
        file << "* tran\n.TRAN 1m 10m\n.PRINT TRAN FORMAT=CSV V(1)\n.END\n";
    }
    const PluginConfig config(fake_exe.string());
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    int calls = 0;
    presenter.set_run_output_handler([&](const studio::RunOutput&, std::shared_ptr<TempOutputDirectory>) {
        calls++;
        return studio::RunOutputResult{.outcome = studio::RunOutputOutcome::Primary, .analysis_loaded = true};
    });
    presenter.on_run_clicked();
    {
        // write an output the canceled run must not adopt
        std::ofstream file(view.start_netlist_path.string() + ".csv");
        file << "TIME,V(1)\n0,0\n1,1\n";
    }
    // act: the process reports a cancel
    presenter.on_simulation_finished(0, true);
    // assert: no dataset was adopted and the status reports the cancel
    EXPECT_EQ(calls, 0);
    EXPECT_EQ(view.statuses.back(), "Simulation canceled");
}

TEST(StudioMainWindowPresenterChecks, a_failed_run_skips_the_run_output_handler) {
    // arrange: a started run
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-failed-output");
    const std::filesystem::path fake_exe = scratch.path() / "Xyce";
    {
        // write a simulator that exits with an error
        std::ofstream file(fake_exe);
        file << "#!/bin/sh\nexit 2\n";
    }
    std::filesystem::permissions(fake_exe, std::filesystem::perms::owner_all);
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        // write a transient netlist with a print
        std::ofstream file(netlist);
        file << "* tran\n.TRAN 1m 10m\n.PRINT TRAN FORMAT=CSV V(1)\n.END\n";
    }
    const PluginConfig config(fake_exe.string());
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    int calls = 0;
    presenter.set_run_output_handler([&](const studio::RunOutput&, std::shared_ptr<TempOutputDirectory>) {
        calls++;
        return studio::RunOutputResult{.outcome = studio::RunOutputOutcome::Primary, .analysis_loaded = true};
    });
    presenter.on_run_clicked();
    {
        // write an output the failed run must not adopt
        std::ofstream file(view.start_netlist_path.string() + ".csv");
        file << "TIME,V(1)\n0,0\n1,1\n";
    }
    // act: the process reports a failure
    presenter.on_simulation_finished(2, false);
    // assert: no dataset was adopted and the status reports the exit code
    EXPECT_EQ(calls, 0);
    EXPECT_EQ(view.statuses.back(), "Simulation failed with exit code 2");
}

TEST(StudioMainWindowPresenterChecks, a_successful_run_without_its_expected_output_reports_the_miss) {
    // arrange: a started run with a print directive but no produced file
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-no-output");
    const std::filesystem::path fake_exe = scratch.path() / "Xyce";
    {
        // write a simulator that exits cleanly
        std::ofstream file(fake_exe);
        file << "#!/bin/sh\nexit 0\n";
    }
    std::filesystem::permissions(fake_exe, std::filesystem::perms::owner_all);
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        // write a transient netlist with a print
        std::ofstream file(netlist);
        file << "R1 1 0 1k\n.TRAN 1m 10m\n.PRINT TRAN FORMAT=CSV V(1)\n.END\n";
    }
    const PluginConfig config(fake_exe.string());
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    int calls = 0;
    presenter.set_run_output_handler([&](const studio::RunOutput&, std::shared_ptr<TempOutputDirectory>) {
        calls++;
        return studio::RunOutputResult{};
    });
    presenter.on_run_clicked();
    // act: the run finishes without writing its print output
    presenter.on_simulation_finished(0, false);
    // assert: the handler was asked and the status names the missing output
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(view.statuses.back(), "Simulation finished but output file could not be found");
}

TEST(StudioMainWindowPresenterChecks, a_run_notifies_the_started_handler_once) {
    // arrange: a valid executable and a loaded netlist
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-started");
    const std::filesystem::path fake_exe = scratch.path() / "Xyce";
    {
        // write a simulator that exits cleanly
        std::ofstream file(fake_exe);
        file << "#!/bin/sh\nexit 0\n";
    }
    std::filesystem::permissions(fake_exe, std::filesystem::perms::owner_all);
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        // write a transient netlist
        std::ofstream file(netlist);
        file << "R1 1 0 1k\n.TRAN 1m 10m\n.END\n";
    }
    const PluginConfig config(fake_exe.string());
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    int starts = 0;
    presenter.set_run_started_handler([&] { starts++; });
    // act: start a run
    presenter.on_run_clicked();
    // assert: the start handler ran once
    EXPECT_EQ(starts, 1);
    // act: the second click cancels the live run
    presenter.on_run_clicked();
    // assert: no second process was started
    EXPECT_EQ(starts, 1);
    EXPECT_EQ(view.start_count, 1);
}

TEST(StudioMainWindowPresenterChecks, a_plot_directive_never_reaches_the_run_netlist) {
    // arrange: a netlist with a chart-only plot directive
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-plot");
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        // write the plot directive between the analysis and the end marker
        std::ofstream file(netlist);
        file << "R1 1 0 1k\n.TRAN 1m 10m\n.PLOT V(1)\n.END\n";
    }
    // make the netlist stand in for the simulator, which only needs an executable path here
    std::filesystem::permissions(netlist, std::filesystem::perms::owner_all);
    // configure the run with that path
    const PluginConfig config(netlist.string());
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    // act: start the run and inspect the private netlist
    presenter.on_run_clicked();
    ASSERT_FALSE(view.start_netlist_path.empty());
    // assert: the simulator receives the analysis but not the chart directive
    std::ifstream file(view.start_netlist_path);
    const std::string written((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    EXPECT_EQ(written.find(".PLOT"), std::string::npos);
    EXPECT_NE(written.find(".TRAN"), std::string::npos);
}

TEST(StudioMainWindowPresenterChecks, a_duplicate_finish_is_ignored) {
    // arrange: a started run with a recording status bar
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-duplicate-finish");
    const std::filesystem::path fake_exe = scratch.path() / "Xyce";
    {
        // write a simulator that exits cleanly
        std::ofstream file(fake_exe);
        file << "#!/bin/sh\nexit 0\n";
    }
    std::filesystem::permissions(fake_exe, std::filesystem::perms::owner_all);
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        // write a transient netlist
        std::ofstream file(netlist);
        file << "R1 1 0 1k\n.TRAN 1m 10m\n.END\n";
    }
    const PluginConfig config(fake_exe.string());
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    presenter.on_run_clicked();
    // act: report the same finish twice
    presenter.on_simulation_finished(0, false);
    const std::size_t statuses = view.statuses.size();
    presenter.on_simulation_finished(0, false);
    // assert: the late finish changed nothing
    EXPECT_EQ(view.statuses.size(), statuses);
}

TEST(StudioMainWindowPresenterChecks, a_netlist_without_end_keeps_its_analysis_in_the_run_netlist) {
    // arrange: a netlist that omits the end marker
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-no-end");
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        // write the analysis without .END
        std::ofstream file(netlist);
        file << "R1 1 0 1k\n.TRAN 1m 10m\n";
    }
    // make the netlist stand in for the simulator, which only needs an executable path here
    std::filesystem::permissions(netlist, std::filesystem::perms::owner_all);
    // configure the run with that path
    const PluginConfig config(netlist.string());
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    // act: start the run and inspect the private netlist
    presenter.on_run_clicked();
    ASSERT_FALSE(view.start_netlist_path.empty());
    // assert: the analysis survives and the rendered netlist gains the end marker
    std::ifstream file(view.start_netlist_path);
    const std::string written((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    EXPECT_NE(written.find(".TRAN"), std::string::npos);
    EXPECT_NE(written.find(".END"), std::string::npos);
}

TEST(StudioMainWindowPresenterChecks, a_subcircuit_end_does_not_hide_the_missing_netlist_end) {
    // arrange: a netlist without a top-level .END but with a .ENDS line
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-ends");
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        // write the subcircuit and the analysis
        std::ofstream file(netlist);
        file << "Title\n.SUBCKT sub 1 2\nR1 1 2 1k\n.ENDS\n.TRAN 1m 10m\n";
    }
    // make the netlist stand in for the simulator, which only needs an executable path here
    std::filesystem::permissions(netlist, std::filesystem::perms::owner_all);
    // configure the run with that path
    const PluginConfig config(netlist.string());
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    // act: start the run and inspect the private netlist
    presenter.on_run_clicked();
    ASSERT_FALSE(view.start_netlist_path.empty());
    // assert: the analysis and the real end marker survive the .ENDS line
    std::ifstream file(view.start_netlist_path);
    const std::string written((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    EXPECT_NE(written.find(".ENDS"), std::string::npos);
    EXPECT_NE(written.find(".TRAN"), std::string::npos);
    EXPECT_NE(written.find("\n.END\n"), std::string::npos);
}

TEST(StudioMainWindowPresenterChecks, a_comment_that_ends_in_end_does_not_move_the_directives) {
    // arrange: a comment line that ends with the end marker text before the devices
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-comment-end");
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        // write the misleading comment above the circuit
        std::ofstream file(netlist);
        file << "Title\n* .END\nR1 1 0 1k\n.TRAN 1m 10m\n.END\n";
    }
    // make the netlist stand in for the simulator, which only needs an executable path here
    std::filesystem::permissions(netlist, std::filesystem::perms::owner_all);
    // configure the run with that path
    const PluginConfig config(netlist.string());
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    // act: start the run and inspect the private netlist
    presenter.on_run_clicked();
    ASSERT_FALSE(view.start_netlist_path.empty());
    // assert: the directives stay after the devices and before the real end marker
    std::ifstream file(view.start_netlist_path);
    const std::string written((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    const std::size_t device = written.find("R1 1 0 1k");
    const std::size_t analysis = written.find(".TRAN");
    const std::size_t end = written.rfind("\n.END\n");
    ASSERT_NE(device, std::string::npos);
    ASSERT_NE(analysis, std::string::npos);
    ASSERT_NE(end, std::string::npos);
    EXPECT_LT(device, analysis);
    EXPECT_LT(analysis, end);
}

TEST(StudioMainWindowPresenterChecks, an_unreadable_analysis_output_preserves_the_user_copy) {
    // arrange: a run whose analysis print writes the produced file
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-preserve-copy");
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        // write the print with its user destination
        std::ofstream file(netlist);
        file << "R1 1 0 1k\n.TRAN 1m 10m\n.PRINT TRAN FORMAT=CSV FILE=requested.csv V(1)\n.END\n";
    }
    // make the netlist stand in for the simulator, which only needs an executable path here
    std::filesystem::permissions(netlist, std::filesystem::perms::owner_all);
    // configure the run with that path
    const PluginConfig config(netlist.string());
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    presenter.set_run_output_handler([&](const studio::RunOutput&, std::shared_ptr<TempOutputDirectory>) {
        // the charts adopted a fallback file, not the configured analysis print
        return studio::RunOutputResult{.outcome = studio::RunOutputOutcome::Primary, .analysis_loaded = false};
    });
    presenter.on_run_clicked();
    ASSERT_FALSE(view.start_netlist_path.empty());
    {
        // the previous user copy
        std::ofstream file(scratch.path() / "requested.csv");
        file << "previous\n";
    }
    {
        // the produced analysis file exists but the charts did not read it
        std::ofstream file(view.start_netlist_path.string() + ".csv");
        file << "produced\n";
    }
    // act: report the successful run
    presenter.on_simulation_finished(0, false);
    // assert: the user copy keeps its previous content
    std::ifstream copied(scratch.path() / "requested.csv");
    const std::string copied_text((std::istreambuf_iterator<char>(copied)), std::istreambuf_iterator<char>());
    EXPECT_EQ(copied_text, "previous\n");
    EXPECT_EQ(view.statuses.back(), "Simulation finished");
}

TEST(StudioMainWindowPresenterChecks, the_run_hands_the_plot_directives_to_the_charts) {
    // arrange: a netlist declaring two charts with .PLOT directives
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-plots");
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        // write the analysis and its chart declarations
        std::ofstream file(netlist);
        file << "R1 1 0 1k\n.TRAN 1m 10m\n.PRINT TRAN FORMAT=CSV V(1)\n.PLOT I(L1)\n.PLOT V(1)\n.END\n";
    }
    // make the netlist stand in for the simulator, which only needs an executable path here
    std::filesystem::permissions(netlist, std::filesystem::perms::owner_all);
    // configure the run with that path
    const PluginConfig config(netlist.string());
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    std::vector<std::vector<std::string>> suggested;
    presenter.set_run_output_handler([&](const studio::RunOutput& output, std::shared_ptr<TempOutputDirectory>) {
        suggested = output.suggested_plots;
        return studio::RunOutputResult{};
    });
    // act: start and finish the run
    presenter.on_run_clicked();
    presenter.on_simulation_finished(0, false);
    // assert: the charts receive one group per .PLOT directive
    ASSERT_EQ(suggested.size(), 2U);
    EXPECT_EQ(suggested[0], std::vector<std::string>{"I(L1)"});
    EXPECT_EQ(suggested[1], std::vector<std::string>{"V(1)"});
}

TEST(StudioMainWindowPresenterChecks, opening_a_netlist_reports_a_new_document) {
    // arrange: a netlist file with known content
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-new-document");
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        std::ofstream file(netlist);
        file << "* a simple tran netlist\nV1 in 0 1\n.END\n";
    }
    const PluginConfig config;
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    int opened = 0;
    presenter.set_on_netlist_opened([&] { opened++; });
    // act: open the netlist as a new document
    presenter.on_open_file(netlist);
    // assert: the shell is told once, so it can close the previous outputs
    EXPECT_EQ(opened, 1);
}

TEST(StudioMainWindowPresenterChecks, opening_a_dataset_does_not_report_a_new_document) {
    // arrange: a presenter that adopts output files
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-open-dataset");
    const PluginConfig config;
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    int opened = 0;
    int datasets = 0;
    presenter.set_on_netlist_opened([&] { opened++; });
    presenter.set_dataset_file_handler([&](const std::filesystem::path&, std::shared_ptr<TempOutputDirectory>) {
        datasets++;
        return true;
    });
    // act: open an output file, which is not a netlist document
    presenter.on_open_file(scratch.path() / "run.raw");
    // assert: the charts consume the file and the output tabs stay
    EXPECT_EQ(datasets, 1);
    EXPECT_EQ(opened, 0);
}

TEST(StudioMainWindowPresenterChecks, opening_a_file_that_fails_to_load_keeps_the_current_document) {
    // arrange
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-open-load-failure");
    const std::filesystem::path first = scratch.path() / "first.cir";
    {
        std::ofstream file(first);
        file << "R1 1 0 1k\n.END\n";
    }
    const std::filesystem::path missing = scratch.path() / "missing.cir";
    const PluginConfig config;
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(first);
    const std::size_t seeded_before = view.seeded_texts.size();
    view.throw_on_netlist_text = true;
    // act
    presenter.on_open_file(missing);
    // assert
    ASSERT_FALSE(view.statuses.empty());
    EXPECT_EQ(view.statuses.back(), "Netlist load failed: editor text unavailable");
    EXPECT_EQ(view.editor_text, "R1 1 0 1k\n.END\n");
    EXPECT_EQ(view.titles.back(), "first.cir");
    EXPECT_EQ(view.seeded_texts.size(), seeded_before);
}

TEST(StudioMainWindowPresenterChecks, saving_an_untitled_netlist_that_fails_to_load_keeps_the_current_source) {
    // arrange
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-save-load-failure");
    const std::filesystem::path target = scratch.path() / "new.cir";
    const PluginConfig config;
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    view.editor_text = "* typed\n.END\n";
    presenter.on_netlist_edited();
    view.save_as_path = target;
    view.throw_on_netlist_text = true;
    // act
    presenter.on_save();
    // assert
    ASSERT_FALSE(view.statuses.empty());
    EXPECT_EQ(view.statuses.back(), "Netlist load failed: editor text unavailable");
    EXPECT_EQ(view.save_as_count, 1);
    EXPECT_FALSE(std::filesystem::exists(target));
    EXPECT_EQ(view.titles.back(), "* ");
}

TEST(StudioMainWindowPresenterChecks, reloading_the_source_does_not_report_a_new_document) {
    // arrange: a plugin source that always reports a reloaded netlist
    const PluginConfig config;
    FakeView view;
    auto source = std::make_unique<FakeNetlistSource>();
    FakeNetlistSource* raw = source.get();
    studio::MainWindowPresenter presenter(view, config, std::move(source));
    int opened = 0;
    presenter.set_on_netlist_opened([&] { opened++; });
    // act: reload the source in place, which a schematic edit does
    presenter.reload_netlist_source();
    // assert: the editor follows the source and the output tabs stay
    EXPECT_EQ(view.editor_text, raw->content);
    EXPECT_TRUE(view.read_only_last);
    EXPECT_EQ(opened, 0);
}

TEST(StudioMainWindowPresenterChecks, prepare_options_reads_the_options_directives) {
    // arrange: an editor holding the editor-scoped packages
    const PluginConfig config;
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    view.editor_text = "R1 1 0 1k\n.TRAN 1m 10m\n.OPTIONS DEVICE GMIN=1e-9 TEMP=25\n.OPTIONS PARSER SCALE=2\n.END\n";
    // act: seed the options editor
    const OptionParameters& prepared = presenter.prepare_options();
    // assert: the editor opens on the options the netlist carries
    EXPECT_EQ(prepared.device.at("GMIN"), "1e-9");
    EXPECT_EQ(prepared.device.at("TEMP"), "25");
    EXPECT_EQ(prepared.parser.at("SCALE"), "2");
}

TEST(StudioMainWindowPresenterChecks, accepted_options_rewrite_the_editor_and_keep_the_analysis) {
    // arrange: an editor holding a transient analysis and one device option
    const PluginConfig config;
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    view.editor_text = "R1 1 0 1k\n.TRAN 1m 10m\n.OPTIONS DEVICE GMIN=1e-12\n.END\n";
    static_cast<void>(presenter.prepare_options());
    // the options the dialog accepted raise the device conductance
    const OptionParameters accepted = OptionParameters::from_xyce_directives({".OPTIONS DEVICE GMIN=1e-9"});
    // act
    presenter.on_options_accepted(accepted);
    // assert: the editor carries the accepted option
    EXPECT_NE(view.editor_text.find(".OPTIONS DEVICE GMIN=1e-9"), std::string::npos);
    EXPECT_EQ(view.editor_text.find("GMIN=1e-12"), std::string::npos);
    // assert: the analysis the dialog did not edit survives the rewrite
    EXPECT_NE(view.editor_text.find(".TRAN 1m 10m"), std::string::npos);
    // assert: the rewrite marked the netlist dirty, which the save action follows
    EXPECT_TRUE(view.save_enabled);
}

TEST(StudioMainWindowPresenterChecks, accepted_options_before_a_parse_read_the_editor_first) {
    // arrange: an editor holding one device option and no prior parse
    const PluginConfig config;
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    view.editor_text = "R1 1 0 1k\n.OPTIONS DEVICE TEMP=25\n.END\n";
    // the options the dialog accepted raise the device temperature
    const OptionParameters accepted = OptionParameters::from_xyce_directives({".OPTIONS DEVICE TEMP=50"});
    // act: accept without a preceding prepare
    presenter.on_options_accepted(accepted);
    // assert: the editor carries the accepted option instead of the old one
    EXPECT_NE(view.editor_text.find(".OPTIONS DEVICE TEMP=50"), std::string::npos);
    EXPECT_EQ(view.editor_text.find("TEMP=25"), std::string::npos);
}

TEST(StudioMainWindowPresenterChecks, accepting_the_options_keeps_the_untouched_directives) {
    // arrange: an editor holding every kind of managed directive around one device option
    const PluginConfig config;
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    view.editor_text = "* divider\nR1 1 0 1k\nV1 1 0 5\n.TRAN 1m 10m\n.PRINT TRAN V(1)\n.MEASURE TRAN vout_max MAX V(1)\n.IC V(1)=0\n.PLOT TRAN V(1)\n.NODESET 1 3.3\n.OPTIONS DEVICE GMIN=1e-12\n.END\n";
    static_cast<void>(presenter.prepare_options());
    const OptionParameters accepted = OptionParameters::from_xyce_directives({".OPTIONS DEVICE GMIN=1e-9"});
    // act
    presenter.on_options_accepted(accepted);
    // assert: the accepted option replaced the old one and nothing else was rendered in
    EXPECT_NE(view.editor_text.find("GMIN=1e-9"), std::string::npos);
    EXPECT_EQ(view.editor_text.find("GMIN=1e-12"), std::string::npos);
    EXPECT_EQ(view.editor_text.find(".PREPROCESS"), std::string::npos);
    // assert: every directive the options editor does not own survives
    EXPECT_NE(view.editor_text.find("* divider"), std::string::npos);
    EXPECT_NE(view.editor_text.find(".TRAN 1m 10m"), std::string::npos);
    EXPECT_NE(view.editor_text.find(".PRINT TRAN V(1)"), std::string::npos);
    EXPECT_NE(view.editor_text.find(".MEASURE TRAN vout_max MAX V(1)"), std::string::npos);
    EXPECT_NE(view.editor_text.find(".IC V(1)=0"), std::string::npos);
    EXPECT_NE(view.editor_text.find(".PLOT TRAN V(1)"), std::string::npos);
    EXPECT_NE(view.editor_text.find(".NODESET 1 3.3"), std::string::npos);
}

TEST(StudioMainWindowPresenterChecks, accepting_without_a_change_leaves_the_netlist_unchanged) {
    // arrange: an editor whose options the dialog leaves alone
    const PluginConfig config;
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    view.editor_text = "* divider\nR1 1 0 1k\n.OPTIONS DEVICE GMIN=1e-12\n.END\n";
    const std::string original = view.editor_text;
    const OptionParameters prepared = presenter.prepare_options();
    // act
    presenter.on_options_accepted(prepared);
    // assert: the no-op accept neither rewrites the netlist nor marks it dirty
    EXPECT_EQ(view.editor_text, original);
    EXPECT_FALSE(view.save_enabled);
}

TEST(StudioMainWindowPresenterChecks, opening_a_netlist_drops_the_previous_analysis) {
    // arrange: two netlists on disk, the first with an analysis and the second without
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-open-reset";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    const std::filesystem::path first = root / "first.cir";
    {
        std::ofstream file(first);
        file << "R1 1 0 1k\n.TRAN 1m 10m\n.END\n";
    }
    const std::filesystem::path second = root / "second.cir";
    {
        std::ofstream file(second);
        file << "R1 1 0 1k\n.OPTIONS DEVICE GMIN=1e-9\n.END\n";
    }
    const PluginConfig config;
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(first);
    static_cast<void>(presenter.prepare_simulation_parameters());
    // act: the second document loads and describes itself
    presenter.on_open_file(second);
    const SimulationConfig& prepared = presenter.prepare_simulation_parameters();
    // assert: the analysis of the previous document is gone
    EXPECT_TRUE(std::holds_alternative<std::monostate>(prepared.analysis));
    // assert: the second document's options are the ones it carries
    EXPECT_EQ(prepared.options.device.at("GMIN"), "1e-9");
    // release the scratch files
    std::filesystem::remove_all(root, error);
}

TEST(StudioMainWindowPresenterChecks, a_standalone_shell_keeps_the_file_actions_available) {
    // arrange: a shell over an untitled editor source
    const PluginConfig config;
    FakeView view;
    // act
    studio::MainWindowPresenter presenter(view, config);
    // assert: the file actions stay available to a netlist the user owns
    EXPECT_TRUE(view.open_enabled);
    EXPECT_FALSE(view.save_enabled);
}

TEST(StudioMainWindowPresenterChecks, a_schematic_shell_seeds_the_editor_and_locks_the_file_actions) {
    // arrange: a shell over the source a plugin session supplies
    const PluginConfig config;
    FakeView view;
    auto source = std::make_unique<FakeNetlistSource>();
    FakeNetlistSource* exported = source.get();
    exported->content = "R1 1 0 1k\n.END\n";
    studio::MainWindowPresenter presenter(view, config, std::move(source), true);
    // act
    presenter.load_schematic();
    // assert: the editor shows the exported netlist and refuses edits
    EXPECT_EQ(view.editor_text, "R1 1 0 1k\n.END\n");
    EXPECT_TRUE(view.read_only_last);
    // assert: the file actions stay off while the run stays available
    EXPECT_FALSE(view.open_enabled);
    EXPECT_FALSE(view.save_enabled);
    EXPECT_TRUE(view.run_enabled);
    // assert: the title names the schematic the netlist came from
    ASSERT_FALSE(view.titles.empty());
    EXPECT_EQ(view.titles.back(), "schematic.kicad_sch");
    EXPECT_EQ(exported->loads, 1);
}

TEST(StudioMainWindowPresenterChecks, a_schematic_reload_replaces_the_editor_content) {
    // arrange: a schematic shell showing the first export
    const PluginConfig config;
    FakeView view;
    auto source = std::make_unique<FakeNetlistSource>();
    FakeNetlistSource* exported = source.get();
    exported->content = "R1 1 0 1k\n.END\n";
    studio::MainWindowPresenter presenter(view, config, std::move(source), true);
    presenter.load_schematic();
    // act: the user edits the schematic, which the next export describes
    exported->content = "R1 1 0 2k\n.END\n";
    presenter.load_schematic();
    // assert: the editor follows the export and stays read only
    EXPECT_EQ(view.editor_text, "R1 1 0 2k\n.END\n");
    EXPECT_TRUE(view.read_only_last);
    EXPECT_EQ(exported->loads, 2);
}

TEST(StudioMainWindowPresenterChecks, an_edit_in_plugin_mode_never_enables_save) {
    // arrange: a schematic shell whose editor a read-only view should not edit
    const PluginConfig config;
    FakeView view;
    studio::MainWindowPresenter presenter(view, config, std::make_unique<FakeNetlistSource>(), true);
    presenter.load_schematic();
    // act: the view reports an edit anyway
    presenter.on_netlist_edited();
    // assert: the schematic owns the netlist, so the save action stays off
    EXPECT_FALSE(view.save_enabled);
}

TEST(StudioMainWindowPresenterChecks, a_schematic_shell_locks_save_even_when_the_source_is_writable) {
    // arrange: a schematic shell whose source claims it could be written
    const PluginConfig config;
    FakeView view;
    auto source = std::make_unique<FakeNetlistSource>();
    source->read_only = false;
    studio::MainWindowPresenter presenter(view, config, std::move(source), true);
    presenter.load_schematic();
    // act: the view reports an edit
    presenter.on_netlist_edited();
    // assert: the plugin mode alone locks Save and suppresses the unsaved marker
    EXPECT_FALSE(view.save_enabled);
    EXPECT_FALSE(view.open_enabled);
    ASSERT_FALSE(view.titles.empty());
    EXPECT_EQ(view.titles.back(), "schematic.kicad_sch");
}

TEST(StudioMainWindowPresenterChecks, an_empty_schematic_export_leaves_the_run_disabled) {
    // arrange: a schematic shell whose exporter returns nothing
    const PluginConfig config;
    FakeView view;
    auto source = std::make_unique<FakeNetlistSource>();
    source->content.clear();
    studio::MainWindowPresenter presenter(view, config, std::move(source), true);
    // act
    presenter.load_schematic();
    // assert: an empty export leaves the run action off and the editor empty
    EXPECT_TRUE(view.editor_text.empty());
    EXPECT_FALSE(view.run_enabled);
    EXPECT_FALSE(view.open_enabled);
    EXPECT_FALSE(view.save_enabled);
}

TEST(StudioMainWindowPresenterChecks, a_failed_schematic_export_reports_a_status_message) {
    // arrange: a schematic shell whose exporter fails
    const PluginConfig config;
    FakeView view;
    auto source = std::make_unique<FakeNetlistSource>();
    source->fail = true;
    studio::MainWindowPresenter presenter(view, config, std::move(source), true);
    // act: the shell asks for the export, which fails
    presenter.load_schematic();
    // assert: the failure is reported instead of ending the process
    ASSERT_FALSE(view.statuses.empty());
    EXPECT_EQ(view.statuses.back(), "Schematic netlist export failed: kicad-cli failed");
    EXPECT_TRUE(view.editor_text.empty());
    EXPECT_FALSE(view.run_enabled);
    EXPECT_TRUE(view.read_only_last);
}

TEST(StudioMainWindowPresenterChecks, a_failed_schematic_reload_reports_the_error_and_keeps_the_editor) {
    // arrange
    const PluginConfig config;
    FakeView view;
    auto source = std::make_unique<FakeNetlistSource>();
    FakeNetlistSource* exported = source.get();
    exported->content = "R1 1 0 1k\n.END\n";
    studio::MainWindowPresenter presenter(view, config, std::move(source), true);
    presenter.load_schematic();
    exported->fail = true;
    // act
    presenter.reload_netlist_source();
    // assert
    ASSERT_FALSE(view.statuses.empty());
    EXPECT_EQ(view.statuses.back(), "Schematic netlist export failed: kicad-cli failed");
    EXPECT_EQ(view.editor_text, "R1 1 0 1k\n.END\n");
    EXPECT_TRUE(view.read_only_last);
}

TEST(StudioMainWindowPresenterChecks, a_failed_schematic_reload_lets_parameters_describe_the_existing_editor) {
    // arrange
    const PluginConfig config;
    FakeView view;
    auto source = std::make_unique<FakeNetlistSource>();
    FakeNetlistSource* exported = source.get();
    exported->content = "R1 1 0 1k\n.TRAN 1m 10m\n.END\n";
    studio::MainWindowPresenter presenter(view, config, std::move(source), true);
    presenter.load_schematic();
    exported->fail = true;
    // act
    const SimulationConfig& prepared = presenter.prepare_simulation_parameters();
    // assert
    ASSERT_FALSE(view.statuses.empty());
    EXPECT_EQ(view.statuses.back(), "Schematic netlist export failed: kicad-cli failed");
    ASSERT_TRUE(std::holds_alternative<TransientSimulationParameters>(prepared.analysis));
    EXPECT_EQ(std::get<TransientSimulationParameters>(prepared.analysis).final_time_value, "10m");
}

TEST(StudioMainWindowPresenterChecks, a_failed_schematic_re_export_refuses_the_run_and_reports_the_error) {
    // arrange
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-schematic-run-failure");
    const std::filesystem::path fake_exe = scratch.path() / "Xyce";
    {
        std::ofstream file(fake_exe);
        file << "#!/bin/sh\nexit 0\n";
    }
    std::filesystem::permissions(fake_exe, std::filesystem::perms::owner_all);
    const PluginConfig config(fake_exe.string());
    FakeView view;
    auto source = std::make_unique<FakeNetlistSource>();
    FakeNetlistSource* exported = source.get();
    exported->content = "R1 1 0 1k\n.TRAN 1m 10m\n.END\n";
    studio::MainWindowPresenter presenter(view, config, std::move(source), true);
    presenter.load_schematic();
    exported->fail = true;
    // act
    presenter.on_run_clicked();
    // assert
    ASSERT_FALSE(view.statuses.empty());
    EXPECT_EQ(view.statuses.back(), "Schematic netlist export failed: kicad-cli failed");
    EXPECT_EQ(view.start_count, 0);
    EXPECT_EQ(view.editor_text, "R1 1 0 1k\n.TRAN 1m 10m\n.END\n");
}

TEST(StudioMainWindowPresenterChecks, a_schematic_reload_seeds_the_editor_without_a_reload_flag) {
    // arrange: a schematic shell whose exporter reports no change
    const PluginConfig config;
    FakeView view;
    auto source = std::make_unique<FakeNetlistSource>();
    FakeNetlistSource* exported = source.get();
    exported->reloaded = false;
    studio::MainWindowPresenter presenter(view, config, std::move(source), true);
    // act
    presenter.load_schematic();
    exported->content = "R1 1 0 3k\n.END\n";
    presenter.load_schematic();
    // assert: the editor follows the export whether or not the source reported a reload
    EXPECT_EQ(view.editor_text, "R1 1 0 3k\n.END\n");
    EXPECT_TRUE(view.read_only_last);
}

TEST(StudioMainWindowPresenterChecks, a_schematic_run_re_exports_the_schematic) {
    // arrange: a valid executable and a schematic shell over the first export
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-schematic-run");
    const std::filesystem::path fake_exe = scratch.path() / "Xyce";
    {
        std::ofstream file(fake_exe);
        file << "#!/bin/sh\nexit 0\n";
    }
    std::filesystem::permissions(fake_exe, std::filesystem::perms::owner_all);
    const PluginConfig config(fake_exe.string());
    FakeView view;
    auto source = std::make_unique<FakeNetlistSource>();
    FakeNetlistSource* exported = source.get();
    exported->content = "R1 1 0 1k\n.TRAN 1m 10m\n.END\n";
    studio::MainWindowPresenter presenter(view, config, std::move(source), true);
    presenter.load_schematic();
    // act: the schematic changes and the user starts a run
    exported->content = "R1 1 0 2k\n.TRAN 1m 10m\n.END\n";
    presenter.on_run_clicked();
    // assert: the export seeded the editor before the run described it
    EXPECT_EQ(view.editor_text, "R1 1 0 2k\n.TRAN 1m 10m\n.END\n");
    EXPECT_EQ(view.start_count, 1);
    std::ifstream written(view.start_netlist_path);
    const std::string content((std::istreambuf_iterator<char>(written)), std::istreambuf_iterator<char>());
    EXPECT_NE(content.find("R1 1 0 2k"), std::string::npos);
    // assert: the plugin shell stays locked after the run started
    EXPECT_TRUE(view.read_only_last);
    EXPECT_FALSE(view.open_enabled);
    EXPECT_FALSE(view.save_enabled);
}

TEST(StudioMainWindowPresenterChecks, a_schematic_run_keeps_the_accepted_directives_when_the_schematic_did_not_change) {
    // arrange: a valid executable and a schematic shell whose export did not change
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-schematic-accepted");
    const std::filesystem::path fake_exe = scratch.path() / "Xyce";
    {
        std::ofstream file(fake_exe);
        file << "#!/bin/sh\nexit 0\n";
    }
    std::filesystem::permissions(fake_exe, std::filesystem::perms::owner_all);
    const PluginConfig config(fake_exe.string());
    FakeView view;
    auto source = std::make_unique<FakeNetlistSource>();
    FakeNetlistSource* exported = source.get();
    exported->content = "R1 1 0 1k\n.TRAN 1m 10m\n.END\n";
    exported->reloaded = false;
    studio::MainWindowPresenter presenter(view, config, std::move(source), true);
    presenter.load_schematic();
    // act: the dialog accepts a longer run, then the user starts it
    presenter.on_simulation_parameters_accepted(SimulationConfig::from_xyce_directives({".TRAN 1m 20m"}));
    presenter.on_run_clicked();
    // assert: the run netlist carries the accepted final time instead of the export's
    EXPECT_EQ(view.start_count, 1);
    std::ifstream written(view.start_netlist_path);
    const std::string content((std::istreambuf_iterator<char>(written)), std::istreambuf_iterator<char>());
    EXPECT_NE(content.find(".TRAN 1m 20m"), std::string::npos);
    EXPECT_EQ(content.find(".TRAN 1m 10m"), std::string::npos);
    // assert: the editor keeps the accepted directive too
    EXPECT_NE(view.editor_text.find(".TRAN 1m 20m"), std::string::npos);
}

TEST(StudioMainWindowPresenterChecks, a_schematic_re_export_keeps_the_accepted_directives) {
    // arrange: a valid executable and a schematic shell showing the first export
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-schematic-reexport");
    const std::filesystem::path fake_exe = scratch.path() / "Xyce";
    {
        std::ofstream file(fake_exe);
        file << "#!/bin/sh\nexit 0\n";
    }
    std::filesystem::permissions(fake_exe, std::filesystem::perms::owner_all);
    const PluginConfig config(fake_exe.string());
    FakeView view;
    auto source = std::make_unique<FakeNetlistSource>();
    FakeNetlistSource* exported = source.get();
    exported->content = "R1 1 0 1k\n.TRAN 1m 10m\n.END\n";
    exported->reloaded = false;
    studio::MainWindowPresenter presenter(view, config, std::move(source), true);
    presenter.load_schematic();
    presenter.on_simulation_parameters_accepted(SimulationConfig::from_xyce_directives({".TRAN 1m 20m"}));
    // act: the user edits the schematic and starts another run
    exported->content = "R1 1 0 2k\n.TRAN 1m 10m\n.END\n";
    exported->reloaded = true;
    presenter.on_run_clicked();
    // assert: the new device reaches the run and the accepted directives survive the re-export
    EXPECT_EQ(view.start_count, 1);
    std::ifstream written(view.start_netlist_path);
    const std::string content((std::istreambuf_iterator<char>(written)), std::istreambuf_iterator<char>());
    EXPECT_NE(content.find("R1 1 0 2k"), std::string::npos);
    EXPECT_NE(content.find(".TRAN 1m 20m"), std::string::npos);
    EXPECT_EQ(content.find(".TRAN 1m 10m"), std::string::npos);
}

TEST(StudioMainWindowPresenterChecks, the_simulation_dialog_describes_the_accepted_directives) {
    // arrange: a schematic shell that accepted a longer run
    const PluginConfig config;
    FakeView view;
    auto source = std::make_unique<FakeNetlistSource>();
    source->content = "R1 1 0 1k\n.TRAN 1m 10m\n.END\n";
    source->reloaded = false;
    studio::MainWindowPresenter presenter(view, config, std::move(source), true);
    presenter.load_schematic();
    presenter.on_simulation_parameters_accepted(SimulationConfig::from_xyce_directives({".TRAN 1m 20m"}));
    // act: the user reopens the dialog
    const SimulationConfig& prepared = presenter.prepare_simulation_parameters();
    // assert: the dialog opens on the accepted run instead of the stale export
    ASSERT_TRUE(std::holds_alternative<TransientSimulationParameters>(prepared.analysis));
    EXPECT_EQ(std::get<TransientSimulationParameters>(prepared.analysis).final_time_value, "20m");
}

TEST(StudioMainWindowPresenterChecks, a_run_without_an_analysis_asks_for_one_instead_of_starting) {
    // arrange: a valid executable and a typed netlist without an analysis
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-prompt");
    const std::filesystem::path fake_exe = scratch.path() / "Xyce";
    {
        std::ofstream file(fake_exe);
        file << "#!/bin/sh\nexit 0\n";
    }
    std::filesystem::permissions(fake_exe, std::filesystem::perms::owner_all);
    const PluginConfig config(fake_exe.string());
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    view.editor_text = "R1 1 0 1k\n.END\n";
    int prompted = 0;
    presenter.set_on_run_needs_configuration([&] { prompted++; });
    // act
    presenter.on_run_clicked();
    // assert: the shell opens the dialog and nothing starts
    EXPECT_EQ(prompted, 1);
    EXPECT_EQ(view.start_count, 0);
}

TEST(StudioMainWindowPresenterChecks, an_accepted_analysis_starts_the_run_that_waited) {
    // arrange: a valid executable and a typed netlist that asked for an analysis
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-resume");
    const std::filesystem::path fake_exe = scratch.path() / "Xyce";
    {
        std::ofstream file(fake_exe);
        file << "#!/bin/sh\nexit 0\n";
    }
    std::filesystem::permissions(fake_exe, std::filesystem::perms::owner_all);
    const PluginConfig config(fake_exe.string());
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    view.editor_text = "R1 1 0 1k\n.END\n";
    presenter.set_on_run_needs_configuration([&] {});
    presenter.on_run_clicked();
    ASSERT_EQ(view.start_count, 0);
    // act: the dialog accepts a transient analysis
    presenter.on_simulation_parameters_accepted(SimulationConfig::from_xyce_directives({".TRAN 1m 10m"}));
    // assert: the waiting run starts over the accepted analysis
    EXPECT_EQ(view.start_count, 1);
    std::ifstream written(view.start_netlist_path);
    const std::string content((std::istreambuf_iterator<char>(written)), std::istreambuf_iterator<char>());
    EXPECT_NE(content.find(".TRAN 1m 10m"), std::string::npos);
}

TEST(StudioMainWindowPresenterChecks, a_cancelled_dialog_drops_the_pending_run) {
    // arrange: a valid executable and a run that waited for an analysis
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-cancel");
    const std::filesystem::path fake_exe = scratch.path() / "Xyce";
    {
        std::ofstream file(fake_exe);
        file << "#!/bin/sh\nexit 0\n";
    }
    std::filesystem::permissions(fake_exe, std::filesystem::perms::owner_all);
    const PluginConfig config(fake_exe.string());
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    view.editor_text = "R1 1 0 1k\n.END\n";
    presenter.set_on_run_needs_configuration([&] {});
    presenter.on_run_clicked();
    ASSERT_EQ(view.start_count, 0);
    // act: the dialog is cancelled, then reopened and accepted
    presenter.on_simulation_parameters_cancelled();
    presenter.on_simulation_parameters_accepted(SimulationConfig::from_xyce_directives({".TRAN 1m 10m"}));
    // assert: the cancellation dropped the run the accept did not resume
    EXPECT_EQ(view.start_count, 0);
}

TEST(StudioMainWindowPresenterChecks, run_with_parallel_config_launches_the_mpi_launcher) {
    // arrange
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-parallel");
#if defined(_WIN32)
    const std::filesystem::path fake_exe = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce.exe");
#else
    const std::filesystem::path fake_exe = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce");
#endif
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        std::ofstream file(netlist);
        file << "* tran\n.tran 1m 10m\n.END\n";
    }
    PluginConfig config(fake_exe.string());
    config.set_parallel_enabled(true);
    config.set_mpi_launcher_path(fake_exe.string());
    config.set_process_count(4);
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    // act
    presenter.on_run_clicked();
    // assert
    EXPECT_EQ(view.probe_count, 1);
    ASSERT_EQ(view.start_count, 1);
    ASSERT_EQ(view.start_argv.size(), 5u);
    EXPECT_EQ(view.start_argv[0], fake_exe.string());
    EXPECT_EQ(view.start_argv[1], "-np");
    EXPECT_EQ(view.start_argv[2], "4");
    EXPECT_EQ(view.start_argv[3], fake_exe.string());
    EXPECT_EQ(view.start_argv[4], view.start_netlist_path.string());
    EXPECT_EQ(view.start_working_directory, scratch.path());
}

TEST(StudioMainWindowPresenterChecks, run_with_parallel_config_inserts_the_launcher_arguments) {
    // arrange
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-parallel-args");
#if defined(_WIN32)
    const std::filesystem::path fake_exe = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce.exe");
#else
    const std::filesystem::path fake_exe = std::filesystem::absolute(std::filesystem::path(testing::internal::GetArgvs()[0]).parent_path() / "fake-xyce");
#endif
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        std::ofstream file(netlist);
        file << "* tran\n.tran 1m 10m\n.END\n";
    }
    PluginConfig config(fake_exe.string());
    config.set_parallel_enabled(true);
    config.set_mpi_launcher_path(fake_exe.string());
    config.set_process_count(2);
    config.set_mpi_launcher_arguments("--oversubscribe  -x  FOO");
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    // act
    presenter.on_run_clicked();
    // assert
    EXPECT_EQ(view.probe_count, 1);
    ASSERT_EQ(view.start_count, 1);
    ASSERT_EQ(view.start_argv.size(), 8u);
    EXPECT_EQ(view.start_argv[0], fake_exe.string());
    EXPECT_EQ(view.start_argv[1], "--oversubscribe");
    EXPECT_EQ(view.start_argv[2], "-x");
    EXPECT_EQ(view.start_argv[3], "FOO");
    EXPECT_EQ(view.start_argv[4], "-np");
    EXPECT_EQ(view.start_argv[5], "2");
    EXPECT_EQ(view.start_argv[6], fake_exe.string());
    EXPECT_EQ(view.start_argv[7], view.start_netlist_path.string());
}

TEST(StudioMainWindowPresenterChecks, run_with_serial_config_launches_xyce_directly) {
    // arrange
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-serial");
    const std::filesystem::path fake_exe = scratch.path() / "Xyce";
    {
        std::ofstream file(fake_exe);
        file << "#!/bin/sh\nexit 0\n";
    }
    std::filesystem::permissions(fake_exe, std::filesystem::perms::owner_all);
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        std::ofstream file(netlist);
        file << "* tran\n.tran 1m 10m\n.END\n";
    }
    PluginConfig config(fake_exe.string());
    config.set_mpi_launcher_path(fake_exe.string());
    config.set_process_count(4);
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    // act
    presenter.on_run_clicked();
    // assert
    ASSERT_EQ(view.start_count, 1);
    ASSERT_EQ(view.start_argv.size(), 2u);
    EXPECT_EQ(view.start_argv[0], fake_exe.string());
    EXPECT_EQ(view.start_argv[1], view.start_netlist_path.string());
}

TEST(StudioMainWindowPresenterChecks, run_refuses_a_parallel_configuration_with_an_invalid_launcher) {
    // arrange
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-parallel-invalid");
    const std::filesystem::path fake_exe = scratch.path() / "Xyce";
    {
        std::ofstream file(fake_exe);
        file << "#!/bin/sh\nexit 0\n";
    }
    std::filesystem::permissions(fake_exe, std::filesystem::perms::owner_all);
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        std::ofstream file(netlist);
        file << "* tran\n.tran 1m 10m\n.END\n";
    }
    PluginConfig config(fake_exe.string());
    config.set_parallel_enabled(true);
    config.set_mpi_launcher_path("/nonexistent/path/to/mpirun");
    config.set_process_count(4);
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    view.statuses.clear();
    // act
    presenter.on_run_clicked();
    // assert
    EXPECT_EQ(view.start_count, 0);
    EXPECT_EQ(view.statuses.back(), "Parallel execution is enabled but the MPI launcher configuration is invalid");
}

TEST(StudioMainWindowPresenterChecks, run_refuses_a_parallel_configuration_with_a_single_process) {
    // arrange
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-parallel-floor");
    const std::filesystem::path fake_exe = scratch.path() / "Xyce";
    {
        std::ofstream file(fake_exe);
        file << "#!/bin/sh\nexit 0\n";
    }
    std::filesystem::permissions(fake_exe, std::filesystem::perms::owner_all);
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        std::ofstream file(netlist);
        file << "* tran\n.tran 1m 10m\n.END\n";
    }
    PluginConfig config(fake_exe.string());
    config.set_parallel_enabled(true);
    config.set_mpi_launcher_path(fake_exe.string());
    config.set_process_count(1);
    FakeView view;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    view.statuses.clear();
    // act
    presenter.on_run_clicked();
    // assert
    EXPECT_EQ(view.start_count, 0);
    EXPECT_EQ(view.statuses.back(), "Parallel execution is enabled but the MPI launcher configuration is invalid");
}

TEST(StudioMainWindowPresenterChecks, run_refuses_a_parallel_configuration_when_the_binary_reports_no_mpi_support) {
    // arrange
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-parallel-serial-binary");
    const std::filesystem::path fake_exe = scratch.path() / "Xyce";
    {
        std::ofstream file(fake_exe);
        file << "#!/bin/sh\nexit 0\n";
    }
    std::filesystem::permissions(fake_exe, std::filesystem::perms::owner_all);
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        std::ofstream file(netlist);
        file << "* tran\n.tran 1m 10m\n.END\n";
    }
    PluginConfig config(fake_exe.string());
    config.set_parallel_enabled(true);
    config.set_mpi_launcher_path(fake_exe.string());
    config.set_process_count(4);
    FakeView view;
    view.parallel_capability = false;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    view.statuses.clear();
    // act
    presenter.on_run_clicked();
    // assert
    EXPECT_EQ(view.probe_count, 1);
    EXPECT_EQ(view.probe_path, fake_exe.string());
    EXPECT_EQ(view.start_count, 0);
    EXPECT_EQ(view.statuses.back(), "Configured Xyce executable does not report MPI support");
}

TEST(StudioMainWindowPresenterChecks, run_with_parallel_config_waits_for_the_capability_probe) {
    // arrange
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-parallel-pending");
    const std::filesystem::path fake_exe = scratch.path() / "Xyce";
    {
        std::ofstream file(fake_exe);
        file << "#!/bin/sh\nexit 0\n";
    }
    std::filesystem::permissions(fake_exe, std::filesystem::perms::owner_all);
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        std::ofstream file(netlist);
        file << "* tran\n.tran 1m 10m\n.END\n";
    }
    PluginConfig config(fake_exe.string());
    config.set_parallel_enabled(true);
    config.set_mpi_launcher_path(fake_exe.string());
    config.set_process_count(4);
    FakeView view;
    view.defer_capability_probe = true;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    view.statuses.clear();
    // act: the first run click starts the probe and queues the launch
    presenter.on_run_clicked();
    // assert: the status names the pending probe and nothing launched yet
    EXPECT_EQ(view.probe_count, 1);
    EXPECT_EQ(view.start_count, 0);
    EXPECT_EQ(view.statuses.back(), "Checking Xyce MPI support...");
    ASSERT_TRUE(view.pending_capability_callback);
    // act: a second run click while pending is ignored
    presenter.on_run_clicked();
    // assert: no second probe or launch was queued
    EXPECT_EQ(view.probe_count, 1);
    EXPECT_EQ(view.start_count, 0);
    // act: the deferred probe reports MPI support
    auto callback = std::move(view.pending_capability_callback);
    view.pending_capability_callback = nullptr;
    callback(true);
    // assert: the launch proceeds only after the probe settles
    EXPECT_EQ(view.start_count, 1);
    EXPECT_EQ(view.statuses.back(), "");
}

TEST(StudioMainWindowPresenterChecks, run_with_parallel_config_refuses_when_the_deferred_probe_fails) {
    // arrange
    const ScratchDirectory scratch(std::filesystem::temp_directory_path() / "xyce-studio-tests" / "mw-run-parallel-pending-fail");
    const std::filesystem::path fake_exe = scratch.path() / "Xyce";
    {
        std::ofstream file(fake_exe);
        file << "#!/bin/sh\nexit 0\n";
    }
    std::filesystem::permissions(fake_exe, std::filesystem::perms::owner_all);
    const std::filesystem::path netlist = scratch.path() / "tran.cir";
    {
        std::ofstream file(netlist);
        file << "* tran\n.tran 1m 10m\n.END\n";
    }
    PluginConfig config(fake_exe.string());
    config.set_parallel_enabled(true);
    config.set_mpi_launcher_path(fake_exe.string());
    config.set_process_count(4);
    FakeView view;
    view.defer_capability_probe = true;
    studio::MainWindowPresenter presenter(view, config);
    presenter.on_open_file(netlist);
    view.statuses.clear();
    // act
    presenter.on_run_clicked();
    auto callback = std::move(view.pending_capability_callback);
    view.pending_capability_callback = nullptr;
    callback(false);
    // assert
    EXPECT_EQ(view.start_count, 0);
    EXPECT_EQ(view.statuses.back(), "Configured Xyce executable does not report MPI support");
}
