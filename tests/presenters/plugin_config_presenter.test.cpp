#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <gtest/gtest.h>

#include "config/plugin_config.h"
#include "core/util.h"
#include "presenters/plugin_config_presenter.h"
#include "views/plugin_config/plugin_config_dialog_view_def.h"

namespace
{
    // the view double records what the presenter asks the surface to do
    class FakeView final : public studio::PluginConfigDialogView
    {
    public:
        void show(const studio::PluginConfigDialogSeed& seed, studio::PluginConfigDialogEvents& new_events) override {
            shown_seed = seed;
            shown_path = seed.xyce_path;
            events = &new_events;
            show_count++;
            // a failed surface reports the close through the same seam the real view uses
            if (fail_show)
                events->on_dialog_closed();
        }

        void close() override { close_count++; }

        void show_error(std::string_view message) override { errors.emplace_back(message); }

        // the values the presenter seeded into the view
        studio::PluginConfigDialogSeed shown_seed;
        std::string shown_path;

        // the presenter that receives the simulated user actions
        studio::PluginConfigDialogEvents* events = nullptr;

        // how many times each surface action ran
        int show_count = 0;
        int close_count = 0;

        // whether the next show fails to create a surface
        bool fail_show = false;

        // every validation message the presenter produced
        std::vector<std::string> errors;
    };

    // point the configuration at a temporary root for one test and restore the previous value afterwards
    class ConfigHome
    {
    public:
        explicit ConfigHome(const std::filesystem::path& config_root) :
            m_test_root(config_root.parent_path()) {
            // start from a clean root, so a previous failed run cannot seed this one
            std::error_code ec;
            std::filesystem::remove_all(m_test_root, ec);
            std::filesystem::create_directories(config_root, ec);
#if defined(_WIN32)
            // windows stores the per user configuration under APPDATA
            if (auto previous = get_environment_variable("APPDATA")) {
                m_previous = *previous;
                m_had_previous = true;
            }
            _putenv_s("APPDATA", config_root.string().c_str());
#else
            // the portable tests use XDG_CONFIG_HOME on every other platform
            const char* previous = std::getenv("XDG_CONFIG_HOME");
            if (previous != nullptr) {
                m_previous = previous;
                m_had_previous = true;
            }
            setenv("XDG_CONFIG_HOME", config_root.string().c_str(), 1);
#endif
        }

        ConfigHome(const ConfigHome&) = delete;

        ConfigHome& operator=(const ConfigHome&) = delete;

        ~ConfigHome() {
#if defined(_WIN32)
            _putenv_s("APPDATA", m_had_previous ? m_previous.c_str() : "");
#else
            if (m_had_previous)
                setenv("XDG_CONFIG_HOME", m_previous.c_str(), 1);
            else
                unsetenv("XDG_CONFIG_HOME");
#endif
            // the test root holds the executable and the configuration file
            std::error_code ec;
            std::filesystem::remove_all(m_test_root, ec);
        }

    private:
        // the root every artifact of the test lives under
        std::filesystem::path m_test_root;

        // the environment value the test replaced
        std::string m_previous;

        // whether there was an environment value to restore
        bool m_had_previous = false;
    };
} // namespace

