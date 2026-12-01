"""Freeze reviewed release notes and verify release distribution artifacts."""

from __future__ import annotations

import argparse
import calendar
import datetime
import http.client
import json
import os
from pathlib import Path, PurePosixPath, PureWindowsPath
import re
import sys
import tarfile
from urllib.parse import quote
import zipfile


MAX_SOURCE_BYTES = 262144
MAX_SNAPSHOT_BYTES = 32768
MAX_ITEM_BYTES = 2048
MAX_ITEMS = 64
CATEGORIES = ("Added", "Changed", "Deprecated", "Removed", "Fixed", "Security")
HEADER = re.compile(r"^## \[([^\]]+)\](?: [—-] (\d{4}-\d{2}-\d{2}))?$", re.MULTILINE)


class NotesError(ValueError):
    """Actionable release-notes validation failure."""


def parse_version_core(core: str, text: str) -> tuple[int, int, int]:
    components = core.split(".")
    if len(components) != 3:
        raise NotesError(f"invalid semantic version '{text}'")
    for part in components:
        if not part.isascii() or not part.isdecimal() or (len(part) > 1 and part[0] == "0"):
            raise NotesError(f"invalid semantic version '{text}'")
    values = tuple(map(int, components))
    if any(value > 0xffffffff for value in values):
        raise NotesError(f"semantic version core overflows 32 bits: '{text}'")
    return values


def validate_identifiers(identifiers: str, numeric_leading_zero: bool, text: str) -> None:
    for part in identifiers.split("."):
        if not part or not part.isascii() or not all(char.isalnum() or char == "-" for char in part):
            raise NotesError(f"invalid semantic version '{text}'")
        if numeric_leading_zero and part.isdecimal() and len(part) > 1 and part[0] == "0":
            raise NotesError(f"noncanonical prerelease version '{text}'")


def version_parts(text: str) -> tuple:
    if not text or len(text) > 128:
        raise NotesError(f"invalid semantic version '{text[:128]}'")
    core_and_prerelease, separator, build = text.partition("+")
    core, prerelease_separator, prerelease = core_and_prerelease.partition("-")
    if (separator and not build) or (prerelease_separator and not prerelease):
        raise NotesError(f"invalid semantic version '{text}'")
    values = parse_version_core(core, text)
    if prerelease_separator:
        validate_identifiers(prerelease, True, text)
    if separator:
        validate_identifiers(build, False, text)
    return values + (prerelease, build)


def unsafe_markdown(item: str) -> bool:
    return (any(ord(char) < 32 or ord(char) == 127 for char in item)
            or "<" in item or ">" in item or re.search(r"!\[|\]\((?!https://)", item) is not None
            or item.count("`") % 2 != 0 or item.count("[") != item.count("]")
            or item.count("(") != item.count(")"))


def validate_item(item: str, version: str) -> str:
    if not item or len(item.encode("utf-8")) > MAX_ITEM_BYTES:
        raise NotesError(f"{version}: missing or oversized note item")
    if unsafe_markdown(item):
        raise NotesError(f"{version}: unsafe or malformed Markdown item")
    return item


def validate_date(version: str, date: str | None) -> None:
    try:
        if not date:
            raise ValueError()
        datetime.date.fromisoformat(date)
    except ValueError as error:
        raise NotesError(f"{version}: missing or invalid ISO release date") from error


def start_category(line: str, version: str, sections: list[dict]) -> dict:
    category = line[4:]
    if category not in CATEGORIES or any(part["category"] == category for part in sections):
        raise NotesError(f"{version}: unknown or repeated category '{category}'")
    section = {"category": category, "items": []}
    sections.append(section)
    return section


def parse_sections(version: str, lines: str) -> list[dict]:
    sections = []
    current = None
    count = 0
    for raw in lines.splitlines():
        line = raw.strip()
        if not line:
            continue
        if line.startswith("### "):
            current = start_category(line, version, sections)
        elif line.startswith("- ") and current is not None:
            count += 1
            if count > MAX_ITEMS:
                raise NotesError(f"{version}: too many note items")
            current["items"].append(validate_item(line[2:].strip(), version))
        else:
            raise NotesError(f"{version}: expected category heading or bullet near '{line[:64]}'")
    if not sections or any(not part["items"] for part in sections):
        raise NotesError(f"{version}: every category must have bullets")
    return sections


