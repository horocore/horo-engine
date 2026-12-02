"""Capture tracked-header consumers from a clean Git revision and complete Ninja build."""

from __future__ import annotations

import argparse
from collections.abc import Sequence
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys

import dev


SCHEMA_VERSION = 3
HEADER_PROVENANCE = "target-includes/header-provenance.tsv"
PREPARABLE_HEADERS = "target-includes/preparable-headers.tsv"
COMPILER_ENVIRONMENT = ("CPATH", "C_INCLUDE_PATH", "CPLUS_INCLUDE_PATH", "OBJC_INCLUDE_PATH", "INCLUDE", "SDKROOT",
                        "GCC_EXEC_PREFIX", "COMPILER_PATH", "LIBRARY_PATH", "PATH", "ImageOS", "ImageVersion")


def git(checkout: Path, *arguments: str) -> bytes:
    return subprocess.check_output(["git", "--no-optional-locks", *arguments], cwd=checkout)


def require_clean_revision(checkout: Path, revision: str) -> str:
    commit = git(checkout, "rev-parse", "--verify", "--end-of-options", f"{revision}^{{commit}}")
    if commit != git(checkout, "rev-parse", "HEAD"):
        raise ValueError("the requested revision must be the current checkout's HEAD")
    if git(checkout, "status", "--porcelain=v1", "--untracked-files=all", "-z"):
        raise ValueError("dependency evidence requires a clean checkout")
    return commit.decode("ascii").strip()


def tracked_headers(checkout: Path) -> dict[str, str]:
    headers: dict[str, str] = {}
    files = git(checkout, "ls-tree", "-r", "--full-tree", "-z", "HEAD")
    for record in filter(None, files.split(b"\0")):
        metadata, raw_path = record.split(b"\t", 1)
        mode, _, _ = metadata.split()
        name = os.fsdecode(raw_path)
        relative = Path(name)
        if relative.suffix.lower() not in dev._HEADER_SUFFIXES or mode not in {b"100644", b"100755"}:
            continue
        path = checkout / relative
        canonical = path.resolve()
        if canonical != path or not path.is_file():
            raise ValueError(f"tracked header is not a regular file at its checkout path: {name}")
        key = os.path.normcase(canonical)
        if key in headers:
            raise ValueError(f"multiple tracked headers resolve to {name}")
        headers[key] = name
    return headers


def configured_graph(directory: Path, targets: Sequence[str]) -> tuple[Path, str, str, dev._ImpactSnapshot]:
    cache = dev._configured_build_cache(directory)
    ninja = dev._refresh_impact_ninja(directory, cache)
    evidence = dev._ImpactSnapshot()
    evidence.require_graph(directory)
    graph = subprocess.check_output([str(ninja), "-t", "graph", *targets], cwd=directory,
                                    encoding="utf-8", errors="replace")
    return ninja, cache.get("CMAKE_BUILD_TYPE", ""), graph, evidence


def compiler_profile(directory: Path, ninja: Path, inputs: dict[str, list[str]], evidence: dev._ImpactSnapshot) -> str:
    """Fingerprint exact recipes, compiler discovery, and the environment that changes header search."""
    records = json.loads(subprocess.check_output([str(ninja), "-t", "compdb", "-x"], cwd=directory, encoding="utf-8"))
    recipes: dict[str, tuple[str, str, str]] = {}
    for record in records:
        output = record["output"].replace("\\", "/")
        if output not in inputs:
            continue
        if output in recipes or not record["command"]:
            raise ValueError(f"Ninja did not provide a unique compile recipe for {output}")
        recipes[output] = (record["directory"], record["file"], record["command"])
    if not recipes or recipes.keys() != inputs.keys():
        raise ValueError("Ninja compile recipes do not cover the complete compiler output set")
    compiler_files = sorted(directory.glob("CMakeFiles/*/CMake*Compiler.cmake"))
    if not compiler_files:
        raise ValueError("CMake compiler discovery metadata is unavailable")
    evidence.watch(directory, [path.relative_to(directory).as_posix() for path in compiler_files])
    discovery = {path.relative_to(directory).as_posix(): digest_file(path) for path in compiler_files}
    environment = {name: os.environ.get(name) for name in COMPILER_ENVIRONMENT}
    payload = json.dumps([recipes, discovery, environment], sort_keys=True, ensure_ascii=True)
    return hashlib.sha256(payload.encode("ascii")).hexdigest()


