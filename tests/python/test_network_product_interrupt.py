"""Regression tests for the POSIX network product shutdown supervisor."""

import os
from pathlib import Path
import subprocess
import sys

import pytest

pytestmark = pytest.mark.skipif(os.name != "posix", reason="Uses POSIX signals and process groups")
SUPERVISOR = Path(__file__).resolve().parents[1] / "integration" / "network_product_interrupt.sh"

# Block signals before publishing startup so a shutdown cannot interrupt a buffered write.
PRODUCT = r"""#!/usr/bin/env python3
import os
from pathlib import Path
import signal
import sys

def finish(phase):
    if phase == os.environ.get("TEST_LEAK_PHASE"):
        folder = Path.cwd() if os.environ["TEST_LEAK_ROOT"] == "CWD" else Path(os.environ[os.environ["TEST_LEAK_ROOT"]])
        (folder / "private-child-path").write_text("unfinished", encoding="utf-8")
    print("network product stopped in mode standalone" if phase != "restart" else
          "network product completed 1 frames in mode standalone", flush=True)
    sys.exit(0)

signals = {signal.SIGINT, signal.SIGTERM}
signal.pthread_sigmask(signal.SIG_BLOCK, signals)
if os.environ.get("TEST_BAD_OUTPUT"):
    print("private-child-stdout", flush=True)
    print("private-child-stderr", file=sys.stderr, flush=True)
    sys.exit(1)
logs = Path.home() / ".horo" / "logs"
logs.mkdir(parents=True, exist_ok=True)
(logs / "horo-engine.jsonl").touch()
print("network product started", flush=True)
if sys.argv[3] == "1":
    finish("restart")
finish(signal.Signals(signal.sigwait(signals)).name)
"""


def run_product(tmp_path, **options):
    engine = tmp_path / "test engine"
    engine.write_text(PRODUCT, encoding="utf-8")
    engine.chmod(0o700)
    env = dict(os.environ, HORO_TEST_PYTHON=sys.executable, HOME=str(tmp_path), TMPDIR=str(tmp_path),
               XDG_RUNTIME_DIR=str(tmp_path), **options)
    return subprocess.run(
        ["/bin/sh", str(SUPERVISOR), "./test engine", "standalone"],
        cwd=tmp_path, env=env, capture_output=True, timeout=25, check=False,
    )


def test_clean_signal_shutdown_and_restart(tmp_path):
    result = run_product(tmp_path)
    assert result.returncode == 0
    assert result.stdout == result.stderr == b""
    assert list(tmp_path.iterdir()) == [tmp_path / "test engine"]


@pytest.mark.parametrize("phase,root", [("SIGINT", "TMPDIR"), ("SIGTERM", "XDG_RUNTIME_DIR"), ("restart", "CWD"), ("restart", "HOME")])
def test_leftovers_rejected_before_temporary_cleanup(tmp_path, phase, root):
    result = run_product(tmp_path, TEST_LEAK_PHASE=phase, TEST_LEAK_ROOT=root)
    assert result.returncode != 0
    assert f"{phase} failed: product left temporary state".encode() in result.stderr
    assert b"private-child" not in result.stdout + result.stderr
    assert list(tmp_path.iterdir()) == [tmp_path / "test engine"]


def test_child_diagnostics_are_not_forwarded(tmp_path):
    result = run_product(tmp_path, TEST_BAD_OUTPUT="1")
    assert result.returncode != 0
    assert b"SIGINT failed" in result.stderr
    assert b"private-child" not in result.stdout + result.stderr
