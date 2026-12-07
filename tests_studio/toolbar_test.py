import io
import os
import time
import unittest
from pathlib import Path

try:
    from PIL import Image
except ImportError:
    # the screenshot check is optional, so the rest of the module still runs
    Image = None

from albor_automation import TestSession, expect, launch


class ToolbarChecks(unittest.TestCase):
    # the toolbar follows the document state, as the legacy toolbar does

    def test_loading_a_netlist_enables_the_document_actions(self) -> None:
        # arrange: a netlist the command line opens
        netlist = Path(__file__).resolve().parents[1] / "netlists" / "tran-simple-01.cir"
        with TestSession(launch(args=["--netlist", str(netlist)]), self.id()) as app:
            editor = app.get_by_id("netlist_editor")
            editor.wait_for_exists()
            # assert: a loaded document accepts open, run and configure and has nothing to save
            expect(app.get_by_id("main_open")).not_().to_have_state("disabled")
            expect(app.get_by_id("main_save")).to_have_state("disabled")
            expect(app.get_by_id("main_run")).not_().to_have_state("disabled")
            expect(app.get_by_id("main_configure")).not_().to_have_state("disabled")
            # act: edit the document
            editor.fill(netlist.read_text() + "* toolbar scenario\n")
            # assert: the edit enables the save action
            expect(app.get_by_id("main_save")).not_().to_have_state("disabled")

    def test_every_toolbar_button_shares_one_geometry(self) -> None:
        # arrange: a netlist so every document action is present
        netlist = Path(__file__).resolve().parents[1] / "netlists" / "tran-simple-01.cir"
        with TestSession(launch(args=["--netlist", str(netlist)]), self.id()) as app:
            app.get_by_id("netlist_editor").wait_for_exists()
            # act: read the geometry of every toolbar action
            node_ids = ("main_open", "main_save", "main_output", "main_run", "main_configure", "main_options", "main_plugin_settings", "main_exit")
            geometries = {node_id: app.get_by_id(node_id).bounds() for node_id in node_ids}
            # assert: every plate has the same height and sits on one row
            heights = {geometry["height"] for geometry in geometries.values()}
            rows = {geometry["y"] for geometry in geometries.values()}
            self.assertEqual(len(heights), 1)
            self.assertGreater(next(iter(heights)), 0.0)
            self.assertEqual(len(rows), 1)

    @unittest.skipIf(Image is None, "Pillow is not installed")
    def test_toolbar_icons_keep_their_contrast_in_both_schemes(self) -> None:
        # arrange: a netlist so the open and configure actions are enabled
        netlist = Path(__file__).resolve().parents[1] / "netlists" / "tran-simple-01.cir"
        # act: launch once per scheme, which the automation override forces
        for scheme in ("light", "dark"):
            # arrange: the launch carries the scheme the toolbar must draw with
            with TestSession(launch(args=["--netlist", str(netlist)], env={"XYCE_STUDIO_APPEARANCE": scheme}), self.id()) as app:
                # arrange: the toolbar settles before the frame is captured
                app.get_by_id("main_toolbar").wait_for_exists()
                time.sleep(0.3)
                # act: capture the frame the toolbar settled on
                image = Image.open(io.BytesIO(app.client().screenshot())).convert("RGB")
                # arrange: the toolbar extent gives the physical scale of the capture
                toolbar = app.get_by_id("main_toolbar").bounds()
                # act: the scale maps the logical button bounds onto the capture
                scale = image.width / toolbar["width"]
                # assert: each icon square keeps a contrast the flat light-on-dark glyph cannot produce
                for node_id in ("main_open", "main_configure"):
                    # arrange: the icon square is twenty logical pixels wide, centred in the plate
                    button = app.get_by_id(node_id).bounds()
                    # act: the centre maps from logical window pixels to capture pixels
                    center_x = (button["x"] + button["width"] / 2.0) * scale
                    # act: the vertical centre follows the same mapping
                    center_y = (button["y"] + button["height"] / 2.0) * scale
                    # act: the half extent is the icon square's half width in capture pixels
                    half = 10.0 * scale
                    # act: crop the icon square out of the captured frame
                    crop = image.crop((round(center_x - half), round(center_y - half), round(center_x + half), round(center_y + half)))
                    # act: collect the luminance of every pixel in the icon square
                    luminance = [0.2126 * pixel[0] + 0.7152 * pixel[1] + 0.0722 * pixel[2] for pixel in crop.getdata()]
                    # act: sample the plate at the left inset, which the icon does not reach
                    plate_crop = image.crop((round((button["x"] + 4.0) * scale), round((button["y"] + button["height"] / 2.0 - 2.0) * scale), round((button["x"] + 8.0) * scale), round((button["y"] + button["height"] / 2.0 + 2.0) * scale)))
                    # act: average the glyph-free plate pixels
                    plate_pixels = list(plate_crop.getdata())
                    plate = sum(0.2126 * pixel[0] + 0.7152 * pixel[1] + 0.0722 * pixel[2] for pixel in plate_pixels) / len(plate_pixels)
                    # assert: the plate carries the scheme the launch forced
                    if scheme == "dark":
                        self.assertLess(plate, 100.0)
                    else:
                        self.assertGreater(plate, 180.0)
                    # assert: the icon reaches the WCAG large-text contrast against its plate
                    high = max(luminance) / 255.0
                    low = min(luminance) / 255.0
                    high_linear = high / 12.92 if high <= 0.04045 else ((high + 0.055) / 1.055) ** 2.4
                    low_linear = low / 12.92 if low <= 0.04045 else ((low + 0.055) / 1.055) ** 2.4
                    self.assertGreater((high_linear + 0.05) / (low_linear + 0.05), 3.0)

    def test_run_and_stop_actions_survive_the_toolbar_rebuild(self) -> None:
        # arrange: a netlist and a fake simulator that keeps the run live between the two clicks
        netlist = Path(__file__).resolve().parents[1] / "netlists" / "tran-simple-01.cir"
        # act: launch once per scheme, which the automation override forces
        for scheme in ("light", "dark"):
            # arrange: the launch carries the scheme the rebuilt action must keep
            with TestSession(launch(args=["--xyce", os.environ["ALBOR_FAKE_XYCE"], "--netlist", str(netlist)], env={"XYCE_STUDIO_APPEARANCE": scheme, "XYCE_FAKE_SLEEP_MS": "10000"}), self.id()) as app:
                # act: a real pointer click starts the run, which rebuilds the action subtree
                app.get_by_id("main_run").click_input()
                # assert: the rebuilt action reads stop while the simulation lives
                expect(app.get_by_id("main_run")).to_have_name("Stop")
                # act: a second pointer click stops the run, which rebuilds the action back
                app.get_by_id("main_run").click_input()
                # assert: the rebuilt action reads run again without a stale handle
                expect(app.get_by_id("main_run")).to_have_name("Run")
                # assert: the rebuilt action still reports the outcome
                expect(app.get_by_id("main_status")).to_have_name("Simulation canceled")


if __name__ == "__main__":
    unittest.main()
