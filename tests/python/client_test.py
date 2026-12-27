import io
import json
import tempfile
import threading
import unittest
import urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from unittest.mock import patch

import numpy as np

from xyce_studio import BridgeError, list_apps, load_dataset, measure, plot


class FakeBridgeHandler(BaseHTTPRequestHandler):

    token = ""

    descriptor: dict = {}

    arrays: dict[str, np.ndarray] = {}

    fourier: list = []

    requests: list = []

    stale_once = False

    busy_once = False

    malformed_health = False

    measure_response: dict = {}

    plot_response: dict = {}

    last_post: tuple = ()

    measure_stale_once = False

    def do_POST(self) -> None:
        # the path and query the request names
        parsed = urllib.parse.urlsplit(self.path)
        # read the JSON body the command carries
        length = int(self.headers.get("Content-Length", "0"))
        body = json.loads(self.rfile.read(length).decode("utf-8"))
        # record the request so the test can inspect the token and body
        FakeBridgeHandler.last_post = (parsed.path, body, self.headers.get("Authorization"))
        # a request without the bearer token is refused
        if self.headers.get("Authorization") != f"Bearer {FakeBridgeHandler.token}":
            self._send_json(401, {"error": "unauthorized"})
            return
        # the chart creation route
        segments = [segment for segment in parsed.path.split("/") if segment]
        if len(segments) == 6 and segments[0:2] == ["v1", "windows"] and segments[3] == "datasets" and segments[5] == "charts":
            self._send_json(200, FakeBridgeHandler.plot_response)
            return
        # an unknown route names nothing
        self._send_json(404, {"error": "not found"})

    def do_GET(self) -> None:
        # the path and query the request names
        parsed = urllib.parse.urlsplit(self.path)
        # the query parameters the request carries
        query = dict(urllib.parse.parse_qsl(parsed.query))
        # record the request so the test can inspect the token
        FakeBridgeHandler.requests.append((parsed.path, query, self.headers.get("Authorization")))
        # a request without the bearer token is refused
        if self.headers.get("Authorization") != f"Bearer {FakeBridgeHandler.token}":
            self._send_json(401, {"error": "unauthorized"})
            return
        # the path segments the route matches
        segments = [segment for segment in parsed.path.split("/") if segment]
        # the health route proves the protocol
        if segments == ["v1", "health"]:
            # a port reused by another local service answers with a non-json body
            if FakeBridgeHandler.malformed_health:
                body = b"<html>not a bridge</html>"
                self.send_response(200)
                self.send_header("Content-Type", "text/html")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)
                return
            self._send_json(200, {"status": "ok", "protocol": 1, "features": ["measure", "charts"]})
            return
        # the first window listing reports a busy ui thread
        if FakeBridgeHandler.busy_once and segments == ["v1", "windows"]:
            FakeBridgeHandler.busy_once = False
            self._send_json(503, {"error": "ui thread unavailable"})
            return
        # the window listing names one window
        if segments == ["v1", "windows"]:
            self._send_json(200, {"windows": [{"id": 1, "title": "test", "datasets": 1, "active_dataset": 1}]})
            return
        # the dataset listing names the descriptor
        if len(segments) == 4 and segments[0:2] == ["v1", "windows"] and segments[3] == "datasets":
            self._send_json(200, {"datasets": [FakeBridgeHandler.descriptor]})
            return
        # the Fourier route names the tables
        if len(segments) == 6 and segments[0:2] == ["v1", "windows"] and segments[5] == "fourier":
            self._send_json(200, {"tables": FakeBridgeHandler.fourier})
            return
        # the measure route returns the configured measurement
        if len(segments) == 6 and segments[0:2] == ["v1", "windows"] and segments[5] == "measure":
            # simulate one rerun while the client measures an old revision
            if FakeBridgeHandler.measure_stale_once and query.get("revision") == "1":
                FakeBridgeHandler.measure_stale_once = False
                FakeBridgeHandler.descriptor["revision"] = 2
                self._send_json(409, {"error": "revision changed"}, {"X-Xyce-Revision": "2"})
                return
            self._send_json(200, FakeBridgeHandler.measure_response)
            return
        # the array route slices the requested chunk
        if len(segments) == 7 and segments[0:2] == ["v1", "windows"] and segments[5] == "arrays":
            # the revision the client read
            revision = int(query.get("revision", "0"))
            # simulate one rerun while the client reads
            if FakeBridgeHandler.stale_once and revision == 1:
                FakeBridgeHandler.stale_once = False
                FakeBridgeHandler.descriptor["revision"] = 2
                self._send_json(409, {"error": "revision changed"}, {"X-Xyce-Revision": "2"})
                return
            # the slice the request names
            offset = int(query.get("offset", "0"))
            count = int(query.get("count", "0"))
            values = FakeBridgeHandler.arrays[segments[6]]
            chunk = values[offset:offset + count]
            # encode the chunk as npy
            buffer = io.BytesIO()
            np.save(buffer, chunk)
            body = buffer.getvalue()
            # send the npy payload
            self.send_response(200)
            self.send_header("Content-Type", "application/x-npy")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        # an unknown route names nothing
        self._send_json(404, {"error": "not found"})

    def _send_json(self, status: int, document: dict, headers: dict | None = None) -> None:
        # the encoded document
        body = json.dumps(document).encode("utf-8")
        # send the status and the json headers
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        for key, value in (headers or {}).items():
            self.send_header(key, value)
        self.end_headers()
        # send the document
        self.wfile.write(body)

    def log_message(self, format: str, *args: object) -> None:
        # the scenario reports its own failures
        return


