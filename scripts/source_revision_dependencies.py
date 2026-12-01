"""Refresh source provenance and record its Git dependencies for the build."""

import os
from pathlib import Path
import subprocess
import sys
import time


def git(root: Path, *args: str) -> str:
    result = subprocess.run(
        ["git", "-C", str(root), *args], capture_output=True, check=False,
        encoding="utf-8", errors="surrogateescape",
    )
    return result.stdout.rstrip("\r\n") if result.returncode == 0 else ""


def existing_input(path: Path) -> Path:
    """For a missing ref, watch the directory where Git will create it."""
    while not path.exists() and path != path.parent:
        path = path.parent
    return path


def revision_dependencies(root: Path) -> set[Path]:
    marker = root / ".git"
    if not marker.exists():
        return {root}

    # A linked checkout's gitfile locates its private HEAD and shared refs.
    inputs = {marker} if marker.is_file() else set()
    try:
        paths = git(root, "rev-parse", "--path-format=absolute", "--git-dir", "--git-common-dir", "--git-path", "HEAD")
    except FileNotFoundError:
        return {marker}
    if not paths:
        return {marker}
    worktree_dir, common_dir, head = map(Path, paths.splitlines())
    inputs.add(existing_input(head))

    if git(root, "rev-parse", "--show-ref-format") == "reftable":
        for directory in {worktree_dir, common_dir}:
            inputs.add(existing_input(directory / "reftable" / "tables.list"))
        return inputs

    # A symbolic ref can point to another symbolic ref. Follow the same chain
    # as Git and track each link, including a packed or unborn final ref.
    ref = "HEAD"
    seen = {ref}
    while target := git(root, "symbolic-ref", "--quiet", "--no-recurse", ref):
        if target in seen:
            break
        seen.add(target)
        ref = target
        path = git(root, "rev-parse", "--path-format=absolute", "--git-path", ref)
        if not path:
            break
        loose = Path(path)
        inputs.add(existing_input(loose))
        if not loose.exists():
            inputs.add(existing_input(common_dir / "packed-refs"))
    return inputs


def depfile_path(path: Path) -> str:
    return path.as_posix().replace("$", "$$").replace("#", r"\#").replace(" ", r"\ ")


if __name__ == "__main__":
    source, stamp, depfile = map(Path, sys.argv[1:4])
    started_at = time.time_ns()
    dependencies = " ".join(depfile_path(path) for path in sorted(revision_dependencies(source.resolve())))
    subprocess.run(sys.argv[4:], check=True)
    depfile.write_text(f"{depfile_path(stamp)}: {dependencies}\n", encoding="utf-8", errors="surrogateescape", newline="\n")
    # A Git write during the refresh stays newer than the successful stamp and
    # will trigger a new observation, even if it races the dependency scan.
    stamp.touch(exist_ok=True)
    os.utime(stamp, ns=(started_at, started_at))
