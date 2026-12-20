#include <cstdio>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <spdlog/spdlog.h>

#include "albor/application/application.h"
#include "albor/text/text_engine.h"
#include "albor_embedded_fonts.h"
#include "albor_embedded_icons.h"
#include "app/run_application.h"
#include "app/schematic_session.h"
#include "app/startup_options.h"
#include "app/studio_app.h"
#include "app/window_instance.h"
#include "config/plugin_config.h"
#include "core/util.h"
#include "kicad/kicad_session.h"

namespace
{
    // apply the verbosity the command line named, which defaults to the info level
    void apply_log_level(const std::string& level) {
        // the debug level narrows nothing
        if (level == "debug") {
            spdlog::set_level(spdlog::level::debug);
            return;
        }
        // the warning level hides the informational lines
        if (level == "warn") {
            spdlog::set_level(spdlog::level::warn);
            return;
        }
        // the error level hides everything below a failure
        if (level == "error") {
            spdlog::set_level(spdlog::level::err);
            return;
        }
        // an unnamed or unknown level keeps the default
        spdlog::set_level(spdlog::level::info);
    }
} // namespace

int studio::run_application(const std::vector<std::string_view>& arguments) {
    try {
        // name the embedded family before the first window shapes any text
        albor::set_installed_font_family(std::string(albor::generated::DEFAULT_FAMILY));
        // the application owns the window registry the shell builds into
        albor::Application& application = albor::Application::instance();
        // the build's icon is inherited by every window that names none
        application.set_application_icon(albor::generated::application_icon());
        // the build's identity reaches the taskbar, the Wayland app id and WM_CLASS
        application.set_application_id(std::string(albor::generated::APPLICATION_ID));
        // the overrides the command line named, without the program name
        const studio::StartupOptions options = studio::parse_startup_options(arguments);
#ifdef XYCE_STUDIO_AUTOMATION
        // the automation harness names the stop file it writes as the first positional argument
        const std::filesystem::path stop_file = !arguments.empty() && !arguments.front().empty() && arguments.front().front() != '-' ? std::filesystem::path(std::string(arguments.front())) : std::filesystem::path();
#endif
        // the requested verbosity applies before the first log line the shell writes
        apply_log_level(options.log_level);
        // load the persisted configuration before the overrides apply
        PluginConfig config = PluginConfig::load();
        // an explicit executable wins for this run without rewriting the file
        if (!options.xyce_path.empty())
            config.set_xyce_executable_path(options.xyce_path);
        // build a schematic session when the plugin launched inside KiCad
        std::optional<KiCadSession> session = KiCadSession::from_environment();
        // the shell binds the session, which keeps the API connection open for the plugin lifetime
        std::shared_ptr<studio::SchematicSession> schematic;
        if (session)
            schematic = std::make_shared<studio::KiCadSchematicSession>(std::make_unique<KiCadSession>(std::move(*session)));
#ifdef XYCE_STUDIO_AUTOMATION
        // the automation build serves a schematic netlist from disk, which drives plugin mode without KiCad
        if (const std::optional<std::string> stub = get_environment_variable("XYCE_STUDIO_SCHEMATIC"); stub.has_value() && !stub->empty())
            schematic = std::make_shared<studio::FileSchematicSession>(std::filesystem::path(*stub));
#endif
        // the live bridge starts unless the launch disables it
        bool live_bridge = true;
        // an explicit switch disables the loopback server
        if (const std::optional<std::string> value = get_environment_variable("XYCE_STUDIO_IPC"); value.has_value() && !value->empty()) {
            // the normalized switch text
            const std::string normalized = to_lower(*value);
            // every documented off spelling disables the bridge
            if (normalized == "0" || normalized == "off" || normalized == "false" || normalized == "disabled")
                live_bridge = false;
        }
        // the shell owns the windows and the event loop
        studio::StudioApp app(
            std::move(config), application,
            [](PluginConfig& plugin_config, albor::Application& application_host, std::unique_ptr<NetlistSource> netlist_source) -> std::unique_ptr<studio::ShellWindow> {
                // the shell the host application builds reads the configuration the app keeps
                auto window = std::make_unique<studio::WindowInstance>(application_host, plugin_config, std::move(netlist_source));
                // a refused shell leaves no window to own
                if (!window->create())
                    return nullptr;
                // hand the caller the created shell
                return window;
            },
            std::move(schematic), live_bridge);
#ifdef XYCE_STUDIO_AUTOMATION
        // the harness ends the run by creating the stop file it named
        if (!stop_file.empty())
            app.set_stop_file(stop_file);
#endif
        // a --netlist argument opens a netlist at startup in the standalone shell
        if (!options.netlist.empty())
            app.set_startup_netlist(options.netlist);
        // a --dataset or --raw argument opens an output file in the charts at startup
        for (const std::filesystem::path& dataset : options.datasets)
            app.set_startup_dataset(dataset);
        // run the application
        return app.run();
    }
    catch (const std::exception& error) {
        // a failure that escaped the shell still reports instead of ending in std::terminate
        std::fprintf(stderr, "xyce-studio: %s\n", error.what());
        return 1;
    }
    catch (...) {
        // an unknown failure that escaped the shell still reports instead of ending in std::terminate
        std::fprintf(stderr, "xyce-studio: unknown failure\n");
        return 1;
    }
}
