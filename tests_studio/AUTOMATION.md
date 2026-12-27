# UI Automation Guide (Albor studio frontend)

How to drive the Albor-based studio frontend from the python UI integration
tests in this folder. The harness API itself — `launch`/`TestSession`,
locators, `expect`, the `app` facade, failure artifacts and the transport — is
documented and maintained by Albor in `tools/automation-harness` and its
`docs/automation.md`. This guide records only what is specific to
xyce-studio: the runner, the launch overrides, the fake simulator, the semantic
ids and the behaviors the scenarios depend on. Every recipe here is reverse
engineered from a passing test in `tests_studio/`; the referenced tests are the
executable documentation.

## Running the scenarios

- The application under test is the debug build
  `.build-debug/xyce-studio` (the `debug` CMake preset,
  built with `ALBOR_DEV=ON` and `ALBOR_AUTOMATION=ON` against the local Albor
  checkout). Release builds do not embed the automation host.
- Run everything: `.venv/bin/python tests_studio/run.py`.
- Run one test: `.venv/bin/python tests_studio/run.py tests_studio.<module>.<Class>.<test_name>`.
- The runner finds the sibling `../albor` checkout; pass `--harness` or set
  `ALBOR_HARNESS_DIR` to select another one, and `--app` to drive another
  executable. `--artifacts` redirects the failure artifacts root.
- Scenarios drive the application exclusively through the public harness API.
  Never build JSON-RPC requests or reach the transport or private client
  members; if an interaction is missing, extend the Albor harness upstream.

## Launch overrides

The scenarios configure the application through its own command line and
environment; the harness only supplies the session.

| Override | Effect |
| --- | --- |
| `--netlist <path>` | opens a `.cir` netlist through the same dispatch the Open action uses |
| `--dataset <path>` | opens an output file in the chart panel; repeatable |
| `--xyce <path>` | overrides the configured Xyce executable for the launch |
| `XYCE_STUDIO_SCHEMATIC=<path>` | exports this schematic netlist into the plugin shell (automation builds) |
| `XYCE_STUDIO_SAVE_PATH=<path>` | supplies the destination the native save panel cannot be driven to (automation builds) |
| `XYCE_STUDIO_APPEARANCE=dark` / `light` | forces the theme scheme at window creation, so appearance scenarios run without changing the desktop (automation builds) |
| `XDG_CONFIG_HOME=<dir>` | isolates or shares the persisted configuration across launches; the app checks it first on every platform |
| `TMPDIR` / `TEMP` / `TMP` | selects the root the private run directories land in |
| `XYCE_STUDIO_IPC=0` | disables the loopback live bridge, which publishes the loaded datasets to the Python client |

## Fake simulator

Scenarios that need a run launch the portable `fake-xyce` helper the debug
preset builds beside the test binary (`.build-debug/tests/fake-xyce[.exe]`).
`tests_studio/run.py` publishes it as `ALBOR_FAKE_XYCE`; a scenario passes that
path to `--xyce` and names the behavior through the child environment:

| Variable | Meaning |
| --- | --- |
| `XYCE_FAKE_STDOUT` | lines reported before the table, separated by `\|` |
| `XYCE_FAKE_STDOUT_AFTER` | lines reported after the delay |
| `XYCE_FAKE_ECHO_NETLIST` | report the netlist the application handed the simulator |
| `XYCE_FAKE_CSV` | table written beside the netlist as `netlist.cir.csv` |
| `XYCE_FAKE_CSV_WHEN_CONTAINS` / `XYCE_FAKE_CSV_WHEN_MATCH` | table chosen when the netlist contains the text |
| `XYCE_FAKE_OUTPUT_PATH` / `XYCE_FAKE_OUTPUT_TEXT` | extra output file, such as a touchstone |
| `XYCE_FAKE_SLEEP_MS` | keep the run live for the given delay |
| `XYCE_FAKE_EXIT_CODE` | outcome the run reports |
| `XYCE_FAKE_CAPABILITIES` | answer to `-capabilities`: `parallel`, `serial` (default), or `fail`; when unset, a `parallel`/`serial` filename suffix selects it |
| `XYCE_FAKE_SLOTS` | slot count reported to `--display map`; a `slots<N>` filename suffix selects it when unset, otherwise `6` |
| `XYCE_FAKE_PROBE_SLEEP_MS` | delay capability and launcher slot probe answers to observe the pending state |
| `XYCE_FAKE_SLOT_PROBE_SLEEP_MS` | delay only the launcher slot probe answer; falls back to `XYCE_FAKE_PROBE_SLEEP_MS` |
| `XYCE_FAKE_LAUNCHER_VERSION` | version banner reported to `--version` |
| `XYCE_FAKE_ECHO_ARGS` | print `arg:<argument>` for every argument the helper received |
| `XYCE_FAKE_CWD` | print the process working directory |
| `XYCE_FAKE_STDERR` | lines reported on standard error, separated by `\|` |

