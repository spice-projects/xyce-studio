#include "views/plugin_config/plugin_config_dialog_view.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "albor/application/application.h"
#include "albor/application/file_dialog.h"
#include "albor/widgets/theme_controller.h"
#include "albor/window/window.h"
#include "app/theme.h"
#include "config/parallel_configuration.h"
#include "config/xyce_capabilities.h"
#include "plugin_config_dialog.h"

namespace
{
    // convert a filesystem path to the utf8 string the field carries
    std::string to_utf8(const std::filesystem::path& path) {
        // the u8 view is the encoding every platform shares
        const std::u8string value = path.u8string();
        // reinterpret the code units as the byte string the ui stores
        return std::string(reinterpret_cast<const char*>(value.data()), value.size());
    }

    // compose the hint describing the launcher slot count
    std::string slots_hint_for(const std::optional<unsigned> available_slots) {
        // a launcher that reported slots describes the ceiling
        if (!available_slots.has_value())
            return "The MPI launcher did not report a slot count";
        // a launcher with fewer than two slots cannot start a parallel run
        if (*available_slots < 2)
            return "The MPI launcher reports fewer than two slots, so a parallel run cannot start";
        // the reported slot count the process count defaults to
        return "The MPI launcher reports " + std::to_string(*available_slots) + " slots on this machine";
    }
} // namespace

struct studio::AlborPluginConfigDialogView::ProbeTarget
{
    // guards the view and application pointers a worker reads
    std::mutex mutex;
    // the application that owns the event loop, null once torn down
    albor::Application* application = nullptr;
    // the live view, null once torn down
    AlborPluginConfigDialogView* view = nullptr;
};

studio::AlborPluginConfigDialogView::AlborPluginConfigDialogView(albor::Application& application, albor::WindowHandle parent) :
    m_app(&application), m_parent(parent) {
    // share the target between the view and the worker callback
    m_probe_target = std::make_shared<ProbeTarget>();
    m_probe_target->application = &application;
    m_probe_target->view = this;
    // the worker holds only a weak reference, so a destroyed view can never be reached
    std::weak_ptr<ProbeTarget> weak_target = m_probe_target;
    // a completed probe arrives on the worker thread and is pushed onto the ui thread
    m_probe_runner.set_outcome_callback([weak_target](const CapabilityProbeOutcome& outcome) {
        // a destroyed view has no target to reach
        auto target = weak_target.lock();
        if (!target)
            return;
        // read the application pointer while the view is still alive
        albor::Application* application_host = nullptr;
        {
            std::lock_guard<std::mutex> lock(target->mutex);
            if (target->view == nullptr || target->application == nullptr)
                return;
            application_host = target->application;
        }
        // post the result onto the ui thread
        application_host->post([weak_target, outcome] {
            // a posted result drops when the target is gone
            auto posted_target = weak_target.lock();
            if (!posted_target)
                return;
            // resolve the live view under the lock
            AlborPluginConfigDialogView* view = nullptr;
            {
                std::lock_guard<std::mutex> lock(posted_target->mutex);
                view = posted_target->view;
            }
            // a destroyed view drops the posted result
            if (view != nullptr)
                view->apply_probe_result(outcome);
        });
    });
}

studio::AlborPluginConfigDialogView::~AlborPluginConfigDialogView() {
    // stop a worker callback from reaching the view or the application
    {
        std::lock_guard<std::mutex> lock(m_probe_target->mutex);
        m_probe_target->view = nullptr;
        m_probe_target->application = nullptr;
    }
    // stop any pending debounced path probe
    cancel_path_probe_timer();
    // invalidate any probe still in flight; the runner joins its worker when destroyed below
    m_probe_runner.cancel();
    // a dialog still up at teardown asks the application to release it
    if (m_handle.valid())
        (void)m_app->request_close(m_handle);
}

