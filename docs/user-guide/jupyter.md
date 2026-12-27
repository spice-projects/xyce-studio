# Jupyter notebooks

Xyce Studio publishes its loaded datasets to Python and Jupyter through its live loopback bridge. The bridge reaches data that has no file on disk: in-memory FFT tabs, evaluated expressions, private run directories and the active chart selection. It also powers the KiCad probe actions through dataset measurement and chart commands.

This page covers the live Python client. Headless bindings (issue #316), the JupyterLab extension (issue #318) and chart write-back (issue #317) are separate phases.

## Install the client

Every release publishes the client as a wheel whose version matches the release tag (`v1.5` publishes version `1.5`). Install it directly from the release URL, replacing `<version>` with the release version (the tag without the leading `v`):

```sh
pip install https://github.com/spice-projects/xyce-studio/releases/download/v<version>/xyce_studio_client-<version>-py3-none-any.whl
```

A source distribution (`xyce_studio_client-<version>.tar.gz`) is published beside the wheel on the [releases page](https://github.com/spice-projects/xyce-studio/releases).

For development from a repository checkout:

```sh
pip install -e python
```

The client depends only on the Python standard library and NumPy.

## Load the current run

Start a simulation in Xyce Studio, or open an output file, then in a notebook:

```python
import xyce_studio

apps = xyce_studio.list_apps()
datasets = xyce_studio.list_datasets()
data = xyce_studio.load_dataset()

print(data.title, data.abscissa_name, data.abscissa_unit)
print(list(data.signals))
```

`load_dataset()` picks the active dataset of the newest running app, or the first dataset when the window shows the netlist. To load a selection:

```python
data = xyce_studio.load_dataset(signals=["V(1)", "V(2)"])
```

The result carries plain NumPy arrays:

| Attribute | Meaning |
| --- | --- |
| `data.abscissa` | The shared abscissa, as `float64` |
| `data.signals` | A dict of signal name to `float64` or `complex128` array |
| `data.steps` | One `Step` per `.STEP` combination |
| `data.steps[i].parameters` | The swept parameter values of the step |
| `data.steps[i].abscissa` | The step's ragged abscissa slice |
| `data.steps[i].signals` | The step's ragged signal slices |
| `data.charts` | The plotted expressions, steps and zoom windows |
| `data.fourier` | The `.FOUR` result tables, when the dataset carries them |
| `data.descriptor` | The complete bridge descriptor |

Adapt the arrays to pandas or xarray in the notebook; the client does not choose an abstraction for you.

## IPython magic

```python
%load_ext xyce_studio.magic
%xyce_load V(1) V(2)
```

The magic binds the loaded dataset to `xyce` and prints a one-line summary. Without arguments it loads every signal.

## What the bridge reaches

- Files loaded from disk, including private `xyce-studio-*` run directories.
- FFT tabs created with **Calculate FFT**, which have no file.
- Custom expressions evaluated by the app.
- Complex AC, touchstone and `.FOUR` data.
- `.STEP` runs, with one slice per step even when the steps carry different point counts.

The dataset routes are read-only. The same bridge exposes `measure` (RMS value query) and `plot` (new-chart command) used by the KiCad probe actions. General expression evaluation (`L3`) and writing Python-computed arrays back into a chart (`L4`) are tracked in issue #317.

```python
rms = xyce_studio.measure("V(1)")
chart = xyce_studio.plot(["V(1) * 2"])
```

## Discovery and security

The app writes a private discovery record per process:

```
<config>/xyce-studio/ipc/<pid>.json
```

The record names a loopback endpoint and a per-process bearer token. The Python client probes `/v1/health` and ignores stale or older-protocol records.

- Bind address: `127.0.0.1` only.
- Token: required on every request, never logged.
- Record permissions: `0600`; directory permissions: `0700`, where supported.
- Disable the bridge for a launch with `XYCE_STUDIO_IPC=0`.
- Point the client at another discovery directory with `XYCE_STUDIO_IPC_DIR`.

The protocol is documented in [the live bridge protocol](../development/ipc-protocol.md).

## Troubleshooting

| Symptom | Cause |
| --- | --- |
| `no running Xyce Studio with the live bridge found` | The app is closed, the bridge is disabled, or the client reads another config root |
| `the bridge speaks protocol N` | The client and the app are from different versions |
| `returned HTTP 409` | The dataset changed while the cell read it; the client retries once, then rerun the cell |
| `returned HTTP 503` | The app UI thread was busy materializing a large dataset; the client retries once |
| Empty `data.signals` | The dataset was opened before any output was parsed |

## Limitations

- The app must be running. For headless parsing, see the native bindings phase in issue #316.
- Dataset endpoints are read-only; `measure` and `plot` expose the initial probe operations. A notebook cannot push Python-computed arrays back into a chart yet; see issue #317.
- Very large arrays are transferred in 8 MiB chunks; the first array request materializes the dataset on the UI thread.
- The JupyterLab sidebar and visible-cell insertion are part of the JupyterLab extension phase in issue #318.