TEST(StudioPluginConfigPresenterChecks, accept_saves_the_trimmed_path_and_closes) {
    // arrange: a temporary config root and a regular executable file
    const std::filesystem::path test_root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "accept-saves";
    ConfigHome config_home(test_root / "config");
    const std::filesystem::path executable = test_root / "Xyce";
    {
        std::ofstream file(executable);
        file << "#!/bin/sh\n";
    }
#if !defined(_WIN32)
    std::error_code permissions_error;
    std::filesystem::permissions(executable, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write | std::filesystem::perms::owner_exec, std::filesystem::perm_options::replace, permissions_error);
#endif
    FakeView view;
    studio::PluginConfigPresenter presenter;
    bool saved = false;
    PluginConfig saved_config;
    // act: open the dialog with an empty path
    presenter.show(view, PluginConfig(""), [&saved, &saved_config](const PluginConfig& config) {
        saved = true;
        saved_config = config;
    });
    // assert: the view received the current path and no action ran yet
    ASSERT_EQ(view.show_count, 1);
    ASSERT_NE(view.events, nullptr);
    EXPECT_EQ(view.shown_path, "");
    EXPECT_EQ(view.close_count, 0);
    // act: the field carries surrounding whitespace
    studio::PluginConfigDialogForm form;
    form.xyce_path = "  " + executable.string() + "  \n";
    view.events->on_accept(form);
    // assert: the trimmed path is saved, the callback runs and the view closes
    EXPECT_EQ(view.close_count, 1);
    EXPECT_TRUE(saved);
    EXPECT_EQ(saved_config.xyce_executable_path(), executable.string());
    EXPECT_TRUE(view.errors.empty());
    EXPECT_TRUE(std::filesystem::is_regular_file(test_root / "config" / "xyce-studio" / "config.json"));
    EXPECT_EQ(PluginConfig::load().xyce_executable_path(), executable.string());
}

TEST(StudioPluginConfigPresenterChecks, show_is_ignored_while_the_dialog_is_open) {
    // arrange: two open requests and two callbacks
    FakeView view;
    studio::PluginConfigPresenter presenter;
    int first_calls = 0;
    int second_calls = 0;
    // act: the second request arrives while the first dialog is still open
    presenter.show(view, PluginConfig("/first"), [&first_calls](const PluginConfig&) { first_calls++; });
    presenter.show(view, PluginConfig("/second"), [&second_calls](const PluginConfig&) { second_calls++; });
    // assert: only the first request reached the view and kept its callback
    EXPECT_EQ(view.show_count, 1);
    EXPECT_EQ(view.shown_path, "/first");
    ASSERT_NE(view.events, nullptr);
    // act: cancel the open dialog
    view.events->on_cancel();
    // assert: the dialog closed and the ignored callback never ran
    EXPECT_EQ(view.close_count, 1);
    EXPECT_EQ(first_calls, 0);
    EXPECT_EQ(second_calls, 0);
}

TEST(StudioPluginConfigPresenterChecks, empty_path_shows_required_error) {
    // arrange: an open dialog with no callback
    FakeView view;
    studio::PluginConfigPresenter presenter;
    presenter.show(view, PluginConfig(""), {});
    ASSERT_NE(view.events, nullptr);
    // act: the field only carries whitespace
    studio::PluginConfigDialogForm form;
    form.xyce_path = " \t\r\n ";
    view.events->on_accept(form);
    // assert: the presenter reports the required message and keeps the dialog open
    ASSERT_EQ(view.errors.size(), 1);
    EXPECT_EQ(view.errors[0], "Xyce executable path is required");
    EXPECT_EQ(view.close_count, 0);
}

TEST(StudioPluginConfigPresenterChecks, non_executable_path_shows_invalid_error) {
    // arrange: a path that is guaranteed not to exist
    const std::filesystem::path missing = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "missing-xyce" / "Xyce";
    std::error_code ec;
    std::filesystem::remove_all(missing.parent_path(), ec);
    FakeView view;
    studio::PluginConfigPresenter presenter;
    presenter.show(view, PluginConfig(""), {});
    ASSERT_NE(view.events, nullptr);
    // act: accept a path that is not an executable file
    studio::PluginConfigDialogForm form;
    form.xyce_path = missing.string();
    view.events->on_accept(form);
    // assert: the presenter reports the invalid message and keeps the dialog open
    ASSERT_EQ(view.errors.size(), 1);
    EXPECT_EQ(view.errors[0], "Selected path is not an executable file");
    EXPECT_EQ(view.close_count, 0);
}

