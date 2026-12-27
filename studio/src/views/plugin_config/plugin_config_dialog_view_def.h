#pragma once

#include <string>
#include <string_view>

namespace studio
{
    // the values the presenter seeds the configuration dialog with
    struct PluginConfigDialogSeed
    {
        // the Xyce executable path to show
        std::string xyce_path;
        // whether a parallel run was requested
        bool parallel_enabled = false;
        // the MPI launcher path to show
        std::string launcher_path;
        // the stored process count, one when no choice was persisted
        int process_count = 1;
        // the stored additional launcher arguments
        std::string launcher_arguments;
    };

    // the raw form the dialog submits for validation and persistence
    struct PluginConfigDialogForm
    {
        // the Xyce executable path the user accepted
        std::string xyce_path;
        // whether the user asked for a parallel run
        bool parallel_enabled = false;
        // whether the probed Xyce build reports MPI support
        bool parallel_capable = false;
        // the MPI launcher path the user accepted
        std::string launcher_path;
        // the process count the user accepted
        int process_count = 1;
        // whether the launcher reported a slot count
        bool slots_known = false;
        // the slot count the launcher reported, valid when slots_known holds
        int available_slots = 0;
        // the additional launcher arguments the user accepted
        std::string launcher_arguments;
    };

    // the outcomes a plugin configuration dialog reports to its presenter
    class PluginConfigDialogEvents
    {
    public:
        virtual ~PluginConfigDialogEvents() = default;

        // the user accepted the dialog with its current form
        virtual void on_accept(const PluginConfigDialogForm& form) = 0;

        // the user cancelled the dialog
        virtual void on_cancel() = 0;

        // the dialog window is gone, whether accepted, cancelled or dismissed natively
        virtual void on_dialog_closed() = 0;
    };

    // the surface the plugin configuration presenter drives, abstracted from the window toolkit
    class PluginConfigDialogView
    {
    public:
        virtual ~PluginConfigDialogView() = default;

        // open the dialog seeded with the current configuration; the events object outlives the dialog
        virtual void show(const PluginConfigDialogSeed& seed, PluginConfigDialogEvents& events) = 0;

        // close the dialog window
        virtual void close() = 0;

        // show a validation message inside the dialog
        virtual void show_error(std::string_view message) = 0;
    };
} // namespace studio
