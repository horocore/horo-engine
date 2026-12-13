"""Exercise the read-only Save CLI across two trusted builds and a rollback."""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import subprocess
import tempfile

CORPUS = Path(__file__).resolve().parents[1] / "tests/fixtures/save/archive-v1-v2"
SLOT = "00000000-0000-0000-0000-000000000001"
GENERATION = "00000000-0000-0000-0000-000000000002"
FIXTURES = {
    1: ("Oyuncu Ç", 1907, 7, "37ac271f085739647eea48437dc4b48a0567532cc2b479d4e9788e5e541a2f5b"),
    2: ("玩家 二", 1928, 1028, "c317e71f0769250f965acf9ac68948e604989140f9d69f955dba0d1996a0b343"),
}


def artifact_digest(path: Path) -> str:
    if not path.is_absolute() or not path.is_file() or not path.stat().st_size:
        raise ValueError("Supply an absolute path to each nonempty CLI executable")
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def require_fields(actual: dict, expected: dict, label: str) -> None:
    for key, value in expected.items():
        if (key not in actual or type(actual[key]) is not type(value)
                or actual[key] != value):
            raise ValueError(f"{label} mismatch in {key}")


class Export:
    def __init__(self, base: Path, version: int):
        name, size, decoded, digest = FIXTURES[version]
        self.data = bytes.fromhex((CORPUS / f"v{version}.hex").read_text(encoding="ascii"))
        if len(self.data) != size or hashlib.sha256(self.data).hexdigest() != digest:
            raise ValueError(f"Unexpected v{version} fixture")
        self.metadata = dict(archiveBytes=size, archiveFormatVersion=version, chunkCount=2,
                             decodedBytes=decoded, participantCount=2, productCompatibilityVersion=1,
                             saveSchemaVersion=1, signaturePresent=False)
        self.home = base / name
        self.root = self.home / "Exported saves"
        self.root.mkdir(parents=True)
        self.archive = self.root / f"{SLOT}.horosave"
        self.archive.write_bytes(self.data)
        self.cursor = ""

    def verify(self) -> None:
        if (self.root.is_symlink() or not self.root.is_dir()
                or list(self.root.iterdir()) != [self.archive] or self.archive.is_symlink()
                or not self.archive.is_file() or self.archive.stat().st_size != len(self.data)
                or self.archive.read_bytes() != self.data):
            raise ValueError("Read-only archive directory changed")

    def invoke(self, binary: Path, action: str, *flags: str, conflict: bool = False) -> dict:
        args = [str(binary), "save", action, "--archive-root", str(self.root),
                "--non-interactive", "--output=json"]
        if action != "list":
            args.extend(["--slot", SLOT])
        args.extend(flags)
        env = os.environ.copy()
        for key in ("HOME", "USERPROFILE", "APPDATA", "LOCALAPPDATA", "XDG_STATE_HOME",
                    "XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME", "TMPDIR", "TMP", "TEMP"):
            env[key] = str(self.home)
        try:
            process = subprocess.run(args, cwd=self.home, env=env, timeout=30, check=False,
                                     stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                     stderr=subprocess.DEVNULL)
        finally:
            self.verify()
        response = json.loads(process.stdout)
        code = 3 if conflict else 0
        if process.returncode != code or not isinstance(response, dict):
            raise ValueError(f"Unexpected save.{action} outcome")
        require_fields(response, dict(command=f"save.{action}", exitCode=code, schemaVersion=1,
                                      status="failed" if conflict else "succeeded",
                                      outputSchema=dict(id=f"horo.save.{action}", version=1)), action)
        if conflict:
            require_fields(response, {"result": None}, action)
            if not isinstance(response.get("error"), dict):
                raise ValueError("Missing stale page diagnostic")
            require_fields(response["error"], {"code": "save.slot.generation_conflict"}, action)
            return {}
        require_fields(response, {"error": None}, action)
        if not isinstance(response.get("result"), dict):
            raise ValueError(f"Missing save.{action} result")
        return response["result"]

    def check(self, binary: Path) -> None:
        require_fields(self.invoke(binary, "list"), dict(count=1, slot0=SLOT), "inventory")
        page = self.invoke(binary, "inspect", "--page-size", "1")
        require_fields(page, dict(self.metadata, slot=SLOT, generation=GENERATION,
                                  pageOffset=0, pageEntryCount=1, nextOffset=1, hasMore=True,
                                  entry0Required=True, entry0DecodedBytes=4), "first page")
        if not self.cursor:
            self.cursor = page.get("archiveHash")
            if not isinstance(self.cursor, str) or not self.cursor:
                raise ValueError("Missing archive hash")
        require_fields(page, dict(archiveHash=self.cursor), "archive continuity")
        last = self.resume(binary, self.cursor)
        require_fields(last, dict(self.metadata, slot=SLOT, generation=GENERATION,
                                  archiveHash=self.cursor, pageOffset=1, pageEntryCount=1,
                                  hasMore=False, entry0Required=False, entry0ParticipantVersion=9,
                                  entry0DecodedBytes=self.metadata["decodedBytes"] - 4), "last page")
        require_fields(self.invoke(binary, "validate"), dict(chunksVerified=True, generation=GENERATION),
                       "validation")
        diagnostics = self.invoke(binary, "diagnostics")
        require_fields(diagnostics, self.metadata, "diagnostics")
        if diagnostics.keys() != self.metadata.keys():
            raise ValueError("Unexpected additional diagnostic fields")

    def resume(self, binary: Path, cursor: str, conflict: bool = False) -> dict:
        return self.invoke(binary, "inspect", "--page-size", "1", "--offset", "1",
                           "--archive-hash", cursor, conflict=conflict)


def qualify(baseline: Path, candidate: Path) -> dict:
    builds = [artifact_digest(path) for path in (baseline, candidate)]
    if builds[0] == builds[1]:
        raise ValueError("Update qualification requires distinct builds")
    with tempfile.TemporaryDirectory(prefix="save-update-") as directory:
        exports = [Export(Path(directory).resolve(), version) for version in FIXTURES]
        for binary in (baseline, candidate, baseline):
            for user in exports:
                user.check(binary)
            for user in exports:
                for other in exports:
                    if other is not user:
                        user.resume(binary, other.cursor, conflict=True)
                user.verify()
    if builds != [artifact_digest(path) for path in (baseline, candidate)]:
        raise ValueError("CLI artifact changed during qualification")
    return dict(scope="headless-exported-save-cli", system=platform.system(), machine=platform.machine(),
                baselineSha256=builds[0], candidateSha256=builds[1],
                fixtureSha256=[entry[3] for entry in FIXTURES.values()],
                phases=["baseline", "candidate", "rollback"], outcome="passed")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--baseline", required=True, type=Path)
    parser.add_argument("--candidate", required=True, type=Path)
    args = parser.parse_args()
    try:
        report = qualify(args.baseline, args.candidate)
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        parser.exit(1, f"Save update qualification failed ({type(error).__name__}): {error}\n")
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    main()
