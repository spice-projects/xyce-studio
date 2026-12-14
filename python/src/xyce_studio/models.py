from dataclasses import dataclass, field
from typing import Any

import numpy as np


@dataclass
class Step:

    index: int

    parameters: dict[str, float]

    abscissa: np.ndarray

    signals: dict[str, np.ndarray]


@dataclass
class Dataset:

    descriptor: dict[str, Any]

    abscissa: np.ndarray

    signals: dict[str, np.ndarray]

    steps: list[Step]

    fourier: list[dict[str, Any]] = field(default_factory=list)

    @property
    def id(self) -> int:
        return int(self.descriptor["id"])

    @property
    def title(self) -> str:
        return str(self.descriptor["title"])

    @property
    def revision(self) -> int:
        return int(self.descriptor["revision"])

    @property
    def plot_type(self) -> str:
        return str(self.descriptor["plot_type"])

    @property
    def abscissa_scale(self) -> str:
        return str(self.descriptor["abscissa_scale"])

    @property
    def is_complex(self) -> bool:
        return bool(self.descriptor["is_complex"])

    @property
    def abscissa_name(self) -> str:
        return str(self.descriptor["abscissa"]["name"])

    @property
    def abscissa_unit(self) -> str:
        return str(self.descriptor["abscissa"]["unit"])

    @property
    def charts(self) -> list[dict[str, Any]]:
        return list(self.descriptor.get("charts", []))

    def to_dict(self) -> dict[str, Any]:
        return {"metadata": self.descriptor, "abscissa": self.abscissa, "signals": self.signals, "steps": [{"index": step.index, "parameters": step.parameters, "abscissa": step.abscissa, "signals": step.signals} for step in self.steps], "fourier": self.fourier}
