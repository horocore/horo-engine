"""Select a closed, CMake-registered Debug scope from a Ninja impact report."""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import json
import os
from pathlib import Path, PurePosixPath
import re
import sys
from typing import Any


HEADER_SUFFIXES = {".h", ".hh", ".hpp", ".hxx", ".inl", ".ipp", ".tpp"}
LINUX_DEBUG_BOUNDARY = ("all", "HoroEditorUiPaintShaderCook", "HoroEditorClusteredLightingShaderCook")
LINUX_PRODUCTION_REGISTRY = "linux-focused-production.tsv"


@dataclass(frozen=True)
class LinuxExecutable:
    artifact: str
    run_tests: bool


@dataclass(frozen=True)
class LinuxProductionOwner:
    target: str
    executables: dict[str, LinuxExecutable]


@dataclass(frozen=True)
class LinuxFocusSelection:
    build_targets: list[str]
    executables: dict[str, LinuxExecutable]
    requires_product_qualification: bool


def read_contracts(path: Path) -> dict[str, set[str]]:
    contracts: dict[str, set[str]] = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        owner, suite = line.split("\t")
        if not owner or not suite:
            raise ValueError("a focus registration needs an owner and a test executable")
        contracts.setdefault(owner, set()).add(suite)
        contracts.setdefault(suite, set()).add(suite)
    return contracts


def read_linux_contracts(registrations: Path) -> dict[str, str]:
    contracts: dict[str, str] = {}
    for line in registrations.read_text(encoding="utf-8").splitlines():
        source, suite = line.split("\t")
        path = PurePosixPath(source)
        if (not path.is_relative_to("tests/unit") or path.suffix != ".cpp" or path.as_posix() != source
                or ".." in path.parts or not re.fullmatch(r"[A-Za-z0-9_][A-Za-z0-9_.+\-]*", suite)):
            raise ValueError(f"invalid Linux focused test registration for {source}")
        if source in contracts:
            raise ValueError(f"duplicate Linux focused test registration for {source}")
        contracts[source] = suite
    return contracts


def read_linux_production_contracts(registrations: Path) -> dict[str, LinuxProductionOwner]:
    source_owners: dict[str, str] = {}
    executables: dict[str, dict[str, LinuxExecutable]] = {}
    for line in registrations.read_text(encoding="utf-8").splitlines():
        role, owner, *fields = line.split("\t")
        if not re.fullmatch(r"[A-Za-z0-9_][A-Za-z0-9_.+\-]*", owner):
            raise ValueError(f"invalid Linux focused production target {owner}")
        if role == "source" and len(fields) == 1:
            source, = fields
            path = PurePosixPath(source)
            if (not path.parts or path.parts[0] not in {"src", "apps"} or path.suffix != ".cpp"
                    or path.as_posix() != source or ".." in path.parts or "\\" in source or source in source_owners):
                raise ValueError(f"invalid or duplicate Linux focused production source {source}")
            source_owners[source] = owner
        elif role in {"test", "build-only"} and len(fields) == 2:
            target, artifact = fields
            path = PurePosixPath(artifact)
            targets = executables.setdefault(owner, {})
            if (not re.fullmatch(r"[A-Za-z0-9_][A-Za-z0-9_.+\-]*", target) or target in targets or artifact == "."
                    or path.is_absolute() or path.as_posix() != artifact or ".." in path.parts or "\\" in artifact):
                raise ValueError(f"invalid or duplicate Linux focused executable {target}")
            targets[target] = LinuxExecutable(artifact, run_tests=role == "test")
        else:
            raise ValueError(f"invalid Linux focused production registration for {owner}")
    if set(source_owners.values()) != executables.keys() or any(
        not any(executable.run_tests for executable in targets.values()) for targets in executables.values()
    ):
        raise ValueError("a Linux focused production owner requires sources and executable tests")
    return {source: LinuxProductionOwner(owner, executables[owner]) for source, owner in source_owners.items()}


def contract_owners(path: str, owners: list[str], contracts: dict[str, set[str]]) -> list[str]:
    suffix = PurePosixPath(path).suffix.lower()
    if suffix == ".cpp" and len(owners) == 1:
        owner, = owners
        prefix = "tests/unit/" if owner in contracts.get(owner, ()) else "src/"
        if path.startswith(prefix):
            return owners
    if suffix in HEADER_SUFFIXES and path.startswith(("src/", "include/Horo/", "tests/unit/")):
        return owners
    return []


def has_focused_evidence(report: dict[str, Any], reference_target: str) -> bool:
    if report["scope"] != "focused" or "graph_source" in report or not report["compile_outputs"]:
        return False
    comparison = report["comparison"]
    return (comparison["reference_target"] == reference_target and comparison["affected_only_objects"] == 0
            and 0 < comparison["affected_objects"] < comparison["reference_objects"])


def focused_targets(report: dict[str, Any], files: list[str], contracts: dict[str, set[str]],
                    reference_target: str) -> list[str]:
    if report["within_target"] != reference_target or not has_focused_evidence(report, reference_target):
        return []

    owners: set[str] = set()
    for path in files:
        candidates = contract_owners(path, report["owners"].get(path, []), contracts)
        if not candidates or not all(owner in contracts for owner in candidates):
            return []
        owners.update(candidates)
    if not owners:
        return []
    suites = set().union(*(contracts[owner] for owner in owners))
    selected = sorted(owners | suites)
    if report["build_targets"] == selected and report["executable_consumers"] == sorted(suites):
        return selected
    return []


def build_inputs(report: dict[str, Any]) -> list[str]:
    documentation = set(report["documentation"])
    return [path for path in report["files"] if path not in documentation]