TEST(StudioPluginConfigPresenterChecks, cancel_closes_without_saving) {
    // arrange: a temporary config root and an open dialog
    const std::filesystem::path test_root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "cancel";
    ConfigHome config_home(test_root / "config");
    FakeView view;
    studio::PluginConfigPresenter presenter;
    int saved_calls = 0;
    presenter.show(view, PluginConfig("/configured/path"), [&saved_calls](const PluginConfig&) { saved_calls++; });
    ASSERT_NE(view.events, nullptr);
    // act: cancel the dialog
    view.events->on_cancel();
    // assert: the view closed, no callback ran and no configuration file was written
    EXPECT_EQ(view.close_count, 1);
    EXPECT_EQ(saved_calls, 0);
    EXPECT_FALSE(std::filesystem::exists(test_root / "config" / "xyce-studio" / "config.json"));
}

TEST(StudioPluginConfigPresenterChecks, stale_accept_cancel_and_close_are_ignored) {
    // arrange: a presenter with no open dialog
    FakeView view;
    studio::PluginConfigPresenter presenter;
    // act: deliver every stale notification a late window may raise
    presenter.on_dialog_closed();
    studio::PluginConfigDialogForm form;
    form.xyce_path = "anything";
    presenter.on_accept(form);
    presenter.on_cancel();
    // assert: no surface action ran and no validation message was produced
    EXPECT_EQ(view.show_count, 0);
    EXPECT_EQ(view.close_count, 0);
    EXPECT_TRUE(view.errors.empty());
}

TEST(StudioPluginConfigPresenterChecks, dialog_closed_allows_a_new_show) {
    // arrange: an open dialog with a callback
    FakeView view;
    studio::PluginConfigPresenter presenter;
    int first_calls = 0;
    int second_calls = 0;
    presenter.show(view, PluginConfig("/first"), [&first_calls](const PluginConfig&) { first_calls++; });
    ASSERT_NE(view.events, nullptr);
    // act: the window disappears without accept or cancel
    view.events->on_dialog_closed();
    // act: a new dialog opens with a new callback
    presenter.show(view, PluginConfig("/second"), [&second_calls](const PluginConfig&) { second_calls++; });
    // assert: the second request reached the view and replaced the seeded path
    EXPECT_EQ(view.show_count, 2);
    EXPECT_EQ(view.shown_path, "/second");
    ASSERT_NE(view.events, nullptr);
    // act: cancel the second dialog
    view.events->on_cancel();
    // assert: only the second dialog closed and neither callback ran
    EXPECT_EQ(view.close_count, 1);
    EXPECT_EQ(first_calls, 0);
    EXPECT_EQ(second_calls, 0);
}

TEST(StudioPluginConfigPresenterChecks, accept_without_callback_still_closes) {
    // arrange: a temporary config root and an executable
    const std::filesystem::path test_root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "accept-without-callback";
    ConfigHome config_home(test_root / "config");
    const std::filesystem::path executable = test_root / "Xyce";
    {
        std::ofstream file(executable);
        file << "#!/bin/sh\n";
    }
#if !defined(_WIN32)
    std::error_code permissions_error;
    std::filesystem::permissions(executable, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write | std::filesystem::perms::owner_exec, std::filesystem::perm_options::replace, permissions_error);
#endif
    FakeView view;
    studio::PluginConfigPresenter presenter;
    // act: open without a result callback and accept a valid path
    presenter.show(view, PluginConfig(""), {});
    ASSERT_NE(view.events, nullptr);
    studio::PluginConfigDialogForm form;
    form.xyce_path = executable.string();
    view.events->on_accept(form);
    // assert: the dialog still saves and closes even when nobody listens for the result
    EXPECT_EQ(view.close_count, 1);
    EXPECT_TRUE(view.errors.empty());
    EXPECT_TRUE(std::filesystem::exists(test_root / "config" / "xyce-studio" / "config.json"));
}

