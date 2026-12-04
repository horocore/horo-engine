"""Fingerprint GNU compiler dependencies and preprocessed translation units."""
from __future__ import annotations

from collections.abc import Iterable
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile

import dev


_PATH_OPTIONS = {"-I", "-isystem", "-iquote", "-idirafter", "-include", "-imacros"}
_EXACT_OPTIONS = {
    "-pthread", "-pipe", "-pedantic", "-pedantic-errors", "-fPIC", "-fpic", "-fPIE", "-fpie",
    "-fno-exceptions", "-fno-rtti", "-fno-strict-aliasing", "-fno-threadsafe-statics",
    "-funsigned-char", "-ftree-vrp", "-fdelete-null-pointer-checks", "-fvisibility-inlines-hidden",
}
_ATTACHED_OPTIONS = ("-D", "-U", "-I", "-isystem", "-iquote", "-idirafter",
                     "-std=", "-fvisibility=", "-ffile-prefix-map=", "-fmacro-prefix-map=",
                     "-fdebug-prefix-map=", "-fdiagnostics-color=", "-ffp-contract=")
_TARGET_OPTIONS = re.compile(r"-(?:O[0-3sgz]?|g[0-3]?|W(?:[A-Za-z0-9_=-]+)?|msse2|mfpmath=sse)")


def dependency_digest(paths: Iterable[str], content_digests: dict[str, str]) -> str:
    """Fingerprint dependency paths, in compiler order, and the bytes at each path."""
    records = []
    for path in paths:
        if path not in content_digests:
            with Path(path).open("rb") as file:
                content_digests[path] = hashlib.file_digest(file, "sha256").hexdigest()
        records.append((path, content_digests[path]))
    encoded = json.dumps(records, ensure_ascii=True, separators=(",", ":"))
    return hashlib.sha256(encoded.encode("ascii")).hexdigest()


def gnu_compilers(directory: Path) -> set[Path]:
    compilers = set()
    for language in ("C", "CXX"):
        for profile in directory.glob(f"CMakeFiles/*/CMake{language}Compiler.cmake"):
            metadata = profile.read_text(encoding="utf-8")
            if f'set(CMAKE_{language}_COMPILER_ID "GNU")' not in metadata.splitlines():
                continue
            match = re.search(rf'^set\(CMAKE_{language}_COMPILER "([^"]+)"\)$', metadata, re.MULTILINE)
            if match:
                compilers.add(Path(match[1]).resolve(strict=True))
    return compilers


def check_preprocessor_options(options: list[str]) -> None:
    """Reject options outside the supported GNU preprocessor recipes."""
    remaining = iter(options)
    for argument in remaining:
        if argument in _PATH_OPTIONS or argument in {"-D", "-U"}:
            operand = next(remaining, "")
            if operand and not operand.startswith(("-", "@")):
                continue
        elif argument in _EXACT_OPTIONS or argument.startswith(_ATTACHED_OPTIONS) or _TARGET_OPTIONS.fullmatch(argument):
            continue
        raise ValueError(f"unsupported GNU dependency option: {argument}")


def dependency_command(recipe: tuple[str, str, str], output: str, directory: Path, compilers: set[Path],
                       *, preprocess: bool = False) -> list[str]:
    working_directory, source, command = recipe
    arguments = shlex.split(command)
    if arguments and Path(arguments[0]).name == "ccache":
        arguments = arguments[1:]
    if Path(working_directory).resolve() != directory or len(arguments) < 10:
        raise ValueError(f"unsupported GNU compiler recipe for {output}")
    compiler, *options, dependency, mt, target, mf, _, out, object_path, compile_only, infile = arguments
    if (not Path(compiler).is_absolute() or Path(compiler).resolve() not in compilers
            or (dependency, mt, mf, out, compile_only) != ("-MD", "-MT", "-MF", "-o", "-c")
            or target != output or object_path != output or infile != source
            or Path(infile).suffix.lower() not in dev._TRANSLATION_UNIT_SUFFIXES):
        raise ValueError(f"unsupported GNU compiler recipe for {output}")
    check_preprocessor_options(options)
    # Keep compiler flags that affect predefined macros and include lookup.
    mode = ("-E", "-MD") if preprocess else ("-M",)
    return [compiler, *options, *mode, infile]


