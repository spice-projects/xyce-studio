import argparse
import os
import sys
import unittest
from pathlib import Path

# the repository root, found relative to this runner
_ROOT = Path(__file__).resolve().parents[1]

# the scenarios live beside this runner
_SCENARIOS = _ROOT / "tests_studio"

# the debug build the scenarios drive when no executable is named
_DEFAULT_APPLICATION = _ROOT / ".build-debug" / ("xyce-studio.exe" if os.name == "nt" else "xyce-studio")

# the variable the harness reads when launch receives no executable
_APPLICATION_ENVIRONMENT_VARIABLE = "ALBOR_TEST_APPLICATION"

# the variable that names the harness checkout
_HARNESS_ENVIRONMENT_VARIABLE = "ALBOR_HARNESS_DIR"

# the variable that redirects the failure artifacts
_ARTIFACTS_ENVIRONMENT_VARIABLE = "ALBOR_TEST_ARTIFACTS"

# the variable that names the portable fake simulator the scenarios launch
_FAKE_SIMULATOR_ENVIRONMENT_VARIABLE = "ALBOR_FAKE_XYCE"


def parse_arguments() -> tuple[argparse.Namespace, list[str]]:
    # build the command line surface of the runner
    parser = argparse.ArgumentParser(description="run the studio ui scenarios through the albor automation harness")
    # the caller may name the executable explicitly
    parser.add_argument("--app", help="the application executable the scenarios drive")
    # the caller may name the harness checkout explicitly
    parser.add_argument("--harness", help="the tools/automation-harness directory of the albor checkout")
    # the discovery pattern keeps the default aligned with the style guide
    parser.add_argument("--pattern", default="*_test.py")
    # the caller may redirect the failure artifacts
    parser.add_argument("--artifacts", help="the directory the harness writes failure artifacts into")
    # every remaining argument names one test
    return parser.parse_known_args()


def resolve_harness(explicit: str | None) -> Path:
    # an explicit directory wins over the environment and the sibling checkout
    candidates = [explicit, os.environ.get(_HARNESS_ENVIRONMENT_VARIABLE), str(_ROOT.parent / "albor" / "tools" / "automation-harness")]
    for candidate in candidates:
        # an unset candidate cannot name a harness
        if not candidate:
            continue
        # the harness directory owns the package this runner imports
        path = Path(candidate).expanduser().resolve()
        if (path / "albor_automation" / "__init__.py").is_file():
            return path
    # a runner without a harness cannot discover the scenarios
    raise SystemExit("error: no albor automation harness found; pass --harness, set ALBOR_HARNESS_DIR, or check out albor beside this repository")


def resolve_application(explicit: str | None) -> Path:
    # an explicit executable wins over the environment and the debug build
    candidate = explicit or os.environ.get(_APPLICATION_ENVIRONMENT_VARIABLE) or str(_DEFAULT_APPLICATION)
    # resolve the executable before publishing it to the harness
    path = Path(candidate).expanduser().resolve()
    # a missing executable is a setup failure the caller must see
    if not path.is_file():
        raise SystemExit(f"error: the application executable does not exist: {path}")
    # the harness launches exactly this path
    return path


def resolve_fake_simulator(application: Path) -> Path:
    # the build places the helper beside the test binaries of the same tree
    candidate = application.parent / "tests" / ("fake-xyce.exe" if os.name == "nt" else "fake-xyce")
    # a tree without the helper cannot run the scenarios that need a simulator
    if not candidate.is_file():
        raise SystemExit(f"error: the fake simulator is missing beside the application: {candidate}")
    # the scenarios launch exactly this path
    return candidate


def main() -> int:
    # read the command line before any path is resolved
    arguments, extras = parse_arguments()
    # only a name that does not start a flag can address a test
    test_names = [name for name in extras if not name.startswith("-")]
    # a test name may name the package or the module directly
    sys.path.insert(0, str(_SCENARIOS))
    sys.path.insert(0, str(_ROOT))
    # the harness comes first, so a stale checkout cannot shadow it
    sys.path.insert(0, str(resolve_harness(arguments.harness)))
    # the application is published through the variable launch reads
    application = resolve_application(arguments.app)
    os.environ[_APPLICATION_ENVIRONMENT_VARIABLE] = str(application)
    # the scenarios that need a simulator read the helper the build placed beside the tests
    os.environ[_FAKE_SIMULATOR_ENVIRONMENT_VARIABLE] = str(resolve_fake_simulator(application))
    # an explicit artifacts root spools a failed session where the caller asked
    if arguments.artifacts:
        os.environ[_ARTIFACTS_ENVIRONMENT_VARIABLE] = str(Path(arguments.artifacts).expanduser().resolve())
    # the harness configures its protocol log from the environment once it is importable
    from albor_automation.log import configure_from_environment
    configure_from_environment()
    # a named test runs alone, and the pattern discovers the full suite otherwise
    loader = unittest.defaultTestLoader
    suite = loader.loadTestsFromNames(test_names) if test_names else loader.discover(str(_SCENARIOS), pattern=arguments.pattern, top_level_dir=str(_SCENARIOS))
    # report every test on stdout so ci logs carry the evidence
    result = unittest.TextTestRunner(verbosity=2).run(suite)
    # a failing or errored test makes the runner fail
    return 0 if result.wasSuccessful() else 1


if __name__ == "__main__":
    sys.exit(main())