TEST(StudioPluginConfigPresenterChecks, failed_show_resets_the_presenter) {
    // arrange: a view whose surface creation fails and reports the close synchronously
    FakeView view;
    view.fail_show = true;
    studio::PluginConfigPresenter presenter;
    // act: the failed show reports the close from inside show
    presenter.show(view, PluginConfig("/path"), {});
    ASSERT_EQ(view.show_count, 1);
    ASSERT_NE(view.events, nullptr);
    // act: a late accept is stale because the presenter already reset
    studio::PluginConfigDialogForm stale_form;
    stale_form.xyce_path = "anything";
    view.events->on_accept(stale_form);
    // assert: no surface action ran for the stale accept
    EXPECT_EQ(view.close_count, 0);
    EXPECT_TRUE(view.errors.empty());
    // act: the next show is allowed after the failed one
    view.fail_show = false;
    presenter.show(view, PluginConfig("/second"), {});
    // assert: the second surface opened with the new path
    EXPECT_EQ(view.show_count, 2);
    EXPECT_EQ(view.shown_path, "/second");
    ASSERT_NE(view.events, nullptr);
    // act: close the second surface
    view.events->on_cancel();
    // assert: the second surface closed
    EXPECT_EQ(view.close_count, 1);
}

TEST(StudioPluginConfigPresenterChecks, show_seeds_the_parallel_configuration) {
    // arrange
    FakeView view;
    studio::PluginConfigPresenter presenter;
    PluginConfig current("/usr/bin/env");
    current.set_parallel_enabled(true);
    current.set_mpi_launcher_path("/usr/bin/mpirun");
    current.set_process_count(6);
    current.set_mpi_launcher_arguments("--oversubscribe");
    // act
    presenter.show(view, current, {});
    // assert
    EXPECT_EQ(view.shown_seed.xyce_path, "/usr/bin/env");
    EXPECT_TRUE(view.shown_seed.parallel_enabled);
    EXPECT_EQ(view.shown_seed.launcher_path, "/usr/bin/mpirun");
    EXPECT_EQ(view.shown_seed.process_count, 6);
    EXPECT_EQ(view.shown_seed.launcher_arguments, "--oversubscribe");
}

TEST(StudioPluginConfigPresenterChecks, accept_saves_the_parallel_configuration) {
    // arrange
    const std::filesystem::path test_root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "accept-parallel";
    ConfigHome config_home(test_root / "config");
    const std::string self = testing::internal::GetArgvs()[0];
    FakeView view;
    studio::PluginConfigPresenter presenter;
    PluginConfig saved_config;
    presenter.show(view, PluginConfig(""), [&saved_config](const PluginConfig& config) { saved_config = config; });
    studio::PluginConfigDialogForm form;
    form.xyce_path = self;
    form.parallel_enabled = true;
    form.parallel_capable = true;
    form.launcher_path = self;
    form.process_count = 4;
    form.slots_known = true;
    form.available_slots = 6;
    form.launcher_arguments = " --oversubscribe ";
    // act
    view.events->on_accept(form);
    // assert
    EXPECT_EQ(view.close_count, 1);
    EXPECT_TRUE(view.errors.empty());
    EXPECT_TRUE(saved_config.parallel_enabled());
    EXPECT_EQ(saved_config.mpi_launcher_path(), self);
    EXPECT_EQ(saved_config.process_count(), 4u);
    EXPECT_EQ(saved_config.mpi_launcher_arguments(), "--oversubscribe");
    const PluginConfig loaded = PluginConfig::load();
    EXPECT_TRUE(loaded.parallel_enabled());
    EXPECT_EQ(loaded.mpi_launcher_path(), self);
    EXPECT_EQ(loaded.process_count(), 4u);
    EXPECT_EQ(loaded.mpi_launcher_arguments(), "--oversubscribe");
}

