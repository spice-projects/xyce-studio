import os
import tempfile
import unittest
from pathlib import Path

from albor_automation import TestSession, expect, launch


class DefaultPlotChecks(unittest.TestCase):
    # the .PLOT directives declare the charts a run presents

    def test_a_plotted_quantity_missing_from_the_print_is_added_to_it(self) -> None:
        # arrange: a transient netlist whose print names a voltage while the chart plots a current
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "Xyce"
            exe.write_text("#!/bin/sh\ncat \"$1\"\n")
            os.chmod(exe, 0o755)
            netlist = Path(tmp) / "tran.cir"
            netlist.write_text("* plot\nR1 1 0 1k\nL1 1 0 1m\n.TRAN 1m 10m\n.PRINT TRAN V(1)\n.PLOT I(L1)\n.END\n")
            with TestSession(launch(args=["--xyce", str(exe), "--netlist", str(netlist)]), self.id()) as app:
                # act: run the simulation
                app.get_by_id("main_run").click()
                # assert: the run netlist prints the plotted quantity beside the requested one
                log = app.get_by_id("output_log")
                log.wait_for_exists()
                app.wait_for_condition(lambda: "I(L1)" in log.value(), timeout=10.0, message="expected the run print to carry the plotted quantity")
                self.assertIn("V(1)", log.value())

    def test_the_charts_follow_the_plot_directives_edited_before_a_rerun(self) -> None:
        # arrange: a netlist declaring one chart and a fake Xyce that produces the table
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "Xyce"
            exe.write_text("#!/bin/sh\n" "DIR=$(dirname \"$1\")\n" "cat > \"$DIR/netlist.cir.csv\" <<'EOF'\n" "TIME,V(1),I(L1)\n" "0,0,0\n" "1,1,2\n" "EOF\n" "echo 'Simulation completed.'\n")
            os.chmod(exe, 0o755)
            netlist = Path(tmp) / "tran.cir"
            netlist.write_text("* plot\nR1 1 0 1k\nL1 1 0 1m\n.TRAN 1m 10m\n.PRINT TRAN FORMAT=CSV V(*) I(*)\n.PLOT V(1)\n.END\n")
            with TestSession(launch(args=["--xyce", str(exe), "--netlist", str(netlist)]), self.id()) as app:
                # step: run the netlist as declared
                app.get_by_id("main_run").click()
                chart = app.get_by_id("charts_view")
                chart.wait_for_exists()
                expect(chart).to_have_name("1 line chart")
                # step: declare a second chart in the editor and run again
                app.get_by_id("document_tabs").click("select-tab-0")
                editor = app.get_by_id("netlist_editor")
                editor.wait_for_exists()
                editor.fill(netlist.read_text().replace(".PLOT V(1)\n", ".PLOT V(1)\n.PLOT I(L1)\n"))
                app.get_by_id("main_run").click()
                # assert: the rerun presents the charts the edited directives declare
                chart.wait_for_exists()
                app.wait_for_condition(lambda: chart.node()["name"].endswith("2 line charts"), timeout=15.0, message="expected the edited plot directives to build two charts")

    def test_a_run_without_plot_directives_opens_an_empty_chart(self) -> None:
        # arrange: a fake Xyce that produces a two-signal table for a netlist with no .PLOT
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "Xyce"
            exe.write_text("#!/bin/sh\n" "DIR=$(dirname \"$1\")\n" "cat > \"$DIR/netlist.cir.csv\" <<'EOF'\n" "TIME,V(1),V(2)\n" "0,1,2\n" "1,2,3\n" "EOF\n" "echo 'Simulation completed.'\n")
            os.chmod(exe, 0o755)
            netlist = Path(tmp) / "tran.cir"
            netlist.write_text("R1 1 0 1k\n.TRAN 1m 10m\n.PRINT TRAN FORMAT=CSV V(1) V(2)\n.END\n")
            with TestSession(launch(args=["--xyce", str(exe), "--netlist", str(netlist)]), self.id()) as app:
                # act: run the simulation
                app.get_by_id("main_run").click()
                chart = app.get_by_id("charts_view")
                chart.wait_for_exists()
                # assert: the panel holds one line chart with no series
                expect(chart).to_have_name("1 line chart")
                chart.click("chart-0-add-remove-plots")
                app.get_by_id("add_plot_filter").wait_for_exists()
                app.get_by_id("add_plot_breadcrumb").click("selected-only")
                expect(app.get_by_id("add_plot_card_0")).not_().to_exist()
                app.get_by_id("add_plot_cancel").click()
                app.get_by_id("add_plot_filter").wait_for_gone()

    def test_a_run_without_plot_directives_keeps_the_chosen_signal_on_the_next_run(self) -> None:
        # arrange: a fake Xyce that produces a two-signal table for a netlist with no .PLOT
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "Xyce"
            exe.write_text("#!/bin/sh\n" "DIR=$(dirname \"$1\")\n" "cat > \"$DIR/netlist.cir.csv\" <<'EOF'\n" "TIME,V(1),V(2)\n" "0,1,2\n" "1,2,3\n" "EOF\n" "echo 'Simulation completed.'\n")
            os.chmod(exe, 0o755)
            netlist = Path(tmp) / "tran.cir"
            netlist.write_text("R1 1 0 1k\n.TRAN 1m 10m\n.PRINT TRAN FORMAT=CSV V(1) V(2)\n.END\n")
            with TestSession(launch(args=["--xyce", str(exe), "--netlist", str(netlist)]), self.id()) as app:
                # step: run once and plot one of the signals
                app.get_by_id("main_run").click()
                chart = app.get_by_id("charts_view")
                chart.wait_for_exists()
                chart.click("chart-0-add-remove-plots")
                app.get_by_id("add_plot_filter").wait_for_exists()
                app.get_by_id("add_plot_card_0").click("toggle")
                app.get_by_id("add_plot_ok").click()
                app.get_by_id("add_plot_filter").wait_for_gone()
                # act: run again
                app.get_by_id("main_run").click()
                expect(app.get_by_id("main_status")).to_have_name("Simulation finished")
                # assert: the same signal is still the chart's only plot
                chart.click("chart-0-add-remove-plots")
                app.get_by_id("add_plot_filter").wait_for_exists()
                app.get_by_id("add_plot_breadcrumb").click("selected-only")
                expect(app.get_by_id("add_plot_card_0")).to_have_name("V(1)")
                expect(app.get_by_id("add_plot_card_1")).not_().to_exist()
                app.get_by_id("add_plot_cancel").click()
                app.get_by_id("add_plot_filter").wait_for_gone()

    def test_an_added_empty_chart_survives_the_next_run(self) -> None:
        # arrange: a fake Xyce that produces a two-signal table for a netlist with no .PLOT
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "Xyce"
            exe.write_text("#!/bin/sh\n" "DIR=$(dirname \"$1\")\n" "cat > \"$DIR/netlist.cir.csv\" <<'EOF'\n" "TIME,V(1),V(2)\n" "0,1,2\n" "1,2,3\n" "EOF\n" "echo 'Simulation completed.'\n")
            os.chmod(exe, 0o755)
            netlist = Path(tmp) / "tran.cir"
            netlist.write_text("R1 1 0 1k\n.TRAN 1m 10m\n.PRINT TRAN FORMAT=CSV V(1) V(2)\n.END\n")
            with TestSession(launch(args=["--xyce", str(exe), "--netlist", str(netlist)]), self.id()) as app:
                # step: run once, add a second chart and plot a signal on the first
                app.get_by_id("main_run").click()
                chart = app.get_by_id("charts_view")
                chart.wait_for_exists()
                chart.click("chart-0-add-chart")
                expect(chart).to_have_name("2 line charts")
                chart.click("chart-0-add-remove-plots")
                app.get_by_id("add_plot_filter").wait_for_exists()
                app.get_by_id("add_plot_card_0").click("toggle")
                app.get_by_id("add_plot_ok").click()
                app.get_by_id("add_plot_filter").wait_for_gone()
                # act: run again
                app.get_by_id("main_run").click()
                expect(app.get_by_id("main_status")).to_have_name("Simulation finished")
                # assert: both charts survived, and the added one is still empty
                expect(chart).to_have_name("2 line charts")
                chart.click("chart-1-add-remove-plots")
                app.get_by_id("add_plot_filter").wait_for_exists()
                app.get_by_id("add_plot_breadcrumb").click("selected-only")
                expect(app.get_by_id("add_plot_card_0")).not_().to_exist()
                app.get_by_id("add_plot_cancel").click()
                app.get_by_id("add_plot_filter").wait_for_gone()

    def test_a_rerun_dropping_a_plotted_signal_keeps_the_other_charts(self) -> None:
        # arrange: a fake Xyce that prints the signals the run netlist asks for
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "Xyce"
            exe.write_text("#!/bin/sh\n" "DIR=$(dirname \"$1\")\n" "if grep -q 'V(2)' \"$1\"; then\n" "cat > \"$DIR/netlist.cir.csv\" <<'EOF'\n" "TIME,V(1),V(2)\n" "0,1,2\n" "1,2,3\n" "EOF\n" "else\n" "cat > \"$DIR/netlist.cir.csv\" <<'EOF'\n" "TIME,V(1)\n" "0,1\n" "1,2\n" "EOF\n" "fi\n" "echo 'Simulation completed.'\n")
            os.chmod(exe, 0o755)
            netlist = Path(tmp) / "tran.cir"
            original = "R1 1 0 1k\n.TRAN 1m 10m\n.PRINT TRAN FORMAT=CSV V(1) V(2)\n.END\n"
            netlist.write_text(original)
            with TestSession(launch(args=["--xyce", str(exe), "--netlist", str(netlist)]), self.id()) as app:
                # step: run once, add a chart and plot one signal on each chart
                app.get_by_id("main_run").click()
                chart = app.get_by_id("charts_view")
                chart.wait_for_exists()
                chart.click("chart-0-add-chart")
                chart.click("chart-0-add-remove-plots")
                app.get_by_id("add_plot_filter").wait_for_exists()
                app.get_by_id("add_plot_card_0").wait_for_exists()
                app.get_by_id("add_plot_card_0").click("toggle")
                app.get_by_id("add_plot_ok").click()
                app.get_by_id("add_plot_filter").wait_for_gone()
                chart.click("chart-1-add-remove-plots")
                app.get_by_id("add_plot_filter").wait_for_exists()
                app.get_by_id("add_plot_card_1").wait_for_exists()
                app.get_by_id("add_plot_card_1").click("toggle")
                app.get_by_id("add_plot_ok").click()
                app.get_by_id("add_plot_filter").wait_for_gone()
                # act: drop the second signal from the print and run again
                app.get_by_id("document_tabs").click("select-tab-0")
                editor = app.get_by_id("netlist_editor")
                editor.wait_for_exists()
                editor.fill(original.replace(" V(2)", ""))
                app.get_by_id("main_run").click()
                expect(app.get_by_id("main_status")).to_have_name("Simulation finished")
                # assert: both charts survive; only the unavailable trace vanishes
                expect(chart).to_have_name("2 line charts")
                chart.click("chart-0-add-remove-plots")
                app.get_by_id("add_plot_filter").wait_for_exists()
                app.get_by_id("add_plot_breadcrumb").click("selected-only")
                expect(app.get_by_id("add_plot_card_0")).to_have_name("V(1)")
                app.get_by_id("add_plot_cancel").click()
                app.get_by_id("add_plot_filter").wait_for_gone()
                chart.click("chart-1-add-remove-plots")
                app.get_by_id("add_plot_filter").wait_for_exists()
                app.get_by_id("add_plot_breadcrumb").click("selected-only")
                expect(app.get_by_id("add_plot_card_0")).not_().to_exist()
                app.get_by_id("add_plot_cancel").click()
                app.get_by_id("add_plot_filter").wait_for_gone()

    def test_an_output_file_opened_from_disk_opens_an_empty_chart(self) -> None:
        # arrange: a transient output file opened at startup
        dataset = Path(__file__).resolve().parent / "fixtures" / "tran-simple-01.csv"
        with TestSession(launch(args=["--dataset", str(dataset)]), self.id()) as app:
            chart = app.get_by_id("charts_view")
            chart.wait_for_exists()
            # assert: the chart waits for the user's expressions
            expect(chart).to_have_name("1 line chart")
            chart.click("chart-0-add-remove-plots")
            app.get_by_id("add_plot_filter").wait_for_exists()
            app.get_by_id("add_plot_breadcrumb").click("selected-only")
            expect(app.get_by_id("add_plot_card_0")).not_().to_exist()
            app.get_by_id("add_plot_cancel").click()
            app.get_by_id("add_plot_filter").wait_for_gone()


if __name__ == "__main__":
    unittest.main()
