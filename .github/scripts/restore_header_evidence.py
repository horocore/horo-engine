"""Restore a Linux build-scope report from the exact canonical main CI run."""
from __future__ import annotations

import argparse
import os
from pathlib import Path
import re
import sys
import tempfile
from urllib.parse import urlencode
from zipfile import BadZipFile

import actions_artifact as actions

_ACTIONS_PATH = f"repos/{actions.REPOSITORY}/actions"
_WORKFLOW = ".github/workflows/ci.yml"
_PAYLOADS = {
    "linux-debug-header-evidence": "horo-linux-debug-header-evidence.json",
    "linux-native-auxiliary-evidence": "horo-linux-native-auxiliary-evidence.json",
}
_MAX_ARCHIVE_BYTES = 16 * 1024 ** 2
_MAX_PAYLOAD_BYTES = 128 * 1024 ** 2


def positive_id(value: object) -> bool:
    return type(value) is int and value > 0


def canonical_run(run: dict, base: str, repository_id: int) -> bool:
    return (
        run.get("path") == _WORKFLOW
        and run.get("event") in {"push", "workflow_dispatch"}
        and run.get("head_branch") == "main"
        and run.get("head_sha") == base
        and (run.get("repository") or {}).get("id") == repository_id
        and (run.get("head_repository") or {}).get("id") == repository_id
        and positive_id(run.get("id"))
        and positive_id(run.get("run_attempt"))
    )


def matches_artifact(artifact: dict, run_id: int, name: str, base: str, repository_id: int) -> bool:
    identity = artifact.get("workflow_run", {})
    size = artifact.get("size_in_bytes")
    return (
        artifact.get("name") == name
        and artifact.get("expired") is False
        and positive_id(artifact.get("id"))
        and actions.DIGEST.fullmatch(artifact.get("digest") or "") is not None
        and type(size) is int
        and 0 < size <= _MAX_ARCHIVE_BYTES
        and identity.get("id") == run_id
        and identity.get("repository_id") == repository_id
        and identity.get("head_repository_id") == repository_id
        and identity.get("head_branch") == "main"
        and identity.get("head_sha") == base
    )


def payload_name(base: str, name: str) -> str:
    if not re.fullmatch(r"[0-9a-f]{40}", base):
        raise ValueError("Invalid base Git revision")
    profile, separator, revision = name.rpartition("-")
    if separator and revision == base:
        for prefix, payload in _PAYLOADS.items():
            if re.fullmatch(re.escape(prefix) + r"-v1-[A-Za-z0-9._-]+", profile):
                return payload
    raise ValueError("Artifact name does not bind the runner profile and base")


def find_evidence(base: str, name: str, repository_id: int) -> tuple[int, dict] | None:
    payload_name(base, name)
    if not positive_id(repository_id):
        raise ValueError("Missing canonical repository identity")

    query = urlencode({"branch": "main", "head_sha": base, "per_page": 10})
    runs = actions.api_document(f"{_ACTIONS_PATH}/workflows/ci.yml/runs?{query}")["workflow_runs"]
    for run in runs:
        if not canonical_run(run, base, repository_id):
            continue
        run_id = run["id"]
        attempt_name = f"{name}-{run['run_attempt']}"
        query = urlencode({"name": attempt_name, "per_page": 10})
        artifacts = actions.api_document(f"{_ACTIONS_PATH}/runs/{run_id}/artifacts?{query}")["artifacts"]
        matching = [artifact for artifact in artifacts if artifact.get("name") == attempt_name]
        if not matching:
            continue
        if len(matching) != 1 or not matches_artifact(matching[0], run_id, attempt_name, base, repository_id):
            raise ValueError("Invalid or ambiguous canonical Linux build-scope artifact metadata")
        return run_id, matching[0]
    return None


def restore_evidence(base: str, name: str, repository_id: int, destination: Path) -> int | None:
    payload = payload_name(base, name)
    if destination.name != payload:
        raise ValueError("Unexpected build-scope evidence destination")
    selection = find_evidence(base, name, repository_id)
    if selection is None:
        return None
    run_id, artifact = selection
    with tempfile.TemporaryDirectory(dir=destination.parent, prefix="horo-build-scope-evidence-") as directory:
        archive = Path(directory) / "artifact.zip"
        actions.download_artifact(str(artifact["id"]), archive, artifact["size_in_bytes"], artifact["digest"],
                                  max_bytes=_MAX_ARCHIVE_BYTES)
        extracted = archive.with_name(payload)
        actions.extract_single_payload(archive, extracted, max_bytes=_MAX_PAYLOAD_BYTES)
        extracted.replace(destination)
    return run_id


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base", required=True)
    parser.add_argument("--name", required=True)
    parser.add_argument("--destination", required=True, type=Path)
    args = parser.parse_args()
    try:
        run_id = restore_evidence(args.base, args.name, int(os.environ["GITHUB_REPOSITORY_ID"]), args.destination)
        if run_id is None:
            print("No canonical main CI artifact matches this base and runner image.")
            return 0
        with Path(os.environ["GITHUB_OUTPUT"]).open("a", encoding="utf-8") as output:
            print(f"run-id={run_id}", file=output)
    except (AttributeError, BadZipFile, KeyError, OSError, TypeError, ValueError) as error:
        print(f"Cannot restore canonical build-scope evidence: {error}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