void studio::AlborPluginConfigDialogView::show(const PluginConfigDialogSeed& seed, PluginConfigDialogEvents& events) {
    // a second show while the window is up is ignored
    if (is_open())
        return;
    // remember the presenter that receives the outcome
    m_events = &events;
    // the new window starts with a clean close state
    m_closing = false;
    // describe a fixed size modal dialog owned by the shell
    albor::WindowOptions options;
    options.title = "Xyce Configuration";
    options.size = albor::Size{560.0f, 480.0f};
    options.role = albor::WindowRole::Dialog;
    options.modality = albor::Modality::WindowModal;
    options.parent = m_parent;
    options.resizable = false;
    options.visible = false;
    // build the compiled dialog tree in a fresh window
    m_handle = m_app->create_window(options, m_root);
    // a refused window leaves the presenter without a surface
    if (!m_handle.valid() || m_root == nullptr) {
        m_handle = {};
        m_root = nullptr;
        m_events = nullptr;
        events.on_dialog_closed();
        return;
    }
    // theme the dialog from the same system appearance as the shell
    m_theme = install_theme(*m_app, m_handle);
    // drop any probe timer a previous show left behind
    cancel_path_probe_timer();
    // seed every field from the configuration the presenter handed over
    m_root->set_path(seed.xyce_path);
    m_root->set_parallel_enabled(seed.parallel_enabled);
    m_root->set_launcher_path(seed.launcher_path);
    m_root->set_process_count(seed.process_count >= 2 ? static_cast<float>(seed.process_count) : 2.0f);
    m_root->set_launcher_arguments(seed.launcher_arguments);
    m_root->set_capabilities_text("Detecting…");
    m_root->set_parallel_capable(false);
    m_root->set_accept_enabled(true);
    m_root->set_launcher_version("");
    m_root->set_slots_hint("");
    // clear any stale validation feedback and probe state
    m_root->set_show_error(false);
    m_root->set_error_message("");
    m_slots_known = false;
    m_available_slots = 0;
    m_launcher_probe_pending = false;
    m_process_count_auto = seed.process_count < 2;
    m_last_process_count_default = seed.process_count < 2 ? 2.0f : 0.0f;
    m_probed_xyce_path.clear();
    // forward the dialog actions to this view
    m_root->set_on_browse_clicked([this] { browse(); });
    m_root->set_on_path_edited([this](std::string path) { on_path_edited(path); });
    m_root->set_on_launcher_browse_clicked([this] { browse_launcher(); });
    m_root->set_on_accepted([this] { accept(); });
    m_root->set_on_dismissed([this] { dismiss(); });
    // show the fully seeded window, which avoids a blank first frame
    if (albor::Window* window = m_app->window(m_handle))
        window->show();
    // ask the configured binary what it was built with, off the ui thread
    start_capability_probe(seed.xyce_path, seed.launcher_path);
}

void studio::AlborPluginConfigDialogView::close() {
    // a close with no open window is a no-op
    if (!m_handle.valid())
        return;
    // a second close waits for the first teardown
    if (m_closing)
        return;
    // record the close so the closed notification knows it was requested
    m_closing = true;
    // ask the application to close the window, which consults the veto and defers an input driven teardown
    (void)m_app->request_close(m_handle);
}

void studio::AlborPluginConfigDialogView::show_error(std::string_view message) {
    // without a live facade there is nothing to update
    if (m_root == nullptr)
        return;
    // carry the message the validation produced
    m_root->set_error_message(std::string(message));
    // show the error row in the layout
    m_root->set_show_error(true);
}

bool studio::AlborPluginConfigDialogView::is_open() const { return m_handle.valid(); }

void studio::AlborPluginConfigDialogView::on_window_closed(albor::WindowHandle handle) {
    // ignore windows this view does not own
    if (handle != m_handle)
        return;
    // stop any debounced path probe
    cancel_path_probe_timer();
    // abandon any probe still in flight for the closed dialog
    m_probe_runner.cancel();
    // take the presenter out before clearing, because the notification may reset it
    PluginConfigDialogEvents* events = m_events;
    // the facade and the theme bindings die with the window
    m_handle = {};
    m_root = nullptr;
    m_events = nullptr;
    m_theme.reset();
    m_closing = false;
    // tell the presenter the surface is gone
    if (events != nullptr)
        events->on_dialog_closed();
}

void studio::AlborPluginConfigDialogView::browse() {
    // a browse without a live dialog is stale
    if (m_root == nullptr)
        return;
    // describe the native open panel, owned by the dialog so it presents as its sheet
    albor::OpenFileOptions options;
    options.parent = m_handle;
    options.title = "Select Xyce Executable";
    // open the native picker for an executable
    const std::optional<std::filesystem::path> path = m_app->open_file(options);
    // a cancelled picker leaves the field untouched
    if (!path.has_value())
        return;
    // push the selected path into the field
    const std::string selected = to_utf8(*path);
    m_root->set_path(selected);
    // a new selection clears the previous validation message
    m_root->set_show_error(false);
    // a different binary may report different capabilities
    start_capability_probe(selected, std::string(m_root->launcher_path()));
}

