#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <vector>

#include "albor/application/lifetime_token.h"
#include "albor/window/window_handle.h"
#include "app/shell_window.h"
#include "app/window_set.h"
#include "charts/chart_engine.h"
#include "config/plugin_config.h"
#include "netlist/netlist_source.h"

class XyceOutputFile;

namespace albor
{
    class Application;
}

namespace studio
{
    class LiveBridge;
    class SchematicSession;

    // owns the shell windows and their presenters, and runs the Albor event loop
    class StudioApp
    {
    public:
        // the factory the application builds a shell with, which a test substitutes
        using ShellFactory = std::function<std::unique_ptr<ShellWindow>(PluginConfig&, albor::Application&, std::unique_ptr<NetlistSource>)>;

        StudioApp(PluginConfig config, albor::Application& application, ShellFactory factory, std::shared_ptr<SchematicSession> schematic = nullptr, bool live_bridge = false);

        StudioApp(const StudioApp&) = delete;

        StudioApp& operator=(const StudioApp&) = delete;

        ~StudioApp();

        // build the windows and block until the last one closes
        int run();

        // the netlist the standalone shell opens through the file dispatch once it is up
        void set_startup_netlist(const std::filesystem::path& path);

        // add an output file the standalone shell opens in the charts once it is up
        void set_startup_dataset(const std::filesystem::path& path);

        // name the stop file the automation harness writes to end the run
        void set_stop_file(const std::filesystem::path& path);

    private:
        // build and show one shell through the factory, returning null when it could not be created
        ShellWindow* build_window(std::unique_ptr<NetlistSource> netlist_source = nullptr);

        // open a dataset in a window of its own
        void open_window(std::shared_ptr<XyceOutputFile> file, ChartKind kind, std::string title);

        // route one closed window to the shell that owns it
        void on_window_closed(albor::WindowHandle closed);

        // the guard a deferred task checks before it touches the app
        albor::LifetimeTokenSource m_lifetime;

        // the application that owns the native loop and the window registry
        albor::Application& m_application;

        // the factory every shell is built with
        ShellFactory m_factory;

        // the schematic session the plugin shell binds, null when running standalone
        std::shared_ptr<SchematicSession> m_schematic;

        // the configuration every window reads and the plugin dialog updates
        PluginConfig m_plugin_config;

        // the netlist the shell opens once it is up, empty when none was requested
        std::filesystem::path m_startup_netlist;

        // the output files the charts open once the shell is up, empty when none was requested
        std::vector<std::filesystem::path> m_startup_datasets;

        // the stop file the automation harness writes to end the run, empty when none was named
        std::filesystem::path m_stop_file;

        // the shell windows the application keeps alive
        WindowSet m_windows;

        // whether the live bridge starts with the run
        bool m_live_bridge_enabled = false;

        // the loopback server that publishes the live datasets
        std::unique_ptr<LiveBridge> m_live_bridge;
    };
} // namespace studio
