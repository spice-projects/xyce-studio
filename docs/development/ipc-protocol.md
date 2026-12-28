# Live bridge protocol

Xyce Studio can publish its loaded datasets to a Python client over a read-only HTTP bridge on loopback. This document describes the protocol the Phase 1 bridge speaks. Expression evaluation and write-back are covered by the L3/L4 follow-up.

## Discovery

Every running app publishes one record per process:

```
<config>/xyce-studio/ipc/<pid>.json
```

`<config>` follows the application configuration directory:

- `XDG_CONFIG_HOME` on every platform, when set
- `%APPDATA%\xyce-studio` on Windows
- `~/Library/Preferences/xyce-studio` on macOS
- `~/.config/xyce-studio` on Linux

The record is private to the process and carries:

```json
{
  "protocol": 1,
  "endpoint": "http://127.0.0.1:45441",
  "token": "b7fdf698fce2997fadddd93d9ea3656f684008c655f3f9433cbccc52847109c9",
  "pid": 16535
}
```

- The directory is `0700` and the record is `0600` where the filesystem supports it.
- Multiple app instances publish one record each; the client probes `/v1/health` and ignores stale records.
- The record is removed on shutdown. A crashed process may leave a stale record the client skips.
- `XYCE_STUDIO_IPC_DIR` overrides the directory the Python client scans.
- `XYCE_STUDIO_IPC=0` disables the bridge in the app.

## Authentication

Every request carries:

```
Authorization: Bearer <token>
```

A missing or wrong token returns `401`. The token is generated per process, never logged, and only readable from the discovery record.

## Endpoints

All routes are read-only `GET` requests. Any other method returns `405`.

| Route | Returns |
| --- | --- |
| `/v1/health` | `{"status":"ok","protocol":1}` |
| `/v1/windows` | Window id, title, dataset count and active dataset id |
| `/v1/windows/{window}/datasets` | Dataset descriptors |
| `/v1/windows/{window}/datasets/{dataset}/arrays/abscissa?revision=&offset=&count=` | NPY chunk of the abscissa |
| `/v1/windows/{window}/datasets/{dataset}/arrays/{key}?revision=&offset=&count=` | NPY chunk of one signal |
| `/v1/windows/{window}/datasets/{dataset}/fourier` | Fourier result tables |

The signal key is the `key` the dataset descriptor publishes, or the bare expression index.

### Dataset descriptor

```json
{
  "id": 1,
  "title": "tran-simple-01",
  "kind": "xy",
  "plot_type": "TRANSIENT",
  "abscissa_scale": "LINEAR",
  "is_complex": false,
  "revision": 1,
  "source": {"file": "/tmp/xyce-studio-.../run.raw", "temp": true},
  "step_info": {"count": 1, "keys": [], "values": []},
  "abscissa": {"key": "abscissa", "name": "time", "unit": "s", "dtype": "float64", "samples": 10, "steps": [{"start": 0, "end": 10}]},
  "expressions": [
    {"key": "signal_0000", "name": "V(1)", "unit": "V", "dtype": "float64", "samples": 10, "steps": [{"start": 0, "end": 10}]}
  ],
  "charts": [
    {"kind": "xy", "expressions": ["V(1)"], "steps": [0], "zoom": {"left": -1, "top": -1, "right": -1, "bottom": -1}}
  ],
  "fourier_available": false
}
```

- `source.file` is informational; the client never reads the path. A temp-run dataset can be served after its directory is replaced.
- `source.temp` marks a dataset owned by a private run directory.
- `dtype` is `float64` or `complex128`.
- `steps` are half-open slices into the array the descriptor names.
- `revision` changes when the dataset content changes, such as a rerun or an FFT tab.

## Array chunks

An array route returns `application/x-npy` with a NumPy `.npy` v1.0 payload. The client requests chunks of at most 8 MiB:

```
/v1/windows/1/datasets/1/arrays/signal_0000?revision=1&offset=0&count=1000
```

- `revision` is required and must match the listing.
- `offset` defaults to `0`; `count` defaults to the remaining samples.
- A chunk larger than the limit returns `413` with `X-Xyce-Max-Samples`.
- A stale revision returns `409` with `X-Xyce-Revision` naming the revision to refresh.
- An offset past the array returns `416`.
- A missing window, dataset or array returns `404`. A dataset closed while its snapshot is still cached keeps serving an in-flight transfer from that cache; the entry is evicted by the normal cache policy.
- A UI thread that does not answer within five seconds returns `503`; the client retries the request once.

The response also carries `X-Xyce-Total-Samples`, `X-Xyce-Offset` and `X-Xyce-Revision`.

## Lifecycle

The server binds `127.0.0.1:0`, so the port is assigned by the system. It starts when `StudioApp` runs and stops before the shell windows are released.

Dataset access is posted to the Albor UI thread. The first array request for a dataset materializes every expression once with `ExpressionBatch`; later chunks read an immutable snapshot. The snapshot keeps the owning `XyceOutputFile` alive, so a closed tab keeps serving an in-flight transfer from the cache. A rerun increments the revision; an in-flight request at the old revision returns `409` so the client refreshes instead of mixing two runs.

Snapshots are cached by `(window, dataset, revision)` with a 256 MB budget and least-recently-used eviction. A dataset change produces a new revision, which the client refreshes once.

## Versioning

The protocol version is `1` in the discovery record and `/v1/health`. A client must reject a different version instead of guessing. New routes are additive; an incompatible payload change requires a new version.

WebSocket `/events` is planned for the JupyterLab extension and is not part of the Phase 1 read-only protocol.
