#include "presenters/plugin_config_presenter.h"

#include <string>
#include <utility>

#include "config/parallel_configuration.h"
#include "config/xyce_capabilities.h"

namespace
{
    // validation feedback strings
    constexpr const char* REQUIRED_ERROR = "Xyce executable path is required";
    constexpr const char* INVALID_ERROR = "Selected path is not an executable file";
    constexpr const char* LAUNCHER_REQUIRED_ERROR = "MPI launcher path is required for a parallel run";
    constexpr const char* LAUNCHER_INVALID_ERROR = "Selected MPI launcher is not an executable file";
    constexpr const char* PROCESS_COUNT_ERROR = "Process count must be at least 2";
    constexpr const char* LAUNCHER_TOO_FEW_SLOTS_ERROR = "The MPI launcher reports fewer than two slots, so a parallel run cannot start";

    // hand out the message one form rejection reports to the user
    const char* rejection_message(const ParallelFormRejection rejection) {
        // map every rejection to its user-facing message
        switch (rejection) {
        case ParallelFormRejection::XyceMissing:
            return REQUIRED_ERROR;
        case ParallelFormRejection::XyceInvalid:
            return INVALID_ERROR;
        case ParallelFormRejection::LauncherMissing:
            return LAUNCHER_REQUIRED_ERROR;
        case ParallelFormRejection::LauncherInvalid:
            return LAUNCHER_INVALID_ERROR;
        case ParallelFormRejection::ProcessCountTooLow:
            return PROCESS_COUNT_ERROR;
        case ParallelFormRejection::LauncherTooFewSlots:
            return LAUNCHER_TOO_FEW_SLOTS_ERROR;
        case ParallelFormRejection::None:
            return nullptr;
        }
        return nullptr;
    }
} // namespace

void studio::PluginConfigPresenter::show(PluginConfigDialogView& view, const PluginConfig& current, SavedHandler on_saved) {
    // a second open request while the dialog is up is ignored
    if (m_view != nullptr)
        return;
    // remember the surface and the result destination for the dialog lifetime
    m_view = &view;
    m_on_saved = std::move(on_saved);
    // seed the dialog from the current configuration
    PluginConfigDialogSeed seed;
    seed.xyce_path = current.xyce_executable_path();
    seed.parallel_enabled = current.parallel_enabled();
    seed.launcher_path = current.mpi_launcher_path().empty() ? discover_mpi_launcher() : current.mpi_launcher_path();
    seed.process_count = static_cast<int>(current.process_count());
    seed.launcher_arguments = current.mpi_launcher_arguments();
    // open the dialog with the seeded values
    view.show(seed, *this);
}

void studio::PluginConfigPresenter::on_accept(const PluginConfigDialogForm& form) {
    // an accept without an open dialog is stale
    if (m_view == nullptr)
        return;
    // the configuration the submitted form describes
    PluginConfig candidate;
    // validate the form and build the configuration it asks for
    const ParallelFormRejection rejection = build_form_config(form.xyce_path, form.parallel_enabled, form.parallel_capable, form.launcher_path, form.process_count, form.slots_known, form.available_slots, form.launcher_arguments, candidate);
    // reject a form that does not describe a usable configuration
    if (rejection != ParallelFormRejection::None) {
        // show the message the rejection names
        m_view->show_error(rejection_message(rejection));
        return;
    }
    // persist the validated configuration before delivering it
    candidate.save();
    // take the view and the callback out before closing, so the closed notification is a no-op
    PluginConfigDialogView* view = m_view;
    SavedHandler on_saved = std::move(m_on_saved);
    m_view = nullptr;
    m_on_saved = nullptr;
    // close the dialog before the shell observes the new configuration
    view->close();
    // deliver the accepted configuration to the shell
    if (on_saved)
        on_saved(candidate);
}

void studio::PluginConfigPresenter::on_cancel() {
    // a cancel without an open dialog is stale
    if (m_view == nullptr)
        return;
    // take the view out before closing, so the closed notification is a no-op
    PluginConfigDialogView* view = m_view;
    m_view = nullptr;
    m_on_saved = nullptr;
    // close the dialog without persisting anything
    view->close();
}

void studio::PluginConfigPresenter::on_dialog_closed() {
    // the window is gone, so the next show is free to open a new one
    m_view = nullptr;
    m_on_saved = nullptr;
}
