"""Verify that only immutable evidence from the exact canonical CI run is restored."""
import hashlib
import io
from urllib.parse import parse_qs, urlsplit
import zipfile

import pytest

import restore_header_evidence as evidence

BASE = "a" * 40
NAME = f"linux-debug-header-evidence-v1-X64-ubuntu24-20261201.1.0-{BASE}"
PAYLOAD = "horo-linux-debug-header-evidence.json"
REPOSITORY_ID = 42


@pytest.fixture
def github(monkeypatch):
    report = b'{"revision": "canonical"}'
    archive = io.BytesIO()
    with zipfile.ZipFile(archive, "w") as zipped:
        zipped.writestr(PAYLOAD, report)
    encoded = archive.getvalue()
    run = {"id": 7, "run_attempt": 2, "path": ".github/workflows/ci.yml", "event": "push",
           "head_branch": "main", "head_sha": BASE,
           "repository": {"id": REPOSITORY_ID}, "head_repository": {"id": REPOSITORY_ID}}
    artifact = {"id": 8, "name": f"{NAME}-2", "expired": False, "size_in_bytes": len(encoded),
                "digest": "sha256:" + hashlib.sha256(encoded).hexdigest(),
                "workflow_run": {"id": 7, "repository_id": REPOSITORY_ID, "head_repository_id": REPOSITORY_ID,
                                 "head_branch": "main", "head_sha": BASE}}
    requests = []

    def api_document(url):
        requests.append(url)
        path = urlsplit(url).path
        query = parse_qs(urlsplit(url).query)
        if path.endswith("/workflows/ci.yml/runs"):
            assert query["branch"] == ["main"]
            assert query["head_sha"] == [BASE]
            return {"workflow_runs": [run]}
        assert path.endswith("/runs/7/artifacts")
        assert query["name"] == [f"{NAME}-{run['run_attempt']}"]
        return {"artifacts": [artifact]}

    def download(url):
        assert url.endswith("/actions/artifacts/8/zip")
        requests.append(url)
        return io.BytesIO(encoded)

    monkeypatch.setattr(evidence.actions, "api_document", api_document)
    monkeypatch.setattr(evidence.actions, "api_request", download)
    return run, artifact, requests, report


def test_restores_digest_verified_archive_from_canonical_workflow(github, tmp_path):
    _, _, requests, report = github
    destination = tmp_path / PAYLOAD
    assert evidence.restore_evidence(BASE, NAME, REPOSITORY_ID, destination) == 7
    assert destination.read_bytes() == report
    assert len(requests) == 3
    assert list(tmp_path.iterdir()) == [destination]


def test_auxiliary_evidence_cannot_use_the_debug_payload(github, tmp_path):
    _, _, requests, _ = github
    name = NAME.replace("linux-debug-header", "linux-native-auxiliary")
    assert evidence.payload_name(BASE, name) == "horo-linux-native-auxiliary-evidence.json"
    with pytest.raises(ValueError, match="destination"):
        evidence.restore_evidence(BASE, name, REPOSITORY_ID, tmp_path / PAYLOAD)
    assert not requests


@pytest.mark.parametrize(("field", "value"), [
    ("path", ".github/workflows/unrelated.yml"),
    ("event", "pull_request"),
    ("head_branch", "feature"),
    ("head_sha", "b" * 40),
    ("repository", {"id": REPOSITORY_ID + 1}),
    ("head_repository", {"id": REPOSITORY_ID + 1}),
    ("run_attempt", True),
])
def test_untrusted_producers_are_skipped_before_artifact_lookup(github, tmp_path, field, value):
    run, _, requests, _ = github
    run[field] = value
    destination = tmp_path / PAYLOAD
    assert evidence.restore_evidence(BASE, NAME, REPOSITORY_ID, destination) is None
    assert len(requests) == 1
    assert not destination.exists()


@pytest.mark.parametrize("stale", ["older-attempt", "different-image"])
def test_other_artifact_names_do_not_match(github, tmp_path, stale):
    _, artifact, requests, _ = github
    artifact["name"] = f"{NAME}-1" if stale == "older-attempt" else artifact["name"].replace("ubuntu24", "ubuntu22")
    destination = tmp_path / PAYLOAD
    assert evidence.restore_evidence(BASE, NAME, REPOSITORY_ID, destination) is None
    assert len(requests) == 2
    assert not destination.exists()


@pytest.mark.parametrize("invalid", ["expired", "run-id", "artifact-repo", "archive-size", "archive-digest"])
def test_invalid_artifact_never_installs_a_report(github, tmp_path, invalid):
    _, artifact, requests, _ = github
    if invalid == "expired":
        artifact["expired"] = True
    elif invalid == "run-id":
        artifact["workflow_run"]["id"] = 9
    elif invalid == "artifact-repo":
        artifact["workflow_run"]["repository_id"] += 1
    elif invalid == "archive-size":
        artifact["size_in_bytes"] = 1 << 30
    else:
        artifact["digest"] = "sha256:" + "f" * 64
    destination = tmp_path / PAYLOAD
    with pytest.raises(ValueError, match="digest differs" if invalid == "archive-digest" else "artifact metadata"):
        evidence.restore_evidence(BASE, NAME, REPOSITORY_ID, destination)
    assert len(requests) == (3 if invalid == "archive-digest" else 2)
    assert not list(tmp_path.iterdir())