class XyceStudioClientChecks(unittest.TestCase):

    def setUp(self) -> None:
        # arrange: a temporary discovery directory
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        # arrange: a fake bridge on a loopback port
        self.server = ThreadingHTTPServer(("127.0.0.1", 0), FakeBridgeHandler)
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()
        self.addCleanup(self.thread.join)
        self.addCleanup(self.server.shutdown)
        self.addCleanup(self.server.server_close)
        # reset the handler state
        FakeBridgeHandler.token = "test-token"
        FakeBridgeHandler.requests = []
        FakeBridgeHandler.stale_once = False
        FakeBridgeHandler.busy_once = False
        FakeBridgeHandler.malformed_health = False
        FakeBridgeHandler.fourier = []
        FakeBridgeHandler.measure_response = {}
        FakeBridgeHandler.plot_response = {}
        FakeBridgeHandler.last_post = ()
        FakeBridgeHandler.measure_stale_once = False
        # publish the discovery record the client reads
        record = {"protocol": 1, "endpoint": f"http://127.0.0.1:{self.server.server_port}", "token": "test-token", "pid": 1234}
        Path(self.directory.name, "1234.json").write_text(json.dumps(record), encoding="utf-8")
        # point the client at the temporary directory
        self.environment = patch.dict("os.environ", {"XYCE_STUDIO_IPC_DIR": self.directory.name})
        self.environment.start()
        self.addCleanup(self.environment.stop)

    def test_loads_a_real_dataset_from_the_live_bridge(self) -> None:
        # arrange: a three-sample real dataset
        FakeBridgeHandler.descriptor = {"id": 1, "title": "tran", "kind": "xy", "plot_type": "TRANSIENT", "abscissa_scale": "LINEAR", "is_complex": False, "revision": 1, "source": {"file": "", "temp": False}, "step_info": {"count": 1, "keys": [], "values": []}, "abscissa": {"key": "abscissa", "name": "time", "unit": "s", "dtype": "float64", "samples": 3, "steps": [{"start": 0, "end": 3}]}, "expressions": [{"key": "signal_0000", "name": "V(1)", "unit": "V", "dtype": "float64", "complex": False, "samples": 3, "steps": [{"start": 0, "end": 3}]}], "charts": [{"kind": "xy", "expressions": ["V(1)"], "steps": [0], "zoom": {"left": -1, "top": -1, "right": -1, "bottom": -1}}], "fourier_available": False}
        FakeBridgeHandler.arrays = {"abscissa": np.array([0.0, 1.0, 2.0]), "signal_0000": np.array([3.0, 4.0, 5.0])}
        # act: load the dataset with a small chunk so the client reassembles it
        with patch("xyce_studio.client.CHUNK_BYTES", 16):
            dataset = load_dataset()
        # assert: the dataset carries the listing and the values
        self.assertEqual(dataset.title, "tran")
        self.assertEqual(dataset.id, 1)
        self.assertEqual(dataset.revision, 1)
        self.assertEqual(dataset.abscissa_name, "time")
        self.assertEqual(dataset.abscissa_unit, "s")
        np.testing.assert_array_equal(dataset.abscissa, [0.0, 1.0, 2.0])
        np.testing.assert_array_equal(dataset.signals["V(1)"], [3.0, 4.0, 5.0])
        self.assertEqual(len(dataset.steps), 1)
        np.testing.assert_array_equal(dataset.steps[0].abscissa, [0.0, 1.0, 2.0])
        np.testing.assert_array_equal(dataset.steps[0].signals["V(1)"], [3.0, 4.0, 5.0])
        self.assertEqual(dataset.charts[0]["expressions"], ["V(1)"])
        self.assertTrue(all(request[2] == "Bearer test-token" for request in FakeBridgeHandler.requests))

    def test_loads_a_complex_signal_with_ragged_steps(self) -> None:
        # arrange: a two-step dataset whose second step carries three samples
        FakeBridgeHandler.descriptor = {"id": 1, "title": "ac", "kind": "xy", "plot_type": "AC", "abscissa_scale": "DECADE", "is_complex": True, "revision": 1, "source": {"file": "", "temp": True}, "step_info": {"count": 2, "keys": ["R1"], "values": [[100.0, 200.0]]}, "abscissa": {"key": "abscissa", "name": "frequency", "unit": "Hz", "dtype": "float64", "samples": 5, "steps": [{"start": 0, "end": 2}, {"start": 2, "end": 5}]}, "expressions": [{"key": "signal_0000", "name": "I(V1)", "unit": "A", "dtype": "complex128", "complex": True, "samples": 5, "steps": [{"start": 0, "end": 2}, {"start": 2, "end": 5}]}], "charts": [], "fourier_available": True}
        FakeBridgeHandler.arrays = {"abscissa": np.array([1.0, 2.0, 3.0, 4.0, 5.0]), "signal_0000": np.array([1.0 + 2.0j, 3.0 + 4.0j, 5.0 + 6.0j, 7.0 + 8.0j, 9.0 + 10.0j])}
        FakeBridgeHandler.fourier = [{"signal": "I(V1)", "step": "", "thd": "1.0 %", "harmonics": "2", "gridsize": "200", "interpolation": "Cubic Spline", "rows": []}]
        # act: load the dataset with a chunk smaller than one sample pair
        with patch("xyce_studio.client.CHUNK_BYTES", 24):
            dataset = load_dataset()
        # assert: the complex values and the ragged steps survive
        self.assertTrue(dataset.is_complex)
        self.assertEqual(dataset.signals["I(V1)"].dtype, np.dtype(np.complex128))
        np.testing.assert_array_equal(dataset.signals["I(V1)"], [1.0 + 2.0j, 3.0 + 4.0j, 5.0 + 6.0j, 7.0 + 8.0j, 9.0 + 10.0j])
        self.assertEqual(len(dataset.steps), 2)
        self.assertEqual(dataset.steps[0].parameters, {"R1": 100.0})
        self.assertEqual(dataset.steps[1].parameters, {"R1": 200.0})
        np.testing.assert_array_equal(dataset.steps[0].abscissa, [1.0, 2.0])
        np.testing.assert_array_equal(dataset.steps[0].signals["I(V1)"], [1.0 + 2.0j, 3.0 + 4.0j])
        np.testing.assert_array_equal(dataset.steps[1].abscissa, [3.0, 4.0, 5.0])
        np.testing.assert_array_equal(dataset.steps[1].signals["I(V1)"], [5.0 + 6.0j, 7.0 + 8.0j, 9.0 + 10.0j])
        self.assertEqual(dataset.fourier[0]["signal"], "I(V1)")

    def test_refuses_a_signal_the_dataset_does_not_carry(self) -> None:
        # arrange: a one-signal dataset
        FakeBridgeHandler.descriptor = {"id": 1, "title": "tran", "kind": "xy", "plot_type": "TRANSIENT", "abscissa_scale": "LINEAR", "is_complex": False, "revision": 1, "source": {"file": "", "temp": False}, "step_info": {"count": 1, "keys": [], "values": []}, "abscissa": {"key": "abscissa", "name": "time", "unit": "s", "dtype": "float64", "samples": 1, "steps": [{"start": 0, "end": 1}]}, "expressions": [{"key": "signal_0000", "name": "V(1)", "unit": "V", "dtype": "float64", "complex": False, "samples": 1, "steps": [{"start": 0, "end": 1}]}], "charts": [], "fourier_available": False}
        FakeBridgeHandler.arrays = {"abscissa": np.array([0.0]), "signal_0000": np.array([1.0])}
        # act / assert: the unknown signal is refused
        with self.assertRaises(BridgeError):
            load_dataset(signals=["V(9)"])

    def test_retries_a_busy_ui_thread_once(self) -> None:
        # arrange: a bridge whose first window listing reports a busy ui thread
        FakeBridgeHandler.descriptor = {"id": 1, "title": "tran", "kind": "xy", "plot_type": "TRANSIENT", "abscissa_scale": "LINEAR", "is_complex": False, "revision": 1, "source": {"file": "", "temp": False}, "step_info": {"count": 1, "keys": [], "values": []}, "abscissa": {"key": "abscissa", "name": "time", "unit": "s", "dtype": "float64", "samples": 1, "steps": [{"start": 0, "end": 1}]}, "expressions": [{"key": "signal_0000", "name": "V(1)", "unit": "V", "dtype": "float64", "complex": False, "samples": 1, "steps": [{"start": 0, "end": 1}]}], "charts": [], "fourier_available": False}
        FakeBridgeHandler.arrays = {"abscissa": np.array([0.0]), "signal_0000": np.array([1.0])}
        FakeBridgeHandler.busy_once = True
        # act: load the dataset, which retries the failed listing
        dataset = load_dataset()
        # assert: the retry reaches the dataset
        self.assertEqual(dataset.title, "tran")

    def test_ignores_a_malformed_health_answer(self) -> None:
        # arrange: a discovery record whose port answers with a non-json body
        FakeBridgeHandler.malformed_health = True
        # act / assert: the probe skips the record and no app is available
        self.assertEqual(list_apps(), [])
        with self.assertRaises(BridgeError):
            load_dataset()

    def test_retries_a_stale_revision_once(self) -> None:
        # arrange: a bridge that reruns while the client reads
        FakeBridgeHandler.descriptor = {"id": 1, "title": "tran", "kind": "xy", "plot_type": "TRANSIENT", "abscissa_scale": "LINEAR", "is_complex": False, "revision": 1, "source": {"file": "", "temp": False}, "step_info": {"count": 1, "keys": [], "values": []}, "abscissa": {"key": "abscissa", "name": "time", "unit": "s", "dtype": "float64", "samples": 1, "steps": [{"start": 0, "end": 1}]}, "expressions": [{"key": "signal_0000", "name": "V(1)", "unit": "V", "dtype": "float64", "complex": False, "samples": 1, "steps": [{"start": 0, "end": 1}]}], "charts": [], "fourier_available": False}
        FakeBridgeHandler.arrays = {"abscissa": np.array([0.0]), "signal_0000": np.array([1.0])}
        FakeBridgeHandler.stale_once = True
        # act: load the dataset, which retries against the refreshed listing
        dataset = load_dataset()
        # assert: the retry returns the new revision
        self.assertEqual(dataset.revision, 2)

    def test_measure_queries_the_dataset_measure_route(self) -> None:
        # arrange: a dataset descriptor and a configured measurement answer
        FakeBridgeHandler.descriptor = {"id": 1, "title": "tran", "kind": "xy", "plot_type": "TRANSIENT", "abscissa_scale": "LINEAR", "is_complex": False, "revision": 4, "source": {"file": "", "temp": False}, "step_info": {"count": 1, "keys": [], "values": []}, "abscissa": {"key": "abscissa", "name": "time", "unit": "s", "dtype": "float64", "samples": 1, "steps": [{"start": 0, "end": 1}]}, "expressions": [{"key": "signal_0000", "name": "V(out)", "unit": "V", "dtype": "float64", "complex": False, "samples": 1, "steps": [{"start": 0, "end": 1}]}], "charts": [], "fourier_available": False}
        FakeBridgeHandler.measure_response = {"expression": "V(out)", "operation": "rms", "value": 2.5, "unit": "V", "formatted": "2.5 V", "analysis": "TRANSIENT", "dataset": 1, "revision": 4, "step": None, "range": {"from": None, "to": None}}
        # act: request a measurement through the module helper
        result = measure("V(out) * 2", operation="rms", step=0, from_value=0.0, to=2.0)
        # assert: the response decodes and the route receives the encoded parameters
        self.assertEqual(result["value"], 2.5)
        self.assertEqual(result["unit"], "V")
        path, query, authorization = FakeBridgeHandler.requests[-1]
        self.assertEqual(path, "/v1/windows/1/datasets/1/measure")
        self.assertEqual(query["expression"], "V(out) * 2")
        self.assertEqual(query["operation"], "rms")
        self.assertEqual(query["step"], "0")
        self.assertEqual(query["from"], "0.0")
        self.assertEqual(query["to"], "2.0")
        self.assertEqual(query["revision"], "4")
        self.assertEqual(authorization, "Bearer test-token")

    def test_measure_retries_a_stale_revision_once_and_propagates_a_pinned_conflict(self) -> None:
        # arrange: a dataset descriptor and a simulated rerun during the measurement
        FakeBridgeHandler.descriptor = {"id": 1, "title": "tran", "kind": "xy", "plot_type": "TRANSIENT", "abscissa_scale": "LINEAR", "is_complex": False, "revision": 1, "source": {"file": "", "temp": False}, "step_info": {"count": 1, "keys": [], "values": []}, "abscissa": {"key": "abscissa", "name": "time", "unit": "s", "dtype": "float64", "samples": 1, "steps": [{"start": 0, "end": 1}]}, "expressions": [{"key": "signal_0000", "name": "V(out)", "unit": "V", "dtype": "float64", "complex": False, "samples": 1, "steps": [{"start": 0, "end": 1}]}], "charts": [], "fourier_available": False}
        FakeBridgeHandler.measure_stale_once = True
        FakeBridgeHandler.measure_response = {"expression": "V(out)", "operation": "rms", "value": 3.0, "unit": "V", "formatted": "3.0 V", "analysis": "TRANSIENT", "dataset": 1, "revision": 2, "step": None, "range": {"from": None, "to": None}}
        # act: measure without pinning the revision
        result = measure("V(out)")
        # assert: the stale revision was refreshed and retried once
        self.assertEqual(result["value"], 3.0)
        self.assertEqual(result["revision"], 2)
        # arrange: another rerun while the caller pins the old revision
        FakeBridgeHandler.descriptor["revision"] = 1
        FakeBridgeHandler.measure_stale_once = True
        # act / assert: a pinned revision reports the conflict
        with self.assertRaises(BridgeError) as conflict:
            measure("V(out)", revision=1)
        self.assertEqual(conflict.exception.status, 409)
        # act / assert: the app advertises its command features
        self.assertEqual(list_apps()[0].features(), ["measure", "charts"])

    def test_plot_posts_the_chart_command(self) -> None:
        # arrange: a dataset descriptor and a configured chart answer
        FakeBridgeHandler.descriptor = {"id": 1, "title": "tran", "kind": "xy", "plot_type": "TRANSIENT", "abscissa_scale": "LINEAR", "is_complex": False, "revision": 4, "source": {"file": "", "temp": False}, "step_info": {"count": 1, "keys": [], "values": []}, "abscissa": {"key": "abscissa", "name": "time", "unit": "s", "dtype": "float64", "samples": 1, "steps": [{"start": 0, "end": 1}]}, "expressions": [{"key": "signal_0000", "name": "V(out)", "unit": "V", "dtype": "float64", "complex": False, "samples": 1, "steps": [{"start": 0, "end": 1}]}], "charts": [], "fourier_available": False}
        FakeBridgeHandler.plot_response = {"chart": {"index": 2, "kind": "xy", "expressions": ["V(out) * 2"], "steps": [], "zoom": {"left": -1, "top": -1, "right": -1, "bottom": -1}}}
        # act: request a new chart through the module helper
        result = plot(["V(out) * 2"])
        # assert: the command carries the encoded dataset and expression body
        self.assertEqual(result["index"], 2)
        self.assertEqual(result["expressions"], ["V(out) * 2"])
        path, body, authorization = FakeBridgeHandler.last_post
        self.assertEqual(path, "/v1/windows/1/datasets/1/charts")
        self.assertEqual(body, {"expressions": ["V(out) * 2"], "mode": "add", "revision": 4})
        self.assertEqual(authorization, "Bearer test-token")

    def test_ignores_a_stale_discovery_record(self) -> None:
        # arrange: a record that names no live bridge
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        Path(directory.name, "999.json").write_text(json.dumps({"protocol": 1, "endpoint": "http://127.0.0.1:1", "token": "x", "pid": 999}), encoding="utf-8")
        # act / assert: the unreachable record is skipped
        with patch.dict("os.environ", {"XYCE_STUDIO_IPC_DIR": directory.name}):
            self.assertEqual(list_apps(), [])
            with self.assertRaises(BridgeError):
                load_dataset()
