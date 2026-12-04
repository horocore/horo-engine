"""Build and test the approved Linux PR scope with its Debug qualifications."""

from __future__ import annotations

import argparse
from collections.abc import Sequence
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from typing import Any

from select_pr_debug_scope import LinuxExecutable, LinuxFocusSelection, read_linux_focus_selection


PRESET = "ci-linux-debug"
BUILD_DIRECTORY = Path("build/ci")
BASELINE_TARGETS = (
    "HoroEditor",
    "HoroEditorViewportOpenGLSmoke",
    "HoroEditorUiPaintShaderCook",
    "HoroEditorClusteredLightingShaderCook",
    "HoroCliProductionOutputContract",
    "HoroExtensionAbiCConsumer",
    "HoroReferenceExtensionQualification",
)
BASELINE_TESTS = (
    "HoroEditorUiPaintShaderCookContract",
    "HoroEditorClusteredLightingShaderCookContract",
    "HoroCliProductionOutputContract",
    "HoroCliMcpStdioContract",
    "HoroExtensionAbiCConsumer",
    "HoroReferenceExtensionExamplesTest",
)


def ctest_indices(inventory: dict[str, Any], executables: dict[str, LinuxExecutable], build_directory: Path,
                  baseline_tests: Sequence[str]) -> list[int]:
    if inventory.get("kind") != "ctestInfo" or not isinstance(inventory.get("tests"), list):
        raise ValueError("CTest did not provide a recognizable inventory")
    affected_executables = {(build_directory / executable.artifact).resolve(): name for name, executable in executables.items()}
    required_executables = {artifact: name for artifact, name in affected_executables.items() if executables[name].run_tests}
    required_tests = set(baseline_tests)
    runnable_executables: set[Path] = set()
    runnable_baseline: set[str] = set()
    indices = []

    for index, test in enumerate(inventory["tests"], start=1):
        command = test.get("command")
        if not command or any(prop["name"] == "DISABLED" and prop["value"] is True for prop in test.get("properties", ())):
            continue
        name = test["name"]
        executable = (build_directory / command[0]).resolve()
        if name in required_tests:
            if name in runnable_baseline:
                raise ValueError(f"CTest listed the required Linux Debug case {name} twice")
            runnable_baseline.add(name)
        if executable in required_executables:
            runnable_executables.add(executable)
        if name in required_tests or executable in affected_executables:
            indices.append(index)
    missing = required_tests - runnable_baseline
    missing.update(name for executable, name in required_executables.items() if executable not in runnable_executables)
    if missing:
        raise ValueError(f"CTest did not discover enabled Linux Debug cases for {', '.join(sorted(missing))}")
    return indices


def run_selected_tests(command: list[str], executables: dict[str, LinuxExecutable], directory: Path,
                       baseline: Sequence[str]) -> int:
    with tempfile.TemporaryDirectory(prefix="horo-focused-linux-") as temporary:
        scratch = Path(temporary)
        discovery = subprocess.check_output(
            [*command, "--output-junit", str(scratch / "discovery.xml"), "--show-only=json-v1"], encoding="utf-8",
        )
        indices = ctest_indices(json.loads(discovery), executables, directory, baseline)
        selection = scratch / "tests.txt"
        selection.write_text("0,0,0," + ",".join(map(str, indices)) + "\n", encoding="ascii")
        print(f"Running {len(indices)} selected Linux Debug CTest cases.", flush=True)
        return subprocess.run([*command, "-I", str(selection)]).returncode


def run_tests(scope: LinuxFocusSelection) -> int:
    command = ["ctest", "--preset", PRESET, "--output-on-failure", "--no-tests=error"]
    baseline = BASELINE_TESTS if scope.requires_product_qualification else ()
    return run_selected_tests(command, scope.executables, BUILD_DIRECTORY.resolve(), baseline)


def build_scope(scope: LinuxFocusSelection) -> int:
    baseline = BASELINE_TARGETS if scope.requires_product_qualification else ()
    targets = dict.fromkeys((*baseline, *scope.build_targets))
    command = ["cmake", "--build", "--preset", PRESET, "--parallel", "4", "--target", *targets]
    return subprocess.run(command).returncode


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("build", "test"))
    parser.add_argument("report", type=Path)
    parser.add_argument("registrations", type=Path)
    args = parser.parse_args()
    try:
        report = json.loads(args.report.read_text(encoding="utf-8"))
        selection = read_linux_focus_selection(report, args.registrations)
        if not selection:
            raise ValueError("the report does not authorize a focused Linux Debug run")
        if args.action == "build":
            return build_scope(selection)
        return run_tests(selection)
    except (OSError, ValueError, TypeError, KeyError, subprocess.CalledProcessError) as error:
        print(f"Focused Linux Debug validation failed ({error}).", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