The helper replaces the per-test shell scripts, so the scenarios run on Windows
as well as macOS and Linux. A run that needs a live process uses
`XYCE_FAKE_SLEEP_MS`; the helper sleeps in-process, so a cancel tears it down.

## Recipes

### Load and edit a netlist (from `netlist_editor_test.py`)

The shell always shows the netlist editor; `--netlist` opens a file through
the same dispatch the toolbar Open action uses. Work on a scratch copy so the
scenario never mutates the fixture, and assert the state through the save
tool's `disabled` flag, which the presenter refreshes with the dirty state:

```python
netlist = Path(__file__).resolve().parents[1] / "netlists" / "tran-simple-01.cir"
with tempfile.TemporaryDirectory() as scratch:
    working_copy = Path(scratch) / "tran-simple-01.cir"
    shutil.copy(netlist, working_copy)
    with TestSession(launch(args=["--netlist", str(working_copy)]), self.id()) as app:
        editor = app.get_by_id("netlist_editor")
        editor.wait_for_exists()
        save = app.get_by_id("main_save")
        expect(editor).to_have_value(netlist.read_text())
        expect(save).to_have_state("disabled")
        edited = netlist.read_text() + "* typed by the scenario\n"
        editor.fill(edited)
        expect(save).not_().to_have_state("disabled")
        save.click()
        app.wait_for_condition(lambda: working_copy.read_text() == edited, timeout=5.0, message="expected the save to write the edited netlist")
        expect(save).to_have_state("disabled")
```

- The save lands inside the click handler, so poll the file on disk instead of
  reading it once.
- An untitled editor (launched without `--netlist`) starts empty and clean;
  its save flow runs the native save panel, which automation cannot drive —
  that decision logic is covered by the presenter unit tests in
  `tests/presenters/main_window_presenter.test.cpp` instead.
- The open panel is native too; scenarios reach the open dispatch through
  `--netlist`, which the presenter treats identically.
- Semantic ids of the shell (from `studio/src/views/main_window/main_window.ui`):
  `main_toolbar` (the action row), `main_open`, `main_save`, `main_output`
  (reveals the simulation log), `main_run` (reads `Run` or `Stop`),
  `main_configure` (opens the simulation parameters dialog),
  `main_plugin_settings`, `main_exit` (toolbar; the icon-only actions announce
  their tooltip as their name), `netlist_editor` (multiline text field),
  `main_status` (status row), `main_progress` (status
  run readout), `main_progress_bar` (the run bar; `indeterminate` while no
  percentage is reported), absent while no run is live.

### Check the toolbar icons in both schemes (from `toolbar_test.py`)

The automation build accepts `XYCE_STUDIO_APPEARANCE=light|dark`, which forces
the theme scheme at window creation. Launch once per scheme with a netlist so
the Open and Configure actions are enabled, capture the frame, and crop the
central 20×20 icon square using the `main_toolbar` and button bounds. Assert
the plate luminance bounds the scheme selects and the WCAG contrast between the
glyph and the plate:

```python
with TestSession(launch(args=["--netlist", str(netlist)], env={"XYCE_STUDIO_APPEARANCE": scheme}), self.id()) as app:
    image = Image.open(io.BytesIO(app.client().screenshot())).convert("RGB")
    toolbar = app.get_by_id("main_toolbar").bounds()
    scale = image.width / toolbar["width"]
    button = app.get_by_id("main_open").bounds()
    center_x = (button["x"] + button["width"] / 2.0) * scale
    center_y = (button["y"] + button["height"] / 2.0) * scale
    half = 10.0 * scale
    crop = image.crop((round(center_x - half), round(center_y - half), round(center_x + half), round(center_y + half)))
```

- The override is compiled into automation builds only; release builds keep
  following the system appearance.
- The forced launch covers the scheme the theme installs at creation. The live
  appearance path is not driven by the harness, so a live system toggle is
  verified manually.

### Edit the simulation parameters (from `simulation_parameters_test.py`)

The dialog opens from `main_configure` and starts on the tab that matches the
analysis the netlist declares. Its acceptance rewrites the managed directive
in the editor:

```python
with TestSession(launch(args=["--netlist", str(netlist)]), self.id()) as app:
    app.get_by_id("main_configure").click()
    initial = app.get_by_id("simulation_tran_initial_step")
    initial.wait_for_exists()
    expect(initial).to_have_value("1m")
    initial.fill("2m")
    app.get_by_id("simulation_parameters_ok").click()
    initial.wait_for_gone()
    editor = app.get_by_id("netlist_editor")
    app.wait_for_condition(lambda: ".TRAN 2m 10m" in editor.value(), timeout=5.0,
                           message="expected the editor to carry the accepted directive")
```

