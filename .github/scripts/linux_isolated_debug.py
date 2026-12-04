"""Use canonical Debug evidence to qualify isolated Linux unit-test builds."""

from __future__ import annotations

import argparse
from collections import defaultdict
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
from typing import Any

from run_focused_linux_debug import run_selected_tests
from select_pr_debug_scope import HEADER_SUFFIXES, LINUX_DEBUG_BOUNDARY, LinuxExecutable, read_linux_contracts

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "scripts"))
import dev
from capture_header_dependencies import SCHEMA_VERSION, compiler_recipes, git, relative_path, require_clean_revision


def changed_files(checkout: Path, base: str, revision: str) -> list[str]:
    if not all(re.fullmatch(r"[0-9a-f]{40}", value) for value in (base, revision)):
        raise ValueError("isolated Debug evidence requires full Git revisions")
    if git(checkout, "rev-parse", "HEAD").decode("ascii").strip() != revision:
        raise ValueError("the checkout does not match the requested Debug revision")
    if git(checkout, "merge-base", base, revision).decode("ascii").strip() != base:
        raise ValueError("the requested base is not the Git merge base")
    records = git(checkout, "diff", "--raw", "--no-renames", "-z", base, revision, "--").split(b"\0")
    if records.pop() or len(records) % 2:
        raise ValueError("Git returned an invalid Debug diff")
    paths = []
    for metadata, raw_path in zip(records[::2], records[1::2]):
        old_mode, new_mode, _, _, status = metadata.split()
        if status != b"M" or old_mode[1:] != new_mode or new_mode not in {b"100644", b"100755"}:
            return []
        paths.append(relative_path(os.fsdecode(raw_path)).as_posix())
    return sorted(paths)


def change_kind(paths: list[str]) -> str:
    if paths and all(path.startswith("tests/unit/") and path.endswith(".cpp") for path in paths):
        return "isolated"
    if paths and all(Path(path).suffix.lower() in HEADER_SUFFIXES for path in paths):
        return "headers"
    return ""


def profiles(directory: Path) -> dict[str, str]:
    result = {}
    registry = directory / "linux-isolated-tests.tsv"
    for line in registry.read_text(encoding="utf-8").splitlines():
        suite, profile = line.split("\t")
        if suite in result or not re.fullmatch(r"[A-Za-z0-9_][A-Za-z0-9_.+\-]*", suite) or profile not in dev._MODULE_BUILDS:
            raise ValueError(f"invalid Linux isolated registration: {line}")
        result[suite] = profile
    return result


def suite_fingerprints(directory: Path, checkout: Path, ninja: Path, inputs: dict[str, list[str]],
                       suites: set[str]) -> dict[str, dict[str, str]]:
    selected = {}
    for output, sources in inputs.items():
        owners = dev._source_output_targets([output])
        if owners and owners[0] in suites:
            selected[output] = sources
    recipes = compiler_recipes(directory, ninja, selected)
    fingerprints: dict[str, dict[str, str]] = defaultdict(dict)
    for output, (working_directory, source, command) in recipes.items():
        if Path(working_directory).resolve() != directory:
            raise ValueError(f"unexpected compile recipe directory for {output}")
        source_path = (directory / source).resolve(strict=True)
        name = source_path.relative_to(checkout).as_posix()
        suite, = dev._source_output_targets([output])
        if not name.startswith("tests/") or name in fingerprints[suite]:
            raise ValueError(f"unexpected or duplicate compile source for {suite}: {name}")
        normalized = command.replace(directory.as_posix(), "$BUILD").replace(checkout.as_posix(), "$SOURCE")
        fingerprints[suite][name] = hashlib.sha256(normalized.encode("utf-8")).hexdigest()
    if fingerprints.keys() != suites:
        raise ValueError("missing compile recipes for selected Linux test executables")
    return dict(fingerprints)


def read_graph(directory: Path, targets: list[str]) -> tuple[Path, str, dict[str, list[str]]]:
    cache = dev._configured_build_cache(directory)
    if cache.get("CMAKE_BUILD_TYPE") != "Debug":
        raise ValueError("isolated test selection requires a Debug graph")
    ninja = dev._configured_ninja(cache, single_config=True)
    graph = subprocess.check_output([str(ninja), "-t", "graph", *targets], cwd=directory, encoding="utf-8")
    inputs, _ = dev._impact_compile_inputs(graph)
    return ninja, graph, inputs


def capture(checkout: Path, directory: Path, evidence: dict[str, Any], revision: str) -> None:
    require_clean_revision(checkout, revision)
    if (evidence["schema_version"] != SCHEMA_VERSION or evidence["revision"] != revision
            or evidence["targets"] != list(LINUX_DEBUG_BOUNDARY)):
        raise ValueError("isolated routes require the canonical Debug evidence")
    registrations = read_linux_contracts(directory / "linux-focused-tests.tsv")
    isolated = profiles(directory)
    ninja, graph, inputs = read_graph(directory, list(LINUX_DEBUG_BOUNDARY))
    if sorted(inputs) != evidence["compiler_outputs"]:
        raise ValueError("the Debug graph differs from its compiler evidence")
    recipes = suite_fingerprints(directory, checkout, ninja, inputs, set(isolated))
    routes = {}
    for path, suite in registrations.items():
        if suite not in isolated or path not in recipes[suite]:
            continue
        consumers = evidence["test_source_consumers"].get(path, [])
        if len(consumers) != 1 or dev._source_output_targets(consumers) != [suite]:
            continue
        if dev._impact_graph_consumers(graph, consumers, "Debug") == ([suite], [], [f"tests/{suite}"]):
            routes[path] = [isolated[suite], suite]
    evidence["isolated_debug"] = {"routes": routes, "recipes": recipes}