void studio::AlborPluginConfigDialogView::on_path_edited(const std::string& path) {
    // a dialog without a facade has nothing to update
    if (m_root == nullptr)
        return;
    // supersede any probe still classifying the previous path
    m_probe_runner.cancel();
    // drop any earlier debounced probe for an intermediate path
    cancel_path_probe_timer();
    // invalidate the classification tied to the previous path
    m_probed_xyce_path.clear();
    m_slots_known = false;
    m_available_slots = 0;
    m_launcher_probe_pending = false;
    m_root->set_accept_enabled(true);
    m_root->set_launcher_version("");
    m_root->set_slots_hint("");
    // an empty path has nothing to probe and reports a failed probe
    if (path.empty()) {
        apply_panel_state(describe_capabilities(std::nullopt, m_root->parallel_enabled()));
        return;
    }
    // hide the stale parallel section while the debounced probe runs
    apply_panel_state(describe_pending_capabilities(m_root->parallel_enabled()));
    // probe the edited path once typing settles
    std::weak_ptr<ProbeTarget> weak_target = m_probe_target;
    m_path_probe_timer = m_app->timers().schedule_once(
        [this, weak_target] {
            // the timer fired, so no timer remains pending
            m_path_probe_timer = 0;
            // resolve the live view through the shared target
            auto target = weak_target.lock();
            if (!target)
                return;
            // a destroyed view drops the probe before touching it
            {
                std::lock_guard<std::mutex> lock(target->mutex);
                if (target->view == nullptr)
                    return;
            }
            // a closed dialog drops the probe
            if (!m_handle.valid() || m_root == nullptr)
                return;
            // probe the path and launcher the fields carry now
            start_capability_probe(std::string(m_root->path()), std::string(m_root->launcher_path()));
        },
        std::chrono::milliseconds(250));
}

void studio::AlborPluginConfigDialogView::cancel_path_probe_timer() {
    // nothing to cancel when no timer is pending
    if (m_path_probe_timer == 0)
        return;
    // cancel the pending one shot timer
    (void)m_app->timers().cancel(m_path_probe_timer);
    // the handle no longer names a pending timer
    m_path_probe_timer = 0;
}

void studio::AlborPluginConfigDialogView::browse_launcher() {
    // a browse without a live dialog is stale
    if (m_root == nullptr)
        return;
    // describe the native open panel, owned by the dialog so it presents as its sheet
    albor::OpenFileOptions options;
    options.parent = m_handle;
    options.title = "Select MPI Launcher";
    // open the native picker for a launcher executable
    const std::optional<std::filesystem::path> path = m_app->open_file(options);
    // a cancelled picker leaves the field untouched
    if (!path.has_value())
        return;
    // push the selected path into the field
    const std::string selected = to_utf8(*path);
    m_root->set_launcher_path(selected);
    // a new selection clears the previous validation message
    m_root->set_show_error(false);
    // the slot count and the banner belong to this launcher
    start_capability_probe(std::string(m_root->path()), selected);
}

void studio::AlborPluginConfigDialogView::start_capability_probe(const std::string& xyce_path, const std::string& launcher_path) {
    // a probe started for the path replaces any debounced one
    cancel_path_probe_timer();
    // a dialog without a configured binary has nothing to probe
    if (xyce_path.empty()) {
        // invalidate any round still in flight
        m_probe_runner.cancel();
        // report the missing binary as a failed probe
        apply_panel_state(describe_capabilities(std::nullopt, m_root != nullptr && m_root->parallel_enabled()));
        // clear the launcher readouts the probe would own
        m_probed_xyce_path.clear();
        m_slots_known = false;
        m_available_slots = 0;
        m_launcher_probe_pending = false;
        if (m_root != nullptr) {
            m_root->set_accept_enabled(true);
            m_root->set_launcher_version("");
            m_root->set_slots_hint("");
        }
        return;
    }
    // show the pending state while a probe runs, carrying the current request through
    apply_panel_state(describe_pending_capabilities(m_root != nullptr && m_root->parallel_enabled()));
    // clear the launcher readouts until the round completes
    m_probed_xyce_path = xyce_path;
    m_slots_known = false;
    m_available_slots = 0;
    m_launcher_probe_pending = false;
    if (m_root != nullptr) {
        m_root->set_accept_enabled(true);
        m_root->set_launcher_version("");
        m_root->set_slots_hint("");
    }
    // start the round, which supersedes any round still in flight
    m_probe_runner.start(xyce_path, launcher_path);
}