def parse_entry(version: str, date: str | None, lines: str) -> dict:
    version_parts(version)
    validate_date(version, date)
    return {"version": version, "date": date, "sections": parse_sections(version, lines)}


def release_headings(text: str) -> list[re.Match]:
    for line in text.splitlines():
        if line.startswith("## ") and HEADER.fullmatch(line) is None:
            raise NotesError(f"malformed release heading: {line[:80]}")
    headings = list(HEADER.finditer(text))
    if not headings:
        raise NotesError("CHANGELOG.md has no version headings")
    return headings


def parse_changelog(text: str) -> list[dict]:
    """Parse bounded released entries; Unreleased is never candidate content."""
    if len(text.encode("utf-8")) > MAX_SOURCE_BYTES:
        raise NotesError(f"CHANGELOG.md exceeds {MAX_SOURCE_BYTES} bytes")
    headings = release_headings(text)
    entries = []
    seen = set()
    for index, heading in enumerate(headings):
        version, date = heading.groups()
        if version == "Unreleased":
            if date:
                raise NotesError("[Unreleased] must not have a date")
            continue
        if version in seen:
            raise NotesError(f"duplicate release notes for {version}")
        seen.add(version)
        end = headings[index + 1].start() if index + 1 < len(headings) else len(text)
        entries.append(parse_entry(version, date, text[heading.end():end]))
    return entries


def select_version(entries: list[dict], version: str) -> dict:
    version_parts(version)
    for entry in entries:
        if entry["version"] == version:
            return entry
    raise NotesError(f"missing release notes for exact candidate version {version}")


def select_range(entries: list[dict], lower: str, upper: str) -> list[dict]:
    """Select released notes in (lower, upper], excluding Unreleased."""
    def precedence(version: str) -> tuple:
        major, minor, patch, prerelease, _build = version_parts(version)
        identifiers = tuple((0, int(part)) if part.isdigit() else (1, part)
                            for part in prerelease.split(".")) if prerelease else ()
        return major, minor, patch, bool(not prerelease), identifiers

    low, high = precedence(lower), precedence(upper)
    if low >= high:
        raise NotesError("release notes range must advance")
    return [entry for entry in entries if low < precedence(entry["version"]) <= high]


def render_markdown(entry: dict) -> str:
    lines = [f'## [{entry["version"]}] — {entry["date"]}']
    for section in entry["sections"]:
        lines += ["", f'### {section["category"]}']
        lines += [f"- {item}" for item in section["items"]]
    return "\n".join(lines) + "\n"


def snapshot_bytes(snapshot: dict) -> bytes:
    return (json.dumps(snapshot, ensure_ascii=False, sort_keys=True, separators=(",", ":")) + "\n").encode("utf-8")


def make_snapshot(entry: dict, product: str, locale: str = "en-US") -> dict:
    if not re.fullmatch(r"[a-z][a-z0-9-]{1,63}", product):
        raise NotesError("product identity must be a bounded lowercase slug")
    if not re.fullmatch(r"[a-z]{2}-[A-Z]{2}", locale):
        raise NotesError("locale must be a language-region tag such as en-US")
    snapshot = {"schemaVersion": 1, "product": product, "version": entry["version"],
                "locale": locale, "date": entry["date"], "sections": entry["sections"],
                "markdown": render_markdown(entry)}
    if len(snapshot_bytes(snapshot)) > MAX_SNAPSHOT_BYTES:
        raise NotesError(f'{entry["version"]}: snapshot exceeds {MAX_SNAPSHOT_BYTES} bytes')
    return snapshot


def render_header(snapshot: dict) -> str:
    """Produce Welcome cards from exactly the frozen candidate snapshot."""
    items = [item for section in snapshot["sections"] for item in section["items"]][:2]
    items += [""] * (2 - len(items))
    title = f'v{snapshot["version"]} — {calendar.month_name[int(snapshot["date"][5:7])]} {snapshot["date"][:4]}'
    cards = [f'    {{"Release Notes", {json.dumps(title, ensure_ascii=False)}, '
             f'{json.dumps(item[:120], ensure_ascii=False)}}}' for item in items]
    return "\n".join((
        "// Generated from the reviewed release-notes snapshot. Do not edit.",
        "#pragma once", "", "namespace Horo::Generated {",
        "struct WhatsNewEntry { const char* tag; const char* title; const char* body; };",
        "inline constexpr int kWhatsNewCount = 2;",
        "inline constexpr WhatsNewEntry kWhatsNewEntries[2] = {",
        ",\n".join(cards), "};", "} // namespace Horo::Generated", ""
    ))


