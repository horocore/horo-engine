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
ready = b"network product started\n"


def interrupt(process, requested, deadline):
    """Wait for the flushed startup marker, never for a guessed startup delay."""
    received = b""
    with selectors.DefaultSelector() as selector:
        selector.register(process.stdout, selectors.EVENT_READ)
        while len(received) < len(ready):
            if not selector.select(max(0, deadline - time.monotonic())):
                raise TimeoutError("product did not finish startup")
            chunk = os.read(process.stdout.fileno(), len(ready) - len(received))
            received += chunk
            if not chunk or not ready.startswith(received):
                raise RuntimeError(f"unexpected startup output {received!r}")
    process.send_signal(requested)


def exercise(environment, requested=None):
    """Bound startup and shutdown together, leaving time inside the enclosing CTest timeout."""
    frames = "10000" if requested else "1"
    command = [engine, "--run-network-product", mode, frames, *options]
    deadline = time.monotonic() + 7
    process = subprocess.Popen(command, env=environment, stdin=subprocess.DEVNULL,
                               stdout=subprocess.PIPE, start_new_session=True)
    try:
        if requested:
            interrupt(process, requested, deadline)
            expected = f"network product stopped in mode {mode}\n".encode()
        else:
            expected = ready + f"network product completed 1 frames in mode {mode}\n".encode()
        output, _ = process.communicate(timeout=max(0, deadline - time.monotonic()))
        if process.returncode != 0 or output != expected:
            raise RuntimeError(f"exit {process.returncode}, expected {expected!r}, received {output!r}")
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


# Reset dispositions even when the calling test runner inherited ignored signals.
signal.signal(signal.SIGINT, signal.default_int_handler)
signal.signal(signal.SIGTERM, signal.default_int_handler)
with tempfile.TemporaryDirectory(prefix="horo-network-") as directory:
    environment = dict(os.environ, HOME=directory, TMPDIR=directory)
    for name in ("DISPLAY", "WAYLAND_DISPLAY", "AUDIODEV", "PULSE_SERVER"):
        environment.pop(name, None)
    for requested in (signal.SIGINT, signal.SIGTERM, None):
        phase = requested.name if requested else "restart"
        try:
            exercise(environment, requested)
        except (OSError, RuntimeError, subprocess.TimeoutExpired) as error:
            sys.exit(f"network product {mode} {phase} failed: {error}")
PY
