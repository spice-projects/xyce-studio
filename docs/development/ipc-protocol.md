# Live bridge protocol

Xyce Studio can publish its loaded datasets to clients over an HTTP bridge on loopback. This document describes the bridge protocol: read-only dataset routes plus the probe measurement and chart commands used by KiCad. Wider expression evaluation and write-back remain covered by the L3/L4 follow-up.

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

Read routes are `GET` requests. Chart creation is a `POST` command. Unsupported methods on a known route return `405`.

| Method | Route | Returns |
| --- | --- | --- |
| `GET` | `/v1/health` | `{"status":"ok","protocol":1,"features":["measure","charts"]}` |
| `GET` | `/v1/windows` | Window id, title, project path, dataset count and active dataset id |
| `GET` | `/v1/windows/{window}/datasets` | Dataset descriptors |
| `GET` | `/v1/windows/{window}/datasets/{dataset}/measure?expression=&operation=&from=&to=&step=&revision=` | Scalar measurement result |
| `POST` | `/v1/windows/{window}/datasets/{dataset}/charts` | Create a chart from one or more expressions |
| `GET` | `/v1/windows/{window}/datasets/{dataset}/arrays/abscissa?revision=&offset=&count=` | NPY chunk of the abscissa |
| `GET` | `/v1/windows/{window}/datasets/{dataset}/arrays/{key}?revision=&offset=&count=` | NPY chunk of one signal |
| `GET` | `/v1/windows/{window}/datasets/{dataset}/fourier` | Fourier result tables |

### Window listing

`GET /v1/windows` returns:

```json
{
  "windows": [
    {"id": 1, "title": "board.kicad_sch", "project_path": "/path/to/project", "datasets": 2, "active_dataset": 0}
  ]
}
```

`project_path` is the schematic project directory a KiCad plugin window serves; standalone windows carry an empty string.

### Measurement query

`GET /v1/windows/{window}/datasets/{dataset}/measure`

Query parameters:

- `expression` (required): Xyce expression, such as `V(out)`, `I(R1)`, or `V(a,b)`. The KiCad probe translates a selected node using the same SPICE net-name sanitization as the KiCad SPICE netlist exporter (for example `Net-(R1-Pad2)` becomes `Net-_R1-Pad2_`). The probe actions require KiCad 11 or newer and reject older hosts before issuing schematic API commands.
- `operation`: `rms` is supported; other operations return `unsupported_operation` until added.
- `revision`: optional expected dataset revision; a stale value returns `409` with `X-Xyce-Revision`.
- `step`: optional step index.
- `from`, `to`: optional inclusive abscissa bounds.

The RMS operation computes the sample-based root mean square `sqrt(mean(|x|^2))` over the selected samples; complex signals use the squared magnitude.

Success response:

```json
{
  "expression": "V(out)",
  "operation": "rms",
  "value": 1.234,
  "unit": "V",
  "formatted": "1.234 V",
  "analysis": "TRANSIENT",
  "dataset": 3,
  "revision": 7,
  "step": null,
  "range": {"from": 0.0, "to": 0.01}
}
```

### Chart command

`POST /v1/windows/{window}/datasets/{dataset}/charts`

Request body:

```json
{"expressions": ["V(out)"], "mode": "add", "revision": 7}
```

`mode` defaults to `add`, which reuses the dataset's first XY chart and adds the expression without removing existing traces; `new_chart` creates a separate chart. The expression resolves through the dataset expression manager (adding a derived expression when needed) on the studio UI thread. The response names the chart:

```json
{"chart": {"index": 1, "kind": "xy", "expressions": ["V(out)"], "steps": [], "zoom": {"left": -1.0, "top": -1.0, "right": -1.0, "bottom": -1.0}}}
```

The chart command is not retried automatically by clients because repeating it creates another chart.

### Bridge errors

Error responses are JSON with an `error` message and, for the probe routes, a stable `code`:

| Status | Code examples | Meaning |
| --- | --- | --- |
| `400` | `invalid_request`, `unsupported_operation`, `measurement_failed` | Malformed parameters/body or unsupported operation |
| `404` | `not_found`, `expression_not_found` | Unknown window, dataset, or expression |
| `409` | `stale_revision` | Dataset revision changed; read `X-Xyce-Revision` and retry once |
| `503` | — | The studio UI thread did not answer in time |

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

The server binds `127.0.0.1:0`, so the port is assigned by the system. It starts when `StudioApp` runs unless `XYCE_STUDIO_IPC=0` and stops before the shell windows are released. The KiCad probe helper discovers it through the same discovery record and queries only the loopback endpoint with the same bearer token.

Dataset access is posted to the Albor UI thread. The first array request for a dataset materializes every expression once with `ExpressionBatch`; later chunks read an immutable snapshot. The snapshot keeps the owning `XyceOutputFile` alive, so a closed tab keeps serving an in-flight transfer from the cache. A rerun increments the revision; an in-flight request at the old revision returns `409` so the client refreshes instead of mixing two runs.

Snapshots are cached by `(window, dataset, revision)` with a 256 MB budget and least-recently-used eviction. A dataset change produces a new revision, which the client refreshes once.

## Versioning

The protocol version is `1` in the discovery record and `/v1/health`. A client must reject a different version instead of guessing. New routes are additive; `/v1/health` advertises `features` (`measure`, `charts`) so clients detect older bridges before calling probe routes. An incompatible payload change requires a new version.

WebSocket `/events` is planned for the JupyterLab extension and is not part of this protocol.