def generated_outputs() -> tuple[Path, Path]:
    """Keep generated output names fixed beneath the invocation's build directory."""
    directory = Path.cwd() / "generated"
    if directory.is_symlink():
        raise NotesError("generated output directory must not be a symlink")
    directory.mkdir(exist_ok=True)
    if not directory.is_dir():
        raise NotesError("generated output directory is not a directory")
    snapshot = directory / "ReleaseNotesSnapshot.json"
    header = directory / "GeneratedBuildInfo.h"
    if snapshot.is_symlink() or header.is_symlink():
        raise NotesError("generated output must not be a symlink")
    return snapshot, header


def notes_main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--version", required=True)
    parser.add_argument("--product", required=True)
    args = parser.parse_args(argv)
    try:
        if not args.source.is_file() or args.source.stat().st_size > MAX_SOURCE_BYTES:
            raise NotesError("CHANGELOG.md is missing or oversized")
        entry = select_version(parse_changelog(args.source.read_text(encoding="utf-8")), args.version)
        snapshot = make_snapshot(entry, args.product)
        snapshot_path, header_path = generated_outputs()
        for path, content in ((snapshot_path, snapshot_bytes(snapshot)),
                              (header_path, render_header(snapshot).encode("utf-8"))):
            # Preserve timestamps so an unchanged configure does not rebuild Welcome.
            if not path.exists() or path.read_bytes() != content:
                path.write_bytes(content)
    except (OSError, UnicodeError, NotesError) as error:
        print(f"[release-notes] {error}", file=sys.stderr)
        return 1
    return 0


def notes_member(name: str) -> bool:
    """Accept only a root or single package-directory notes file."""
    if not name or "\\" in name or name.startswith("/") or PureWindowsPath(name).drive:
        raise NotesError(f"unsafe package member path: {name}")
    if any(ord(char) < 32 or ord(char) == 127 for char in name):
        raise NotesError(f"unsafe package member path: {name}")
    parts = PurePosixPath(name).parts
    if any(part in (".", "..") for part in name.split("/")) or any(not part for part in name.split("/")):
        raise NotesError(f"unsafe package member path: {name}")
    return parts[-1] == "release-notes.json" and len(parts) in (1, 2)


def verify_tar(snapshot: bytes, archive: Path) -> None:
    # Read-only tar stream: extractfile returns bytes and never materializes member paths.
    with tarfile.open(archive, "r:gz") as package:
        members = [member for member in package.getmembers()
                   if notes_member(member.name.rstrip("/"))]
        if len(members) != 1 or not members[0].isfile() or members[0].size != len(snapshot):
            raise NotesError("package must contain exactly one matching release-notes.json")
        content = package.extractfile(members[0])
        if content is None or content.read(MAX_SNAPSHOT_BYTES + 1) != snapshot:
            raise NotesError("packaged release notes differ from the reviewed snapshot")


def verify_zip(snapshot: bytes, archive: Path) -> None:
    with zipfile.ZipFile(archive) as package:
        members = [member for member in package.infolist()
                   if notes_member(member.orig_filename.rstrip("/"))]
        if len(members) != 1 or members[0].is_dir() or members[0].file_size != len(snapshot):
            raise NotesError("package must contain exactly one matching release-notes.json")
        with package.open(members[0]) as content:
            if content.read(MAX_SNAPSHOT_BYTES + 1) != snapshot:
                raise NotesError("packaged release notes differ from the reviewed snapshot")


def verify_archive(snapshot: bytes, archive: Path) -> None:
    if not snapshot or len(snapshot) > MAX_SNAPSHOT_BYTES:
        raise NotesError("reviewed notes snapshot is missing or oversized")
    if archive.name.endswith(".tar.gz"):
        verify_tar(snapshot, archive)
    elif archive.suffix == ".zip":
        verify_zip(snapshot, archive)
    else:
        raise NotesError(f"unsupported release archive format: {archive.name}")