def registered_linux_selection(reach: dict[str, Any], files: list[str], contracts: dict[str, str],
                               production: dict[str, LinuxProductionOwner]) -> LinuxFocusSelection | None:
    if reach["loadable_library_consumers"] != []:
        return None
    owners: set[str] = set()
    executables: dict[str, LinuxExecutable] = {}
    for path in files:
        if suite := contracts.get(path):
            owner, consumers = suite, {suite: LinuxExecutable(f"tests/{suite}", run_tests=True)}
        elif contract := production.get(path):
            owner, consumers = contract.target, contract.executables
        else:
            return None
        if reach["owners"].get(path) != [owner]:
            return None
        owners.add(owner)
        for target, executable in consumers.items():
            if executables.setdefault(target, executable) != executable:
                return None
    selected = sorted(owners.union(executables))
    artifacts = sorted(executable.artifact for executable in executables.values())
    if (selected and len(set(artifacts)) == len(artifacts)
            and reach["executable_consumers"] == sorted(executables) and reach["executable_artifacts"] == artifacts):
        return LinuxFocusSelection(selected, executables, any(path in production for path in files))
    return None


def linux_focus_selection(report: dict[str, Any], contracts: dict[str, str],
                          production: dict[str, LinuxProductionOwner]) -> LinuxFocusSelection | None:
    if report.get("within_targets") != list(LINUX_DEBUG_BOUNDARY) or not has_focused_evidence(report, "all"):
        return None
    selection = registered_linux_selection(report, build_inputs(report), contracts, production)
    if selection and selection.build_targets == report["build_targets"]:
        return selection
    return None


def linux_header_candidate_selection(report: dict[str, Any], contracts: dict[str, str],
                                     production: dict[str, LinuxProductionOwner]) -> LinuxFocusSelection | None:
    if (report["targets"] != list(LINUX_DEBUG_BOUNDARY) or report["compiler_profile_matches"] is not True
            or not 0 < len(report["observed_compile_candidates"]) < report["compiler_output_count"]):
        return None
    reach = report["header_candidate_reach"]
    if reach["unmapped_compile_outputs"]:
        return None
    return registered_linux_selection(reach, sorted(reach["sources"]), contracts, production)


def read_linux_registrations(registrations: Path) -> tuple[dict[str, str], dict[str, LinuxProductionOwner]]:
    contracts = read_linux_contracts(registrations)
    registry = registrations.with_name(LINUX_PRODUCTION_REGISTRY)
    production = read_linux_production_contracts(registry) if registry.is_file() else {}
    return contracts, production


def read_linux_focus_selection(report: dict[str, Any], registrations: Path) -> LinuxFocusSelection | None:
    return linux_focus_selection(report, *read_linux_registrations(registrations))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("report", type=Path)
    parser.add_argument("registrations", type=Path)
    parser.add_argument("--reference-target")
    linux = parser.add_mutually_exclusive_group()
    linux.add_argument("--linux", action="store_true", help="admit audited Linux test and production translation units")
    linux.add_argument("--linux-header-audit", action="store_true", help="report registered reach of observed header candidates")
    args = parser.parse_args()
    if (args.linux or args.linux_header_audit) and args.reference_target:
        parser.error("--linux selects the Linux Debug preset graph")
    if not (args.linux or args.linux_header_audit or args.reference_target):
        parser.error("provide --reference-target for Windows registrations")

    try:
        report = json.loads(args.report.read_text(encoding="utf-8"))
        if args.linux_header_audit:
            proposal = linux_header_candidate_selection(report, *read_linux_registrations(args.registrations))
            if proposal:
                print(f"Registered Linux Debug header candidates reach {', '.join(proposal.build_targets)}.")
            else:
                print("Observed header candidates have no closed Linux Debug focus registration.")
            return 0
        files = build_inputs(report)
        linux_selection = None
        if args.linux:
            linux_selection = read_linux_focus_selection(report, args.registrations)
            targets = linux_selection.build_targets if linux_selection else []
        else:
            targets = focused_targets(report, files, read_contracts(args.registrations), args.reference_target)
        print("### PR Debug build impact\n")
        print(f"Reviewed {len(files)} changed build inputs and {len(report['documentation'])} architecture or ADR documents.")
        if report["scope"] == "focused" and (comparison := report.get("comparison")) is not None:
            print(f"Found {len(report['compile_outputs'])} directly affected compile outputs.")
            reference = "the default build target" if args.linux else "the preset"
            print(f"The impact graph reaches {comparison['affected_objects']} C++ objects, "
                  f"compared with {comparison['reference_objects']} in {reference}.")
            print(f"There are {comparison['shared_objects']} shared objects and "
                  f"{comparison['affected_only_objects']} affected objects outside {reference}.")
        else:
            print(f"Focused scope could not be confirmed for {len(report['reasons'])} inputs.")
        selection = ", ".join(targets) if targets else "complete preset"
        if linux_selection and linux_selection.requires_product_qualification:
            print(f"\nDebug selection is {selection}, plus the fixed Linux qualification targets.")
        else:
            print(f"\nDebug selection is {selection}.")
        if targets and (output_path := os.environ.get("GITHUB_OUTPUT")):
            with Path(output_path).open("a", encoding="utf-8") as output:
                print("focused=true", file=output)
                if linux_selection:
                    value = "true" if linux_selection.requires_product_qualification else "false"
                    print(f"product_qualification={value}", file=output)
    except (OSError, ValueError, TypeError, KeyError) as error:
        print(f"The complete Debug preset will run because the focus evidence is unavailable ({error}).")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
