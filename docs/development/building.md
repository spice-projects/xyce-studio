# Building from Source

This section is for developers and packagers. If you only use the
application, everything you need is in the
[Getting Started](../getting-started/installation.md) section.

## Prerequisites

- C++20-capable compiler and CMake 3.28+
- [vcpkg](https://vcpkg.io) for dependencies (see `vcpkg.json`)
- [ccache](https://ccache.dev) (recommended — enabled by the build
  presets)

## Configure and build

```bash
cmake --preset debug
cmake --build --preset debug
```

Four presets remain in `CMakePresets.json`:

- `debug` — local development against the sibling `../albor` checkout via
  `ALBOR_LOCAL_SOURCE_DIR`; Debug build of the app plus the single unit test
  suite (`xyce-studio-tests`), with the automation host embedded.
  Binary: `.build-debug/xyce-studio`.
- `release` — clean-checkout release build using the vendored Albor port via
  `VCPKG_MANIFEST_FEATURES=albor-package`; Release build of the app with no tests
  and no automation host, and it runs the `link-boundary` check. Binary:
  `.build-release/xyce-studio`.
- `coverage` — CI coverage build using the vendored port; Debug with
  instrumentation.
- `asan` — CI sanitizer build using the vendored port.

Albor is not published in the vcpkg registry. Its latest GitHub release is
`v0.0.2`, which carries the application icon, identity, explicit window chrome,
TextField line-number APIs, the menu substrate, surface-resolved physical pixel
lengths and outline-resolved text; the overlay port vendored in `.ports/albor`
pins the `v0.0.2` release commit
`c1e3c231f6c5567abcefbb95d665a8c1984565ae` (version 0.0.2, port-version 0).
`.ports` is the single overlay directory. Local development still uses the
sibling `../albor` checkout via `ALBOR_LOCAL_SOURCE_DIR`, but the root
`CMakeLists.txt` no longer adds that checkout's port to `VCPKG_OVERLAY_PORTS`.

The vcpkg binary cache (`.vcpkg-cache/`) and ccache speed up rebuilds;
first configuration downloads and builds dependencies (Albor, protobuf,
NNG, spdlog, pocketfft, GoogleTest).

## Run the application

The binary runs in two modes:

- **Standalone**: `.build-debug/xyce-studio` — opens netlist and
  simulation output files through the file dialog.
- **KiCad plugin mode**: launched by KiCad over IPC using the
  `KICAD_API_SOCKET` and `KICAD_API_TOKEN` environment variables; the
  plugin entrypoint metadata is the `plugin.json` packaged with the build.

## Application icon and identity

The build embeds the window icon sizes and the reverse-DNS identity
`com.github.spice-projects.xyce-studio`, and the composition root applies them
before the first window. A window that names no icon inherits that set.

Packaging still owns the launcher and file icons. Windows compiles
`studio/assets/app.rc`, so Explorer and the file properties show
`studio/assets/xyce-studio.ico`. A macOS distribution needs an application
bundle with `CFBundleIconFile` and a matching `CFBundleIdentifier`, and a Linux
distribution needs `share/applications/com.github.spice-projects.xyce-studio.desktop`
plus the hicolor PNGs beside it.

## UI integration tests

UI tests drive the real debug build through the Albor automation harness
(`tools/automation-harness` in the Albor checkout) and live in `tests_studio/`:

```bash
.venv/bin/python tests_studio/run.py
```

The runner finds the sibling `../albor` checkout; pass `--harness` or set
`ALBOR_HARNESS_DIR` to use another checkout, and `--app` to drive another
executable. A single scenario runs with
`.venv/bin/python tests_studio/run.py tests_studio.<module>.<Class>.<test_name>`.

Scenarios that need a simulated run launch the portable `fake-xyce` helper,
which the debug preset builds beside the test binary; the KiCad plugin mode
scenario requires `pynng` (`pip install pynng`) and the chart scenarios use
Pillow (`pip install pillow`) to compare captured frames.

## Python client tests

The live bridge client lives under `python/` and depends only on the standard
library and NumPy:

```bash
python3 -m venv .venv-python
.venv-python/bin/pip install -e python
.venv-python/bin/python -m unittest discover -s tests/python -p '*_test.py'
```

The client tests use a fake loopback server; the real bridge is covered by the
`tests_studio/live_bridge_test.py` scenarios.

## Build the KiCad plugin package

```bash
./build/create-kicad-package.sh <version>
```

The result is written to `dist/`. The executable defaults to
`.build-debug/xyce-studio` and can be overridden as the second argument. The
KiCad probe helper defaults to `.build-debug/xyce-studio-probe`; set
`PROBE_EXECUTABLE` and `PROBE_ENTRYPOINT_NAME` when packaging release artifacts.

## Building this documentation site

The documentation site is built with MkDocs + Material for MkDocs.

```bash
python3 -m venv .venv-docs
.venv-docs/bin/pip install mkdocs-material
.venv-docs/bin/mkdocs serve      # local preview at http://localhost:8000
.venv-docs/bin/mkdocs build      # static output in site/
```

The site is deployed to GitHub Pages by the
[docs workflow](https://github.com/spice-projects/xyce-studio/blob/main/.github/workflows/docs.yml)
on every change under `docs/` or to `mkdocs.yml`.
