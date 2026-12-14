import io
import shutil
import tempfile
import time
import unittest
from pathlib import Path

try:
    from PIL import Image
except ImportError:
    # the screenshot check is optional, so the rest of the module still runs
    Image = None

from albor_automation import TestSession, expect, launch


class NetlistEditorChecks(unittest.TestCase):

    def test_untitled_editor_starts_clean_and_empty(self) -> None:
        # arrange: launch the application in a session scoped to this test
        with TestSession(launch(), self.id()) as app:
            # arrange: locate the editor and the save tool
            editor = app.get_by_id("netlist_editor")
            editor.wait_for_exists()
            save = app.get_by_id("main_save")
            save.wait_for_exists()
            # assert: the untitled editor holds nothing and save is disabled
            expect(editor).to_have_value("")
            expect(save).to_have_state("disabled")

    def test_edit_and_save_netlist_round_trip(self) -> None:
        # arrange: resolve the sample netlist shipped with the repository
        netlist = Path(__file__).resolve().parents[1] / "netlists" / "tran-simple-01.cir"
        # arrange: work on a scratch copy so the scenario never mutates the fixture
        with tempfile.TemporaryDirectory() as scratch:
            working_copy = Path(scratch) / "tran-simple-01.cir"
            shutil.copy(netlist, working_copy)
            # arrange: launch the application with the working copy in a session scoped to this test
            with TestSession(launch(args=["--netlist", str(working_copy)]), self.id()) as app:
                # arrange: locate the netlist editor and the save tool
                editor = app.get_by_id("netlist_editor")
                editor.wait_for_exists()
                save = app.get_by_id("main_save")
                # assert: the editor shows the netlist file content and the state is clean
                expect(editor).to_have_value(netlist.read_text())
                expect(save).to_have_state("disabled")
                # step 1: type an edit into the editor
                edited = netlist.read_text() + "* typed by the scenario\n"
                editor.fill(edited)
                # assert: the edit marks the netlist dirty and enables save
                expect(editor).to_have_value(edited)
                expect(save).not_().to_have_state("disabled")
                # step 2: save the netlist from the toolbar
                save.click()
                # assert: the file on disk received the typed line
                app.wait_for_condition(lambda: working_copy.read_text() == edited, timeout=5.0, message="expected the save to write the edited netlist")
                # assert: the save tool is disabled again after the save
                expect(save).to_have_state("disabled")

    def test_reopened_netlist_starts_clean(self) -> None:
        # arrange: resolve the sample netlist shipped with the repository
        netlist = Path(__file__).resolve().parents[1] / "netlists" / "tran-simple-01.cir"
        # arrange: work on a scratch copy so the scenario never mutates the fixture
        with tempfile.TemporaryDirectory() as scratch:
            working_copy = Path(scratch) / "tran-simple-01.cir"
            shutil.copy(netlist, working_copy)
            # step 1: edit and save in a session scoped to the first launch
            with TestSession(launch(args=["--netlist", str(working_copy)]), self.id()) as app:
                editor = app.get_by_id("netlist_editor")
                editor.wait_for_exists()
                # arrange: the edit leaves a dirty marker until the save writes it
                edited = netlist.read_text() + "* saved by the scenario\n"
                editor.fill(edited)
                app.get_by_id("main_save").click()
                # assert: the save reached the file on disk
                app.wait_for_condition(lambda: working_copy.read_text() == edited, timeout=5.0, message="expected the save to write the edited netlist")
            # step 2: relaunch with the same file in a second scoped session
            with TestSession(launch(args=["--netlist", str(working_copy)]), self.id()) as app:
                # assert: the relaunched editor holds the saved content and starts clean
                editor = app.get_by_id("netlist_editor")
                editor.wait_for_exists()
                expect(editor).to_have_value(edited)
                expect(app.get_by_id("main_save")).to_have_state("disabled")

    @unittest.skipIf(Image is None, "Pillow is not installed")
    def test_netlist_editor_draws_line_numbers(self) -> None:
        # arrange: resolve the sample netlist, whose rows give the gutter its labels
        netlist = Path(__file__).resolve().parents[1] / "netlists" / "tran-simple-01.cir"
        # arrange: force the light scheme so the digit contrast is predictable
        with TestSession(launch(args=["--netlist", str(netlist)], env={"XYCE_STUDIO_APPEARANCE": "light"}), self.id()) as app:
            # arrange: the editor settles before the frame is captured
            editor = app.get_by_id("netlist_editor")
            editor.wait_for_exists()
            time.sleep(0.3)
            # act: capture the frame the editor settled on
            image = Image.open(io.BytesIO(app.client().screenshot())).convert("RGB")
            # arrange: the toolbar spans the window, so its width gives the capture scale
            scale = image.width / app.get_by_id("main_toolbar").bounds()["width"]
            # arrange: the number column sits inside the field's leading inset, left of the text
            bounds = editor.bounds()
            left = round((bounds["x"] + 6.0) * scale)
            right = round((bounds["x"] + 22.0) * scale)
            top = round((bounds["y"] + 2.0) * scale)
            bottom = round((bounds["y"] + bounds["height"] - 2.0) * scale)
            # act: crop the number column and read every row's darkest pixel
            gutter = image.crop((left, top, right, bottom)).convert("L")
            pixels = list(gutter.getdata())
            # act: count the contiguous dark bands, one per numbered logical line
            bands = 0
            previous = False
            for y in range(gutter.height):
                dark = min(pixels[y * gutter.width:(y + 1) * gutter.width]) < 150
                if dark and not previous:
                    bands += 1
                previous = dark
            # assert: every line of the fixture shows its number
            self.assertGreaterEqual(bands, len(netlist.read_text().splitlines()))


if __name__ == "__main__":
    unittest.main()
