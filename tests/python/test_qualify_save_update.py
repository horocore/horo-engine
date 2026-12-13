"""Contract checks for the two-artifact Save CLI qualification."""
import importlib.util
import json
from pathlib import Path
import subprocess

import pytest

SPEC = importlib.util.spec_from_file_location(
    "save_update", Path(__file__).resolve().parents[2] / "scripts/qualify_save_update.py"
)
assert SPEC and SPEC.loader
runner = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(runner)


@pytest.fixture
def artifacts(tmp_path):
    pair = tmp_path / "old", tmp_path / "new"
    for path in pair:
        path.write_bytes(path.name.encode())
    return pair


def test_identical_build_is_not_update_evidence(artifacts):
    old, new = artifacts
    new.write_bytes(old.read_bytes())
    with pytest.raises(ValueError, match="distinct"):
        runner.qualify(old, new)


@pytest.mark.parametrize("damage", ["replace", "delete", "extra"])
def test_any_changed_export_fails_even_on_success(artifacts, monkeypatch, damage):
    def invoke(args, **kwargs):
        root = Path(args[args.index("--archive-root") + 1])
        [archive] = root.iterdir()
        if damage == "delete":
            archive.unlink()
        elif damage == "extra":
            (root / "journal").touch()
        else:
            archive.write_bytes(b"changed")
        return subprocess.CompletedProcess(args, 0, stdout=b"{}")

    monkeypatch.setattr(subprocess, "run", invoke)
    with pytest.raises(ValueError, match="changed"):
        runner.qualify(*artifacts)


@pytest.mark.parametrize("change", [
    {"status": "failed"}, {"exitCode": 3}, {"command": "save.inspect"},
    {"schemaVersion": 2}, {"outputSchema": {}}, {"result": None},
    {"error": {"code": "unexpected"}}, {"result": {"count": True, "slot0": "wrong"}},
])
def test_bad_list_contract_stops_before_upgrade(artifacts, monkeypatch, change):
    def invoke(args, **kwargs):
        assert args[1:3] == ["save", "list"]
        response = dict(command="save.list", schemaVersion=1, status="succeeded", exitCode=0,
                        error=None, outputSchema=dict(id="horo.save.list", version=1),
                        result=dict(count=1, slot0=runner.SLOT))
        response.update(change)
        return subprocess.CompletedProcess(args, 0, stdout=json.dumps(response).encode())

    monkeypatch.setattr(subprocess, "run", invoke)
    with pytest.raises(ValueError):
        runner.qualify(*artifacts)


def test_upgrade_and_rollback_preserve_independent_profiles(artifacts, monkeypatch):
    visits = []
    homes = set()

    def invoke(args, **kwargs):
        path = Path(args[0])
        home = kwargs["cwd"]
        homes.add(home)
        assert kwargs["env"]["HOME"] == kwargs["env"]["USERPROFILE"] == str(home)
        assert " " in home.name and not home.name.isascii()
        root = Path(args[args.index("--archive-root") + 1])
        assert root.parent == home
        size = (root / f"{runner.SLOT}.horosave").stat().st_size
        version, decoded = {1907: (1, 7), 1928: (2, 1028)}[size]
        metadata = dict(archiveBytes=size, archiveFormatVersion=version, chunkCount=2,
                        decodedBytes=decoded, participantCount=2, productCompatibilityVersion=1,
                        saveSchemaVersion=1, signaturePresent=False)
        action = args[2]
        conflict = False
        if action == "list":
            visits.append((path, version))
            result = dict(count=1, slot0=runner.SLOT)
        elif action == "validate":
            result = dict(chunksVerified=True, generation=runner.GENERATION)
        elif action == "diagnostics":
            result = metadata
        else:
            assert action == "inspect"
            result = dict(metadata, slot=runner.SLOT, generation=runner.GENERATION,
                          archiveHash=str(version), pageEntryCount=1)
            if "--offset" in args:
                conflict = args[args.index("--archive-hash") + 1] != str(version)
                result.update(pageOffset=1, hasMore=False, entry0Required=False,
                              entry0ParticipantVersion=9, entry0DecodedBytes=decoded - 4)
            else:
                result.update(pageOffset=0, nextOffset=1, hasMore=True, entry0Required=True,
                              entry0DecodedBytes=4)
        code = 3 if conflict else 0
        response = dict(command=f"save.{action}", schemaVersion=1, exitCode=code,
                        status="failed" if conflict else "succeeded",
                        error=dict(code="save.slot.generation_conflict") if conflict else None,
                        outputSchema=dict(id=f"horo.save.{action}", version=1),
                        result=None if conflict else result)
        return subprocess.CompletedProcess(args, code, stdout=json.dumps(response).encode())

    monkeypatch.setattr(subprocess, "run", invoke)
    report = runner.qualify(*artifacts)
    assert report["outcome"] == "passed"
    old, new = artifacts
    assert visits == [(path, version) for path in (old, new, old) for version in (1, 2)]
    assert len(homes) == 2 and all(not home.exists() for home in homes)
