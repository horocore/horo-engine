#!/bin/sh
# A foreground supervisor owns each process group. Asynchronous shells can start children with SIGINT ignored.
set -eu
exec "${HORO_TEST_PYTHON:-python3}" - "$@" <<'PY'
import os
import selectors
import signal
import subprocess
import sys
import tempfile
import time

engine, mode, *options = sys.argv[1:]
engine = os.path.abspath(engine)
ready = b"network product started\n"


def expect(process, expected, deadline, *, final=False):
    """Match only the bounded public protocol. Never forward provider output."""
    with selectors.DefaultSelector() as selector:
        selector.register(process.stdout, selectors.EVENT_READ)
        while expected or final:
            if not selector.select(max(0, deadline - time.monotonic())):
                raise TimeoutError("product marker deadline exceeded")
            chunk = os.read(process.stdout.fileno(), len(expected) or 1)
            if not chunk and not expected:
                return
            if not chunk or not expected.startswith(chunk):
                raise RuntimeError("unexpected product output")
            expected = expected[len(chunk):]


def exercise(environment, working, requested=None):
    """Bound startup and shutdown together, leaving time inside the enclosing CTest timeout."""
    frames = "10000" if requested else "1"
    command = [engine, "--run-network-product", mode, frames, *options]
    deadline = time.monotonic() + 7
    process = subprocess.Popen(command, env=environment, cwd=working, stdin=subprocess.DEVNULL,
                               stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, start_new_session=True)
    try:
        expect(process, ready, deadline)
        if requested:
            process.send_signal(requested)
            expected = f"network product stopped in mode {mode}\n".encode()
        else:
            expected = f"network product completed 1 frames in mode {mode}\n".encode()
        expect(process, expected, deadline, final=True)
        if process.wait(timeout=max(0, deadline - time.monotonic())) != 0:
            raise RuntimeError(f"product exited with status {process.returncode}")
    finally:
        process.stdout.close()
        # A child retaining stdout also triggers the deadline. Retire the entire isolated group.
        try:
            os.killpg(process.pid, signal.SIGKILL)
            group_survived = True
        except ProcessLookupError:
            group_survived = False
        process.wait(timeout=1)
    if group_survived:
        raise RuntimeError("product left a live process group")


# The CLI opens these observability files even for a single frame with no project.
ROOTS = ("HOME", "TMPDIR", "XDG_RUNTIME_DIR", "XDG_CACHE_HOME", "XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME", "PWD")
DIRECTORIES = {*ROOTS, "HOME/.horo", "HOME/.horo/logs", "HOME/.horo/logs/operations"}
LOGS = {"HOME/.horo/logs/" + name for name in (
    "horo-engine.jsonl", "horo-engine.session.json", "horo-engine.shutdown.json", "operations/horo-engine.jsonl"
)}


def verify_cleanup(directory, relative=""):
    """Permit only the bounded CLI log inventory. Do not follow links or print child-controlled names."""
    with os.scandir(os.path.join(directory, relative)) as entries:
        for entry in entries:
            path = os.path.join(relative, entry.name)
            if path in DIRECTORIES and entry.is_dir(follow_symlinks=False):
                verify_cleanup(directory, path)
            elif path not in LOGS or not entry.is_file(follow_symlinks=False):
                raise RuntimeError("product left temporary state")


# Reset dispositions even when the calling test runner inherited ignored signals.
signal.signal(signal.SIGINT, signal.default_int_handler)
signal.signal(signal.SIGTERM, signal.default_int_handler)
with tempfile.TemporaryDirectory(prefix="horo-network-") as directory:
    environment = os.environ.copy()
    for name in ("DISPLAY", "WAYLAND_DISPLAY", "AUDIODEV", "PULSE_SERVER"):
        environment.pop(name, None)
    for name in ("SDL_VIDEO_DRIVER", "SDL_AUDIO_DRIVER", "SDL_VIDEODRIVER", "SDL_AUDIODRIVER"):
        environment[name] = "horo-unavailable"

    for name in ROOTS:
        environment[name] = os.path.join(directory, name)
        os.mkdir(environment[name], mode=0o700)
    for requested in (signal.SIGINT, signal.SIGTERM, None):
        phase = requested.name if requested else "restart"
        try:
            exercise(environment, environment["PWD"], requested)
            verify_cleanup(directory)
        except (OSError, subprocess.TimeoutExpired):
            sys.exit(f"network product {mode} {phase} failed: process or filesystem error")
        except RuntimeError as error:
            sys.exit(f"network product {mode} {phase} failed: {error}")
PY