def archive_main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--snapshot", type=Path, required=True)
    parser.add_argument("--archive", type=Path, required=True)
    args = parser.parse_args(argv)
    try:
        verify_archive(args.snapshot.read_bytes(), args.archive)
    except (OSError, ValueError, tarfile.TarError, zipfile.BadZipFile) as error:
        print(f"[release-notes] {error}", file=sys.stderr)
        return 1
    return 0


def verify(snapshot_bytes: bytes, tag: str, cmake_text: str, release_body: str) -> None:
    if not tag.startswith("v"):
        raise NotesError("release tag must use v<exact-semver>")
    version = tag[1:]
    version_parts(version)
    declared = [line.removeprefix('set(HORO_ENGINE_VERSION "').removesuffix('")')
                for line in cmake_text.splitlines()
                if line.startswith('set(HORO_ENGINE_VERSION "') and line.endswith('")')]
    if declared != [version]:
        raise NotesError(f"release tag {tag} does not match HORO_ENGINE_VERSION")
    if not snapshot_bytes or len(snapshot_bytes) > MAX_SNAPSHOT_BYTES:
        raise NotesError("reviewed notes snapshot is missing or oversized")
    try:
        snapshot = json.loads(snapshot_bytes)
    except ValueError as error:
        raise NotesError("reviewed notes snapshot is malformed") from error
    if not isinstance(snapshot, dict):
        raise NotesError("reviewed notes snapshot must be an object")
    if (snapshot.get("schemaVersion") != 1 or snapshot.get("product") != "horo-editor"
        or snapshot.get("version") != version or snapshot.get("locale") != "en-US"):
        raise NotesError("reviewed notes snapshot product or exact version differs from release tag")
    if release_body.replace((chr(13) + chr(10)), "\n") != snapshot.get("markdown", ""):
        raise NotesError("GitHub Release body must equal the reviewed snapshot Markdown")


def release_body(tag: str) -> str:
    if not tag.startswith("v"):
        raise NotesError("release tag must use v<exact-semver>")
    version_parts(tag[1:])
    repository = os.environ.get("GITHUB_REPOSITORY", "")
    token = os.environ.get("GH_TOKEN", "")
    parts = repository.split("/")
    if (len(parts) != 2 or not all(part not in (".", "..") and all(char.isascii() and
        (char.isalnum() or char in "._-") for char in part) for part in parts) or not token):
        raise NotesError("GITHUB_REPOSITORY and GH_TOKEN are required for release verification")
    path = f"/repos/{repository}/releases/tags/{quote(tag, safe='')}"
    connection = http.client.HTTPSConnection("api.github.com", timeout=30)
    try:
        connection.request("GET", path, headers={"Accept": "application/vnd.github+json",
                                                 "Authorization": f"Bearer {token}",
                                                 "User-Agent": "horo-release-notes-verifier"})
        response = connection.getresponse()
        if response.status != 200:
            raise NotesError(f"GitHub Release lookup failed with HTTP {response.status}")
        body = response.read(131073)
        if len(body) > 131072:
            raise NotesError("GitHub Release response exceeds 128 KiB")
        data = json.loads(body)
    except (OSError, http.client.HTTPException, ValueError) as error:
        raise NotesError(f"cannot read GitHub Release for {tag}: {error}") from error
    finally:
        connection.close()
    if not isinstance(data, dict) or not isinstance(data.get("body"), str):
        raise NotesError(f"GitHub Release for {tag} has no reviewed body")
    return data["body"]


def release_main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--snapshot", type=Path, required=True)
    parser.add_argument("--cmake", type=Path, default=Path("CMakeLists.txt"))
    parser.add_argument("--tag", required=True)
    args = parser.parse_args(argv)
    try:
        verify(args.snapshot.read_bytes(), args.tag, args.cmake.read_text(encoding="utf-8"), release_body(args.tag))
    except (OSError, NotesError) as error:
        print(f"[release-notes] {error}", file=sys.stderr)
        return 1
    return 0


COMMANDS = {
    "release-notes": notes_main,
    "verify-release-archive": archive_main,
    "verify-release-notes": release_main,
}


if __name__ == "__main__":
    raise SystemExit(notes_main())
