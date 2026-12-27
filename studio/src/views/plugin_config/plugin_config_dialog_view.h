#pragma once

#include <memory>
#include <string>
#include <string_view>

#include "albor/application/timer.h"
#include "albor/window/window_handle.h"
#include "config/capability_probe_runner.h"
#include "config/parallel_configuration.h"
#include "views/plugin_config/plugin_config_dialog_view_def.h"

namespace albor
{
    class Application;
    class PluginConfigDialog;
    class ThemeController;
} // namespace albor

namespace studio
{
    // the Albor window that renders the plugin configuration dialog
    class AlborPluginConfigDialogView final : public PluginConfigDialogView
    {
    public:
        AlborPluginConfigDialogView(albor::Application& application, albor::WindowHandle parent);

        AlborPluginConfigDialogView(const AlborPluginConfigDialogView&) = delete;

        AlborPluginConfigDialogView& operator=(const AlborPluginConfigDialogView&) = delete;

        ~AlborPluginConfigDialogView() override;

        void show(const PluginConfigDialogSeed& seed, PluginConfigDialogEvents& events) override;

        void close() override;

        void show_error(std::string_view message) override;

        // report whether the dialog window is currently open
        [[nodiscard]] bool is_open() const;

        // clear the borrowed facade when the application reports the window is gone
        void on_window_closed(albor::WindowHandle handle);

    private:
        // the shared target a worker callback checks before posting to the ui thread
        struct ProbeTarget;

        // open the native picker and push the choice into the path field
        void browse();

        // handle a manually edited path by invalidating the stale probe and rescheduling one
        void on_path_edited(const std::string& path);

        // cancel the pending debounced path probe
        void cancel_path_probe_timer();

        // open the native picker and push the choice into the launcher field
        void browse_launcher();

        // start a capability probe off the ui thread for the given binary and launcher
        void start_capability_probe(const std::string& xyce_path, const std::string& launcher_path);

        // push a described panel state onto the facade
        void apply_panel_state(const CapabilityPanelState& state);

        // push a completed probe result onto the facade, ignoring a stale round
        void apply_probe_result(const CapabilityProbeOutcome& outcome);

        // forward the form values to the presenter
        void accept();

        // forward the cancel request to the presenter
        void dismiss();

        // the application that owns the window and its engines
        albor::Application* m_app = nullptr;

        // the shell window the dialog is parented to
        albor::WindowHandle m_parent;

        // the dialog window, invalid while it is closed
        albor::WindowHandle m_handle;

        // the borrowed generated facade
        albor::PluginConfigDialog* m_root = nullptr;

        // the presenter that receives the outcome
        PluginConfigDialogEvents* m_events = nullptr;

        // the theme bindings installed over the dialog tree
        std::shared_ptr<albor::ThemeController> m_theme;

        // whether a close request is already in flight
        bool m_closing = false;

        // whether the last probe reported a launcher slot count
        bool m_slots_known = false;

        // the slot count the last probe reported
        int m_available_slots = 0;

        // whether the process count still follows the probed launcher default
        bool m_process_count_auto = false;

        // the last process count written by the probe default, to detect a user edit without relying on a signal
        float m_last_process_count_default = 0.0f;

        // the binary path the last probe classified
        std::string m_probed_xyce_path;

        // whether the launcher probes for a parallel classification are still in flight
        bool m_launcher_probe_pending = false;

        // the debounce timer for a manually edited binary path
        albor::TimerHandle m_path_probe_timer = 0;

        // the shared target a worker callback locks before touching the view
        std::shared_ptr<ProbeTarget> m_probe_target;

        // runs the capability probes off the ui thread and joins its worker at teardown
        CapabilityProbeRunner m_probe_runner;
    };
} // namespace studio
