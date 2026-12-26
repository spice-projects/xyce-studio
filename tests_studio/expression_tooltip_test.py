import tempfile
import unittest
from pathlib import Path

from albor_automation import TestSession, expect, launch


class ExpressionTooltipChecks(unittest.TestCase):
    # long expression names reveal themselves through the chip tooltip on hover

    def test_the_add_plot_chip_tooltip_carries_the_full_expression_name(self) -> None:
        # arrange: a transient dataset whose one expression sits inside a subcircuit scope
        with tempfile.TemporaryDirectory() as tmp:
            dataset = Path(tmp) / "tran-long-expression.csv"
            dataset.write_text("TIME,V(XU1:A_VERY_LONG_NODE_NAME_THAT_ELIDES)\n0,0\n1,1\n")
            with TestSession(launch(args=["--dataset", str(dataset)]), self.id()) as app:
                chart = app.get_by_id("charts_view")
                chart.wait_for_exists()
                # act: open the plot selection dialog
                chart.click("chart-0-add-remove-plots")
                app.get_by_id("add_plot_filter").wait_for_exists()
                # assert: the expression collapses into its scope card carrying the scope tooltip
                scope = app.get_by_id("add_plot_card_0")
                app.wait_for_condition(lambda: "button add_plot_card_0 XU1 description=Open XU1 (1 expressions)" in app.tree_text(), timeout=5.0, message="expected the scope chip tooltip to name the scope and count")
                # act: drill into the scope and hover the truncated expression chip
                scope.click("activate")
                app.wait_for_condition(lambda: "checkbox add_plot_card_0 V(A_VERY_LONG_NODE_NAME_THAT_ELIDES) description=V(XU1:A_VERY_LONG_NODE_NAME_THAT_ELIDES)" in app.tree_text(), timeout=5.0, message="expected the expression chip tooltip to carry the full expression name")
                app.client().input_pointer("add_plot_card_0", "move")
                # assert: the full name remains the chip tooltip while the pointer hovers it
                self.assertIn("description=V(XU1:A_VERY_LONG_NODE_NAME_THAT_ELIDES)", app.tree_text())
                # step: dismiss the dialog
                app.get_by_id("add_plot_cancel").click()
                app.get_by_id("add_plot_filter").wait_for_gone()

    def test_the_fft_chip_tooltip_carries_the_full_expression_name(self) -> None:
        # arrange: a transient dataset whose one expression sits inside a subcircuit scope
        with tempfile.TemporaryDirectory() as tmp:
            dataset = Path(tmp) / "tran-long-expression.csv"
            dataset.write_text("TIME,V(XU1:A_VERY_LONG_NODE_NAME_THAT_ELIDES)\n0,0\n1,1\n")
            with TestSession(launch(args=["--dataset", str(dataset)]), self.id()) as app:
                chart = app.get_by_id("charts_view")
                chart.wait_for_exists()
                # act: open the FFT dialog
                chart.click("chart-0-calculate-fft")
                app.get_by_id("fft_filter").wait_for_exists()
                # assert: the expression collapses into its scope card carrying the scope tooltip
                scope = app.get_by_id("fft_card_0")
                app.wait_for_condition(lambda: "button fft_card_0 XU1 description=Open XU1 (1 expressions)" in app.tree_text(), timeout=5.0, message="expected the FFT scope chip tooltip to name the scope and count")
                # act: drill into the scope and hover the truncated expression chip
                scope.click("activate")
                app.wait_for_condition(lambda: "checkbox fft_card_0 V(A_VERY_LONG_NODE_NAME_THAT_ELIDES) description=V(XU1:A_VERY_LONG_NODE_NAME_THAT_ELIDES)" in app.tree_text(), timeout=5.0, message="expected the FFT expression chip tooltip to carry the full expression name")
                app.client().input_pointer("fft_card_0", "move")
                # assert: the full name remains the chip tooltip while the pointer hovers it
                self.assertIn("description=V(XU1:A_VERY_LONG_NODE_NAME_THAT_ELIDES)", app.tree_text())
                # step: dismiss the dialog
                app.get_by_id("fft_cancel").click()
                app.get_by_id("fft_ok").wait_for_gone()


if __name__ == "__main__":
    unittest.main()