def modified_headers(checkout: Path, base: str, head: str) -> list[str]:
    if git(checkout, "merge-base", base, head).decode("ascii").strip() != base:
        raise ValueError("the expected base revision does not match the Git merge base")
    raw_diff = git(checkout, "diff", "--raw", "--no-renames", "-z", base, head, "--")
    records = raw_diff.split(b"\0")
    if records.pop() or len(records) % 2:
        raise ValueError("Git returned an invalid header diff")
    names = []
    for metadata, raw_path in zip(records[::2], records[1::2]):
        old_mode, new_mode, _, _, status = metadata.split()
        name = os.fsdecode(raw_path)
        if (status != b"M" or old_mode[1:] != new_mode or new_mode not in {b"100644", b"100755"}
                or Path(name).suffix.lower() not in dev._HEADER_SUFFIXES):
            raise ValueError(f"the diff is not limited to existing regular header modifications: {name}")
        names.append(name)
    if not names:
        raise ValueError("the diff does not modify any headers")
    return sorted(names)


def relative_path(value: str) -> Path:
    path = Path(value)
    if path.anchor or not path.parts or ".." in path.parts or path.as_posix() != value:
        raise ValueError(f"compiler evidence requires a normalized relative path: {value}")
    return path


def staged_header_origins(directory: Path, evidence: dev._ImpactSnapshot) -> dict[str, list[str]]:
    evidence.watch(directory, [HEADER_PROVENANCE])
    registry = directory / HEADER_PROVENANCE
    origins: dict[str, list[str]] = {}
    if registry.is_file():
        if registry.resolve() != registry:
            raise ValueError("staged header origins must be a regular file in the build tree")
        for line in registry.read_text(encoding="utf-8").splitlines():
            output, source, operation = line.split("\t")
            key = os.path.normcase(relative_path(output)).replace("\\", "/")
            relative_path(source)
            if operation not in {"forward", "copy"} or key in origins:
                raise ValueError(f"invalid or ambiguous staged header origin: {output}")
            origins[key] = [source, operation]
    return origins


def preparable_headers(directory: Path, evidence: dev._ImpactSnapshot) -> dict[str, list[str]]:
    evidence.watch(directory, [PREPARABLE_HEADERS])
    registry = directory / PREPARABLE_HEADERS
    entries: dict[str, list[str]] = {}
    if registry.is_file():
        if registry.resolve() != registry:
            raise ValueError("header preparation declarations must be a regular file in the build tree")
        for line in registry.read_text(encoding="utf-8").splitlines():
            output, policy = line.split("\t")
            key = os.path.normcase(relative_path(output)).replace("\\", "/")
            if output.startswith("-") or policy not in {"stable", "git-revision"} or key in entries:
                raise ValueError(f"invalid or ambiguous header preparation declaration: {output}")
            entries[key] = [output, policy]
    return entries


def prepare_required_headers(directory: Path, ninja: Path, paths: Sequence[str], declarations: dict[str, list[str]],
                             evidence: dev._ImpactSnapshot) -> list[str]:
    targets = []
    for path in paths:
        file = directory / relative_path(path)
        if file.resolve() != file:
            raise ValueError(f"recorded build header is no longer a regular build-tree file: {path}")
        if path in declarations:
            targets.append(declarations[path][0])
        elif not file.is_file():
            raise ValueError(f"missing build header has no preparation declaration: {path}")
    if not targets:
        return []

    graph = subprocess.check_output([str(ninja), "-t", "graph", *targets], cwd=directory, encoding="utf-8")
    paths_by_node, rules, dependents = dev._parse_ninja_impact_graph(graph, strict=True)
    if set(rules.values()) - {"CUSTOM_COMMAND", "phony"}:
        raise ValueError("header preparation reaches a compiler, linker, or unsupported rule")
    nodes = {path: node for node, path in paths_by_node.items()}
    prerequisites = dev._ninja_impact_prerequisites(dependents)
    for path in targets:
        node = nodes.get(path)
        producers = (node, *prerequisites.get(node, ()))
        if not any(rules.get(producer) == "CUSTOM_COMMAND" for producer in producers):
            raise ValueError(f"declared build header lacks an exact Ninja custom producer: {path}")

    evidence.verify()
    result = subprocess.run([str(ninja), "-j", "2", *targets], cwd=directory, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True, check=False)
    if result.returncode:
        raise ValueError(f"preparing observed build headers failed\n{result.stdout.strip()}")
    evidence.verify()
    return targets


def revision_header_hashes(checkout: Path, revision: str) -> set[str]:
    short = git(checkout, "rev-parse", "--short=12", revision).decode("ascii").strip()
    header = f'#pragma once\n#define HORO_SOURCE_REVISION "{short}"\n'
    return {hashlib.sha256(content.encode("ascii")).hexdigest() for content in (header, header.replace("\n", "\r\n"))}


