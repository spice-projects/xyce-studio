from __future__ import annotations

import io
import json
import urllib.error
import urllib.request
from dataclasses import dataclass
from typing import Any

import numpy as np

from .discovery import PROTOCOL_VERSION, DiscoveryRecord, list_records
from .models import Dataset, Step

# the largest array chunk the client requests from the bridge
CHUNK_BYTES = 8 * 1024 * 1024

# the timeout one request waits for
REQUEST_TIMEOUT = 10.0

# the opener ignores proxies, because the bridge is loopback only
_OPENER = urllib.request.build_opener(urllib.request.ProxyHandler({}))


class BridgeError(Exception):

    def __init__(self, message: str, status: int | None = None) -> None:
        super().__init__(message)
        self.status = status


@dataclass(frozen=True)
class App:

    record: DiscoveryRecord

    @property
    def endpoint(self) -> str:
        return self.record.endpoint

    def _get(self, path: str) -> bytes:
        # the request carries the bearer token the discovery record published
        request = urllib.request.Request(f"{self.record.endpoint}{path}", headers={"Authorization": f"Bearer {self.record.token}"})
        # a busy ui thread is retried once, which covers the listing and array routes
        for attempt in range(2):
            # a refused request keeps the status the bridge reported
            try:
                with _OPENER.open(request, timeout=REQUEST_TIMEOUT) as response:
                    return response.read()
            except urllib.error.HTTPError as error:
                # release the error response before the caller handles the failure
                error.close()
                # a 503 reports the ui thread materializing a dataset
                if error.code == 503 and attempt == 0:
                    continue
                raise BridgeError(f"{path} returned HTTP {error.code}", status=error.code) from error
            except urllib.error.URLError as error:
                raise BridgeError(f"{self.record.endpoint} is unreachable: {error.reason}") from error
        raise BridgeError(f"{path} returned HTTP 503", status=503)

    def health(self) -> dict[str, Any]:
        # the health route proves the protocol the bridge speaks
        document = json.loads(self._get("/v1/health"))
        # a bridge of another protocol is not compatible
        if int(document.get("protocol", 0)) != PROTOCOL_VERSION:
            raise BridgeError(f"the bridge speaks protocol {document.get('protocol')}, the client needs {PROTOCOL_VERSION}")
        # hand out the health document
        return document

    def windows(self) -> list[dict[str, Any]]:
        # the window listing names the shells the app keeps
        document = json.loads(self._get("/v1/windows"))
        # hand out the windows
        return list(document.get("windows", []))

    def datasets(self, window_id: int) -> list[dict[str, Any]]:
        # the dataset listing names the datasets one window shows
        document = json.loads(self._get(f"/v1/windows/{window_id}/datasets"))
        # hand out the datasets
        return list(document.get("datasets", []))

    def fourier(self, window_id: int, dataset_id: int) -> list[dict[str, Any]]:
        # the Fourier route names the table blocks one dataset carries
        document = json.loads(self._get(f"/v1/windows/{window_id}/datasets/{dataset_id}/fourier"))
        # hand out the tables
        return list(document.get("tables", []))

    def array(self, window_id: int, dataset_id: int, key: str, dtype: np.dtype[Any], samples: int, revision: int) -> np.ndarray:
        # an empty array needs no request
        if samples <= 0:
            return np.empty(0, dtype=dtype)
        # the bytes one sample occupies
        itemsize = numpy_itemsize(dtype)
        # the samples one chunk carries
        chunk_samples = max(1, CHUNK_BYTES // itemsize)
        # the chunks the array is assembled from
        parts: list[np.ndarray] = []
        # read the array from the first sample
        offset = 0
        while offset < samples:
            # the samples this chunk carries
            count = min(chunk_samples, samples - offset)
            # the chunk route names the array, the revision and the slice
            path = f"/v1/windows/{window_id}/datasets/{dataset_id}/arrays/{key}?revision={revision}&offset={offset}&count={count}"
            # the npy payload the server returns
            body = self._get(path)
            # decode the payload without allowing pickled objects
            chunk = np.load(io.BytesIO(body), allow_pickle=False)
            # keep the chunk in the dtype the descriptor names
            parts.append(np.asarray(chunk, dtype=dtype))
            # advance to the next chunk
            offset += count
        # a single chunk is already the array
        if len(parts) == 1:
            return parts[0]
        # join the chunks into one contiguous array
        return np.concatenate(parts)


def numpy_itemsize(dtype: np.dtype[Any]) -> int:
    # the dtype reports its own item size
    return int(np.dtype(dtype).itemsize)


@dataclass(frozen=True)
class DatasetInfo:

    app: App

    window_id: int

    descriptor: dict[str, Any]

    @property
    def id(self) -> int:
        return int(self.descriptor["id"])

    @property
    def title(self) -> str:
        return str(self.descriptor["title"])

    def load(self, signals: list[str] | None = None, include_fourier: bool = True) -> Dataset:
        # load the dataset the listing described
        return load_dataset(app=self.app, window_id=self.window_id, dataset_id=self.id, signals=signals, include_fourier=include_fourier)


def list_apps() -> list[App]:
    # the apps that answer their health route
    apps: list[App] = []
    # probe every discovery record
    for record in list_records():
        # the app the record names
        app = App(record)
        # a stale record or a malformed answer names no running app
        try:
            app.health()
        except (BridgeError, ValueError, TypeError, AttributeError):
            continue
        # keep the reachable app
        apps.append(app)
    # hand out the apps
    return apps


def connect(app: App | None = None) -> App:
    # an explicit app wins
    if app is not None:
        return app
    # the newest running app answers the default request
    apps = list_apps()
    # a launch without a bridge has no app to load from
    if not apps:
        raise BridgeError("no running Xyce Studio with the live bridge found")
    # hand out the last app, which the discovery scan sorted by modification time then pid
    return apps[-1]


def list_datasets(app: App | None = None, window_id: int | None = None) -> list[DatasetInfo]:
    # the app the listing reads
    application = connect(app)
    # the windows the app keeps
    windows = application.windows()
    # a window id names the shell the listing reads
    if window_id is None:
        # an app without a window has nothing to list
        if not windows:
            raise BridgeError("the running app has no window")
        # read the first window
        window_id = int(windows[0]["id"])
    # the datasets the window shows
    descriptors = application.datasets(window_id)
    # wrap every descriptor with the app and window it came from
    return [DatasetInfo(app=application, window_id=window_id, descriptor=descriptor) for descriptor in descriptors]


def load_dataset(signals: list[str] | None = None, app: App | None = None, window_id: int | None = None, dataset_id: int | None = None, include_fourier: bool = True, retry: bool = True) -> Dataset:
    # the app the dataset reads
    application = connect(app)
    # the windows the app keeps
    windows = application.windows()
    # a window id names the shell the dataset reads
    if window_id is None:
        # an app without a window has nothing to load
        if not windows:
            raise BridgeError("the running app has no window")
        # read the first window
        window_id = int(windows[0]["id"])
    # the window the dataset belongs to
    window = next((entry for entry in windows if int(entry["id"]) == window_id), None)
    # a missing window names no dataset
    if window is None:
        raise BridgeError(f"window {window_id} is not open")
    # the datasets the window shows
    descriptors = application.datasets(window_id)
    # the dataset id defaults to the active dataset
    if dataset_id is None:
        active = int(window.get("active_dataset", -1))
        # the active dataset wins when the window still shows it
        if any(int(descriptor["id"]) == active for descriptor in descriptors):
            dataset_id = active
        # otherwise the first dataset is the default
        elif descriptors:
            dataset_id = int(descriptors[0]["id"])
        else:
            raise BridgeError(f"window {window_id} has no dataset")
    # the descriptor the listing read
    descriptor = next((entry for entry in descriptors if int(entry["id"]) == dataset_id), None)
    # a dataset the window no longer shows names no data
    if descriptor is None:
        raise BridgeError(f"dataset {dataset_id} is not open in window {window_id}")
    # a stale revision is retried once against the refreshed listing
    try:
        return _build_dataset(application, window_id, descriptor, signals, include_fourier)
    except BridgeError as error:
        # a rerun while the notebook reads is retried once against the refreshed listing
        if error.status == 409 and retry:
            return load_dataset(signals=signals, app=application, window_id=window_id, dataset_id=dataset_id, include_fourier=include_fourier, retry=False)
        # every other failure reaches the caller
        raise


def _build_dataset(app: App, window_id: int, descriptor: dict[str, Any], signals: list[str] | None, include_fourier: bool) -> Dataset:
    # the revision the listing read
    revision = int(descriptor["revision"])
    # the dataset identity
    dataset_id = int(descriptor["id"])
    # the abscissa descriptor
    abscissa_descriptor = descriptor["abscissa"]
    # the abscissa the steps slice
    abscissa = app.array(window_id, dataset_id, "abscissa", np.dtype(np.float64), int(abscissa_descriptor["samples"]), revision)
    # the signals the dataset offers by name
    available = {str(entry["name"]): entry for entry in descriptor.get("expressions", [])}
    # every signal when the caller names none
    names = list(available) if signals is None else list(signals)
    # the values the caller asked for
    values: dict[str, np.ndarray] = {}
    # read every requested signal
    for name in names:
        # a name the dataset does not carry is a caller error
        entry = available.get(name)
        if entry is None:
            raise BridgeError(f"dataset {dataset_id} has no signal {name}")
        # the dtype the bridge listed selects the array type
        dtype = np.dtype(np.complex128) if str(entry.get("dtype")) == "complex128" else np.dtype(np.float64)
        # read the signal
        values[name] = app.array(window_id, dataset_id, str(entry["key"]), dtype, int(entry["samples"]), revision)
    # the per-step views the ragged steps produce
    steps = _build_steps(descriptor, abscissa, values)
    # the Fourier tables the dataset carries
    fourier: list[dict[str, Any]] = []
    # fetch the tables only when the caller wants them
    if include_fourier and bool(descriptor.get("fourier_available")):
        fourier = app.fourier(window_id, dataset_id)
    # hand out the loaded dataset
    return Dataset(descriptor=descriptor, abscissa=abscissa, signals=values, steps=steps, fourier=fourier)


def _build_steps(descriptor: dict[str, Any], abscissa: np.ndarray, signals: dict[str, np.ndarray]) -> list[Step]:
    # the swept parameter metadata
    step_info = descriptor.get("step_info", {})
    # the step count the app reported
    step_count = int(step_info.get("count", 0))
    keys = list(step_info.get("keys", []))
    values = list(step_info.get("values", []))
    # the abscissa slices one step each
    abscissa_steps = list(descriptor.get("abscissa", {}).get("steps", []))
    # the slices every signal reported
    expression_steps = {str(entry["name"]): list(entry.get("steps", [])) for entry in descriptor.get("expressions", [])}
    # the steps under construction
    steps: list[Step] = []
    # build every step
    for index in range(step_count):
        # the swept values of this step
        parameters = {str(key): float(values[position][index]) for position, key in enumerate(keys) if position < len(values) and index < len(values[position])}
        # the abscissa slice this step reads
        start = int(abscissa_steps[index]["start"]) if index < len(abscissa_steps) else 0
        end = int(abscissa_steps[index]["end"]) if index < len(abscissa_steps) else int(abscissa.size)
        # the signals sliced to this step
        step_signals: dict[str, np.ndarray] = {}
        # every signal carries its own slices
        for name, signal in signals.items():
            slices = expression_steps.get(name, abscissa_steps)
            signal_start = int(slices[index]["start"]) if index < len(slices) else start
            signal_end = int(slices[index]["end"]) if index < len(slices) else end
            step_signals[name] = signal[signal_start:signal_end]
        # keep the step
        steps.append(Step(index=index, parameters=parameters, abscissa=abscissa[start:end], signals=step_signals))
    # hand out the steps
    return steps
