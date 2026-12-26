import os
import shutil
import subprocess
import tempfile
import time
import unittest
from pathlib import Path


class KiCadApiServerChecks(unittest.TestCase):

    def test_api_and_cli_exports_match_the_golden_netlist(self) -> None:
        # arrange: the probe, kicad-cli, and fixture paths the CTest registration provides
        probe = os.environ.get("XYCE_KICAD_API_PROBE", "")
        kicad_cli = os.environ.get("XYCE_KICAD_CLI", "")
        fixture = Path(os.environ.get("XYCE_KICAD_FIXTURE", ""))
        self.assertTrue(probe, "XYCE_KICAD_API_PROBE must name the probe executable")
        self.assertTrue(kicad_cli, "XYCE_KICAD_CLI must name kicad-cli")
        self.assertTrue((fixture / "divider.kicad_sch").exists(), "the fixture project must exist")
        temp_root = "/tmp" if os.name != "nt" else None
        # arrange: a private copy of the fixture project and a headless API socket
        with tempfile.TemporaryDirectory(dir=temp_root) as temp_name:
            project_dir = Path(temp_name) / "divider"
            shutil.copytree(fixture, project_dir)
            socket_path = Path(temp_name) / "api.sock"
            # arrange: start kicad-cli api-server over the fixture schematic
            server = subprocess.Popen(
                [kicad_cli, "api-server", "--socket", str(socket_path), str(project_dir / "divider.kicad_sch")],
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
            )
            try:
                # retry until the server finishes preloading and answers the API probe
                deadline = time.monotonic() + 15.0
                api_result = None
                while time.monotonic() < deadline and server.poll() is None:
                    api_result = subprocess.run([probe, "api", f"ipc://{socket_path}"], capture_output=True, text=True, timeout=30)
                    if api_result.returncode == 0:
                        break
                    time.sleep(0.1)
                # fail with the probe diagnostic when the API export never succeeded
                if api_result is None or api_result.returncode != 0:
                    self.fail(f"API probe did not succeed: {api_result.stderr if api_result is not None else 'server exited'}")
                # act: export the same saved project through the CLI netlist source
                cli_result = subprocess.run([probe, "cli", str(project_dir), kicad_cli], capture_output=True, text=True, timeout=30)
            finally:
                # stop the headless server before the temporary directory is removed
                if server.poll() is None:
                    server.terminate()
                try:
                    server.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    server.kill()
                    server.wait(timeout=5)
            # assert: both exports succeeded
            self.assertEqual(api_result.returncode, 0, api_result.stderr)
            self.assertEqual(cli_result.returncode, 0, cli_result.stderr)
            # normalize line endings, trailing whitespace, and blank lines for comparison
            api_lines = [line.rstrip() for line in api_result.stdout.replace("\r\n", "\n").replace("\r", "\n").split("\n") if line.strip()]
            cli_lines = [line.rstrip() for line in cli_result.stdout.replace("\r\n", "\n").replace("\r", "\n").split("\n") if line.strip()]
            golden_lines = [line.rstrip() for line in (fixture / "golden.net").read_text(encoding="utf-8").replace("\r\n", "\n").replace("\r", "\n").split("\n") if line.strip()]
            # assert: the live API export and the CLI export both match the golden netlist
            self.assertEqual(api_lines, golden_lines)
            self.assertEqual(cli_lines, golden_lines)
            self.assertEqual(api_lines, cli_lines)
            # assert: the fixture netlist carries the expected circuit and transient directive
            self.assertIn(".tran 1m 2m", api_lines)
            self.assertTrue(any(line.startswith("R1 ") for line in api_lines))
            self.assertTrue(any(line.startswith("R2 ") for line in api_lines))


if __name__ == "__main__":
    unittest.main()
