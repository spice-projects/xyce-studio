import importlib.util
import subprocess
import sys
import unittest


class XyceStudioMagicChecks(unittest.TestCase):

    def test_the_package_import_does_not_load_the_magic_module(self) -> None:
        # arrange: a fresh interpreter that imports only the package
        command = "import sys, xyce_studio; raise SystemExit(0 if 'xyce_studio.magic' not in sys.modules else 1)"
        # act: run the import in the interpreter
        result = subprocess.run([sys.executable, "-c", command], capture_output=True, text=True)
        # assert: the optional magic module was not loaded
        self.assertEqual(result.returncode, 0, result.stderr)

    @unittest.skipUnless(importlib.util.find_spec("IPython") is not None, "IPython is not installed")
    def test_the_magic_registers_with_ipython(self) -> None:
        # arrange: the installed IPython shell
        from IPython.core.interactiveshell import InteractiveShell
        from xyce_studio.magic import load_ipython_extension
        shell = InteractiveShell.instance()
        # act: register the extension
        load_ipython_extension(shell)
        # assert: the line magic is available
        self.assertIn("xyce_load", shell.magics_manager.magics["line"])
