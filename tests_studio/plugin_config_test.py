import json
import os
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

from albor_automation import TestSession, expect, launch


class PluginConfigDialogChecks(unittest.TestCase):
    # the dialog shows the configured path on open, persists an accepted value
    # across launches, and reports validation errors without persisting them

    def test_dialog_shows_configured_path_on_open(self) -> None:
        # arrange: launch the application in a session scoped to this test
        with TestSession(launch(args=["--xyce", sys.executable]), self.id()) as app:
            # step 1: open the plugin configuration dialog from the toolbar
            app.get_by_id("main_plugin_settings").click()
            # arrange: locate the xyce path text box inside the dialog
            field = app.get_by_id("plugin_config_path")
            field.wait_for_exists()
            # assert: the value shown matches the configured path
            expect(field).to_have_value(sys.executable)

    def test_accepted_path_persists_across_launches(self) -> None:
        # arrange: an isolated configuration root both launches share
        with tempfile.TemporaryDirectory() as config_root:
            # step 1: open the dialog and accept a new path in the first session
            with TestSession(launch(env={"XDG_CONFIG_HOME": config_root}), self.id()) as app:
                app.get_by_id("main_plugin_settings").click()
                field = app.get_by_id("plugin_config_path")
                field.wait_for_exists()
                field.fill(sys.executable)
                app.get_by_id("plugin_config_ok").click()
                # assert: the dialog closes after the acceptance
                field.wait_for_gone()
            # step 2: relaunch with the same configuration root in a second session
            with TestSession(launch(env={"XDG_CONFIG_HOME": config_root}), self.id()) as app:
                app.get_by_id("main_plugin_settings").click()
                field = app.get_by_id("plugin_config_path")
                field.wait_for_exists()
                # assert: the path persisted across the relaunch
                expect(field).to_have_value(sys.executable)

    def test_invalid_path_reports_error_and_dialog_stays_open(self) -> None:
        # arrange: launch the application in a session scoped to this test
        with TestSession(launch(args=["--xyce", sys.executable]), self.id()) as app:
            # step 1: open the dialog and type a path that does not exist
            app.get_by_id("main_plugin_settings").click()
            field = app.get_by_id("plugin_config_path")
            field.wait_for_exists()
            field.fill("/nonexistent/xyce")
            # step 2: accept the dialog, which the validation must refuse
            app.get_by_id("plugin_config_ok").click()
            # assert: the error label appears and states the problem
            error = app.get_by_id("plugin_config_error")
            error.wait_for_exists()
            expect(error).to_have_name("Selected path is not an executable file")
            # assert: the dialog stays open, so the value can be corrected
            self.assertTrue(app.get_by_id("plugin_config_ok").exists())

    def test_dialog_opens_with_the_path_field_focused(self) -> None:
        # arrange: launch the application in a session scoped to this test
        with TestSession(launch(args=["--xyce", sys.executable]), self.id()) as app:
            # step 1: open the plugin configuration dialog from the toolbar
            app.get_by_id("main_plugin_settings").click()
            # assert: the caption names the value the field edits
            caption = app.get_by_id("plugin_config_caption")
            caption.wait_for_exists()
            expect(caption).to_have_name("Xyce path:")
            # assert: the passive caption stays out of the focus order, so the
            # field is the first control and typing goes straight into it
            field = app.get_by_id("plugin_config_path")
            field.wait_for_exists()
            expect(field).to_have_state("focused")

    def test_cancel_discards_the_rejected_value(self) -> None:
        # arrange: launch and open the dialog with a valid configured path
        with TestSession(launch(args=["--xyce", sys.executable]), self.id()) as app:
            app.get_by_id("main_plugin_settings").click()
            field = app.get_by_id("plugin_config_path")
            field.wait_for_exists()
            # step 1: type an invalid path and let the validation refuse it
            field.fill("/nonexistent/xyce")
            app.get_by_id("plugin_config_ok").click()
            app.get_by_id("plugin_config_error").wait_for_exists()
            # step 2: cancel, which dismisses the dialog without persisting
            app.get_by_id("plugin_config_cancel").click()
            field.wait_for_gone()
            # step 3: reopen and check the field reverted to the configured path
            app.get_by_id("main_plugin_settings").click()
            field = app.get_by_id("plugin_config_path")
            field.wait_for_exists()
            expect(field).to_have_value(sys.executable)
            expect(app.get_by_id("plugin_config_error")).not_().to_exist()

    def test_parallel_capable_binary_shows_the_parallel_section(self) -> None:
        # arrange: a fake parallel-capable Xyce with a launcher reporting six slots
        with tempfile.TemporaryDirectory() as config_root:
            config_dir = Path(config_root) / "xyce-studio"
            config_dir.mkdir(parents=True)
            fake = os.environ["ALBOR_FAKE_XYCE"]
            (config_dir / "config.json").write_text(json.dumps({"xyce_executable_path": fake, "parallel_enabled": False, "mpi_launcher_path": fake, "process_count": 1, "mpi_launcher_arguments": ""}))
            env = {"XDG_CONFIG_HOME": config_root, "XYCE_FAKE_CAPABILITIES": "parallel", "XYCE_FAKE_SLOTS": "6"}
            with TestSession(launch(env=env), self.id()) as app:
                # step 1: open the configuration dialog
                app.get_by_id("main_plugin_settings").click()
                # assert: the capability line reports the parallel build and the toggle appears
                capabilities = app.get_by_id("plugin_config_capabilities")
                capabilities.wait_for_exists()
                expect(capabilities).to_have_name("Parallel with MPI")
                toggle = app.get_by_id("plugin_config_parallel_enabled")
                toggle.wait_for_exists()
                self.assertEqual(app.client().value("plugin_config_parallel_enabled"), "no")
                # step 2: enable parallel runs, which reveals the launcher rows
                toggle.click("toggle")
                app.get_by_id("plugin_config_launcher_path").wait_for_exists()
                expect(app.get_by_id("plugin_config_launcher_path")).to_have_value(fake)
                expect(app.get_by_id("plugin_config_process_count")).to_have_value("6")
                expect(app.get_by_id("plugin_config_slots_hint")).to_have_name("The MPI launcher reports 6 slots on this machine")

    def test_serial_binary_hides_the_parallel_section_and_clears_the_flag(self) -> None:
        # arrange: a persisted parallel configuration pointed at a serial-capable binary
        with tempfile.TemporaryDirectory() as config_root:
            config_dir = Path(config_root) / "xyce-studio"
            config_dir.mkdir(parents=True)
            fake = os.environ["ALBOR_FAKE_XYCE"]
            config_file = config_dir / "config.json"
            config_file.write_text(json.dumps({"xyce_executable_path": fake, "parallel_enabled": True, "mpi_launcher_path": fake, "process_count": 4, "mpi_launcher_arguments": ""}))
            env = {"XDG_CONFIG_HOME": config_root, "XYCE_FAKE_CAPABILITIES": "serial"}
            with TestSession(launch(env=env), self.id()) as app:
                # step 1: open the configuration dialog over the serial binary
                app.get_by_id("main_plugin_settings").click()
                # assert: the status explains the serial build and the parallel rows are hidden
                capabilities = app.get_by_id("plugin_config_capabilities")
                capabilities.wait_for_exists()
                expect(capabilities).to_have_name("Serial build — parallel execution unavailable")
                self.assertFalse(app.get_by_id("plugin_config_parallel_enabled").exists())
                # step 2: accept the dialog, which persists the cleared parallel flag
                app.get_by_id("plugin_config_ok").click()
                capabilities.wait_for_gone()
                app.wait_for_condition(lambda: json.loads(config_file.read_text()).get("parallel_enabled") is False, timeout=5.0, message="expected the serial binary to clear the parallel flag")

    def test_probe_failure_reports_the_status_and_hides_the_parallel_section(self) -> None:
        # arrange: a fake binary whose capability probe fails
        with tempfile.TemporaryDirectory() as config_root:
            config_dir = Path(config_root) / "xyce-studio"
            config_dir.mkdir(parents=True)
            fake = os.environ["ALBOR_FAKE_XYCE"]
            (config_dir / "config.json").write_text(json.dumps({"xyce_executable_path": fake}))
            env = {"XDG_CONFIG_HOME": config_root, "XYCE_FAKE_CAPABILITIES": "fail"}
            with TestSession(launch(env=env), self.id()) as app:
                # step 1: open the configuration dialog
                app.get_by_id("main_plugin_settings").click()
                # assert: the probe failure is named and no parallel rows are offered
                capabilities = app.get_by_id("plugin_config_capabilities")
                capabilities.wait_for_exists()
                expect(capabilities).to_have_name("Capability probe failed")
                self.assertFalse(app.get_by_id("plugin_config_parallel_enabled").exists())

    def test_process_count_defaults_to_the_launcher_slots_and_persists(self) -> None:
        # arrange: a configuration pointing at a parallel fake binary and launcher
        with tempfile.TemporaryDirectory() as config_root:
            config_dir = Path(config_root) / "xyce-studio"
            config_dir.mkdir(parents=True)
            fake = os.environ["ALBOR_FAKE_XYCE"]
            config_file = config_dir / "config.json"
            config_file.write_text(json.dumps({"xyce_executable_path": fake, "parallel_enabled": False, "mpi_launcher_path": fake, "process_count": 1, "mpi_launcher_arguments": ""}))
            env = {"XDG_CONFIG_HOME": config_root, "XYCE_FAKE_CAPABILITIES": "parallel", "XYCE_FAKE_SLOTS": "6"}
            with TestSession(launch(env=env), self.id()) as app:
                # step 1: open the dialog, enable parallel runs and raise the process count
                app.get_by_id("main_plugin_settings").click()
                app.get_by_id("plugin_config_capabilities").wait_for_exists()
                toggle = app.get_by_id("plugin_config_parallel_enabled")
                toggle.wait_for_exists()
                toggle.click("toggle")
                stepper = app.get_by_id("plugin_config_process_count")
                stepper.wait_for_exists()
                expect(stepper).to_have_value("6")
                stepper.click("increment")
                expect(stepper).to_have_value("7")
                app.get_by_id("plugin_config_launcher_arguments").fill("--oversubscribe")
                # step 2: accept the dialog and check the saved configuration
                app.get_by_id("plugin_config_ok").click()
                stepper.wait_for_gone()
                app.wait_for_condition(lambda: json.loads(config_file.read_text()).get("process_count") == 7, timeout=5.0, message="expected the accepted process count on disk")
                saved = json.loads(config_file.read_text())
                self.assertTrue(saved["parallel_enabled"])
                self.assertEqual(saved["process_count"], 7)
                self.assertEqual(saved["mpi_launcher_arguments"], "--oversubscribe")
            # step 3: relaunch with the same configuration root
            with TestSession(launch(env=env), self.id()) as app:
                app.get_by_id("main_plugin_settings").click()
                app.get_by_id("plugin_config_capabilities").wait_for_exists()
                toggle = app.get_by_id("plugin_config_parallel_enabled")
                toggle.wait_for_exists()
                app.wait_for_condition(lambda: app.client().value("plugin_config_parallel_enabled") == "yes", timeout=5.0, message="expected the persisted parallel toggle to be checked")
                # assert: the process count and extra arguments persisted across launches
                expect(app.get_by_id("plugin_config_process_count")).to_have_value("7")
                expect(app.get_by_id("plugin_config_launcher_arguments")).to_have_value("--oversubscribe")

    def test_parallel_run_with_an_invalid_launcher_reports_an_error(self) -> None:
        # arrange: a persisted parallel configuration with a missing launcher
        with tempfile.TemporaryDirectory() as config_root:
            config_dir = Path(config_root) / "xyce-studio"
            config_dir.mkdir(parents=True)
            fake = os.environ["ALBOR_FAKE_XYCE"]
            (config_dir / "config.json").write_text(json.dumps({"xyce_executable_path": fake, "parallel_enabled": True, "mpi_launcher_path": "/nonexistent/path/to/mpirun", "process_count": 4, "mpi_launcher_arguments": ""}))
            env = {"XDG_CONFIG_HOME": config_root, "XYCE_FAKE_CAPABILITIES": "parallel"}
            with TestSession(launch(env=env), self.id()) as app:
                # step 1: open the dialog and accept the invalid launcher
                app.get_by_id("main_plugin_settings").click()
                app.get_by_id("plugin_config_capabilities").wait_for_exists()
                toggle = app.get_by_id("plugin_config_parallel_enabled")
                toggle.wait_for_exists()
                app.wait_for_condition(lambda: app.client().value("plugin_config_parallel_enabled") == "yes", timeout=5.0, message="expected the persisted parallel toggle to be checked")
                app.get_by_id("plugin_config_ok").click()
                # assert: the validation message appears and the dialog stays open
                error = app.get_by_id("plugin_config_error")
                error.wait_for_exists()
                expect(error).to_have_name("Selected MPI launcher is not an executable file")
                self.assertTrue(app.get_by_id("plugin_config_ok").exists())

    def test_probe_shows_the_detecting_state_before_the_result(self) -> None:
        # arrange: a fake binary that delays its capability answer
        with tempfile.TemporaryDirectory() as config_root:
            config_dir = Path(config_root) / "xyce-studio"
            config_dir.mkdir(parents=True)
            fake = os.environ["ALBOR_FAKE_XYCE"]
            (config_dir / "config.json").write_text(json.dumps({"xyce_executable_path": fake, "mpi_launcher_path": fake}))
            env = {"XDG_CONFIG_HOME": config_root, "XYCE_FAKE_CAPABILITIES": "parallel", "XYCE_FAKE_SLOTS": "4", "XYCE_FAKE_PROBE_SLEEP_MS": "800"}
            with TestSession(launch(env=env), self.id()) as app:
                # step 1: open the dialog while the probe is delayed
                app.get_by_id("main_plugin_settings").click()
                # assert: the pending line is shown first and the result follows asynchronously
                capabilities = app.get_by_id("plugin_config_capabilities")
                capabilities.wait_for_exists()
                expect(capabilities).to_have_name("Detecting…")
                expect(capabilities).to_have_name("Parallel with MPI", timeout=5.0)

    def test_parallel_run_launches_through_the_configured_launcher(self) -> None:
        # arrange: a persisted parallel configuration that runs through the fake launcher
        with tempfile.TemporaryDirectory() as config_root:
            config_dir = Path(config_root) / "xyce-studio"
            config_dir.mkdir(parents=True)
            fake = os.environ["ALBOR_FAKE_XYCE"]
            (config_dir / "config.json").write_text(json.dumps({"xyce_executable_path": fake, "parallel_enabled": True, "mpi_launcher_path": fake, "process_count": 4, "mpi_launcher_arguments": "--oversubscribe"}))
            netlist = Path(config_root) / "tran.cir"
            netlist.write_text("* run\n.tran 1m 10m\n.END\n")
            env = {"XDG_CONFIG_HOME": config_root, "XYCE_FAKE_CAPABILITIES": "parallel", "XYCE_FAKE_SLOTS": "6", "XYCE_FAKE_ECHO_ARGS": "1", "XYCE_FAKE_STDOUT": "Netlist warning: parallel launcher ran|Simulation completed."}
            with TestSession(launch(args=["--netlist", str(netlist)], env=env), self.id()) as app:
                # step 1: run the simulation with the persisted parallel configuration
                app.get_by_id("main_run").click()
                log = app.get_by_id("output_log")
                log.wait_for_exists()
                # assert: the launcher received the extra arguments, process count and binary
                app.wait_for_condition(lambda: "arg:-np" in log.value() and "arg:4" in log.value() and "arg:--oversubscribe" in log.value(), timeout=10.0, message="expected the command to pass through the MPI launcher")
                expect(app.get_by_id("main_status")).to_have_name("Simulation finished")

    def test_editing_the_path_to_a_serial_binary_hides_parallel_and_clears_the_flag(self) -> None:
        # arrange: two fake binaries whose names select the parallel and serial capability answers
        with tempfile.TemporaryDirectory() as config_root:
            config_dir = Path(config_root) / "xyce-studio"
            config_dir.mkdir(parents=True)
            source = Path(os.environ["ALBOR_FAKE_XYCE"])
            parallel = Path(config_root) / f"fake-xyce-parallel{source.suffix}"
            serial = Path(config_root) / f"fake-xyce-serial{source.suffix}"
            shutil.copy2(source, parallel)
            shutil.copy2(source, serial)
            config_file = config_dir / "config.json"
            config_file.write_text(json.dumps({"xyce_executable_path": str(parallel), "parallel_enabled": True, "mpi_launcher_path": str(parallel), "process_count": 4, "mpi_launcher_arguments": ""}))
            env = {"XDG_CONFIG_HOME": config_root, "XYCE_FAKE_SLOTS": "6"}
            with TestSession(launch(env=env), self.id()) as app:
                # step 1: open the dialog over the parallel binary
                app.get_by_id("main_plugin_settings").click()
                capabilities = app.get_by_id("plugin_config_capabilities")
                capabilities.wait_for_exists()
                expect(capabilities).to_have_name("Parallel with MPI")
                app.get_by_id("plugin_config_parallel_enabled").wait_for_exists()
                # step 2: edit the path to the serial binary
                field = app.get_by_id("plugin_config_path")
                field.fill(str(serial))
                # assert: the stale parallel section disappears and the serial status is shown
                expect(capabilities).to_have_name("Serial build — parallel execution unavailable")
                self.assertFalse(app.get_by_id("plugin_config_parallel_enabled").exists())
                # step 3: accept the dialog and check the saved flag is cleared
                app.get_by_id("plugin_config_ok").click()
                capabilities.wait_for_gone()
                app.wait_for_condition(lambda: json.loads(config_file.read_text()).get("parallel_enabled") is False, timeout=5.0, message="expected the edited serial path to clear the parallel flag")

    def test_clearing_the_path_reports_the_failed_probe_state(self) -> None:
        # arrange: a parallel fake binary and a launcher reporting slots
        with tempfile.TemporaryDirectory() as config_root:
            config_dir = Path(config_root) / "xyce-studio"
            config_dir.mkdir(parents=True)
            fake = os.environ["ALBOR_FAKE_XYCE"]
            (config_dir / "config.json").write_text(json.dumps({"xyce_executable_path": fake, "mpi_launcher_path": fake}))
            env = {"XDG_CONFIG_HOME": config_root, "XYCE_FAKE_CAPABILITIES": "parallel", "XYCE_FAKE_SLOTS": "4"}
            with TestSession(launch(env=env), self.id()) as app:
                # step 1: open the dialog over the parallel binary
                app.get_by_id("main_plugin_settings").click()
                capabilities = app.get_by_id("plugin_config_capabilities")
                capabilities.wait_for_exists()
                expect(capabilities).to_have_name("Parallel with MPI")
                app.get_by_id("plugin_config_parallel_enabled").wait_for_exists()
                # step 2: clear the path field
                app.get_by_id("plugin_config_path").fill("")
                # assert: the failed probe state replaces the stale classification
                expect(capabilities).to_have_name("Capability probe failed")
                self.assertFalse(app.get_by_id("plugin_config_parallel_enabled").exists())

    def test_launcher_reporting_too_few_slots_is_rejected_on_accept(self) -> None:
        # arrange: a launcher reporting a single slot
        with tempfile.TemporaryDirectory() as config_root:
            config_dir = Path(config_root) / "xyce-studio"
            config_dir.mkdir(parents=True)
            fake = os.environ["ALBOR_FAKE_XYCE"]
            (config_dir / "config.json").write_text(json.dumps({"xyce_executable_path": fake, "parallel_enabled": True, "mpi_launcher_path": fake, "process_count": 4}))
            env = {"XDG_CONFIG_HOME": config_root, "XYCE_FAKE_CAPABILITIES": "parallel", "XYCE_FAKE_SLOTS": "1"}
            with TestSession(launch(env=env), self.id()) as app:
                # step 1: open the dialog and wait for the slot hint
                app.get_by_id("main_plugin_settings").click()
                capabilities = app.get_by_id("plugin_config_capabilities")
                capabilities.wait_for_exists()
                expect(capabilities).to_have_name("Parallel with MPI")
                expect(app.get_by_id("plugin_config_slots_hint")).to_have_name("The MPI launcher reports fewer than two slots, so a parallel run cannot start")
                # step 2: accept the dialog
                app.get_by_id("plugin_config_ok").click()
                # assert: the slot error appears and the dialog stays open
                error = app.get_by_id("plugin_config_error")
                error.wait_for_exists()
                expect(error).to_have_name("The MPI launcher reports fewer than two slots, so a parallel run cannot start")
                self.assertTrue(app.get_by_id("plugin_config_ok").exists())

    def test_a_persisted_parallel_configuration_over_a_serial_binary_is_refused_at_run(self) -> None:
        # arrange: a serial fake binary with a persisted parallel configuration
        with tempfile.TemporaryDirectory() as config_root:
            config_dir = Path(config_root) / "xyce-studio"
            config_dir.mkdir(parents=True)
            source = Path(os.environ["ALBOR_FAKE_XYCE"])
            serial = Path(config_root) / f"fake-xyce-serial{source.suffix}"
            shutil.copy2(source, serial)
            (config_dir / "config.json").write_text(json.dumps({"xyce_executable_path": str(serial), "parallel_enabled": True, "mpi_launcher_path": str(serial), "process_count": 4}))
            netlist = Path(config_root) / "tran.cir"
            netlist.write_text("* run\n.tran 1m 10m\n.END\n")
            env = {"XDG_CONFIG_HOME": config_root}
            with TestSession(launch(args=["--netlist", str(netlist)], env=env), self.id()) as app:
                # step 1: start the run over the persisted parallel configuration
                app.get_by_id("main_run").click()
                # assert: the serial binary is refused before any launcher process starts
                expect(app.get_by_id("main_status")).to_have_name("Configured Xyce executable does not report MPI support")
                expect(app.get_by_id("output_log")).not_().to_exist()

    def test_auto_process_count_follows_a_probed_slot_count_change(self) -> None:
        # arrange: two parallel fake binaries whose names report different launcher slot counts
        with tempfile.TemporaryDirectory() as config_root:
            config_dir = Path(config_root) / "xyce-studio"
            config_dir.mkdir(parents=True)
            source = Path(os.environ["ALBOR_FAKE_XYCE"])
            four = Path(config_root) / f"fake-xyce-parallel-slots4{source.suffix}"
            eight = Path(config_root) / f"fake-xyce-parallel-slots8{source.suffix}"
            shutil.copy2(source, four)
            shutil.copy2(source, eight)
            (config_dir / "config.json").write_text(json.dumps({"xyce_executable_path": str(four), "parallel_enabled": True, "mpi_launcher_path": str(four), "process_count": 1}))
            env = {"XDG_CONFIG_HOME": config_root}
            with TestSession(launch(env=env), self.id()) as app:
                # step 1: open the dialog and wait for the first defaulted count
                app.get_by_id("main_plugin_settings").click()
                capabilities = app.get_by_id("plugin_config_capabilities")
                capabilities.wait_for_exists()
                expect(capabilities).to_have_name("Parallel with MPI")
                stepper = app.get_by_id("plugin_config_process_count")
                stepper.wait_for_exists()
                expect(stepper).to_have_value("4")
                # step 2: edit the path to the binary whose launcher reports eight slots
                app.get_by_id("plugin_config_path").fill(str(eight))
                # assert: the untouched process count follows the newly probed slot count
                expect(app.get_by_id("plugin_config_process_count")).to_have_value("8")

    def test_rapid_path_edits_end_on_the_newest_classification(self) -> None:
        # arrange: serial and parallel copies of the fake binary
        with tempfile.TemporaryDirectory() as config_root:
            config_dir = Path(config_root) / "xyce-studio"
            config_dir.mkdir(parents=True)
            source = Path(os.environ["ALBOR_FAKE_XYCE"])
            parallel = Path(config_root) / f"fake-xyce-parallel{source.suffix}"
            serial = Path(config_root) / f"fake-xyce-serial{source.suffix}"
            shutil.copy2(source, parallel)
            shutil.copy2(source, serial)
            (config_dir / "config.json").write_text(json.dumps({"xyce_executable_path": str(parallel), "mpi_launcher_path": str(parallel)}))
            env = {"XDG_CONFIG_HOME": config_root}
            with TestSession(launch(env=env), self.id()) as app:
                # step 1: open the dialog over the parallel binary
                app.get_by_id("main_plugin_settings").click()
                capabilities = app.get_by_id("plugin_config_capabilities")
                capabilities.wait_for_exists()
                expect(capabilities).to_have_name("Parallel with MPI")
                # step 2: edit to serial and immediately back to parallel
                field = app.get_by_id("plugin_config_path")
                field.fill(str(serial))
                field.fill(str(parallel))
                # assert: the final classification is the newest path's
                expect(capabilities).to_have_name("Parallel with MPI")
                app.get_by_id("plugin_config_parallel_enabled").wait_for_exists()

    def test_exit_while_a_probe_is_in_flight_closes_safely(self) -> None:
        # arrange: a slow capability probe the application can exit while running
        with tempfile.TemporaryDirectory() as config_root:
            config_dir = Path(config_root) / "xyce-studio"
            config_dir.mkdir(parents=True)
            fake = os.environ["ALBOR_FAKE_XYCE"]
            (config_dir / "config.json").write_text(json.dumps({"xyce_executable_path": fake, "mpi_launcher_path": fake}))
            env = {"XDG_CONFIG_HOME": config_root, "XYCE_FAKE_CAPABILITIES": "parallel", "XYCE_FAKE_PROBE_SLEEP_MS": "1500"}
            with TestSession(launch(env=env), self.id()) as app:
                # step 1: open the dialog so the probe is in flight
                app.get_by_id("main_plugin_settings").click()
                capabilities = app.get_by_id("plugin_config_capabilities")
                capabilities.wait_for_exists()
                expect(capabilities).to_have_name("Detecting…")
                # assert: leaving the session tears down safely while the worker finishes
                self.assertTrue(app.is_running())

    def test_launcher_probe_pending_disables_accept(self) -> None:
        # arrange: a slow launcher slot probe that separates the capability and slot outcomes
        with tempfile.TemporaryDirectory() as config_root:
            config_dir = Path(config_root) / "xyce-studio"
            config_dir.mkdir(parents=True)
            fake = os.environ["ALBOR_FAKE_XYCE"]
            (config_dir / "config.json").write_text(json.dumps({"xyce_executable_path": fake, "parallel_enabled": True, "mpi_launcher_path": fake, "process_count": 1}))
            env = {"XDG_CONFIG_HOME": config_root, "XYCE_FAKE_CAPABILITIES": "parallel", "XYCE_FAKE_SLOTS": "6", "XYCE_FAKE_SLOT_PROBE_SLEEP_MS": "1200"}
            with TestSession(launch(env=env), self.id()) as app:
                # step 1: open the dialog and wait for the capability classification
                app.get_by_id("main_plugin_settings").click()
                capabilities = app.get_by_id("plugin_config_capabilities")
                capabilities.wait_for_exists()
                expect(capabilities).to_have_name("Parallel with MPI")
                # assert: accepting waits while the launcher slot probes are still running
                ok = app.get_by_id("plugin_config_ok")
                expect(ok).to_have_state("disabled")
                # step 2: wait for the slot probe to finish
                expect(app.get_by_id("plugin_config_process_count")).to_have_value("6", timeout=5.0)
                # assert: the dialog becomes acceptable after slot validation settles
                expect(ok).not_().to_have_state("disabled")

    def test_user_edited_process_count_survives_a_path_change(self) -> None:
        # arrange: two parallel fake binaries reporting different slot counts
        with tempfile.TemporaryDirectory() as config_root:
            config_dir = Path(config_root) / "xyce-studio"
            config_dir.mkdir(parents=True)
            source = Path(os.environ["ALBOR_FAKE_XYCE"])
            four = Path(config_root) / f"fake-xyce-parallel-slots4{source.suffix}"
            eight = Path(config_root) / f"fake-xyce-parallel-slots8{source.suffix}"
            shutil.copy2(source, four)
            shutil.copy2(source, eight)
            (config_dir / "config.json").write_text(json.dumps({"xyce_executable_path": str(four), "parallel_enabled": True, "mpi_launcher_path": str(four), "process_count": 1}))
            env = {"XDG_CONFIG_HOME": config_root}
            with TestSession(launch(env=env), self.id()) as app:
                # step 1: open the dialog and wait for the defaulted count
                app.get_by_id("main_plugin_settings").click()
                capabilities = app.get_by_id("plugin_config_capabilities")
                capabilities.wait_for_exists()
                expect(capabilities).to_have_name("Parallel with MPI")
                stepper = app.get_by_id("plugin_config_process_count")
                stepper.wait_for_exists()
                expect(stepper).to_have_value("4")
                # step 2: raise the count and edit the path to a launcher reporting eight slots
                stepper.click("increment")
                expect(stepper).to_have_value("5")
                app.get_by_id("plugin_config_path").fill(str(eight))
                # assert: the user chosen count is preserved across the probe change
                expect(app.get_by_id("plugin_config_slots_hint")).to_have_name("The MPI launcher reports 8 slots on this machine")
                expect(app.get_by_id("plugin_config_process_count")).to_have_value("5")

    def test_cancelling_the_parameters_dialog_clears_the_parallel_check_status(self) -> None:
        # arrange: a parallel configuration and a netlist without an analysis
        with tempfile.TemporaryDirectory() as config_root:
            config_dir = Path(config_root) / "xyce-studio"
            config_dir.mkdir(parents=True)
            fake = os.environ["ALBOR_FAKE_XYCE"]
            (config_dir / "config.json").write_text(json.dumps({"xyce_executable_path": fake, "parallel_enabled": True, "mpi_launcher_path": fake, "process_count": 4}))
            netlist = Path(config_root) / "bare.cir"
            netlist.write_text("R1 1 0 1k\n.END\n")
            env = {"XDG_CONFIG_HOME": config_root, "XYCE_FAKE_CAPABILITIES": "parallel"}
            with TestSession(launch(args=["--netlist", str(netlist)], env=env), self.id()) as app:
                # step 1: run the netlist, which probes the binary and opens the parameters dialog
                app.get_by_id("main_run").click()
                cancel = app.get_by_id("simulation_parameters_cancel")
                cancel.wait_for_exists()
                cancel.click()
                cancel.wait_for_gone()
                # assert: cancelling the dialog clears the parallel check status
                app.wait_for_condition(lambda: app.get_by_id("main_status").text() != "Checking Xyce MPI support...", timeout=5.0, message="expected the parameters cancel to clear the launch status")


if __name__ == "__main__":
    unittest.main()