TEST(StudioPluginConfigPresenterChecks, accept_drops_the_parallel_flag_for_a_serial_binary) {
    // arrange
    const std::filesystem::path test_root = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "accept-serial-drop";
    ConfigHome config_home(test_root / "config");
    const std::string self = testing::internal::GetArgvs()[0];
    FakeView view;
    studio::PluginConfigPresenter presenter;
    PluginConfig saved_config;
    presenter.show(view, PluginConfig(""), [&saved_config](const PluginConfig& config) { saved_config = config; });
    studio::PluginConfigDialogForm form;
    form.xyce_path = self;
    form.parallel_enabled = true;
    form.parallel_capable = false;
    form.launcher_path = self;
    form.process_count = 4;
    // act
    view.events->on_accept(form);
    // assert
    EXPECT_EQ(view.close_count, 1);
    EXPECT_FALSE(saved_config.parallel_enabled());
}

TEST(StudioPluginConfigPresenterChecks, accept_parallel_without_a_launcher_shows_an_error) {
    // arrange
    const std::string self = testing::internal::GetArgvs()[0];
    FakeView view;
    studio::PluginConfigPresenter presenter;
    presenter.show(view, PluginConfig(""), {});
    studio::PluginConfigDialogForm form;
    form.xyce_path = self;
    form.parallel_enabled = true;
    form.parallel_capable = true;
    form.launcher_path = "   ";
    form.process_count = 4;
    // act
    view.events->on_accept(form);
    // assert
    ASSERT_EQ(view.errors.size(), 1);
    EXPECT_EQ(view.errors[0], "MPI launcher path is required for a parallel run");
    EXPECT_EQ(view.close_count, 0);
}

TEST(StudioPluginConfigPresenterChecks, accept_parallel_with_an_invalid_launcher_shows_an_error) {
    // arrange
    const std::string self = testing::internal::GetArgvs()[0];
    FakeView view;
    studio::PluginConfigPresenter presenter;
    presenter.show(view, PluginConfig(""), {});
    studio::PluginConfigDialogForm form;
    form.xyce_path = self;
    form.parallel_enabled = true;
    form.parallel_capable = true;
    form.launcher_path = "/nonexistent/path/to/mpirun";
    form.process_count = 4;
    // act
    view.events->on_accept(form);
    // assert
    ASSERT_EQ(view.errors.size(), 1);
    EXPECT_EQ(view.errors[0], "Selected MPI launcher is not an executable file");
    EXPECT_EQ(view.close_count, 0);
}

TEST(StudioPluginConfigPresenterChecks, accept_parallel_with_too_few_slots_shows_an_error) {
    // arrange
    const std::string self = testing::internal::GetArgvs()[0];
    FakeView view;
    studio::PluginConfigPresenter presenter;
    presenter.show(view, PluginConfig(""), {});
    studio::PluginConfigDialogForm form;
    form.xyce_path = self;
    form.parallel_enabled = true;
    form.parallel_capable = true;
    form.launcher_path = self;
    form.process_count = 2;
    form.slots_known = true;
    form.available_slots = 1;
    // act
    view.events->on_accept(form);
    // assert
    ASSERT_EQ(view.errors.size(), 1);
    EXPECT_EQ(view.errors[0], "The MPI launcher reports fewer than two slots, so a parallel run cannot start");
    EXPECT_EQ(view.close_count, 0);
}

TEST(StudioPluginConfigPresenterChecks, accept_parallel_with_a_single_process_shows_an_error) {
    // arrange
    const std::string self = testing::internal::GetArgvs()[0];
    FakeView view;
    studio::PluginConfigPresenter presenter;
    presenter.show(view, PluginConfig(""), {});
    studio::PluginConfigDialogForm form;
    form.xyce_path = self;
    form.parallel_enabled = true;
    form.parallel_capable = true;
    form.launcher_path = self;
    form.process_count = 1;
    // act
    view.events->on_accept(form);
    // assert
    ASSERT_EQ(view.errors.size(), 1);
    EXPECT_EQ(view.errors[0], "Process count must be at least 2");
    EXPECT_EQ(view.close_count, 0);
}