- The dialog ids are `simulation_op_*`, `simulation_dc_*`, `simulation_tran_*`,
  `simulation_ac_*`, `simulation_noise_*`, `simulation_hb_*` and
  `simulation_lin_*` for the seven analysis tabs, with
  `simulation_parameters_page` for the transient panel's scrolling form, and
  `simulation_parameters_error`, `simulation_parameters_ok` and
  `simulation_parameters_cancel` for the footer. The window chrome owns the
  close action, so there is no in-form close button. The DC sweep table adds
  rows through `simulation_dc_add_sweep`; the PCE table adds rows through
  `simulation_pce_add_parameter` and keeps its PCES options in
  `simulation_pce_options`.
- The `.OPTIONS` cards show one row per documented key, seeded from the
  netlist and edited in place. A key with documented choices renders a
  combo (`<default>`, the `flag is set` marker for a bare flag, then the
  guide's values); a free key renders a text field with the reference
  default as its hint.
- The dialog is assembled from the root `simulation_parameters_dialog.ui` and one
  `*_parameters_panel.ui` per analysis; the shared `sweep_mode_row.ui`,
  `ground_replace_row.ui`, `measure_section.ui`, `ic_section.ui`,
  `print_section.ui`, `pce_section.ui` and `option_package_card.ui` hold the
  rows more than one analysis uses.
- The tab order is `.OP`, `.DC`, `.TRAN`, `.AC`, `.NOISE`, `.HB`, `.LIN`, and
  the sidebar tab pages carry the `simulation_tab_*` ids; click
  `simulation_tab_dc` to switch to the DC page.
- A validation failure keeps the dialog open and writes its message into the
  error label, so the assertion reads `simulation_parameters_error` by name.
  The label reserves its place in the layout and stays in the tree with an
  empty name while the form is valid, so an error assertion also checks that
  `simulation_parameters_ok` is still present.
- Cancelling leaves the editor untouched; the accepted configuration is the
  only path that rewrites the directive block.

### Edit the simulation-agnostic `.OPTIONS` packages (from `options_test.py`)

The toolbar's options action opens the `.OPTIONS` editor over the packages the
simulation parameters dialog does not show (DEVICE, LINSOL, PARSER,
DIAGNOSTIC, DIST, MEASURE, RESTART). Every row carries the id
`options_row_<PACKAGE>_<KEY>`, where the package is the directive name with a
hyphen (`options_row_DEVICE_GMIN`):

```python
app.get_by_id("main_options").click()
field = app.get_by_id("options_row_DEVICE_GMIN")
field.wait_for_exists()
expect(field).to_have_value("1e-12")
field.fill("1e-9")
app.get_by_id("options_ok").click()
app.get_by_id("options_ok").wait_for_gone()
editor = app.get_by_id("netlist_editor")
app.wait_for_condition(lambda: "GMIN=1e-9" in editor.value(), timeout=5.0,
                       message="expected the editor to carry the accepted option")
```

- A documented choice and a bare flag render a combo under the same id: call
  `select_next` on the combo to open the native popup and move its highlight,
  then `activate` the `<combo-id>-popup-list` node to commit, which writes the
  chosen value. `<default>` clears the option and `flag is set` keeps it as a
  bare flag.
- Every other key renders a text field whose placeholder is the reference
  default; an empty field omits the option.
- `options_ok` rewrites only the values the editor owns, so the analysis the
  parameters dialog configured survives; `options_cancel` leaves the netlist
  untouched.

### Open the plugin configuration dialog (from `plugin_config_test.py`)

The dialog opens from the main window toolbar button; the field resolves
against the dialog's semantic ids once the dialog is up:

```python
with TestSession(launch(args=["--xyce", sys.executable]), self.id()) as app:
    app.get_by_id("main_plugin_settings").click()
    field = app.get_by_id("plugin_config_path")
    field.wait_for_exists()
    expect(field).to_have_value(sys.executable)
```

Semantic ids of the dialog (from `studio/src/views/plugin_config/plugin_config_dialog.ui`):
`plugin_config_caption` (the passive "Xyce path:" label), `plugin_config_path`
(text box), `plugin_config_browse`, `plugin_config_capabilities` (the always
visible capability status line), `plugin_config_parallel_enabled` (the
checkbox, absent while the binary is serial or the probe failed),
`plugin_config_launcher_path`, `plugin_config_launcher_browse`,
`plugin_config_launcher_version`, `plugin_config_process_count` (a
`numeric_stepper` with `increment`/`decrement` actions and a `value`),
`plugin_config_slots_hint`, `plugin_config_launcher_arguments`,
`plugin_config_error` (validation message, absent until validation fails),
`plugin_config_cancel`, `plugin_config_ok`.

`sys.executable` is the portable stand-in for an executable path, which the
dialog accepts on every platform.

### Show and accept the parallel configuration (from `plugin_config_test.py`)

The dialog probes `<xyce> -capabilities` when it opens. Seed `config.json`
under `XDG_CONFIG_HOME` when a launcher path or persisted parallel state is
needed, and use the portable fake helper for both the simulator and launcher:

```python
with tempfile.TemporaryDirectory() as config_root:
    config_dir = Path(config_root) / "xyce-studio"
    config_dir.mkdir(parents=True)
    fake = os.environ["ALBOR_FAKE_XYCE"]
    (config_dir / "config.json").write_text(json.dumps({"xyce_executable_path": fake, "mpi_launcher_path": fake, "process_count": 1}))
    env = {"XDG_CONFIG_HOME": config_root, "XYCE_FAKE_CAPABILITIES": "parallel", "XYCE_FAKE_SLOTS": "6"}
    with TestSession(launch(env=env), self.id()) as app:
        app.get_by_id("main_plugin_settings").click()
        capabilities = app.get_by_id("plugin_config_capabilities")
        capabilities.wait_for_exists()
        expect(capabilities).to_have_name("Parallel with MPI")
        app.get_by_id("plugin_config_parallel_enabled").click("toggle")
        stepper = app.get_by_id("plugin_config_process_count")
        expect(stepper).to_have_value("6")          # defaulted to the reported slots
        stepper.click("increment")
        expect(stepper).to_have_value("7")
```

- `plugin_config_capabilities` reports `Detecting…` while a probe runs, then
  `Parallel with MPI`, `Serial build — parallel execution unavailable`, or
  `Capability probe failed` (also shown for an empty path). Editing the path
  invalidates the previous classification and schedules a fresh probe.
- The parallel toggle and rows are absent from the tree for a serial or
  failed binary, and the launcher/process/argument rows appear only while the
  checkbox is checked. Use `app.client().value("plugin_config_parallel_enabled")`
  (`yes`/`no`) and `click("toggle")` on the checkbox; the stepper is driven
  with `increment`/`decrement` or `semantic.set_value` and read with
  `to_have_value`.
- A persisted `parallel_enabled: true` with a serial probe is cleared on
  accept, and an invalid launcher keeps the dialog open with
  `plugin_config_error`.
- A run through a seeded fake launcher passes the launcher arguments and
  `-np <count>`; set `XYCE_FAKE_ECHO_ARGS=1` and assert the echoed arguments
  in `output_log`. A parallel run probes the configured binary off the UI
  thread before launching; a serial or failed probe reports
  `Configured Xyce executable does not report MPI support` and starts nothing.
- While the launcher slot probe is in flight, `plugin_config_ok` is disabled so
  acceptance cannot skip the slot and process-count validation.

### Edit a text field and persist the value across launches (from `plugin_config_test.py`)

Configuration persistence is a two-launch scenario over one configuration
root: point `XDG_CONFIG_HOME` at a temporary directory and pass it to both
launches; the second launch must see the first run's persisted state.

```python
with tempfile.TemporaryDirectory() as config_root:
    with TestSession(launch(env={"XDG_CONFIG_HOME": config_root}), self.id()) as app:
        app.get_by_id("main_plugin_settings").click()
        field = app.get_by_id("plugin_config_path")
        field.wait_for_exists()
        field.fill(sys.executable)
        app.get_by_id("plugin_config_ok").click()
        field.wait_for_gone()                  # dialog closed after acceptance
    # relaunch sharing the same configuration root
    with TestSession(launch(env={"XDG_CONFIG_HOME": config_root}), self.id()) as app:
        app.get_by_id("main_plugin_settings").click()
        field = app.get_by_id("plugin_config_path")
        field.wait_for_exists()
        expect(field).to_have_value(sys.executable)
```

Without the override the app falls back to the platform location, so the
dialog shows the path from the launch arguments (`--xyce`) instead of
persisted state.

### Assert a validation error without losing the dialog (from `plugin_config_test.py`)

A rejected accept keeps the dialog open; the error label appears only after
the refusal, so wait for it and assert its name:

```python
with TestSession(launch(args=["--xyce", sys.executable]), self.id()) as app:
    app.get_by_id("main_plugin_settings").click()
    field = app.get_by_id("plugin_config_path")
    field.wait_for_exists()
    field.fill("/nonexistent/xyce")
    app.get_by_id("plugin_config_ok").click()
    error = app.get_by_id("plugin_config_error")
    error.wait_for_exists()
    expect(error).to_have_name("Selected path is not an executable file")
    self.assertTrue(app.get_by_id("plugin_config_ok").exists())  # dialog stays open
```

### Cancel reverts the edited value (from `plugin_config_test.py`)

Drive to the failing state first, then cancel, then reopen and compare
against the configured value:

```python
with TestSession(launch(args=["--xyce", sys.executable]), self.id()) as app:
    app.get_by_id("main_plugin_settings").click()
    field = app.get_by_id("plugin_config_path")
    field.wait_for_exists()
    field.fill("/nonexistent/xyce")
    app.get_by_id("plugin_config_ok").click()
    app.get_by_id("plugin_config_error").wait_for_exists()
    app.get_by_id("plugin_config_cancel").click()
    field.wait_for_gone()                      # cancel closes the dialog
    app.get_by_id("main_plugin_settings").click()
    field = app.get_by_id("plugin_config_path")
    field.wait_for_exists()
    expect(field).to_have_value(sys.executable)   # the rejected value was discarded
    expect(app.get_by_id("plugin_config_error")).not_().to_exist()
```

### Run a simulation and read the live progress (from `simulation_output_test.py`)

The portable `fake-xyce` helper stands in for the simulator: point `--xyce`
at `ALBOR_FAKE_XYCE`, give it a netlist, and press the run action. The console
lines reach the output panel and the parsed state reaches the status bar.

```python
with TestSession(launch(args=["--xyce", os.environ["ALBOR_FAKE_XYCE"], "--netlist", str(netlist)], env={"XYCE_FAKE_STDOUT": "***** Percent complete: 40 %|***** Estimated time to completion: 12 sec.|Netlist warning: parallel device count mismatch", "XYCE_FAKE_SLEEP_MS": "30000"}), self.id()) as app:
    expect(app.get_by_id("main_output")).to_have_state("disabled")
    app.get_by_id("main_run").click()
    progress = app.get_by_id("main_progress")
    progress.wait_for_exists()
    expect(progress).to_have_name("40% · ETA 12 sec. · 1 warning")
    expect(app.get_by_id("output_warning_badge")).to_have_name("1 warning")
    expect(app.get_by_id("output_error_badge")).not_().to_exist()
    expect(app.get_by_id("main_output")).not_().to_have_state("disabled")
    app.get_by_id("main_run").click()          # the action reads Stop while the run lives
    progress.wait_for_gone()                   # the live readout folds away on finish
```

- `XYCE_FAKE_SLEEP_MS` keeps the run live; the helper sleeps in-process, so a
  cancel tears it down instead of waiting for a child.
- `main_progress` is the status readout, and `main_progress_bar` is the bar,
  both absent while no run is live.
- The bar is determinate once Xyce reports a percentage and `indeterminate`
  otherwise; assert the sweep with `expect(bar).to_have_state("indeterminate")`
  on a run whose analysis reports no percentage (AC, DC sweep, HB, operating
  point).
- The output header shows one badge per reported severity; assert the counts
  on `output_warning_badge` and `output_error_badge`, which stay out of the
  tree while their count is zero.
- Semantic ids of the output panel: `output_panel`, `output_title`,
  `output_warning_badge`, `output_error_badge`, `output_copy` (copies the
  selection or the whole log), `output_close`, `output_log` (read-only
  multiline field that follows its end).

### Reopen the closed simulation log from the toolbar (from `simulation_output_test.py`)

Closing the panel keeps the log in the shell; the toolbar output action reveals
it again:

```python
with TestSession(launch(args=["--xyce", os.environ["ALBOR_FAKE_XYCE"], "--netlist", str(netlist)], env={"XYCE_FAKE_STDOUT": "*** Running Xyce simulation ***|Simulation completed."}), self.id()) as app:
    app.get_by_id("main_run").click()
    log = app.get_by_id("output_log")
    log.wait_for_exists()
    expect(log).to_have_value("*** Running Xyce simulation ***\nSimulation completed.\n")
    app.get_by_id("output_close").click()
    log.wait_for_gone()
    app.get_by_id("main_output").click()
    log.wait_for_exists()
```

### Open the plugin configuration dialog focused on the path (from `plugin_config_test.py`)

The path field is the dialog's first control, so typing goes straight into it
without a click:

```python
with TestSession(launch(args=["--xyce", sys.executable]), self.id()) as app:
    app.get_by_id("main_plugin_settings").click()
    field = app.get_by_id("plugin_config_path")
    field.wait_for_exists()
    expect(field).to_have_state("focused")
```

### Open a waveform dataset in the native chart panel (from `charts_test.py`)

`--dataset` opens an output file at startup and selects its document tab. The
body follows the tab strip: the netlist is the first tab, and the datasets
follow it:

```python
dataset = Path(__file__).resolve().parent / "fixtures" / "tran-simple-01.csv"
with TestSession(launch(args=["--dataset", str(dataset)]), self.id()) as app:
    chart = app.get_by_id("charts_view")
    chart.wait_for_exists()
    expect(chart).to_have_name("1 line chart")
    expect(app.get_by_id("netlist_editor")).not_().to_exist()
    app.get_by_id("document_tabs").click("select-tab-0")
    app.get_by_id("netlist_editor").wait_for_exists()
```

- The panel accepts `.raw`, `.prn`, `.csd`, `.csv`, `.dat` and touchstone
  `.s1p`/`.s2p`/`.s3p`/`.s4p`/`.ts`. A touchstone file opens a Smith chart.
- `charts_view` is the native canvas; its accessible name summarises the chart
  count and kind (`1 line chart`, `1 smith chart`, `2 line charts`).
- `document_tabs` is the body strip. Tab 0 is always the non-closable netlist;
  tabs 1.. are the open datasets in tab order.
- The chart text and series are pixels inside the canvas; scenario assertions
  use the accessible summary, not the pixel content.
- The zoom and hover math is covered by the controller unit tests. The context
  menu commands and the document strip are driven through semantic actions; the
  dev build also exposes `open-context-menu` on the canvas, which opens the
  chart menu without a pointer, and `press-center`, which dispatches the pointer
  press a click scenario needs.

### Open several datasets as tabs (from `charts_test.py`)

Repeat `--dataset` to open one dataset tab per file. With more than one
dataset the canvas name carries the tab count and the active dataset, while the
strip exposes `select-tab-<index>` (every tab) and `close-tab-<index>`
(closable tabs) semantic actions:

```python
dataset = Path(__file__).resolve().parent / "fixtures" / "tran-simple-01.csv"
with TestSession(launch(args=["--dataset", str(dataset), "--dataset", str(dataset)]), self.id()) as app:
    chart = app.get_by_id("charts_view")
    chart.wait_for_exists()
    expect(chart).to_have_name("2 datasets, 1 line chart, active: tran-simple-01 (2)")
    app.get_by_id("document_tabs").click("select-tab-1")
    expect(chart).to_have_name("2 datasets, 1 line chart, active: tran-simple-01")
    app.get_by_id("document_tabs").click("close-tab-1")
    expect(chart).to_have_name("1 line chart")
```

- Tab 0 is the netlist and never carries a close cross.
- A user dataset carries a close cross; the run's primary and companion tabs
  do not, because the next run replaces them.
- Closing the last dataset returns the body to the netlist tab.

### Open a run's charts automatically (from `charts_test.py`)

A successful run hands its analysis print to the charts. The run netlist is
written into a private directory with every `.PRINT FILE=` option removed, so
the produced file stays beside it; the destination is copied back after the
run:

```python
with tempfile.TemporaryDirectory() as tmp:
    netlist = Path(tmp) / "tran.cir"
    netlist.write_text("R1 1 0 1k\n.TRAN 1m 10m\n.PRINT TRAN FORMAT=CSV FILE=requested.csv V(1)\n.END\n")
    with TestSession(launch(args=["--xyce", os.environ["ALBOR_FAKE_XYCE"], "--netlist", str(netlist)], env={"XYCE_FAKE_CSV": "TIME,V(1)|0,0|1,1", "XYCE_FAKE_STDOUT": "Simulation completed."}), self.id()) as app:
        app.get_by_id("main_run").click()
        chart = app.get_by_id("charts_view")
        chart.wait_for_exists()
        expect(chart).to_have_name("1 line chart")
        expect(app.get_by_id("main_status")).to_have_name("Simulation finished")
```

- The primary tab is the analysis print file named by the configured
  `.PRINT`; its `.PLOT` directives build one chart per declared group, and a
  netlist without them builds one default chart.
- A Touchstone `.LIN` run adds line and Smith companion tabs.
- A rerun repoints the primary tab in place, keeping its position and chart
  state, so the tab count does not grow.
- A failed or canceled run never opens or replaces the charts; a successful
  run without its expected output reports
  `Simulation finished but output file could not be found`.

### Drive the chart context menu (from `charts_test.py`)

The chart context menu is the in-tree Albor `Menu` popup, so the automation
host publishes its semantic tree as the active tree while the menu is open.
Open it on the first chart without a pointer through the automation build's
`open-context-menu` action on `charts_view`, then query the row ids, expand the
nested `Chart` submenu and activate a leaf:

```python
chart = app.get_by_id("charts_view")
chart.wait_for_exists()
expect(chart).to_have_name("1 line chart")
chart.click("open-context-menu")
zoom = app.get_by_id("chart_menu_zoom_to_fit")
zoom.wait_for_exists()
expect(zoom).to_have_value("Cmd+1")
expect(app.get_by_id("chart_menu_zoom_abscissa_extent")).to_have_value("Cmd+0")
submenu = app.get_by_id("chart_menu_chart")
submenu.click("expand")
expect(submenu).to_have_state("expanded")
expect(app.get_by_id("chart_menu_move_chart_up")).to_have_state("disabled")
expect(app.get_by_id("chart_menu_move_chart_down")).to_have_state("disabled")
app.get_by_id("chart_menu_add_chart").click("activate")
expect(chart).to_have_name("2 line charts")
```

- The menu opens fresh at `open-context-menu` over the first chart's plot
  center; hiding or activating a row returns the active automation tree to the
  owning window. The open menu's semantic tree carries the `Menu` role with id
  `chart_menu` and `MenuItem` rows whose accelerator is the value, with
  `disabled`/`expanded` states and `activate`/`expand`/`collapse` actions.
- Row ids are `chart_menu_zoom_to_fit` (`Cmd+1`),
  `chart_menu_autorange` (`Cmd+2`),
  `chart_menu_zoom_abscissa_extent` (`Cmd+0`),
  `chart_menu_add_remove_plots`, `chart_menu_delete_all_plots`,
  `chart_menu_calculate_fft` (present only on a cartesian chart of a
  time-domain dataset), `chart_menu_step_tool` (present only on a dataset with
  steps), `chart_menu_chart` (the nested `Chart` branch, whose child menu
  carries id `chart_menu_chart_menu` while expanded) and
  `chart_menu_new_window`.
- Expanding `chart_menu_chart` reveals the child rows
  `chart_menu_add_chart`, `chart_menu_move_chart_up`,
  `chart_menu_move_chart_down` and `chart_menu_delete_chart`. The move rows
  stay visible on every cartesian chart and are disabled for the first and last
  chart; the nested cascade, hover delay and Left/Escape dismissal come from
  the shared Albor `Menu`.
- The `charts_view` canvas keeps one semantic action per chart and command:
  `chart-<index>-zoom-to-fit`, `chart-<index>-autorange`,
  `chart-<index>-zoom-abscissa-extent`, `chart-<index>-add-remove-plots`,
  `chart-<index>-delete-all-plots`, `chart-<index>-calculate-fft`,
  `chart-<index>-step-tool`, `chart-<index>-add-chart`,
  `chart-<index>-move-chart-up`, `chart-<index>-move-chart-down`,
  `chart-<index>-delete-chart` and `chart-<index>-new-window`; the move actions
  stay present at stack edges and the presenter ignores the edge.
- A Smith chart exposes only `chart-<index>-add-remove-plots`,
  `chart-<index>-delete-all-plots` and, on a stepped dataset,
  `chart-<index>-step-tool`, because its plane is fixed at the unit circle.
- New Window spawns a second shell over the dataset the chart reads, and that
  window becomes the tree the automation drives until it closes; see the
  two-window recipe in `charts_test.py`.
- The accelerators are real menu routes: with the menu open,
  `app.client().input_key("1", modifiers="command")` runs **Zoom to Fit** and
  closes the surface, which is the same command the row presents.
- Add Chart inserts an empty chart after the named chart; Delete Chart removes
  it and keeps one replacement when the last chart goes.

### Edit a chart's plots (from `charts_test.py`)

`chart-<index>-add-remove-plots` opens the plot selection dialog, which is a
modal `WindowRole::Dialog` Albor window and therefore binds to the automation.
The expression chips are host-built and carry stable ids
`add_plot_card_<n>`; each chip exposes `toggle` (expression) or `activate`
(scope) as its semantic action:

```python
chart.click("chart-0-add-remove-plots")
app.get_by_id("add_plot_filter").wait_for_exists()
expect(app.get_by_id("add_plot_card_0")).to_have_name("V(1)")
app.get_by_id("add_plot_card_0").click("toggle")
app.get_by_id("add_plot_breadcrumb").click("selected-only")
expect(app.get_by_id("add_plot_card_0")).to_have_name("V(2)")
app.get_by_id("add_plot_ok").click()
app.get_by_id("add_plot_filter").wait_for_gone()
```

- The filter (`add_plot_filter`) hides the chips whose expression name does not
  match.
- The breadcrumb (`add_plot_breadcrumb`) exposes `selected-only` and one
  `segment-<level>` action per parent scope; the selected-only view flattens the
  grid to the expressions the chart plots.
- The custom field (`add_plot_custom`, `add_plot_add`) resolves through the
  dataset expression manager and reports a refusal in `add_plot_error`.
- A Smith chart lists the diagonal entries only and hides the custom row.
- The footer buttons are `add_plot_cancel` and `add_plot_ok`; the window close
  button dismisses the dialog without applying.
- Every scope and expression chip carries its tooltip text as the native Albor
  hover tip; a scope-relative expression exposes the full name in its semantic
  description, which the hover scenario in `expression_tooltip_test.py` checks.

### Read a Fourier results table (from `charts_test.py`)

A `.FOUR` companion of a run, or a `.four*` file opened through `--dataset`,
has no plottable spectra and is presented as a read-only table instead of the
chart canvas:

```python
dataset = Path(__file__).resolve().parent / "fixtures" / "four-simple-01.four0"
with TestSession(launch(args=["--dataset", str(dataset)]), self.id()) as app:
    table = app.get_by_id("fourier_results_view")
    table.wait_for_exists()
    expect(table).to_have_name("Fourier results: FOUR: 1000 Hz")
    expect(app.get_by_id("charts_view")).not_().to_exist()
    expect(app.get_by_id("fourier_block_0")).to_have_name("V(1)  -  THD: 28.64 %")
    expect(app.get_by_id("fourier_block_0_settings")).to_have_name("No. Harmonics: 5  -  Gridsize: 200  -  Cubic Spline")
    expect(app.get_by_id("fourier_block_0_row_2")).to_have_name("Harmonic 2, 2.000000e+03 Hz, 1.250000e+00, 9.000000e+01 deg, normalized 2.500000e-01, 9.000000e+01 deg")
```

- `fourier_results_view` is the table panel; its accessible name carries the
  dataset title, and the chart canvas leaves the body while it is shown.
- `fourier_block_<n>` is one signal and step block; its name carries the
  signal, the step label of a multi-step file and the block THD.
- `fourier_block_<n>_settings` is the analysis strip of the block, naming the
  harmonic count, the interpolation grid size and the interpolation type.
- `fourier_block_<n>_row_<harmonic>` is one harmonic row, with the index, the
  frequency, the magnitude, the phase and the two cells normalized to the
  fundamental in its name.
- The table exposes `scroll-page-down`, `scroll-page-up`, `scroll-to-start` and
  `scroll-to-end`; the wheel, the paging keys and the bar clamp the same offset.
  The wheel, the paging keys, the modified-key guard and the thumb drag are
  covered by the view unit tests (`StudioFourierResultsViewChecks`), not by the
  scenarios; a scenario only needs `chart`/`table` presence and names.

### Read the live bridge (from `live_bridge_test.py`)

The application publishes a discovery record per process under
`<XDG_CONFIG_HOME>/xyce-studio/ipc/<pid>.json`; the record names the loopback
endpoint and the bearer token. Query the bridge with the standard library, then
validate the NPY chunk the array route serves:

```python
with tempfile.TemporaryDirectory() as scratch:
    config = Path(scratch) / "config"
    with TestSession(launch(args=["--dataset", str(dataset)], env={"XDG_CONFIG_HOME": str(config)}), self.id()) as app:
        ipc = config / "xyce-studio" / "ipc"
        app.wait_for_condition(lambda: ipc.exists() and len(list(ipc.glob("*.json"))) == 1, timeout=10.0, message="expected the live bridge discovery record")
        record = json.loads(next(ipc.glob("*.json")).read_text())
        authorization = "Bearer " + record["token"]
        request = urllib.request.Request(record["endpoint"] + "/v1/windows", headers={"Authorization": authorization})
        with urllib.request.urlopen(request, timeout=5.0) as response:
            windows = json.loads(response.read())
        window = windows["windows"][0]
        datasets_request = urllib.request.Request(f"{record['endpoint']}/v1/windows/{window['id']}/datasets", headers={"Authorization": authorization})
        with urllib.request.urlopen(datasets_request, timeout=5.0) as response:
            descriptor = json.loads(response.read())["datasets"][0]
        array_request = urllib.request.Request(f"{record['endpoint']}/v1/windows/{window['id']}/datasets/{descriptor['id']}/arrays/{descriptor['expressions'][0]['key']}?revision={descriptor['revision']}&offset=0&count=3", headers={"Authorization": authorization})
        with urllib.request.urlopen(array_request, timeout=5.0) as response:
            payload = response.read()
        self.assertEqual(payload[:6], b"\x93NUMPY")
```

- The bridge starts by default; `XYCE_STUDIO_IPC=0` disables it, and the test
  asserts no `ipc` directory appears.
- `XYCE_STUDIO_IPC_DIR` points the Python client at another discovery directory;
  the app itself follows `XDG_CONFIG_HOME`.
- The run scenario proves temp-run access: the dataset descriptor carries
  `"source": {"temp": true}` while the private run directory is live.
- The FFT scenario proves in-memory access: the FFT tab carries an empty
  `source.file` and still serves arrays.
- The `.FOUR` scenario reads `/fourier` and asserts the table blocks.
- A request without the token returns `401`; a stale revision returns `409`.
- Parse NPY payloads with `struct` and `array`; the scenarios do not depend on
  NumPy.
- The live bridge protocol is documented in `docs/development/ipc-protocol.md`.

## Conventions

- Every scenario starts with `# arrange`, uses `# step` for each interaction
  and `# assert` for each verification.
- Tests derive from `unittest.TestCase` and own the application through
  `with TestSession(launch(...), self.id()) as app:`; a test never holds the
  application outside the block, and a relaunch uses a second block.
- Test methods must be self-contained: no helper functions and no shared
  utilities between tests; the `fake-xyce` helper is the only shared test
  double.
- Run one test while developing and the full suite once the work is done.
- A scenario that needs a run uses `os.environ["ALBOR_FAKE_XYCE"]` and the
  `XYCE_FAKE_*` variables; never write a platform-specific shell script.
- Native panels and dialogs are not reachable by automation; use the startup
  overrides and the semantic actions the views expose instead. The chart
  context menu is the in-tree popup menu its `open-context-menu` action opens,
  so its tree is the active automation tree while it is shown.
- Tests must not perform external network I/O; the embedded automation host and
  the application's own loopback live bridge are the only allowed endpoints.
- Do not document the harness API here. It is owned by Albor; update
  `tools/automation-harness` and its `docs/automation.md` upstream instead.
