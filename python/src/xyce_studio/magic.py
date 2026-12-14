import shlex
from typing import Any

from IPython.core.magic import Magics, line_magic, magics_class

from .client import load_dataset
from .models import Dataset


@magics_class
class XyceStudioMagics(Magics):

    @line_magic
    def xyce_load(self, line: str) -> Dataset:
        # the signal names the cell asks for
        names = shlex.split(line)
        # load every signal when the cell names none
        dataset = load_dataset(signals=names or None)
        # bind the result where the notebook expects it
        self.shell.user_ns["xyce"] = dataset
        # report what the cell loaded
        print(f"loaded {dataset.title}: {len(dataset.signals)} signal(s), {len(dataset.steps)} step(s)")
        # hand the dataset to the cell
        return dataset


def load_ipython_extension(ipython: Any) -> None:
    # register the magic the notebook uses
    ipython.register_magics(XyceStudioMagics)
