"""Use canonical Ninja and CTest evidence to select auxiliary Linux qualifications."""

from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from typing import Any

from linux_isolated_debug import change_kind, changed_files
# linux_isolated_debug loads the repository build tooling from scripts/.
import dev
from capture_header_dependencies import SCHEMA_VERSION as DEBUG_SCHEMA_VERSION, require_clean_revision

# These are the native build and test presets used by the shared Linux job.
VARIANTS = {
    "ci-audio-release": "skip-audio-release",
    "ci-navigation-null": "skip-navigation-null",
    "ci-navigation-physics-null": "skip-navigation-physics-null",
    "ci-navigation-providers-null": "skip-navigation-providers-null",
    "ci-xr-openxr": "skip-xr-openxr",
}
SCHEMA_VERSION = 1


def build_boundary(checkout: Path, preset: str) -> tuple[Path, list[str]]:
    presets = json.loads((checkout / "CMakePresets.json").read_text(encoding="utf-8"))
    configure, = (entry for entry in presets["configurePresets"] if entry["name"] == preset)
    build, = (entry for entry in presets["buildPresets"] if entry["name"] == preset)
    test, = (entry for entry in presets["testPresets"] if entry["name"] == preset)
    if build["configurePreset"] != preset or test["configurePreset"] != preset:
        raise ValueError(f"{preset} build and test presets must use the same configuration")
    prefix = "${sourceDir}/build/"
    path = configure["binaryDir"]
    if path != prefix + preset:
        raise ValueError(f"unexpected build directory for {preset}: {path}")
    return (checkout / "build" / preset).resolve(), build["targets"]


def native_test_inventory(checkout: Path, directory: Path, preset: str, graph_paths: set[str]) -> list[dict[str, Any]]:
    with tempfile.TemporaryDirectory(prefix="horo-auxiliary-ctest-") as scratch:
        inventory = subprocess.check_output(
            ["ctest", "--preset", preset, "--show-only=json-v1", "--output-junit", str(Path(scratch) / "discovery.xml")],
            cwd=checkout, encoding="utf-8",
        )
    report = json.loads(inventory)
    if report["kind"] != "ctestInfo" or not report["tests"]:
        raise ValueError(f"{preset} has no CTest inventory")
    selected = []
    for test in report["tests"]:
        if any(prop["name"] == "DISABLED" and prop["value"] is True for prop in test.get("properties", ())):
            continue
        command = test.get("command", [])
        if not command:
            raise ValueError(f"{preset} has an enabled test without a runnable command: {test['name']}")
        artifact = (directory / command[0]).resolve(strict=True)
        if not artifact.is_relative_to(directory / "tests") or str(artifact) not in graph_paths or not artifact.is_file():
            raise ValueError(f"{preset} test is outside the native build boundary: {test['name']}")
        selected.append(test)
    if not selected:
        raise ValueError(f"{preset} has no enabled native test cases")
    return selected


def unaffected_sources(checkout: Path, preset: str, candidates: set[str]) -> list[str]:
    directory, targets = build_boundary(checkout, preset)
    ninja = dev._configured_ninja(dev._configured_build_cache(directory), single_config=True)
    evidence = dev._ImpactSnapshot()
    evidence.require_graph(directory)
    evidence.watch(directory, dev._NINJA_LOG_FILES)
    graph = subprocess.check_output([str(ninja), "-t", "graph", *targets], cwd=directory, encoding="utf-8")
    paths, _, _ = dev._parse_ninja_impact_graph(graph)
    graph_paths = {os.path.normpath(directory / path) for path in paths.values()}
    candidates_by_path = {str(checkout / path): path for path in candidates}
    affected = {path for candidate, path in candidates_by_path.items() if candidate in graph_paths}
    tests = native_test_inventory(checkout, directory, preset, graph_paths)
    test_metadata = json.dumps(tests, ensure_ascii=False)
    affected.update(path for path in candidates if Path(path).name in test_metadata)

    def observe_dependency(_output: str, path: str) -> None:
        if source := candidates_by_path.get(path):
            affected.add(source)

    dev._impact_header_outputs(directory, ninja, graph, (), target_scoped=True, record_dependency=observe_dependency)
    outputs, _ = dev._impact_compile_inputs(graph)
    if not dev._ninja_objects_are_current(directory, ninja, sorted(outputs)):
        raise ValueError(f"{preset} compile inputs are not current")
    evidence.verify()
    return sorted(candidates - affected)


def capture(checkout: Path, revision: str, debug: dict[str, Any], presets: list[str]) -> dict[str, Any]:
    require_clean_revision(checkout, revision)
    if debug.get("revision") != revision or debug.get("schema_version") != DEBUG_SCHEMA_VERSION:
        raise ValueError("the isolated Debug evidence does not describe this checkout")
    candidates = set(debug.get("isolated_debug", {}).get("routes", {}))
    if change_kind(sorted(candidates)) != "isolated":
        raise ValueError("no canonical test-only Debug routes")
    unaffected = {}
    for preset in presets:
        try:
            if paths := unaffected_sources(checkout, preset, candidates):
                unaffected[preset] = paths
        except (OSError, ValueError, KeyError, TypeError, subprocess.CalledProcessError) as error:
            print(f"Linux auxiliary evidence unavailable for {preset}: {error}", file=sys.stderr)
    require_clean_revision(checkout, revision)
    return {"schema_version": SCHEMA_VERSION, "revision": revision, "unaffected": unaffected}


def skipped_variants(paths: list[str], base: str, evidence: dict[str, Any]) -> list[str]:
    if (change_kind(paths) != "isolated" or evidence.get("revision") != base
            or evidence.get("schema_version") != SCHEMA_VERSION):
        return []
    unaffected = evidence.get("unaffected")
    if not isinstance(unaffected, dict):
        return []
    return [preset for preset in VARIANTS if isinstance(unaffected.get(preset), list)
            and all(path in unaffected[preset] for path in paths)]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    actions = parser.add_subparsers(dest="action", required=True)
    publish = actions.add_parser("capture")
    publish.add_argument("--revision", required=True)
    publish.add_argument("--debug-evidence", type=Path, required=True)
    publish.add_argument("--output", type=Path, required=True)
    publish.add_argument("--preset", action="append", choices=VARIANTS, required=True)
    select = actions.add_parser("select")
    select.add_argument("--base", required=True)
    select.add_argument("--revision", required=True)
    select.add_argument("--evidence", type=Path, required=True)
    args = parser.parse_args()
    checkout = dev.REPOSITORY_ROOT.resolve()
    try:
        if args.action == "capture":
            debug = json.loads(args.debug_evidence.read_text(encoding="utf-8"))
            receipt = capture(checkout, args.revision, debug, args.preset)
            if receipt["unaffected"]:
                args.output.write_text(json.dumps(receipt, separators=(",", ":")), encoding="utf-8")
                with Path(os.environ["GITHUB_OUTPUT"]).open("a", encoding="utf-8") as output:
                    print("ready=true", file=output)
        else:
            paths = changed_files(checkout, args.base, args.revision)
            receipt = json.loads(args.evidence.read_text(encoding="utf-8"))
            skips = skipped_variants(paths, args.base, receipt)
            if skips:
                print(f"Unchanged Linux auxiliary qualifications: {', '.join(skips)}")
                with Path(os.environ["GITHUB_OUTPUT"]).open("a", encoding="utf-8") as output:
                    for preset in skips:
                        print(f"{VARIANTS[preset]}=true", file=output)
    except (OSError, ValueError, KeyError, TypeError, subprocess.CalledProcessError) as error:
        print(f"Linux auxiliary scope {args.action} failed: {error}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