def admitted_groups(paths: list[str], evidence: dict[str, Any], base: str) -> dict[str, set[str]]:
    if change_kind(paths) != "isolated" or evidence.get("revision") != base or evidence.get("schema_version") != SCHEMA_VERSION:
        return {}
    routes = evidence.get("isolated_debug", {}).get("routes", {})
    if not all(path in routes for path in paths):
        return {}
    groups: dict[str, set[str]] = defaultdict(set)
    for path in paths:
        profile, suite = routes[path]
        if profile not in dev._MODULE_BUILDS or not re.fullmatch(r"[A-Za-z0-9_][A-Za-z0-9_.+\-]*", suite):
            raise ValueError(f"invalid canonical Debug route for {path}")
        groups[profile].add(suite)
    return dict(groups)


def prepare(checkout: Path, groups: dict[str, set[str]], evidence: dict[str, Any],
            dependency_cache: Path) -> dict[str, list[str]]:
    result = {}
    for profile, suites in sorted(groups.items()):
        directory = checkout / "build" / f"ci-isolated-{profile}"
        flag, _ = dev._MODULE_BUILDS[profile]
        subprocess.run(["cmake", "--preset", "ci-linux-debug", "-B", str(directory), f"-D{flag}=ON",
                        f"-DPython3_EXECUTABLE={sys.executable}", f"-DHORO_DEPENDENCY_SDK_CACHE={dependency_cache}",
                        "-DHORO_FETCH_DEPENDENCY_SDK_PACKAGES=ON"], cwd=checkout, check=True)
        configured = profiles(directory)
        if any(configured.get(suite) != profile for suite in suites):
            raise ValueError(f"the {profile} graph does not register every selected suite")
        ninja, _, inputs = read_graph(directory, sorted(suites))
        actual = suite_fingerprints(directory, checkout, ninja, inputs, suites)
        expected = {suite: evidence["isolated_debug"]["recipes"][suite] for suite in suites}
        if actual != expected:
            raise ValueError(f"the {profile} C++ test recipes differ from canonical Debug")
        print(f"Isolated {profile}: {', '.join(sorted(suites))} ({len(inputs)} compile outputs)")
        result[profile] = sorted(suites)
    return result


def run(checkout: Path, plan: dict[str, list[str]]) -> int:
    if not isinstance(plan, dict) or not plan:
        raise ValueError("the prepared Linux Debug plan is empty")
    for profile, suites in sorted(plan.items()):
        if profile not in dev._MODULE_BUILDS or not isinstance(suites, list) or not suites:
            raise ValueError("invalid prepared Linux Debug profile")
        directory = checkout / "build" / f"ci-isolated-{profile}"
        configured = profiles(directory)
        if any(configured.get(suite) != profile for suite in suites):
            raise ValueError(f"the prepared {profile} plan contains an unregistered suite")
        subprocess.run(["cmake", "--build", str(directory), "--parallel", "4", "--target", *suites],
                       cwd=checkout, check=True)
        command = ["ctest", "--test-dir", str(directory), "--output-on-failure", "--no-tests=error",
                   "--parallel", "4", "-LE", "gui|tooling", "--output-junit", str(directory / "ctest.xml")]
        executables = {suite: LinuxExecutable(f"tests/{suite}", run_tests=True) for suite in suites}
        if status := run_selected_tests(command, executables, directory, ()):
            return status
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    actions = parser.add_subparsers(dest="action", required=True)
    for operation in ("identify", "prepare"):
        action = actions.add_parser(operation)
        action.add_argument("--base", required=True)
        action.add_argument("--revision", required=True)
    prepare_args = actions.choices["prepare"]
    prepare_args.add_argument("--evidence", required=True, type=Path)
    prepare_args.add_argument("--plan", required=True, type=Path)
    prepare_args.add_argument("--dependency-cache", required=True, type=Path)
    capture_args = actions.add_parser("capture")
    capture_args.add_argument("--revision", required=True)
    capture_args.add_argument("--build-dir", required=True, type=Path)
    capture_args.add_argument("--evidence", required=True, type=Path)
    run_args = actions.add_parser("run")
    run_args.add_argument("--plan", required=True, type=Path)
    args = parser.parse_args()
    checkout = dev.REPOSITORY_ROOT.resolve()
    try:
        if args.action == "identify":
            print(change_kind(changed_files(checkout, args.base, args.revision)))
        elif args.action == "capture":
            evidence = json.loads(args.evidence.read_text(encoding="utf-8"))
            capture(checkout, args.build_dir.resolve(), evidence, args.revision)
            print(json.dumps(evidence, separators=(",", ":")))
        elif args.action == "prepare":
            require_clean_revision(checkout, args.revision)
            evidence = json.loads(args.evidence.read_text(encoding="utf-8"))
            groups = admitted_groups(changed_files(checkout, args.base, args.revision), evidence, args.base)
            if groups:
                scope = prepare(checkout, groups, evidence, args.dependency_cache)
                require_clean_revision(checkout, args.revision)
                args.plan.parent.mkdir(parents=True, exist_ok=True)
                args.plan.write_text(json.dumps({"revision": args.revision, "profiles": scope}), encoding="utf-8")
                with Path(os.environ["GITHUB_OUTPUT"]).open("a", encoding="utf-8") as output:
                    print("selected=true", file=output)
        else:
            plan = json.loads(args.plan.read_text(encoding="utf-8"))
            require_clean_revision(checkout, plan["revision"])
            return run(checkout, plan["profiles"])
    except (OSError, ValueError, KeyError, TypeError, subprocess.CalledProcessError) as error:
        print(f"Linux isolated Debug {args.action} failed: {error}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