void studio::AlborPluginConfigDialogView::apply_panel_state(const CapabilityPanelState& state) {
    // a dialog without a facade has nothing to update
    if (m_root == nullptr)
        return;
    // the capability line the dialog displays
    m_root->set_capabilities_text(state.text);
    // a binary that reports MPI support shows the parallel section
    m_root->set_parallel_capable(state.parallel_capable);
    // a serial or unclassifiable binary cannot keep a parallel request
    m_root->set_parallel_enabled(state.parallel_enabled);
}

void studio::AlborPluginConfigDialogView::apply_probe_result(const CapabilityProbeOutcome& outcome) {
    // a newer probe already replaced this one
    if (outcome.generation != m_probe_runner.generation())
        return;
    // the dialog was closed while the probe was in flight
    if (!m_handle.valid() || m_root == nullptr)
        return;
    // a result for a path the field no longer carries is stale
    if (m_probed_xyce_path != std::string(m_root->path()))
        return;
    // report the classification, which also drops a request a serial binary cannot honour
    const CapabilityPanelState state = describe_capabilities(outcome.capabilities, m_root->parallel_enabled());
    // push the classification onto the facade
    apply_panel_state(state);
    // the launcher details follow in a final outcome for a parallel binary
    if (!outcome.launcher_probed) {
        // a parallel binary waits for its slot validation before accepting
        m_launcher_probe_pending = true;
        m_root->set_accept_enabled(false);
        return;
    }
    // the launcher probes settled, so validation is complete
    m_launcher_probe_pending = false;
    m_root->set_accept_enabled(true);
    // remember the slot count for validation and the process default
    m_slots_known = outcome.available_slots.has_value();
    m_available_slots = m_slots_known ? static_cast<int>(*outcome.available_slots) : 0;
    // the launcher banner, empty when the launcher could not identify itself
    m_root->set_launcher_version(outcome.launcher_version.has_value() ? std::string(*outcome.launcher_version) : std::string());
    // the slot hint describes what the launcher reported
    m_root->set_slots_hint(slots_hint_for(outcome.available_slots));
    // the process count follows the launcher slots while the user has not chosen one
    if (state.parallel_capable) {
        // a different current count means the user edited the stepper since the last default
        const bool user_changed = m_process_count_auto && m_last_process_count_default != 0.0f && m_root->process_count() != m_last_process_count_default;
        // a user edited count stops following the probed default
        if (user_changed)
            m_process_count_auto = false;
        // update the untouched default to the newly probed slot count
        if (m_process_count_auto) {
            // the default the launcher reported
            const float next_default = static_cast<float>(default_process_count(outcome.available_slots));
            // remember the programmatic value so a later edit is detectable
            m_last_process_count_default = next_default;
            // apply the default to the stepper
            m_root->set_process_count(next_default);
        }
    }
}

void studio::AlborPluginConfigDialogView::accept() {
    // an accept without a live dialog is stale
    if (m_root == nullptr || m_events == nullptr)
        return;
    // an accept waits for the launcher slot probe to settle
    if (m_launcher_probe_pending)
        return;
    // the raw form values the presenter validates and persists
    PluginConfigDialogForm form;
    form.xyce_path = m_root->path();
    form.parallel_enabled = m_root->parallel_enabled();
    // only a probe that classified the accepted path may keep the parallel request
    form.parallel_capable = m_root->parallel_capable() && !m_probed_xyce_path.empty() && m_probed_xyce_path == form.xyce_path;
    form.launcher_path = m_root->launcher_path();
    form.process_count = static_cast<int>(m_root->process_count());
    form.slots_known = m_slots_known;
    form.available_slots = m_available_slots;
    form.launcher_arguments = m_root->launcher_arguments();
    // hand the form to the presenter, which owns validation
    m_events->on_accept(form);
}

void studio::AlborPluginConfigDialogView::dismiss() {
    // stop any pending debounced path probe
    cancel_path_probe_timer();
    // abandon any probe still in flight before closing
    m_probe_runner.cancel();
    // a dismiss without a presenter is stale
    if (m_events == nullptr)
        return;
    // forward the cancel request to the presenter
    m_events->on_cancel();
}
