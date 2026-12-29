#include "app/studio_app.h"

#include <chrono>
#include <cstdio>
#include <exception>
#include <memory>
#include <string>
#include <system_error>
#include <utility>

#include <spdlog/spdlog.h>

#include "albor/application/application.h"
#include "app/schematic_session.h"
#include "ipc/live_bridge.h"
#include "kicad/kicad_connection.h"

studio::StudioApp::StudioApp(PluginConfig config, albor::Application& application, ShellFactory factory, std::shared_ptr<SchematicSession> schematic, const bool live_bridge) :
    m_application(application),
    m_factory(std::move(factory)),
    m_schematic(std::move(schematic)),
    m_plugin_config(std::move(config)),
    m_windows([this](std::function<void()> task) {
        // the release waits for the close dispatch to return, and never outlives the app
        (void)m_application.post(std::move(task), m_lifetime.token());
    }),
    m_live_bridge_enabled(live_bridge) {}

studio::StudioApp::~StudioApp() {
    // the handler captures this app, so it must not outlive it
    m_application.set_closed_handler({});
}

void studio::StudioApp::set_startup_netlist(const std::filesystem::path& path) {
    // the shell opens the requested netlist once it is up
    m_startup_netlist = path;
}

void studio::StudioApp::set_startup_dataset(const std::filesystem::path& path) {
    // the charts open every requested output file once they are wired
    m_startup_datasets.push_back(path);
}

void studio::StudioApp::set_stop_file(const std::filesystem::path& path) {
    // the harness ends the run by creating the file it named on the command line
    m_stop_file = path;
}

int studio::StudioApp::run() {
    try {
        // the plugin session supplies the schematic source the primary shell reads
        std::unique_ptr<NetlistSource> schematic_source = m_schematic != nullptr ? m_schematic->take_netlist_source() : nullptr;
        // whether the primary shell reads a schematic, which owns the document instead of the command line
        const bool schematic = schematic_source != nullptr;
        // the first window is the shell the command line seeds
        ShellWindow* primary = build_window(std::move(schematic_source));
        // a shell that could not be created reports the failure
        if (primary == nullptr) {
            std::fprintf(stderr, "xyce-studio: the main window could not be created\n");
            return 1;
        }
        // the schematic owns the document in plugin mode, so the command line cannot seed another one
        if (!schematic) {
            // the requested netlist reaches the shell through the same dispatch the open action uses
            if (!m_startup_netlist.empty())
                primary->open_netlist(m_startup_netlist);
            // the datasets the command line named open as tabs
            primary->show_startup_datasets(m_startup_datasets);
        }
#if defined(_WIN32)
        // KiCad launches exec plugins hidden, so re-show the shell once the startup show state is consumed
        if (KiCadConnection::is_kicad_mode()) {
            // resolve the application window the primary shell created
            if (albor::Window* window = m_application.window(primary->handle())) {
                // a second show is not overridden by the inherited startup show state
                window->show();
            }
        }
#endif
        // the live bridge publishes the windows and datasets to the Python client
        if (m_live_bridge_enabled) {
            // the dispatcher posts through the application, which outlives this app
            m_live_bridge = std::make_unique<LiveBridge>(
                [application = &m_application, token = m_lifetime.token()](std::function<void()> task) {
                    // a task posted after the app expired is dropped
                    if (token.expired())
                        return;
                    // post the task onto the ui thread
                    (void)application->post(std::move(task), token);
                },
                [this] {
                    // the windows the bridge may read, always on the ui thread
                    std::vector<LiveWindow*> windows;
                    // collect every shell that serves live data
                    for (std::size_t index = 0; index < m_windows.size(); ++index) {
                        // a shell that closed serves nothing
                        ShellWindow* shell = m_windows.at(index);
                        // keep the live view the shell exposes
                        if (shell != nullptr) {
                            // the live view of the shell
                            LiveWindow* live = shell->live_window();
                            // a shell without live data is skipped
                            if (live != nullptr)
                                windows.push_back(live);
                        }
                    }
                    // hand out the windows
                    return windows;
                });
            // a refused bridge leaves the shell running without it
            if (!m_live_bridge->start()) {
                spdlog::warn("Live bridge could not start; the Python client is unavailable");
                m_live_bridge.reset();
            }
        }
        // every window reports its close before the shell is released
        m_application.set_closed_handler([this](const albor::WindowHandle handle) { on_window_closed(handle); });
        // the automation harness ends the run by creating the file it named
        albor::TimerHandle stop_timer = 0;
        if (!m_stop_file.empty())
            stop_timer = m_application.timers().schedule_repeating(
                [this] {
                    // a stop file ends the loop after the current frame
                    std::error_code error;
                    if (std::filesystem::exists(m_stop_file, error))
                        m_application.quit();
                },
                std::chrono::milliseconds(100));
        // block until the last window closes
        const int exit_code = m_application.run();
        // the timer must not outlive the run it ends
        if (stop_timer != 0)
            m_application.timers().cancel(stop_timer);
        // stop the bridge before the windows are released
        if (m_live_bridge != nullptr) {
            m_live_bridge->stop();
            m_live_bridge.reset();
        }
        // hand back the exit code the run produced
        return exit_code;
    }
    catch (const std::exception& error) {
        // report a failure that escaped the shell instead of ending in std::terminate
        spdlog::error("Studio: application run failed: {}", error.what());
        // hand back a failure exit code
        return 1;
    }
}

studio::ShellWindow* studio::StudioApp::build_window(std::unique_ptr<NetlistSource> netlist_source) {
    // build the shell through the factory the application installed
    std::unique_ptr<ShellWindow> window = m_factory(m_plugin_config, m_application, std::move(netlist_source));
    // a refused shell leaves no window to own
    if (window == nullptr)
        return nullptr;
    // a window spawns the windows its charts ask for
    window->set_on_new_window([this](std::shared_ptr<XyceOutputFile> file, const ChartKind kind, std::string title) { open_window(std::move(file), kind, std::move(title)); });
    // the window outlives this call
    m_windows.add(std::move(window));
    // hand back the window the caller may seed
    return m_windows.at(m_windows.size() - 1);
}

void studio::StudioApp::open_window(std::shared_ptr<XyceOutputFile> file, const ChartKind kind, std::string title) {
    // a request without a dataset opens nothing
    if (file == nullptr)
        return;
    // the shell is built before the dataset reaches it
    ShellWindow* window = build_window();
    // a refused shell leaves the dataset to the window that asked for it
    if (window == nullptr) {
        spdlog::error("Studio: the requested window could not be created");
        return;
    }
    // the shell shows the dataset it was asked to open
    if (!window->show_dataset(std::move(file), kind, std::move(title))) {
        spdlog::error("Studio: the requested dataset could not be shown in its own window");
        // an empty shell the dataset never reached leaves the screen
        window->request_close();
    }
}

void studio::StudioApp::on_window_closed(const albor::WindowHandle closed) {
    // the shell that owns the handle is released after this dispatch
    m_windows.route_close(closed);
}
