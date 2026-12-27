# Xyce Studio Python client

Pure Python client for the live bridge a running Xyce Studio exposes. It uses only the standard library and NumPy.

## Install

Every Xyce Studio release publishes the client as a wheel whose version matches the release tag (`v1.5` publishes version `1.5`). Install it directly from the release URL, replacing `<version>` with the release version (the tag without the leading `v`):

```sh
pip install https://github.com/spice-projects/xyce-studio/releases/download/v<version>/xyce_studio_client-<version>-py3-none-any.whl
```

A source distribution (`xyce_studio_client-<version>.tar.gz`) is published beside the wheel on the [releases page](https://github.com/spice-projects/xyce-studio/releases).

For development from a repository checkout:

```sh
pip install -e python
```

## Use

Start Xyce Studio, open or run a simulation, then in Jupyter:

```python
import xyce_studio

apps = xyce_studio.list_apps()
datasets = xyce_studio.list_datasets()
data = xyce_studio.load_dataset()

print(data.title, data.abscissa_name, data.abscissa_unit)
print(list(data.signals))
print(data.steps[0].signals["V(1)"])
```

Load a selection of signals:

```python
data = xyce_studio.load_dataset(signals=["V(1)", "V(2)"])
```

The IPython magic binds the result to `xyce`:

```python
%load_ext xyce_studio.magic
%xyce_load V(1) V(2)
```

## What the client reaches

- Datasets loaded from disk, including private run directories.
- In-memory FFT tabs and evaluated expressions, which have no file.
- Complex signals as `complex128`; real signals as `float64`.
- `.STEP` metadata and ragged per-step views.
- Chart selection and `.FOUR` result tables.

The dataset routes are read-only. The bridge also exposes the `measure` and `plot` operations used by the KiCad probe actions:

```python
rms = xyce_studio.measure("V(1)")
chart = xyce_studio.plot(["V(1) * 2"])
```

General expression evaluation and chart write-back live in the L3/L4 follow-up.

## Discovery and security

The app publishes one record per running process in `<config>/xyce-studio/ipc/<pid>.json`, with a loopback endpoint and a per-process bearer token. The client probes the health route and ignores stale records.

Set `XYCE_STUDIO_IPC_DIR` to read records from another directory. Set `XYCE_STUDIO_IPC=0` in the app environment to disable the bridge.

The server binds `127.0.0.1` only and requires the token on every request. The UI scenarios run with an isolated `XDG_CONFIG_HOME`, so each launch publishes its own discovery record.
