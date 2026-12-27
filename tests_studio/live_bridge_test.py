import array
import json
import os
import struct
import sys
import tempfile
import time
import unittest
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

from albor_automation import TestSession, expect, launch


class LiveBridgeChecks(unittest.TestCase):
    # the running app publishes its live datasets to the Python client over loopback

    def test_the_bridge_lists_a_loaded_dataset_and_serves_its_arrays(self) -> None:
        # arrange: a dataset argument and an isolated discovery directory
        dataset = Path(__file__).resolve().parents[1] / "tests_studio" / "fixtures" / "tran-simple-01.csv"
        with tempfile.TemporaryDirectory() as scratch:
            # the configuration root the discovery record lands under
            config = Path(scratch) / "config"
            with TestSession(launch(args=["--dataset", str(dataset)], env={"XDG_CONFIG_HOME": str(config)}), self.id()) as app:
                # act: wait for the discovery record the bridge publishes
                ipc = config / "xyce-studio" / "ipc"
                app.wait_for_condition(lambda: ipc.exists() and len(list(ipc.glob("*.json"))) == 1, timeout=10.0, message="expected the live bridge discovery record")
                record = json.loads(next(ipc.glob("*.json")).read_text())
                # the bearer token and endpoint the record names
                authorization = "Bearer " + record["token"]
                endpoint = record["endpoint"]
                # the window and dataset the bridge lists
                windows_request = urllib.request.Request(endpoint + "/v1/windows", headers={"Authorization": authorization})
                with urllib.request.urlopen(windows_request, timeout=5.0) as response:
                    windows = json.loads(response.read())
                window = windows["windows"][0]
                datasets_request = urllib.request.Request(f"{endpoint}/v1/windows/{window['id']}/datasets", headers={"Authorization": authorization})
                with urllib.request.urlopen(datasets_request, timeout=5.0) as response:
                    datasets = json.loads(response.read())["datasets"]
                descriptor = datasets[0]
                # assert: the listing names the CSV signals and their abscissa
                self.assertEqual(window["datasets"], 1)
                self.assertEqual(window["active_dataset"], descriptor["id"])
                self.assertEqual(descriptor["title"], "tran-simple-01")
                self.assertEqual(descriptor["plot_type"], "TRANSIENT")
                self.assertEqual(descriptor["abscissa"]["name"], "TIME")
                self.assertEqual([entry["name"] for entry in descriptor["expressions"]], ["V(1)", "V(2)"])
                self.assertFalse(descriptor["source"]["temp"])
                # act: read the first signal chunk
                array_request = urllib.request.Request(f"{endpoint}/v1/windows/{window['id']}/datasets/{descriptor['id']}/arrays/{descriptor['expressions'][0]['key']}?revision={descriptor['revision']}&offset=0&count=3", headers={"Authorization": authorization})
                with urllib.request.urlopen(array_request, timeout=5.0) as response:
                    payload = response.read()
                # assert: the chunk is an npy payload with the first samples
                self.assertEqual(payload[:6], b"\x93NUMPY")
                header_length = struct.unpack("<H", payload[8:10])[0]
                header = payload[10:10 + header_length].decode("ascii")
                self.assertIn("'shape': (3,)", header)
                values = array.array("d")
                values.frombytes(payload[10 + header_length:])
                if sys.byteorder == "big":
                    values.byteswap()
                self.assertEqual(list(values), [0.0, 4.8, 5.1])
                # act: show the netlist tab, which hides the chart body
                app.get_by_id("document_tabs").click("select-tab-0")
                app.wait_for_condition(lambda: "active: Netlist" in app.get_by_id("document_tabs").node()["name"], timeout=5.0, message="expected the netlist tab to become active")
                # assert: the window reports no active dataset while the netlist shows
                with urllib.request.urlopen(windows_request, timeout=5.0) as response:
                    hidden = json.loads(response.read())
                self.assertEqual(hidden["windows"][0]["active_dataset"], -1)
                # assert: a request without the token is refused
                with self.assertRaises(urllib.error.HTTPError) as refused:
                    urllib.request.urlopen(endpoint + "/v1/health", timeout=5.0)
                self.assertEqual(refused.exception.code, 401)

    def test_the_bridge_serves_an_in_memory_fft_tab(self) -> None:
        # arrange: a transient dataset whose FFT tab has no backing file
        dataset = Path(__file__).resolve().parents[1] / "tests_studio" / "fixtures" / "tran-simple-01.csv"
        with tempfile.TemporaryDirectory() as scratch:
            # the configuration root the discovery record lands under
            config = Path(scratch) / "config"
            with TestSession(launch(args=["--dataset", str(dataset)], env={"XDG_CONFIG_HOME": str(config)}), self.id()) as app:
                # act: compute the FFT over both signals
                chart = app.get_by_id("charts_view")
                chart.wait_for_exists()
                chart.click("chart-0-calculate-fft")
                app.get_by_id("fft_ok").wait_for_exists()
                app.get_by_id("fft_card_0").click("toggle")
                app.get_by_id("fft_card_1").click("toggle")
                app.get_by_id("fft_ok").click()
                app.get_by_id("fft_ok").wait_for_gone()
                # wait for the bridge record
                ipc = config / "xyce-studio" / "ipc"
                app.wait_for_condition(lambda: ipc.exists() and len(list(ipc.glob("*.json"))) == 1, timeout=10.0, message="expected the live bridge discovery record")
                record = json.loads(next(ipc.glob("*.json")).read_text())
                authorization = "Bearer " + record["token"]
                # the windows and datasets the bridge lists
                windows_request = urllib.request.Request(record["endpoint"] + "/v1/windows", headers={"Authorization": authorization})
                with urllib.request.urlopen(windows_request, timeout=5.0) as response:
                    windows = json.loads(response.read())
                window = windows["windows"][0]
                datasets_request = urllib.request.Request(f"{record['endpoint']}/v1/windows/{window['id']}/datasets", headers={"Authorization": authorization})
                with urllib.request.urlopen(datasets_request, timeout=5.0) as response:
                    datasets = json.loads(response.read())["datasets"]
                # assert: the FFT tab is listed with no source file
                fft = next(entry for entry in datasets if entry["title"].startswith("FFT:"))
                self.assertEqual(fft["source"]["file"], "")
                self.assertFalse(fft["source"]["temp"])
                self.assertGreaterEqual(len(fft["expressions"]), 1)
                # act: read the FFT signal chunk
                fft_request = urllib.request.Request(f"{record['endpoint']}/v1/windows/{window['id']}/datasets/{fft['id']}/arrays/{fft['expressions'][0]['key']}?revision={fft['revision']}&offset=0&count=2", headers={"Authorization": authorization})
                with urllib.request.urlopen(fft_request, timeout=5.0) as response:
                    fft_payload = response.read()
                # assert: the in-memory signal is served as an npy chunk
                self.assertEqual(fft_payload[:6], b"\x93NUMPY")

    def test_the_bridge_serves_a_temp_run_dataset(self) -> None:
        # arrange: a fake Xyce that writes a csv analysis output beside its netlist
        with tempfile.TemporaryDirectory() as scratch:
            # the netlist the run simulates
            netlist = Path(scratch) / "tran.cir"
            netlist.write_text("R1 1 0 1k\n.TRAN 1m 10m\n.PRINT TRAN FORMAT=CSV V(1)\n.END\n")
            # the configuration root the discovery record lands under
            config = Path(scratch) / "config"
            with TestSession(launch(args=["--xyce", os.environ["ALBOR_FAKE_XYCE"], "--netlist", str(netlist)], env={"XDG_CONFIG_HOME": str(config), "XYCE_FAKE_CSV": "TIME,V(1)|0,0|1,1|2,2", "XYCE_FAKE_STDOUT": "Simulation completed."}), self.id()) as app:
                # act: run the simulation
                app.get_by_id("main_run").click()
                expect(app.get_by_id("main_status")).to_have_name("Simulation finished", timeout=30.0)
                # wait for the bridge record
                ipc = config / "xyce-studio" / "ipc"
                app.wait_for_condition(lambda: ipc.exists() and len(list(ipc.glob("*.json"))) == 1, timeout=10.0, message="expected the live bridge discovery record")
                record = json.loads(next(ipc.glob("*.json")).read_text())
                authorization = "Bearer " + record["token"]
                # the datasets the run produced
                windows_request = urllib.request.Request(record["endpoint"] + "/v1/windows", headers={"Authorization": authorization})
                with urllib.request.urlopen(windows_request, timeout=5.0) as response:
                    windows = json.loads(response.read())
                window = windows["windows"][0]
                datasets_request = urllib.request.Request(f"{record['endpoint']}/v1/windows/{window['id']}/datasets", headers={"Authorization": authorization})
                with urllib.request.urlopen(datasets_request, timeout=5.0) as response:
                    datasets = json.loads(response.read())["datasets"]
                # assert: the run dataset is owned by the private run directory
                dataset = next(entry for entry in datasets if entry["source"]["temp"])
                self.assertTrue(dataset["source"]["file"])
                self.assertGreaterEqual(len(dataset["expressions"]), 1)
                # act: read the run signal chunk while the private directory is live
                run_request = urllib.request.Request(f"{record['endpoint']}/v1/windows/{window['id']}/datasets/{dataset['id']}/arrays/{dataset['expressions'][0]['key']}?revision={dataset['revision']}&offset=0&count=2", headers={"Authorization": authorization})
                with urllib.request.urlopen(run_request, timeout=5.0) as response:
                    run_payload = response.read()
                # assert: the temp-run signal is served as an npy chunk
                self.assertEqual(run_payload[:6], b"\x93NUMPY")

    def test_the_bridge_serves_the_fourier_tables(self) -> None:
        # arrange: a Fourier output and an isolated discovery directory
        dataset = Path(__file__).resolve().parents[1] / "tests_studio" / "fixtures" / "four-simple-01.four0"
        with tempfile.TemporaryDirectory() as scratch:
            # the configuration root the discovery record lands under
            config = Path(scratch) / "config"
            with TestSession(launch(args=["--dataset", str(dataset)], env={"XDG_CONFIG_HOME": str(config)}), self.id()) as app:
                # act: wait for the bridge record and list the dataset
                ipc = config / "xyce-studio" / "ipc"
                app.wait_for_condition(lambda: ipc.exists() and len(list(ipc.glob("*.json"))) == 1, timeout=10.0, message="expected the live bridge discovery record")
                record = json.loads(next(ipc.glob("*.json")).read_text())
                authorization = "Bearer " + record["token"]
                windows_request = urllib.request.Request(record["endpoint"] + "/v1/windows", headers={"Authorization": authorization})
                with urllib.request.urlopen(windows_request, timeout=5.0) as response:
                    windows = json.loads(response.read())
                window = windows["windows"][0]
                datasets_request = urllib.request.Request(f"{record['endpoint']}/v1/windows/{window['id']}/datasets", headers={"Authorization": authorization})
                with urllib.request.urlopen(datasets_request, timeout=5.0) as response:
                    descriptor = json.loads(response.read())["datasets"][0]
                # assert: the dataset reports its Fourier tables
                self.assertTrue(descriptor["fourier_available"])
                fourier_request = urllib.request.Request(f"{record['endpoint']}/v1/windows/{window['id']}/datasets/{descriptor['id']}/fourier", headers={"Authorization": authorization})
                with urllib.request.urlopen(fourier_request, timeout=5.0) as response:
                    tables = json.loads(response.read())["tables"]
                self.assertGreaterEqual(len(tables), 1)
                self.assertIn("signal", tables[0])

    def test_the_bridge_serves_a_complex_touchstone_array(self) -> None:
        # arrange: a touchstone dataset whose s parameter values are complex
        dataset = Path(__file__).resolve().parents[1] / "tests_studio" / "fixtures" / "lin-simple-01.s2p"
        with tempfile.TemporaryDirectory() as scratch:
            # the configuration root the discovery record lands under
            config = Path(scratch) / "config"
            with TestSession(launch(args=["--dataset", str(dataset)], env={"XDG_CONFIG_HOME": str(config)}), self.id()) as app:
                # act: wait for the bridge and list the dataset
                ipc = config / "xyce-studio" / "ipc"
                app.wait_for_condition(lambda: ipc.exists() and len(list(ipc.glob("*.json"))) == 1, timeout=10.0, message="expected the live bridge discovery record")
                record = json.loads(next(ipc.glob("*.json")).read_text())
                authorization = "Bearer " + record["token"]
                windows_request = urllib.request.Request(record["endpoint"] + "/v1/windows", headers={"Authorization": authorization})
                with urllib.request.urlopen(windows_request, timeout=5.0) as response:
                    windows = json.loads(response.read())
                window = windows["windows"][0]
                datasets_request = urllib.request.Request(f"{record['endpoint']}/v1/windows/{window['id']}/datasets", headers={"Authorization": authorization})
                with urllib.request.urlopen(datasets_request, timeout=5.0) as response:
                    descriptor = json.loads(response.read())["datasets"][0]
                # assert: the touchstone dataset lists complex s parameters
                self.assertTrue(descriptor["is_complex"])
                self.assertEqual(descriptor["expressions"][0]["dtype"], "complex128")
                self.assertEqual(descriptor["expressions"][0]["name"], "S11")
                # act: read the first complex array
                array_request = urllib.request.Request(f"{record['endpoint']}/v1/windows/{window['id']}/datasets/{descriptor['id']}/arrays/{descriptor['expressions'][0]['key']}?revision={descriptor['revision']}&offset=0&count=4", headers={"Authorization": authorization})
                with urllib.request.urlopen(array_request, timeout=5.0) as response:
                    payload = response.read()
                # assert: the payload is complex128 and carries the first reflection coefficient
                header_length = struct.unpack("<H", payload[8:10])[0]
                self.assertIn("'<c16'", payload[10:10 + header_length].decode("ascii"))
                self.assertEqual(len(payload), 10 + header_length + 4 * 16)
                self.assertEqual(struct.unpack("<2d", payload[10 + header_length:10 + header_length + 16]), (0.2, 0.0))

    def test_the_bridge_serves_a_stepped_array(self) -> None:
        # arrange: a two-step csv output
        dataset = Path(__file__).resolve().parents[1] / "tests_studio" / "fixtures" / "tran-stepped-01.csv"
        with tempfile.TemporaryDirectory() as scratch:
            # the configuration root the discovery record lands under
            config = Path(scratch) / "config"
            with TestSession(launch(args=["--dataset", str(dataset)], env={"XDG_CONFIG_HOME": str(config)}), self.id()) as app:
                # act: wait for the bridge and list the dataset
                ipc = config / "xyce-studio" / "ipc"
                app.wait_for_condition(lambda: ipc.exists() and len(list(ipc.glob("*.json"))) == 1, timeout=10.0, message="expected the live bridge discovery record")
                record = json.loads(next(ipc.glob("*.json")).read_text())
                authorization = "Bearer " + record["token"]
                windows_request = urllib.request.Request(record["endpoint"] + "/v1/windows", headers={"Authorization": authorization})
                with urllib.request.urlopen(windows_request, timeout=5.0) as response:
                    windows = json.loads(response.read())
                window = windows["windows"][0]
                datasets_request = urllib.request.Request(f"{record['endpoint']}/v1/windows/{window['id']}/datasets", headers={"Authorization": authorization})
                with urllib.request.urlopen(datasets_request, timeout=5.0) as response:
                    descriptor = json.loads(response.read())["datasets"][0]
                # assert: the two step slices cover the concatenated array
                self.assertEqual(descriptor["step_info"]["count"], 2)
                self.assertEqual([entry["start"] for entry in descriptor["abscissa"]["steps"]], [0, 11])
                self.assertEqual([entry["end"] for entry in descriptor["abscissa"]["steps"]], [11, 22])
                # act: read the concatenated signal
                array_request = urllib.request.Request(f"{record['endpoint']}/v1/windows/{window['id']}/datasets/{descriptor['id']}/arrays/{descriptor['expressions'][0]['key']}?revision={descriptor['revision']}&offset=0&count=22", headers={"Authorization": authorization})
                with urllib.request.urlopen(array_request, timeout=5.0) as response:
                    payload = response.read()
                    total = response.headers["X-Xyce-Total-Samples"]
                # assert: the payload carries both steps in one array
                header_length = struct.unpack("<H", payload[8:10])[0]
                self.assertEqual(total, "22")
                self.assertIn("'shape': (22,)", payload[10:10 + header_length].decode("ascii"))
                self.assertEqual(len(payload), 10 + header_length + 22 * 8)

    def test_a_snapshot_survives_the_dataset_close(self) -> None:
        # arrange: a loaded dataset and an isolated discovery directory
        dataset = Path(__file__).resolve().parents[1] / "tests_studio" / "fixtures" / "tran-simple-01.csv"
        with tempfile.TemporaryDirectory() as scratch:
            # the configuration root the discovery record lands under
            config = Path(scratch) / "config"
            with TestSession(launch(args=["--dataset", str(dataset)], env={"XDG_CONFIG_HOME": str(config)}), self.id()) as app:
                # act: wait for the bridge and read the dataset descriptor
                ipc = config / "xyce-studio" / "ipc"
                app.wait_for_condition(lambda: ipc.exists() and len(list(ipc.glob("*.json"))) == 1, timeout=10.0, message="expected the live bridge discovery record")
                record = json.loads(next(ipc.glob("*.json")).read_text())
                authorization = "Bearer " + record["token"]
                windows_request = urllib.request.Request(record["endpoint"] + "/v1/windows", headers={"Authorization": authorization})
                with urllib.request.urlopen(windows_request, timeout=5.0) as response:
                    windows = json.loads(response.read())
                window = windows["windows"][0]
                datasets_request = urllib.request.Request(f"{record['endpoint']}/v1/windows/{window['id']}/datasets", headers={"Authorization": authorization})
                with urllib.request.urlopen(datasets_request, timeout=5.0) as response:
                    descriptor = json.loads(response.read())["datasets"][0]
                # act: read the first chunk, which materializes the snapshot
                first_request = urllib.request.Request(f"{record['endpoint']}/v1/windows/{window['id']}/datasets/{descriptor['id']}/arrays/abscissa?revision={descriptor['revision']}&offset=0&count=2", headers={"Authorization": authorization})
                with urllib.request.urlopen(first_request, timeout=5.0) as response:
                    first_payload = response.read()
                # act: close the dataset while the snapshot is cached
                app.get_by_id("document_tabs").click("close-tab-1")
                app.wait_for_condition(lambda: "active: Netlist" in app.get_by_id("document_tabs").node()["name"], timeout=5.0, message="expected the dataset tab to close")
                # act: read the next chunk from the cached snapshot
                second_request = urllib.request.Request(f"{record['endpoint']}/v1/windows/{window['id']}/datasets/{descriptor['id']}/arrays/abscissa?revision={descriptor['revision']}&offset=2&count=2", headers={"Authorization": authorization})
                with urllib.request.urlopen(second_request, timeout=5.0) as response:
                    second_payload = response.read()
                # assert: both chunks are npy payloads from the same snapshot
                self.assertEqual(first_payload[:6], b"\x93NUMPY")
                self.assertEqual(second_payload[:6], b"\x93NUMPY")

    def test_the_bridge_measures_a_signal_and_creates_a_chart(self) -> None:
        # arrange: a loaded transient dataset in an isolated discovery directory
        dataset = Path(__file__).resolve().parents[1] / "tests_studio" / "fixtures" / "tran-simple-01.csv"
        with tempfile.TemporaryDirectory() as scratch:
            # the configuration root the discovery record lands under
            config = Path(scratch) / "config"
            with TestSession(launch(args=["--dataset", str(dataset)], env={"XDG_CONFIG_HOME": str(config)}), self.id()) as app:
                # act: wait for the bridge and read the window and dataset descriptors
                ipc = config / "xyce-studio" / "ipc"
                app.wait_for_condition(lambda: ipc.exists() and len(list(ipc.glob("*.json"))) == 1, timeout=10.0, message="expected the live bridge discovery record")
                record = json.loads(next(ipc.glob("*.json")).read_text())
                authorization = "Bearer " + record["token"]
                windows_request = urllib.request.Request(record["endpoint"] + "/v1/windows", headers={"Authorization": authorization})
                with urllib.request.urlopen(windows_request, timeout=5.0) as response:
                    window = json.loads(response.read())["windows"][0]
                datasets_request = urllib.request.Request(f"{record['endpoint']}/v1/windows/{window['id']}/datasets", headers={"Authorization": authorization})
                with urllib.request.urlopen(datasets_request, timeout=5.0) as response:
                    descriptor = json.loads(response.read())["datasets"][0]
                # act: request the RMS measurement for the first signal
                query = urllib.parse.urlencode({"expression": "V(1)", "operation": "rms", "revision": descriptor["revision"]})
                measure_request = urllib.request.Request(f"{record['endpoint']}/v1/windows/{window['id']}/datasets/{descriptor['id']}/measure?{query}", headers={"Authorization": authorization})
                with urllib.request.urlopen(measure_request, timeout=5.0) as response:
                    measurement = json.loads(response.read())
                # assert: the measurement names the expression, unit and analysis
                self.assertEqual(measurement["expression"], "V(1)")
                self.assertEqual(measurement["operation"], "rms")
                self.assertEqual(measurement["unit"], "V")
                self.assertEqual(measurement["analysis"], "TRANSIENT")
                self.assertEqual(measurement["revision"], descriptor["revision"])
                self.assertGreater(measurement["value"], 0.0)
                # act: add a derived expression to the existing chart
                chart_body = json.dumps({"expressions": ["V(1) * 2"], "revision": descriptor["revision"]}).encode("utf-8")
                chart_request = urllib.request.Request(f"{record['endpoint']}/v1/windows/{window['id']}/datasets/{descriptor['id']}/charts", data=chart_body, method="POST", headers={"Authorization": authorization, "Content-Type": "application/json"})
                with urllib.request.urlopen(chart_request, timeout=5.0) as response:
                    created = json.loads(response.read())["chart"]
                # assert: the existing chart was reused and the dataset exposes its expression
                self.assertEqual(created["expressions"], ["V(1) * 2"])
                with urllib.request.urlopen(datasets_request, timeout=5.0) as response:
                    updated = json.loads(response.read())["datasets"][0]
                self.assertIn("V(1) * 2", [entry["name"] for entry in updated["expressions"]])
                self.assertEqual(len(updated["charts"]), len(descriptor["charts"]))
                self.assertIn("V(1) * 2", updated["charts"][0]["expressions"])
                app.get_by_id("charts_view").wait_for_exists()

    def test_the_bridge_is_disabled_by_the_environment(self) -> None:
        # arrange: a launch that switches the bridge off
        with tempfile.TemporaryDirectory() as scratch:
            # the configuration root the bridge would write into
            config = Path(scratch) / "config"
            with TestSession(launch(env={"XDG_CONFIG_HOME": str(config), "XYCE_STUDIO_IPC": "0"}), self.id()) as app:
                # act: let the shell settle
                time.sleep(1.0)
                # assert: no discovery record was published
                self.assertFalse((config / "xyce-studio" / "ipc").exists())
