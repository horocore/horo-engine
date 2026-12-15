"""Qualify the headless XR sample through its executable and written artifacts."""

import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile


def read_scenario(path: Path):
    # The simulator stores poses and radii as binary32. Compare the exact values at that precision.
    def binary32(token: str) -> float:
        return struct.unpack("f", struct.pack("f", float(token)))[0]

    return json.loads(path.read_text(encoding="utf-8"), parse_float=binary32)


def run_sample(executable: Path, project: Path, scenario: str | None = None):
    arguments = [str(executable), str(project)]
    if scenario is not None:
        arguments.append(f"Scenarios/{scenario}")
    result = subprocess.run(arguments, capture_output=True, text=True, timeout=30, check=False)
    assert result.returncode == 0, (result.returncode, result.stdout, result.stderr)
    assert "Synthetic developer workflow only" in result.stdout
    capture = project / ".horo/xr-simulator/captures/sample-capture.json"
    return read_scenario(capture), result.stdout


def main():
    executable = Path(sys.argv[1]).resolve(strict=True)
    sample = Path(sys.argv[2]).resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix="horo-xr-sample-") as directory:
        project = Path(directory).resolve() / "sample project"
        shutil.copytree(sample, project)

        replay = read_scenario(project / "Scenarios/synthetic-movement.json")
        steps = [replay["steps"][0]] * 256
        replay["steps"] = steps
        (project / "Scenarios/full-replay.json").write_text(json.dumps(replay), encoding="utf-8")

        captured, output = run_sample(executable, project, "full-replay.json")
        assert captured["steps"] == steps, (len(captured["steps"]), len(steps))
        assert captured["complete"] is True and captured["dropped"] == 0
        assert "Simulator actor position: 64,0,0" in output

        hands = read_scenario(project / "Scenarios/hand-tracking.json")
        captured, output = run_sample(executable, project, "hand-tracking.json")
        assert captured["complete"] is True and captured["dropped"] == 0
        assert captured["steps"] == hands["steps"]
        assert [[joint["joint"] for joint in step["joints"]] for step in captured["steps"]] == [[0, 10], [0]]
        assert "Simulator actor position: 0,0,0" in output

        # A failed import must leave the last committed sample intact and must not report a new capture.
        capture = project / ".horo/xr-simulator/captures/sample-capture.json"
        previous = capture.read_bytes()
        hands["steps"][0]["joints"][0]["radius"] = -1
        (project / "Scenarios/invalid-hand.json").write_text(json.dumps(hands), encoding="utf-8")
        rejected = subprocess.run([str(executable), str(project), "Scenarios/invalid-hand.json"],
                                  capture_output=True, text=True, timeout=30, check=False)
        assert rejected.returncode == 1, (rejected.returncode, rejected.stdout, rejected.stderr)
        assert "Simulator capture:" not in rejected.stdout
        assert capture.read_bytes() == previous

        # Session loss is the final authored event. Recording completeness follows the source timeline.
        loss = read_scenario(project / "Scenarios/focus-and-session-loss.json")
        assert loss["complete"] is True and len(loss["steps"]) == 6
        partial = dict(loss, complete=False, dropped=1)
        (project / "Scenarios/partial-loss.json").write_text(json.dumps(partial), encoding="utf-8")
        for scenario, complete in (("focus-and-session-loss.json", True), ("partial-loss.json", False)):
            captured, output = run_sample(executable, project, scenario)
            assert captured["steps"] == loss["steps"]
            assert captured["complete"] is complete
            assert "Simulator actor position: 0.75,0,0" in output

        captured, output = run_sample(executable, project)
        assert len(captured["steps"]) == 32 and captured["complete"] is True
        assert "Simulator actor position: 16,0,0" in output


if __name__ == "__main__":
    main()