def write_scan_manifest(scratch: Path, commands: dict[str, list[str]], *, preprocess: bool) -> tuple[Path, dict[str, str]]:
    manifest = scratch / "scan.ninja"
    stamps = {}
    with manifest.open("w", encoding="utf-8") as file:
        file.write(f"builddir = {dev._ninja_manifest_path(scratch.as_posix())}\n"
                   "rule dependencies\n"
                   "  command = $recipe\n"
                   "  description = Checking compiler dependencies for $label\n"
                   "  depfile = $out.d\n"
                   "  deps = gcc\n")
        for index, (output, arguments) in enumerate(commands.items()):
            stamp = scratch / f"{index}.stamp"
            compiler = shlex.join([*arguments, "-MQ", str(stamp), "-MF", f"{stamp}.d"])
            destination = shlex.quote(str(stamp))
            if preprocess:
                # Hash stdout as it streams and preserve the compiler exit status.
                command = shlex.join(["/bin/bash", "-o", "pipefail", "-c",
                                      f"{compiler} | /usr/bin/sha256sum > {destination}"])
            else:
                command = f"{compiler} && : > {destination}"
            if "\n" in command or "\r" in command:
                raise ValueError("unsupported multiline GNU compiler command")
            file.write(f"build {dev._ninja_manifest_path(stamp.as_posix())}: dependencies\n"
                       f"  recipe = {command.replace('$', '$$')}\n"
                       f"  label = {dev._ninja_manifest_path(output)}\n")
            stamps[stamp.as_posix()] = output
    return manifest, stamps


def read_scan_records(directory: Path, ninja: Path, manifest: Path, stamps: dict[str, str]) -> dict[str, str]:
    dependencies: dict[str, list[str]] = {}
    canonical: dict[str, str] = {}
    content_digests: dict[str, str] = {}
    current = None
    for line in dev._ninja_dependency_lines(directory, ninja, manifest=manifest):
        if not line.startswith("    "):
            stamp, marker, status = line.rstrip().partition(": #deps ")
            current = stamps.get(stamp) if marker and status.endswith("(VALID)") else None
            if current is not None:
                dependencies[current] = []
            continue
        if current is not None:
            path = line[4:].rstrip("\r\n")
            if path not in canonical:
                canonical[path] = os.path.normcase((directory / path).resolve(strict=True))
            dependencies[current].append(canonical[path])
    if dependencies.keys() != set(stamps.values()) or not all(dependencies.values()):
        raise ValueError("the head GCC dependency scan did not cover all requested outputs")
    return {output: dependency_digest(paths, content_digests) for output, paths in dependencies.items()}


def run_scan(directory: Path, ninja: Path, recipes: dict[str, tuple[str, str, str]], outputs: Iterable[str],
             *, preprocess: bool) -> tuple[dict[str, str], dict[str, str]]:
    """Run GCC without compiling and optionally hash its preprocessed output."""
    if sys.platform != "linux":
        raise ValueError("head compiler dependency verification requires Linux GCC")
    compilers = gnu_compilers(directory)
    if not compilers:
        raise ValueError("head compiler dependency verification requires a configured GNU compiler")
    if any(os.environ.get(name) for name in ("DEPENDENCIES_OUTPUT", "SUNPRO_DEPENDENCIES", "GCC_COMPARE_DEBUG")):
        raise ValueError("the GCC environment overrides dependency scan behavior")
    commands = {output: dependency_command(recipes[output], output, directory, compilers, preprocess=preprocess)
                for output in sorted(outputs)}
    with tempfile.TemporaryDirectory(prefix="horo-gcc-deps-") as directory_name:
        manifest, stamps = write_scan_manifest(Path(directory_name), commands, preprocess=preprocess)
        result = subprocess.run([str(ninja), "-f", str(manifest), "-j", "2"], cwd=directory,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, check=False)
        if result.returncode:
            raise ValueError(f"head GCC dependency scan failed\n{result.stdout.strip()[-6000:]}")
        dependencies = read_scan_records(directory, ninja, manifest, stamps)
        if not preprocess:
            return dependencies, {}
        preprocessed = {}
        for stamp, output in stamps.items():
            contents = Path(stamp).read_text(encoding="ascii")
            if not re.fullmatch(r"[0-9a-f]{64}  -\n", contents):
                raise ValueError(f"invalid preprocessor fingerprint for {output}")
            preprocessed[output] = contents[:64]
        return dependencies, preprocessed


def verify(directory: Path, ninja: Path, recipes: dict[str, tuple[str, str, str]], baseline: object,
           selected: Iterable[str], *, preprocessed_baseline: dict[str, str] | None = None) -> int:
    """Verify all excluded objects against the base compiler record."""
    omitted = sorted(recipes.keys() - set(selected))
    if not omitted or not isinstance(baseline, dict) or recipes.keys() != baseline.keys():
        raise ValueError("an incomplete base cannot verify excluded outputs")
    if preprocessed_baseline is not None and (
        not isinstance(preprocessed_baseline, dict) or recipes.keys() != preprocessed_baseline.keys()
    ):
        raise ValueError("the base preprocessor fingerprints are incomplete")
    dependencies, preprocessed = run_scan(directory, ninja, recipes, omitted, preprocess=preprocessed_baseline is not None)
    for output in omitted:
        if dependencies[output] != baseline[output]:
            raise ValueError(f"head compiler dependencies differ from the base record for {output}")
        if preprocessed_baseline is not None and preprocessed[output] != preprocessed_baseline[output]:
            raise ValueError(f"head preprocessed output differs from the base record for {output}")
    return len(omitted)