def digest_file(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def build_header_hashes(directory: Path, checkout: Path, paths: Sequence[str], origins: dict[str, list[str]],
                        evidence: dev._ImpactSnapshot) -> dict[str, str]:
    files = {name: directory / relative_path(name) for name in paths}
    evidence.watch(directory, paths)
    digests = {}
    for name, path in files.items():
        if path.resolve() != path or not path.is_file():
            raise ValueError(f"recorded build header is missing or is no longer a regular build-tree file: {name}")
        digest = digest_file(path)
        if (origin := origins.get(name)) and origin[1] == "copy":
            source = checkout / relative_path(origin[0])
            if source.resolve() != source or digest_file(source) != digest:
                raise ValueError(f"staged header copy differs from its declared source: {name}")
        digests[name] = digest
    return digests


def observed_candidates(report: dict[str, object], headers: list[str], modified_build_headers: list[str],
                        inputs: dict[str, list[str]]) -> list[str]:
    selected: set[str] = set()
    for field, names in (("tracked_headers", headers), ("build_headers", modified_build_headers)):
        records = report.get(field)
        if not isinstance(records, dict):
            raise ValueError(f"compiler evidence lacks {field}")
        for name in names:
            outputs = records.get(name)
            if not isinstance(outputs, list) or any(not isinstance(output, str) or output not in inputs for output in outputs):
                raise ValueError(f"compiler evidence has invalid consumers for {name}")
            selected.update(outputs)
    return sorted(selected)


def capture(build: Path, revision: str, targets: Sequence[str]) -> dict[str, object]:
    checkout = dev.REPOSITORY_ROOT.resolve()
    directory = build.resolve()
    with dev._impact_lease(executing=True):
        commit = require_clean_revision(checkout, revision)
        headers = tracked_headers(checkout)
        ninja, configuration, graph, evidence = configured_graph(directory, targets)
        evidence.watch(directory, dev._NINJA_LOG_FILES)
        inputs, pch_side_outputs = dev._impact_compile_inputs(graph)
        if any(Path(output).is_absolute() or ".." in Path(output).parts for output in inputs):
            raise ValueError("Ninja did not provide checkout-independent compiler output paths")
        consumers: dict[str, set[str]] = {name: set() for name in headers.values()}
        build_headers: dict[str, set[str]] = {}
        build_prefix = os.path.normcase(directory) + os.sep

        def add_dependency(output: str, path: str) -> None:
            if name := headers.get(path):
                consumers[name].add(output)
            elif path.startswith(build_prefix) and Path(path).suffix.lower() in dev._HEADER_SUFFIXES:
                staged = Path(path[len(build_prefix):]).as_posix()
                build_headers.setdefault(staged, set()).add(output)

        dev._impact_header_outputs(directory, ninja, graph, (), target_scoped=True, record_dependency=add_dependency)
        if not dev._ninja_objects_are_current(directory, ninja, sorted(inputs)):
            raise ValueError("Ninja could not verify that all compiler commands and inputs are current")
        profile = compiler_profile(directory, ninja, inputs, evidence)
        origins = staged_header_origins(directory, evidence)
        prepare = preparable_headers(directory, evidence)
        if origins.keys() & prepare.keys():
            raise ValueError("staged and preparable header declarations overlap")
        generated = build_header_hashes(directory, checkout, sorted(build_headers), origins, evidence)
        revision_paths = (name for name, (_, policy) in prepare.items() if policy == "git-revision" and name in generated)
        for name in revision_paths:
            if generated[name] not in revision_header_hashes(checkout, commit):
                raise ValueError(f"generated revision header does not name the captured base: {name}")

        producers = {path.removesuffix(".pch") + ".obj" for path in pch_side_outputs}
        producers.update(path for path in inputs if path.endswith((".gch", ".pch")))
        downstream = {output: dev._impact_pch_consumers(graph, {output}, pch_side_outputs, inputs) for output in producers}
        for records in (consumers, build_headers):
            for outputs in records.values():
                for producer in producers.intersection(outputs):
                    outputs.update(downstream[producer])

        if require_clean_revision(checkout, revision) != commit:
            raise ValueError("the checked-out revision changed while reading compiler dependencies")
        evidence.verify()

    return {
        "schema_version": SCHEMA_VERSION,
        "revision": commit,
        "configuration": configuration,
        "compiler_profile": profile,
        "targets": list(targets),
        "compiler_outputs": sorted(inputs),
        "tracked_headers": {name: sorted(outputs) for name, outputs in sorted(consumers.items())},
        "build_headers": {name: sorted(outputs) for name, outputs in sorted(build_headers.items())},
        "build_header_hashes": generated,
        "staged_header_origins": origins,
        "preparable_headers": prepare,
    }


def changed_build_headers(checkout: Path, base: str, head: str, hashes: dict[str, str], actual: dict[str, str],
                          origins: dict[str, list[str]], declarations: dict[str, list[str]], headers: list[str]) -> list[str]:
    changed = []
    for path, digest in actual.items():
        if path in declarations and declarations[path][1] == "git-revision":
            if (hashes[path] not in revision_header_hashes(checkout, base)
                    or digest not in revision_header_hashes(checkout, head)):
                raise ValueError(f"generated revision header does not name the expected commit: {path}")
        elif digest != hashes[path]:
            origin = origins.get(path)
            if not origin or origin[1] != "copy" or origin[0] not in headers:
                raise ValueError(f"an observed build header changed since the base build: {path}")
        if digest != hashes[path]:
            changed.append(path)
    return changed


def check_profile(build: Path, revision: str, targets: Sequence[str], baseline: Path, base: str, *,
                  prepare_generated: bool = False) -> dict[str, object]:
    """Compare a configured graph and observed build headers to a built base."""
    checkout = dev.REPOSITORY_ROOT.resolve()
    directory = build.resolve()
    report = json.loads(baseline.read_text(encoding="utf-8"))
    if not isinstance(report, dict) or report.get("schema_version") != SCHEMA_VERSION:
        raise ValueError("unsupported compiler dependency evidence schema")
    if not re.fullmatch(r"[0-9a-f]{40}|[0-9a-f]{64}", base) or report.get("revision") != base:
        raise ValueError("compiler dependency evidence does not match the expected base commit")
    with dev._impact_lease(executing=True):
        head = require_clean_revision(checkout, revision)
        headers = modified_headers(checkout, base, head)
        tracked = report.get("tracked_headers")
        if not isinstance(tracked, dict) or any(header not in tracked for header in headers):
            raise ValueError("base compiler records do not cover the modified headers")
        ninja, configuration, graph, evidence = configured_graph(directory, targets)
        inputs, _ = dev._impact_compile_inputs(graph)
        if (report.get("targets") != list(targets) or report.get("configuration") != configuration
                or report.get("compiler_outputs") != sorted(inputs)
                or report.get("compiler_profile") != compiler_profile(directory, ninja, inputs, evidence)):
            raise ValueError("compiler dependency evidence does not match the configured compiler profile")
        origins = staged_header_origins(directory, evidence)
        if report.get("staged_header_origins") != origins:
            raise ValueError("staged header origins changed since the base build")
        declarations = preparable_headers(directory, evidence)
        if report.get("preparable_headers") != declarations or origins.keys() & declarations.keys():
            raise ValueError("build header preparation declarations do not match the base build")
        hashes = report.get("build_header_hashes")
        build_headers = report.get("build_headers")
        if not isinstance(hashes, dict) or not isinstance(build_headers, dict) or hashes.keys() != build_headers.keys():
            raise ValueError("compiler dependency evidence lacks recorded build header hashes")
        paths = sorted(hashes)
        prepared = prepare_required_headers(directory, ninja, paths, declarations, evidence) if prepare_generated else []
        actual = build_header_hashes(directory, checkout, paths, origins, evidence)
        changed = changed_build_headers(checkout, base, head, hashes, actual, origins, declarations, headers)
        candidates = observed_candidates(report, headers, changed, inputs)
        if require_clean_revision(checkout, revision) != head:
            raise ValueError("the checked-out revision changed while verifying the compiler profile")
        evidence.verify()
    return {"base": base, "revision": head, "modified_headers": headers,
            "compiler_profile_matches": True, "observed_compile_candidates": candidates, "prepared_headers": prepared}


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("-B", "--build-dir", type=Path, required=True)
    parser.add_argument("--revision", required=True, help="exact checked-out revision")
    parser.add_argument("--within-target", action="append", required=True, dest="targets")
    parser.add_argument("--check-profile", type=Path, metavar="BASELINE", help="compare a configured graph with captured evidence")
    parser.add_argument("--base", help="full expected Git base commit for --check-profile")
    parser.add_argument("--prepare-generated", action="store_true", help="prepare observed declared headers without compiling")
    args = parser.parse_args(argv)
    if bool(args.check_profile) != bool(args.base):
        parser.error("--check-profile and --base must be supplied together")
    if args.prepare_generated and not args.check_profile:
        parser.error("--prepare-generated requires --check-profile")
    try:
        if args.check_profile:
            evidence = check_profile(args.build_dir, args.revision, args.targets, args.check_profile, args.base,
                                     prepare_generated=args.prepare_generated)
        else:
            evidence = capture(args.build_dir, args.revision, args.targets)
    except (KeyError, OSError, TypeError, ValueError, dev.CacheError, subprocess.CalledProcessError) as error:
        print(f"Cannot capture compiler dependency evidence: {error}", file=sys.stderr)
        return 2
    print(json.dumps(evidence, ensure_ascii=True, separators=(",", ":")))
    return 0


if __name__ == "__main__":
    sys.exit(main())
