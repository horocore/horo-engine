"""Qualify the headless XR sample through its executable and written artifacts."""

import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def run_sample(executable: Path, project: Path, scenario: str | None = None):
    arguments = [str(executable), str(project)]
    if scenario is not None:
        arguments.append(f"Scenarios/{scenario}")
    result = subprocess.run(arguments, capture_output=True, text=True, timeout=30, check=False)
    assert result.returncode == 0, (result.returncode, result.stdout, result.stderr)
    assert "Synthetic developer workflow only" in result.stdout
    capture = project / ".horo/xr-simulator/captures/sample-capture.json"
    return json.loads(capture.read_text(encoding="utf-8")), result.stdout


def main():
    executable = Path(sys.argv[1]).resolve(strict=True)
    sample = Path(sys.argv[2]).resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix="horo-xr-sample-") as directory:
        project = Path(directory).resolve() / "sample project"
        shutil.copytree(sample, project)

        replay = json.loads((project / "Scenarios/synthetic-movement.json").read_text(encoding="utf-8"))
        steps = [replay["steps"][0]] * 256
        replay["steps"] = steps
        (project / "Scenarios/full-replay.json").write_text(json.dumps(replay), encoding="utf-8")

        captured, output = run_sample(executable, project, "full-replay.json")
        assert captured["steps"] == steps, (len(captured["steps"]), len(steps))
        assert captured["complete"] is True and captured["dropped"] == 0
        assert "Simulator actor position: 64,0,0" in output

        captured, output = run_sample(executable, project, "focus-and-session-loss.json")
        assert len(captured["steps"]) == 6 and captured["complete"] is False
        assert "Simulator actor position: 0.75,0,0" in output

        captured, output = run_sample(executable, project)
        assert len(captured["steps"]) == 32 and captured["complete"] is True
        assert "Simulator actor position: 16,0,0" in output


if __name__ == "__main__":
    main()
