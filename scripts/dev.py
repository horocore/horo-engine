"""Build, setup, cache, process ownership, CI qualification and release tools."""

from __future__ import annotations

from collections import Counter
from concurrent.futures import ThreadPoolExecutor, as_completed
from contextlib import nullcontext
from copy import deepcopy
from dataclasses import asdict, dataclass, field
from enum import Enum
from functools import partial
from pathlib import Path
from typing import Any, Callable, Iterable, Iterator, Mapping, Sequence
from urllib.parse import urlencode
import argparse
import asyncio
import contextlib
import ctypes
import errno
import hashlib
import http.client
import json
import os
import platform
import re
import shlex
import shutil
import signal
import stat
import struct
import subprocess
import sys
import tempfile
import textwrap
import time
import uuid


# Error

class HoroError(Exception):
    """An application error with the same owned payload exposed by other hosts."""

    def __init__(self, payload: dict[str, Any], exit_code: int) -> None:
        self.payload = deepcopy(payload)
        self.exit_code = exit_code
        self.domain = self.payload["domain"]
        self.code = self.payload["code"]
        self.severity = self.payload["severity"]
        self.message = self.payload["message"]
        self.diagnostics = self.payload["diagnostics"]
        self.metadata = self.payload["metadata"]
        self.cause = self.payload["cause"]
        super().__init__(self.message)


class HoroUsageError(HoroError):
    """CLI request syntax or option failure (exit 2)."""


class HoroValidationError(HoroError):
    """Application input validation failure (exit 3)."""


class HoroCapabilityError(HoroError):
    """Required capability unavailable (exit 4)."""


class HoroOperationError(HoroError):
    """Application operation failure (exit 5)."""


class HoroPermissionError(HoroError):
    """Security or permission refusal (exit 6)."""


class HoroCancelledError(HoroError):
    """Cooperative cancellation (exit 7)."""


class HoroTimeoutError(HoroError):
    """Declared deadline elapsed (exit 8)."""


class HoroInvariantError(HoroError):
    """Reported in-process invariant failure (exit 10)."""


_EXCEPTIONS: dict[int, type[HoroError]] = {
    2: HoroUsageError,
    3: HoroValidationError,
    4: HoroCapabilityError,
    5: HoroOperationError,
    6: HoroPermissionError,
    7: HoroCancelledError,
    8: HoroTimeoutError,
    10: HoroInvariantError,
}
_SEVERITIES = {"info", "warning", "error", "fatal"}


def _is_integer(value: Any) -> bool:
    """Accept integer schema values while rejecting JSON booleans."""
    return isinstance(value, int) and not isinstance(value, bool)


def _validate_payload(payload: Any, depth: int = 0) -> None:
    """Reject malformed or unbounded envelopes without inventing a business error."""
    if depth >= 16 or not isinstance(payload, dict):
        raise ValueError("Invalid Horo error payload")
    if set(payload) != {"domain", "code", "severity", "message", "diagnostics", "metadata", "cause"}:
        raise ValueError("Invalid Horo error fields")
    for key in ("domain", "code", "severity", "message"):
        value = payload[key]
        if not isinstance(value, str) or len(value.encode("utf-8")) > 4096:
            raise ValueError("Invalid Horo error text")
    if not payload["domain"] or not payload["code"] or payload["severity"] not in _SEVERITIES:
        raise ValueError("Invalid Horo error identity or severity")
    diagnostics = payload["diagnostics"]
    if not isinstance(diagnostics, list) or len(diagnostics) > 64 or payload["metadata"] != {}:
        raise ValueError("Invalid Horo error details")
    for diagnostic in diagnostics:
        _validate_diagnostic(diagnostic)
    if payload["cause"] is not None:
        _validate_payload(payload["cause"], depth + 1)


def _validate_diagnostic(diagnostic: Any) -> None:
    """Validate the canonical diagnostic vocabulary and location representation."""
    if not isinstance(diagnostic, dict) or set(diagnostic) != {"code", "severity", "message", "location", "path"}:
        raise ValueError("Invalid Horo diagnostic")
    for key in ("code", "severity", "message", "path"):
        value = diagnostic[key]
        if not isinstance(value, str) or len(value.encode("utf-8")) > 4096:
            raise ValueError("Invalid Horo diagnostic text")
    if not diagnostic["code"] or diagnostic["severity"] not in {"note", "warning", "error", "fatal"}:
        raise ValueError("Invalid Horo diagnostic identity or severity")
    location = diagnostic["location"]
    if not isinstance(location, dict) or set(location) != {"source", "line", "column"}:
        raise ValueError("Invalid Horo diagnostic location")
    if not isinstance(location["source"], str) or len(location["source"].encode("utf-8")) > 4096:
        raise ValueError("Invalid Horo diagnostic source")
    if any(not _is_integer(location[key]) or not 0 <= location[key] <= 0xFFFFFFFF for key in ("line", "column")):
        raise ValueError("Invalid Horo diagnostic coordinates")


def raise_application_error(envelope: dict[str, Any]) -> None:
    """Raise a typed exception only at the Python edge of a translated C++ failure.

    Malformed protocol/schema input raises ``ValueError``; it is never classified
    as a new application error. Host failure exit 1 and OS signals are excluded.
    """
    if not isinstance(envelope, dict) or set(envelope) != {"schemaVersion", "exitCode", "error"}:
        raise ValueError("Invalid Horo application-error envelope")
    if not _is_integer(envelope["schemaVersion"]) or envelope["schemaVersion"] != 1:
        raise ValueError("Unsupported Horo application-error schema")
    exit_code = envelope["exitCode"]
    if not _is_integer(exit_code) or exit_code not in _EXCEPTIONS:
        raise ValueError("Invalid Horo application-error exit category")
    _validate_payload(envelope["error"])
    raise _EXCEPTIONS[exit_code](envelope["error"], exit_code)


# Process

# Required stdlib for explicit, shell-free owned process execution.
  # nosec B404


class CleanupError(OSError):

    """Owned descendants were not proven terminal; callers must retain safety protection."""


@dataclass(frozen=True)
class _Identity:
    pid: int
    parent: int
    group: int
    state: str
    birth: str


def validated_command(command: Sequence[str], cwd: Path, env: Mapping[str, str] | None = None) -> list[str]:
    """Validate authorized argv and resolve its executable; this is not command authorization."""
    if isinstance(command, (str, bytes)) or not command or any(not isinstance(item, str) or "\0" in item for item in command):
        raise ValueError("A command must be a nonempty sequence of NUL-free strings")
    executable = command[0]
    if not executable:
        raise ValueError("A command executable must not be empty")
    resolved = _executable_path(executable, cwd.resolve(), env)
    if resolved is None:
        raise FileNotFoundError(errno.ENOENT, os.strerror(errno.ENOENT), executable)
    # Preserve the selected executable path: resolving a venv Python symlink changes its environment.
    return [os.path.abspath(resolved), *command[1:]]


def _executable_path(executable: str, directory: Path, env: Mapping[str, str] | None) -> str | None:
    """Resolve executable lookup from the child's working directory and PATH."""
    if Path(executable).is_absolute() or any(separator in executable for separator in ("/", "\\")):
        candidate = Path(executable)
        candidate = candidate if candidate.is_absolute() else directory / candidate
        resolved = shutil.which(str(candidate))
    else:
        paths = [str(Path(item) if Path(item).is_absolute() else directory / item)
                 for item in os.get_exec_path(env)]
        resolved = shutil.which(executable, path=os.pathsep.join(paths))
    return resolved


def _snapshot() -> dict[int, _Identity]:
    """Capture PID birth and ancestry together; command names never establish ownership."""
    # Fixed OS inventory binary and argv; process names cannot supply executable or options.
    result = subprocess.run(["/bin/ps", "-axo", "pid=,ppid=,pgid=,stat=,lstart="],  # nosec B603
                            capture_output=True, text=True, check=False, shell=False)
    if result.returncode:
        raise OSError(f"Cannot verify developer process ownership: {result.stderr.strip()}")
    records = {}
    for line in result.stdout.splitlines():
        fields = line.split(None, 4)
        if len(fields) != 5:
            raise OSError("Malformed process ownership inventory")
        pid, parent, group = map(int, fields[:3])
        records[pid] = _Identity(pid, parent, group, fields[3], fields[4].strip())
    return records


def _discover(root: int, known: dict[int, _Identity], table: dict[int, _Identity]) -> None:
    """A dedicated launch group discovers orphans; verified ancestry discovers other children."""
    original = known.get(root)
    current = table.get(root)
    group_owned = not (original and current and original.birth != current.birth)
    pending = list(table.values())
    while pending:
        additions = []
        for record in pending:
            parent = known.get(record.parent)
            live_parent = table.get(record.parent)
            verified_parent = parent and live_parent and parent.birth == live_parent.birth
            if (record.group == root and group_owned) or verified_parent:
                known[record.pid] = record
                additions.append(record)
        if not additions:
            return
        pending = [record for record in pending if record not in additions]


def _live(known: dict[int, _Identity], table: dict[int, _Identity]) -> list[_Identity]:
    return [record for pid, record in known.items() if pid in table
            and table[pid].birth == record.birth and not table[pid].state.startswith(("Z", "X"))]


def _depth(record: _Identity, known: dict[int, _Identity]) -> int:
    parents = set()
    while record.parent in known and record.parent not in parents:
        parents.add(record.parent)
        record = known[record.parent]
    return len(parents)


def _signal(record: _Identity, number: int) -> None:
    """Recheck exact PID/birth before signaling; never target a bare process group."""
    current = _snapshot().get(record.pid)
    if current is None or current.birth != record.birth or current.state.startswith(("Z", "X")):
        return
    try:
        if hasattr(os, "pidfd_open") and hasattr(signal, "pidfd_send_signal"):
            descriptor = os.pidfd_open(record.pid)
            try:
                # Revalidate after opening to bind the same process, even across PID reuse.
                latest = _snapshot().get(record.pid)
                if latest and latest.birth == record.birth:
                    signal.pidfd_send_signal(descriptor, number)
            finally:
                os.close(descriptor)
        else:
            os.kill(record.pid, number)
    except ProcessLookupError:
        pass


def _cleanup(process: subprocess.Popen, known: dict[int, _Identity]) -> None:
    """Stop children before their parent, then verify termination and reap the owned root."""
    last_error = None
    for number, grace in ((signal.SIGINT, 0.4), (signal.SIGTERM, 0.6), (signal.SIGKILL, 2.0)):
        table = _snapshot()
        _discover(process.pid, known, table)
        for record in sorted(_live(known, table), key=lambda item: _depth(item, known), reverse=True):
            try:
                _signal(record, number)
            except OSError as error:
                last_error = error
        deadline = time.monotonic() + grace
        while True:
            process.poll()
            table = _snapshot()
            _discover(process.pid, known, table)
            if not _live(known, table):
                process.wait(timeout=1)
                return
            if time.monotonic() >= deadline:
                break
            time.sleep(0.05)
    raise CleanupError("Developer subprocess cleanup could not verify all owned descendants terminated") from last_error


class _WindowsJob:
    """Contain descendants before user code runs; verify an empty kernel-owned job before release."""

    KILL_ON_CLOSE = 0x2000
    ACTIVE_PROCESS_LIMIT = 0x8

    def __init__(self) -> None:
        from ctypes import wintypes as w

        class BasicLimits(ctypes.Structure):
            _fields_ = [("process_time", ctypes.c_int64), ("job_time", ctypes.c_int64),
                        ("flags", w.DWORD), ("min_ws", ctypes.c_size_t), ("max_ws", ctypes.c_size_t),
                        ("active", w.DWORD), ("affinity", ctypes.c_size_t), ("priority", w.DWORD), ("scheduling", w.DWORD)]

        class Limits(ctypes.Structure):
            _fields_ = [("basic", BasicLimits), ("io", ctypes.c_uint64 * 6),
                        ("process_memory", ctypes.c_size_t), ("job_memory", ctypes.c_size_t),
                        ("peak_process", ctypes.c_size_t), ("peak_job", ctypes.c_size_t)]

        class ThreadEntry(ctypes.Structure):
            _fields_ = [("size", w.DWORD), ("usage", w.DWORD), ("tid", w.DWORD), ("pid", w.DWORD),
                        ("base_priority", w.LONG), ("delta_priority", w.LONG), ("flags", w.DWORD)]

        class Accounting(ctypes.Structure):
            _fields_ = [("user", ctypes.c_int64), ("kernel", ctypes.c_int64),
                        ("period_user", ctypes.c_int64), ("period_kernel", ctypes.c_int64),
                        ("faults", w.DWORD), ("total", w.DWORD), ("active", w.DWORD), ("terminated", w.DWORD)]

        self._thread_entry, self._accounting, self._limits = ThreadEntry, Accounting, Limits
        self._windows_types = w
        self.kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        signatures = {
            "CreateJobObjectW": ([ctypes.c_void_p, w.LPCWSTR], w.HANDLE),
            "SetInformationJobObject": ([w.HANDLE, ctypes.c_int, ctypes.c_void_p, w.DWORD], w.BOOL),
            "AssignProcessToJobObject": ([w.HANDLE, w.HANDLE], w.BOOL),
            "TerminateJobObject": ([w.HANDLE, w.UINT], w.BOOL),
            "QueryInformationJobObject": ([w.HANDLE, ctypes.c_int, ctypes.c_void_p, w.DWORD, ctypes.c_void_p], w.BOOL),
            "CloseHandle": ([w.HANDLE], w.BOOL),
            "OpenProcess": ([w.DWORD, w.BOOL, w.DWORD], w.HANDLE),
            "IsProcessInJob": ([w.HANDLE, w.HANDLE, ctypes.POINTER(w.BOOL)], w.BOOL),
            "CreateToolhelp32Snapshot": ([w.DWORD, w.DWORD], w.HANDLE),
            "Thread32First": ([w.HANDLE, ctypes.POINTER(ThreadEntry)], w.BOOL),
            "Thread32Next": ([w.HANDLE, ctypes.POINTER(ThreadEntry)], w.BOOL),
            "OpenThread": ([w.DWORD, w.BOOL, w.DWORD], w.HANDLE),
            "GetProcessIdOfThread": ([w.HANDLE], w.DWORD),
            "WaitForSingleObject": ([w.HANDLE, w.DWORD], w.DWORD),
            "ResumeThread": ([w.HANDLE], w.DWORD),
        }
        for name, (arguments, result) in signatures.items():
            function = getattr(self.kernel, name)
            function.argtypes, function.restype = arguments, result
        self.handle = self.check(self.kernel.CreateJobObjectW(None, None))
        try:
            self._set_limits(self.KILL_ON_CLOSE)
        except BaseException:
            self.close()
            raise

    def _set_limits(self, flags: int, active: int = 0) -> None:
        limits = self._limits()
        limits.basic.flags = flags
        limits.basic.active = active
        self.check(self.kernel.SetInformationJobObject(self.handle, 9, ctypes.byref(limits), ctypes.sizeof(limits)))

    def release_children(self) -> None:
        """Allow a service retained after an explicitly admitted successful command to keep running."""
        self._set_limits(0)

    @staticmethod
    def check(value):
        if not value:
            raise ctypes.WinError(ctypes.get_last_error())
        return value

    def attach_and_resume(self, process: subprocess.Popen) -> None:
        self.check(self.kernel.AssignProcessToJobObject(self.handle, int(process._handle)))
        # Popen closes the initial thread handle. Locate its sole suspended thread,
        # pin it, and check both its owner and the still-live original process handle.
        snapshot = self.kernel.CreateToolhelp32Snapshot(4, 0)
        if snapshot == ctypes.c_void_p(-1).value:
            raise ctypes.WinError(ctypes.get_last_error())
        try:
            entry = self._thread_entry()
            entry.size = ctypes.sizeof(entry)
            threads = []
            available = self.kernel.Thread32First(snapshot, ctypes.byref(entry))
            while available:
                if entry.pid == process.pid:
                    threads.append(entry.tid)
                available = self.kernel.Thread32Next(snapshot, ctypes.byref(entry))
            if ctypes.get_last_error() != 18:  # ERROR_NO_MORE_FILES
                raise ctypes.WinError(ctypes.get_last_error())
            if len(threads) != 1:
                raise OSError("Cannot identify sole suspended developer process thread")
            thread = self.check(self.kernel.OpenThread(0x0802, False, threads[0]))  # QUERY_LIMITED_INFORMATION | SUSPEND_RESUME
            try:
                if (self.check(self.kernel.GetProcessIdOfThread(thread)) != process.pid
                        or self.kernel.WaitForSingleObject(int(process._handle), 0) != 258):
                    raise OSError("Suspended developer process identity changed")
                if self.kernel.ResumeThread(thread) != 1:
                    raise OSError("Unexpected developer process thread suspend count")
            finally:
                self.check(self.kernel.CloseHandle(thread))
        finally:
            self.check(self.kernel.CloseHandle(snapshot))

    def _process_ids(self, deadline: float) -> tuple[int, ...]:
        """Read the job's own process list, retrying if the buffer filled."""
        w = self._windows_types
        capacity = 16
        while time.monotonic() < deadline:
            class ProcessIds(ctypes.Structure):
                _fields_ = [("assigned", w.DWORD), ("count", w.DWORD), ("ids", ctypes.c_size_t * capacity)]

            members = ProcessIds()
            if self.kernel.QueryInformationJobObject(self.handle, 3, ctypes.byref(members), ctypes.sizeof(members), None):
                return tuple(members.ids[:members.count])
            error = ctypes.get_last_error()
            if error != 234:  # ERROR_MORE_DATA
                raise ctypes.WinError(error)
            capacity = max(2 * capacity, members.assigned)
        raise OSError("Timed out reading owned Windows developer processes")

    def _pin_process(self, pid: int, stack: contextlib.ExitStack) -> int | None:
        """Open a waitable handle and recheck membership to rule out a reused PID."""
        handle = self.kernel.OpenProcess(0x101000, False, pid)  # QUERY_LIMITED_INFORMATION | SYNCHRONIZE
        if not handle and ctypes.get_last_error() == 87:  # ERROR_INVALID_PARAMETER: process already gone
            return None
        self.check(handle)
        stack.callback(lambda: self.check(self.kernel.CloseHandle(handle)))
        belongs = self._windows_types.BOOL()
        self.check(self.kernel.IsProcessInJob(handle, self.handle, ctypes.byref(belongs)))
        return handle if belongs.value else None

    def _wait_until_empty(self, deadline: float) -> None:
        while True:
            accounting = self._accounting()
            self.check(self.kernel.QueryInformationJobObject(
                self.handle, 1, ctypes.byref(accounting), ctypes.sizeof(accounting), None))
            if accounting.active == 0:
                return
            if time.monotonic() >= deadline:
                raise OSError("Timed out waiting for owned Windows developer process tree")
            time.sleep(0.01)

    def stop(self) -> None:
        deadline = time.monotonic() + 5
        with contextlib.ExitStack() as handles:
            try:
                # Every live creator already occupies a slot. This prevents descendants from
                # joining the job between discovery and termination, without changing launch policy.
                self._set_limits(self.KILL_ON_CLOSE | self.ACTIVE_PROCESS_LIMIT, active=1)
                members = [self._pin_process(pid, handles) for pid in self._process_ids(deadline)]
            finally:
                self.check(self.kernel.TerminateJobObject(self.handle, 130))
            # Job accounting can reach zero before a terminating process handle is signaled.
            for handle in filter(None, members):
                remaining_ms = max(0, int((deadline - time.monotonic()) * 1000))
                if self.kernel.WaitForSingleObject(handle, remaining_ms) != 0:  # WAIT_OBJECT_0
                    raise OSError("Could not confirm an owned Windows developer process terminated")
        self._wait_until_empty(deadline)

    def close(self) -> None:
        self.check(self.kernel.CloseHandle(self.handle))


def _stop_windows_process(job: _WindowsJob, process: subprocess.Popen | None, resumed: bool) -> None:
    """Reap a suspended launch failure even if it never entered the job."""
    if process is not None and not resumed and process.poll() is None:
        process.terminate()
    job.stop()
    if process is not None:
        process.wait(timeout=5)


@contextlib.contextmanager
def owned_windows_process(
    command: Sequence[str], *, cwd: Path | None = None, env: Mapping[str, str] | None = None,
    capture_output: bool = False, retain_children_on_success: bool = False,
) -> Iterator[subprocess.Popen]:
    """Contain the suspended launch before yielding it. Verify tree retirement unless success explicitly retains a service."""
    job = _WindowsJob()
    process = None
    resumed = False
    retain_children = False
    try:
        # CREATE_SUSPENDED prevents child creation before containment, including during attach failures.
        pipes = {"stdout": subprocess.PIPE, "stderr": subprocess.STDOUT, "stdin": subprocess.DEVNULL} if capture_output else {}
        process = subprocess.Popen(command, cwd=cwd, env=env, shell=False, **pipes,
                                   creationflags=subprocess.CREATE_NEW_PROCESS_GROUP | 0x4)
        job.attach_and_resume(process)
        resumed = True
        yield process
        retain_children = retain_children_on_success and process.returncode == 0
    finally:
        try:
            if retain_children:
                job.release_children()
            else:
                _stop_windows_process(job, process, resumed)
        except (KeyboardInterrupt, SystemExit) as cleanup_error:
            raise cleanup_error from CleanupError("Windows developer process cleanup was not confirmed")
        except Exception as cleanup_error:
            raise CleanupError("Windows developer process cleanup was not confirmed") from cleanup_error
        finally:
            try:
                if process is not None:
                    process._handle.Close()
            finally:
                job.close()


def _windows_run(command: Sequence[str], cwd: Path, env: Mapping[str, str] | None) -> int:
    """Return the exit status or 130 after verified cancellation."""
    with owned_windows_process(command, cwd=cwd, env=env) as process:
        try:
            return process.wait()
        except KeyboardInterrupt:
            return 130


def run(command: Sequence[str], cwd: Path, env: Mapping[str, str] | None = None) -> int:
    """Run argv without a shell; return 130 only after verified owned-tree cleanup."""
    command = validated_command(command, cwd, env)
    if os.name == "nt":
        return _windows_run(command, cwd, env)
    # Caller-authorized absolute executable and validated argv; a shell never interprets arguments.
    # S8705: this local developer runner accepts operator-selected tool arguments, not agent-tool input.
    # Sonar properties use single -DKEY=VALUE entries; extra scanner flags are explicit CLI options.
    # nosemgrep: python.lang.security.audit.dangerous-subprocess-use-audit.dangerous-subprocess-use-audit
    process = subprocess.Popen(command, cwd=cwd, env=env, start_new_session=True, shell=False)  # NOSONAR  # nosec B603
    known: dict[int, _Identity] = {}
    try:
        while True:
            table = _snapshot()
            _discover(process.pid, known, table)
            try:
                code = process.wait(timeout=0.5)
                _cleanup(process, known)
                return code
            except subprocess.TimeoutExpired:
                continue
    except KeyboardInterrupt:
        try:
            _cleanup(process, known)
        except (KeyboardInterrupt, SystemExit) as error:
            raise error from CleanupError("Interrupted developer subprocess cleanup was not confirmed")
        except Exception as error:
            raise CleanupError("Interrupted developer subprocess cleanup was not confirmed") from error
        return 130
    except CleanupError:
        raise
    except BaseException:
        # Inventory/launch errors also must not silently release an active owned root.
        try:
            _cleanup(process, known)
        except (KeyboardInterrupt, SystemExit) as error:
            raise error from CleanupError("Developer subprocess cleanup after failure was not confirmed")
        except Exception as error:
            raise CleanupError("Developer subprocess cleanup after failure was not confirmed") from error
        raise


# Cache

# Git metadata/worktree operations use explicit argv without a shell.
  # nosec B404


_GENERATION = re.compile(r"gen-[0-9a-f]{32}")
_COMMIT = re.compile(r"[0-9a-f]{40}(?:[0-9a-f]{24})?")
_OWNER = "horo-local-build-cache-v1"
_CLEANUP_MARKER = "cleanup-unverified.json"
_READONLY_CONFIG = "readonly.conf"
_GENERATION_MARKER = "generation.json"
_MAX_SIZE = re.compile(r"[1-9]\d*(?:[KMGT]i?B?|[kmgt])?", re.ASCII)


class CacheError(RuntimeError):

    """A local cache operation could not complete safely."""


@dataclass(frozen=True)
class CacheBinding:

    """Compiler launcher and private environment for one leased generation."""

    launcher: str
    env: dict[str, str]
    generation: str
    main_commit: str


def _git(repo: Path, *arguments: str) -> str:
    executable = shutil.which("git")
    if executable is None:
        raise CacheError("Git is required for local build cache ownership")
    command = [os.path.abspath(executable), "-c", "core.fsmonitor=false", "-C", str(repo), *arguments]
    # The local operator owns PATH and the checkout; executable discovery preserves that tool choice.
    # Private callers supply fixed Git subcommands and pinned refs; paths remain separate argv entries.
    # nosemgrep: python.lang.security.audit.dangerous-subprocess-use-audit.dangerous-subprocess-use-audit, python.lang.security.audit.dangerous-subprocess-use-tainted-env-args.dangerous-subprocess-use-tainted-env-args
    result = subprocess.run(command, check=False, capture_output=True, text=True, encoding="utf-8", shell=False)  # nosec B603
    if result.returncode:
        raise CacheError(f"git {' '.join(arguments[:2])} failed: {result.stderr.strip()}")
    return result.stdout.strip()


def cache_directory(repo: Path) -> Path:
    """Share checkpoints across linked worktrees, separately for each host platform."""
    common = Path(_git(repo, "rev-parse", "--git-common-dir"))
    common = (common if common.is_absolute() else repo / common).resolve()
    identity = hashlib.sha256(os.fsencode(common)).hexdigest()[:24]
    if sys.platform == "win32":
        base = Path(os.environ.get("LOCALAPPDATA", str(Path.home() / "AppData" / "Local")))
    elif sys.platform == "darwin":
        base = Path.home() / "Library" / "Caches"
    else:
        base = Path(os.environ.get("XDG_CACHE_HOME", str(Path.home() / ".cache")))
    return base / "horo-build" / identity / f"{sys.platform}-{platform.machine()}"


def _safe_root(root: Path, repo: Path) -> None:
    """Never manage storage through symlinks or inside any source checkout."""
    if any(path.is_symlink() for path in (root, *root.parents)):
        raise CacheError("Local build cache path must not contain symlinks")
    resolved = root.resolve()
    sources = [Path(item[len("worktree "):]).resolve()
               for item in _git(repo, "worktree", "list", "--porcelain", "-z").split("\0")
               if item.startswith("worktree ")]
    common = Path(_git(repo, "rev-parse", "--git-common-dir"))
    common = (common if common.is_absolute() else repo / common).resolve()
    if any(resolved.is_relative_to(source) for source in sources) or resolved.is_relative_to(common):
        raise CacheError("Local build cache must be outside source and Git directories")
    if root.exists() and not root.is_dir():
        raise CacheError("Local build cache root is not a directory")


def _atomic_json(path: Path, value: dict[str, object]) -> None:
    temporary = path.with_name(f".{path.name}-{uuid.uuid4().hex}.tmp")
    try:
        with temporary.open("x", encoding="utf-8") as stream:
            json.dump(value, stream, indent=2)
            stream.write("\n")
            stream.flush()
            os.fsync(stream.fileno())
        temporary.replace(path)
    finally:
        temporary.unlink(missing_ok=True)


def _read_json(path: Path) -> dict[str, object] | None:
    if path.is_symlink():
        return None
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None
    return value if isinstance(value, dict) else None


class _FileLock:

    """OS-owned byte/file locks release automatically on crash; Windows supports readers."""

    def __init__(self, path: Path, *, shared: bool = False, blocking: bool = True):
        self.path, self.shared, self.blocking = path, shared, blocking
        self.stream = None
        self.overlapped = None

    def __enter__(self) -> "_FileLock":
        if self.path.is_symlink():
            raise CacheError(f"Cache lock must not be a symlink: {self.path}")
        self.stream = self.path.open("a+b")
        try:
            if os.name == "nt":
                self._windows_lock()
            else:
                import fcntl
                flags = fcntl.LOCK_SH if self.shared else fcntl.LOCK_EX
                if not self.blocking:
                    flags |= fcntl.LOCK_NB
                fcntl.flock(self.stream.fileno(), flags)
        except BaseException:
            self.stream.close()
            self.stream = None
            raise
        return self

    def _windows_lock(self) -> None:
        import ctypes
        from ctypes import wintypes
        import msvcrt

        class Overlapped(ctypes.Structure):
            _fields_ = [("Internal", ctypes.c_size_t), ("InternalHigh", ctypes.c_size_t),
                        ("Offset", wintypes.DWORD), ("OffsetHigh", wintypes.DWORD),
                        ("hEvent", wintypes.HANDLE)]

        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        lock = kernel.LockFileEx
        lock.argtypes = [wintypes.HANDLE, wintypes.DWORD, wintypes.DWORD,
                         wintypes.DWORD, wintypes.DWORD, ctypes.POINTER(Overlapped)]
        lock.restype = wintypes.BOOL
        self.overlapped = Overlapped()
        flags = 0 if self.shared else 2
        # Poll nonblocking requests so Python can handle cancellation while waiting.
        while not lock(msvcrt.get_osfhandle(self.stream.fileno()), flags | 1, 0, 1, 0,
                       ctypes.byref(self.overlapped)):
            error = ctypes.get_last_error()
            if error not in (32, 33):
                raise ctypes.WinError(error)
            if not self.blocking:
                raise BlockingIOError(error, "Cache generation is in use")
            time.sleep(0.1)

    def __exit__(self, *_: object) -> None:
        if self.stream is None:
            return
        try:
            if os.name == "nt":
                import ctypes
                from ctypes import wintypes
                import msvcrt
                unlock = ctypes.WinDLL("kernel32", use_last_error=True).UnlockFileEx
                unlock.argtypes = [wintypes.HANDLE, wintypes.DWORD, wintypes.DWORD,
                                   wintypes.DWORD, ctypes.c_void_p]
                unlock.restype = wintypes.BOOL
                if not unlock(msvcrt.get_osfhandle(self.stream.fileno()), 0, 1, 0,
                              ctypes.byref(self.overlapped)):
                    raise ctypes.WinError(ctypes.get_last_error())
            else:
                import fcntl
                fcntl.flock(self.stream.fileno(), fcntl.LOCK_UN)
        finally:
            self.stream.close()
            self.stream = None


def _initialize(root: Path, repo: Path) -> None:
    _safe_root(root, repo)
    root.mkdir(parents=True, exist_ok=True)
    for name in ("generations", "leases"):
        directory = root / name
        if directory.is_symlink():
            raise CacheError(f"Cache directory must not be a symlink: {directory}")
        directory.mkdir(exist_ok=True)


@contextlib.contextmanager
def heavy_build_lock(repo: Path, *, blocking: bool = True) -> Iterator[None]:
    """Serialize heavy work; nonblocking admission raises BlockingIOError when busy."""
    root = cache_directory(repo)
    _initialize(root, repo)
    with _FileLock(root / "heavy-build.lock", blocking=blocking):
        if (root / _CLEANUP_MARKER).exists():
            raise CacheError(f"An earlier build has unverified descendants; inspect {root / _CLEANUP_MARKER} before further builds")
        yield


def record_cleanup_failure(repo: Path) -> None:
    """Preserve generations and block new builds until orphan ownership is audited."""
    root = cache_directory(repo)
    _initialize(root, repo)
    _atomic_json(root / _CLEANUP_MARKER, {"schema": 1, "reason": "subprocess descendant termination was not confirmed"})


def _ready(root: Path) -> tuple[Path, dict[str, object]] | None:
    pointer = _read_json(root / "ready.json")
    if not pointer or pointer.get("schema") != 1:
        return None
    name, commit = pointer.get("generation"), pointer.get("main_commit")
    if not isinstance(name, str) or not _GENERATION.fullmatch(name):
        return None
    if not isinstance(commit, str) or not _COMMIT.fullmatch(commit):
        return None
    directory = root / "generations" / name
    if any(path.is_symlink() for path in (root / "generations", directory, directory / "compiler",
                                         directory / _READONLY_CONFIG)):
        return None
    marker = _read_json(directory / _GENERATION_MARKER)
    if not marker or marker.get("schema") != 1 or marker.get("owner") != _OWNER or marker.get("state") != "ready":
        return None
    if marker.get("main_commit") != commit or marker.get("generation") != name:
        return None
    if not (directory / "compiler").is_dir() or not (directory / _READONLY_CONFIG).is_file():
        return None
    if not _valid_readonly_config(directory, marker):
        return None
    return directory, pointer


def _valid_readonly_config(directory: Path, marker: dict[str, object]) -> bool:
    """Admit only the exact manager-generated read-only compiler configuration."""
    size = marker.get("max_size")
    if not isinstance(size, str) or not _MAX_SIZE.fullmatch(size):
        return False
    try:
        return (directory / _READONLY_CONFIG).read_text(encoding="utf-8") == _config(size, readonly=True)
    except (OSError, UnicodeError):
        return False


def _binding(directory: Path, commit: str, source: Path, launcher: str,
             environ: Mapping[str, str] | None, *, readonly: bool) -> CacheBinding:
    environment = {key: value for key, value in (os.environ if environ is None else environ).items()
                   if not key.upper().startswith("CCACHE_")}
    environment.update({"CCACHE_DIR": str(directory / "compiler"),
                        "CCACHE_CONFIGPATH": str(directory / (_READONLY_CONFIG if readonly else "writer.conf")),
                        "CCACHE_BASEDIR": str(source.resolve())})
    if readonly:
        # read_only alone still updates counters and creates compiler scratch in the generation.
        environment.update({"CCACHE_NOSTATS": "1", "CCACHE_TEMPDIR": tempfile.gettempdir()})
    return CacheBinding(launcher, environment, directory.name, commit)


@contextlib.contextmanager
def automatic_cache(repo: Path, env: Mapping[str, str] | None = None) -> Iterator[CacheBinding | None]:
    """Discover a completed checkpoint without creating storage on a miss."""
    root = cache_directory(repo)
    launcher = shutil.which("ccache")
    stack = contextlib.ExitStack()
    binding = None
    try:
        _safe_root(root, repo)
        candidate = _ready(root) if launcher else None
        if candidate and not (root / "leases").is_symlink() and (root / "leases").is_dir():
            directory, pointer = candidate
            stack.enter_context(_FileLock(root / "leases" / f"{directory.name}.lock", shared=True))
            # GC may have retired this generation between discovery and lock acquisition.
            current = _ready(root)
            if current is not None and current[0] == directory:
                binding = _binding(directory, str(pointer["main_commit"]), repo, launcher, env, readonly=True)
    except (CacheError, OSError):
        stack.close()
    with stack:
        yield binding


def status(repo: Path) -> dict[str, object]:
    """Report readiness without creating directories or changing cache metadata."""
    root = cache_directory(repo)
    try:
        _safe_root(root, repo)
        ready = _ready(root)
    except (CacheError, OSError):
        ready = None
    result: dict[str, object] = {"root": str(root), "ready": ready is not None,
                                 "launcher_available": shutil.which("ccache") is not None,
                                 "cleanup_blocked": (root / _CLEANUP_MARKER).exists()}
    if ready:
        result.update(ready[1])
    return result


def _config(max_size: str, *, readonly: bool) -> str:
    # ccache accepts multiline remote_storage values; an empty value must be last.
    return (f"compiler_check = content\nsloppiness =\nmax_size = {max_size}\n"
            f"read_only = {'true' if readonly else 'false'}\nremote_storage =\n")


def _write_configs(directory: Path, max_size: str) -> None:
    for name, readonly in (("writer.conf", False), (_READONLY_CONFIG, True)):
        (directory / name).write_text(_config(max_size, readonly=readonly), encoding="utf-8")


def _seed(source: Path, destination: Path) -> None:
    """Copy compiler entries without aliases or links to the previous generation."""
    if any(path.is_symlink() for path in source.rglob("*")):
        raise CacheError("Previous compiler generation contains symlinks; refusing to copy")
    shutil.copytree(source, destination, dirs_exist_ok=True, copy_function=shutil.copy2)


def _retirement_candidate(directory: Path) -> bool:
    """Keep unknown generations and partial producer worktrees recoverable."""
    marker = _read_json(directory / _GENERATION_MARKER)
    if not marker or marker.get("schema") != 1 or marker.get("owner") != _OWNER or marker.get("state") != "ready":
        return False
    if marker.get("generation") != directory.name:
        return False
    return not (directory / "source").exists() and not (directory / "source").is_symlink()


def _retire(root: Path, active: str) -> None:
    """Delete only ready manager-owned generations whose readers have all released."""
    if any(path.is_symlink() for path in (root, *root.parents, root / "generations", root / "leases")):
        raise CacheError("Refusing retirement through a symlinked cache directory")
    if (root / _CLEANUP_MARKER).exists():
        return
    for directory in (root / "generations").iterdir():
        if directory.name == active or not _GENERATION.fullmatch(directory.name) or directory.is_symlink():
            continue
        if not _retirement_candidate(directory):
            continue
        try:
            with _FileLock(root / "leases" / f"{directory.name}.lock", blocking=False):
                if (root / _CLEANUP_MARKER).exists():
                    return
                if directory.resolve().parent != (root / "generations").resolve():
                    raise CacheError("Refusing generation retirement outside managed storage")
                shutil.rmtree(directory)
        except OSError:
            continue


def _new_candidate(root: Path, commit: str, max_size: str) -> tuple[Path, dict[str, object]]:
    """Create an unpublished, manager-owned generation before seeding or checkout creation."""
    name = f"gen-{uuid.uuid4().hex}"
    directory = root / "generations" / name
    directory.mkdir()
    (root / "leases" / f"{name}.lock").touch()
    marker: dict[str, object] = {"schema": 1, "owner": _OWNER, "generation": name,
                                 "main_commit": commit, "max_size": max_size, "state": "preparing"}
    _atomic_json(directory / _GENERATION_MARKER, marker)
    (directory / "compiler").mkdir()
    return directory, marker


def prepare_cache(repo: Path, build_callback: Callable[[Path, Path, CacheBinding], int],
                  max_size: str = "4G", main_ref: str = "origin/main",
                  env: Mapping[str, str] | None = None) -> int:
    """Build pinned clean main, then atomically publish; any failure preserves ready A."""
    if main_ref not in ("origin/main", "refs/remotes/origin/main"):
        raise CacheError("Only origin/main may produce local compiler checkpoints")
    if not _MAX_SIZE.fullmatch(max_size):
        raise CacheError("Cache max size must be a positive size such as 4G")
    launcher = shutil.which("ccache")
    if launcher is None:
        raise CacheError("ccache is required for cache prepare; install ccache and retry")
    root = cache_directory(repo)
    _initialize(root, repo)
    with _FileLock(root / "writer.lock"):
        if (root / _CLEANUP_MARKER).exists():
            raise CacheError("An earlier build has unverified descendants; checkpoint preparation is blocked")
        commit = _git(repo, "rev-parse", "--verify", f"{main_ref}^{{commit}}")
        if not _COMMIT.fullmatch(commit):
            raise CacheError("Cannot identify pinned origin/main commit")
        directory, marker = _new_candidate(root, commit, max_size)
        name = directory.name
        compiler = directory / "compiler"
        previous = _ready(root)
        if previous:
            with _FileLock(root / "leases" / f"{previous[0].name}.lock", shared=True):
                _seed(previous[0] / "compiler", compiler)
        _write_configs(directory, max_size)
        source = directory / "source"
        build = source / "build" / "dev-cache"
        _git(repo, "worktree", "add", "--detach", str(source), commit)
        if _git(source, "rev-parse", "HEAD") != commit or _git(source, "status", "--porcelain"):
            raise CacheError("Cache producer checkout must remain clean at pinned main")
        binding = _binding(directory, commit, source, launcher, env, readonly=False)
        code = build_callback(source, build, binding)
        if code:
            marker["state"] = "failed"
            _atomic_json(directory / _GENERATION_MARKER, marker)
            return code
        if _git(source, "rev-parse", "HEAD") != commit or _git(source, "status", "--porcelain"):
            marker["state"] = "failed"
            _atomic_json(directory / _GENERATION_MARKER, marker)
            raise CacheError("Cache producer modified pinned main; checkpoint was not published")
        _preserve_producer_recipe(build, directory)
        _git(repo, "worktree", "remove", str(source))
        marker["state"] = "ready"
        _atomic_json(directory / _GENERATION_MARKER, marker)
        _atomic_json(root / "ready.json", {"schema": 1, "generation": name, "main_commit": commit})
        _retire(root, name)
        return 0


def _preserve_producer_recipe(build: Path, generation: Path) -> None:
    """Retain diagnostic compiler recipes without retaining the disposable producer."""
    compile_commands = build / "compile_commands.json"
    if compile_commands.is_file():
        shutil.copy2(compile_commands, generation / "producer-compile-commands.json")


# Ci Cache

def dependency_fingerprint(root: Path) -> str:
    """Hash declarations and capability defaults, including file names and CRLF normalization."""
    paths = {
        root / "CMakeLists.txt",
        root / "cmake" / "Dependencies.cmake",
        *root.glob("cmake/*Dependency.cmake"),
        *root.glob("cmake/Horo*DependencyPolicy.cmake"),
        root / "cmake" / "HoroGnsProtobufConfig.cmake",
    }
    digest = hashlib.sha256(b"horo-ci-dependencies-v1\0")
    for path in sorted(paths):
        digest.update(path.relative_to(root).as_posix().encode("utf-8") + b"\0")
        digest.update(path.read_bytes().replace(bytes((13, 10)), b"\n") + b"\0")
    return digest.hexdigest()


def compiler_identity(compiler: str, text: str) -> str:
    """Validate version output from the composite action's fixed tool probes."""
    if compiler == "cl":
        match = re.search(r"Compiler Version (\d+(?:\.\d+)+)", text)
        family = "msvc"
    elif compiler in {"clang", "clang++"}:
        match = re.search(r"clang version (\d+(?:\.\d+)+)", text)
        family = "appleclang" if "Apple clang" in text else "clang"
    elif compiler in {"gcc", "g++"}:
        match = re.fullmatch(r"(\d+(?:\.\d+)+)", text.strip())
        family = "gcc"
    else:
        raise ValueError(f"Unsupported CI compiler {compiler}")
    if match is None:
        raise ValueError(f"Cannot identify compiler {compiler}")
    return f"{family}-{match.group(1)}"


def ci_cache_main(argv: list[str] | None = None) -> None:
    """Write validated toolchain and dependency identities to GitHub step outputs."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--github-output", type=Path, required=True)
    parser.add_argument("--cc", required=True)
    parser.add_argument("--cxx", required=True)
    parser.add_argument("--cc-version", required=True)
    parser.add_argument("--cxx-version", required=True)
    parser.add_argument("--cmake-version", required=True)
    args = parser.parse_args(argv)
    root = Path(__file__).resolve().parents[1]
    match = re.search(r"cmake version (\d+\.\d+)\.", args.cmake_version)
    if match is None:
        raise ValueError("Cannot identify CMake version")
    identities = {
        "compiler": compiler_identity(args.cxx, args.cxx_version),
        "c-compiler": compiler_identity(args.cc, args.cc_version),
        "cmake": match.group(1),
        "dependencies": dependency_fingerprint(root),
    }
    with args.github_output.open("a", encoding="utf-8") as output:
        for key, value in identities.items():
            print(f"{key}={value}", file=output)
    print(f"Compiler: {identities['compiler']}; C compiler: {identities['c-compiler']}; CMake: {identities['cmake']}")


# Pr

#!/usr/bin/env python3


MAX_RESPONSE_BYTES = 16 * 1024 * 1024
REPOSITORY = re.compile(r"[A-Za-z0-9][A-Za-z0-9_.-]{0,99}/[A-Za-z0-9][A-Za-z0-9_.-]{0,99}")
JIRA_KEY = re.compile(r"(?<![A-Z0-9])([A-Z][A-Z0-9]+-\d+)(?![A-Z0-9])")
CLOSING_REF = re.compile(
    r"\b(?:close[sd]?|fix(?:e[sd])?|resolve[sd]?)\s+(?:horocore/horo-engine)?#(\d+)\b",
    re.IGNORECASE,
)
ISSUE_REF = re.compile(r"(?<!\w)#(\d+)\b")


class AnnotationError(Exception):
    """A PR cannot be checked safely or a GitHub operation failed."""


async def cli_token() -> str:
    """Read CLI credentials with fixed arguments; no PR or user data enters argv."""
    process = await asyncio.create_subprocess_exec(
        "gh",
        "auth",
        "token",
        "--hostname",
        "github.com",
        stdout=asyncio.subprocess.PIPE,
        stderr=asyncio.subprocess.DEVNULL,
    )
    try:
        output, _ = await asyncio.wait_for(process.communicate(), timeout=30)
    except TimeoutError:
        process.kill()
        await process.communicate()
        raise AnnotationError("GitHub CLI credential lookup timed out") from None
    if process.returncode:
        raise AnnotationError("authenticate gh for github.com or set GH_TOKEN")
    return output.decode("utf-8").strip()


def github_token() -> str:
    """Resolve credentials once before workers start; never print token output."""
    token = os.environ.get("GH_TOKEN") or os.environ.get("GITHUB_TOKEN")
    if not token:
        try:
            token = asyncio.run(cli_token())
        except (OSError, UnicodeError) as error:
            raise AnnotationError("cannot read GitHub CLI credentials; set GH_TOKEN") from error
    if (
        not token
        or not token.isascii()
        or any(not 33 <= ord(character) < 127 for character in token)
    ):
        raise AnnotationError("GitHub credentials are empty or malformed")
    return token


def repository(value: str) -> str:
    """Accept only OWNER/REPO, never options, URLs, traversal or query fragments."""
    if REPOSITORY.fullmatch(value) is None:
        raise argparse.ArgumentTypeError("--repo must be an ASCII OWNER/REPO name")
    return value


class GitHub:
    """Fixed-host, bounded JSON transport; each worker owns its connection."""

    def __init__(self, token: str) -> None:
        """Retain credentials for this transport's fixed GitHub host."""
        self.token = token

    def request(self, method: str, path: str, payload: dict[str, Any] | None = None) -> Any:
        connection = http.client.HTTPSConnection("api.github.com", timeout=30)
        try:
            connection.request(
                method,
                path,
                body=json.dumps(payload) if payload is not None else None,
                headers={
                    "Accept": "application/vnd.github+json",
                    "Authorization": f"Bearer {self.token}",
                    "Content-Type": "application/json",
                    "User-Agent": "horo-pr-annotations",
                },
            )
            response = connection.getresponse()
            if not 200 <= response.status < 300:
                raise AnnotationError(f"GitHub request failed with HTTP {response.status}")
            body = response.read(MAX_RESPONSE_BYTES + 1)
            if len(body) > MAX_RESPONSE_BYTES:
                raise AnnotationError("GitHub response exceeds 16 MiB")
            return json.loads(body) if body else None
        except (OSError, http.client.HTTPException, ValueError) as error:
            raise AnnotationError("cannot read GitHub JSON response") from error
        finally:
            connection.close()

    def graphql(self, query: str, variables: dict[str, Any]) -> Any:
        result = self.request("POST", "/graphql", {"query": query, "variables": variables})
        if (
            not isinstance(result, dict)
            or result.get("errors")
            or not isinstance(result.get("data"), dict)
        ):
            raise AnnotationError("GitHub GraphQL request failed")
        return result["data"]

    def pages(self, path: str, params: dict[str, Any] | None = None) -> list[dict[str, Any]]:
        items: list[dict[str, Any]] = []
        for page in range(1, 1001):
            batch = self.request(
                "GET",
                path + "?" + urlencode({**(params or {}), "per_page": 100, "page": page}),
            )
            if not isinstance(batch, list):
                raise AnnotationError("GitHub paginated response must be an array")
            items.extend(batch)
            if len(batch) < 100:
                return items
        raise AnnotationError("GitHub pagination exceeds 1000 pages")


@dataclass
class CheckOptions:
    """Explicit shared check policy; transport creates a connection per request."""

    api: GitHub
    repo: str
    default_branch: str
    issue_override: int | None = None
    project: str | None = None
    project_number: int | None = None
    project_pr_numbers: set[int] = field(default_factory=set)
    include_development: bool = True
    fix: bool = False


def jira_key(pr: dict[str, Any]) -> str | None:
    text = " ".join((pr.get("headRefName") or "", pr.get("title") or "", pr.get("body") or ""))
    match = JIRA_KEY.search(text)
    return match.group(1) if match else None


def referenced_numbers(text: str, pattern: re.Pattern[str], excluded: int) -> set[int]:
    """Collect distinct references while excluding the PR's own number."""
    return {int(number) for number in pattern.findall(text)} - {excluded}


def issue_number(pr: dict[str, Any]) -> int | None:
    title_links = referenced_numbers(pr.get("title") or "", ISSUE_REF, pr["number"])
    if len(title_links) == 1:
        return next(iter(title_links))
    linked = {item["number"] for item in pr.get("closingIssuesReferences") or []}
    linked.update(referenced_numbers(pr.get("body") or "", CLOSING_REF, pr["number"]))
    if not linked:
        linked = title_links
    linked.discard(pr["number"])
    if len(linked) > 1:
        raise AnnotationError(f"multiple development issues: {sorted(linked)}")
    return next(iter(linked)) if linked else None


def search_jira_issue(pr: dict[str, Any], options: CheckOptions) -> int:
    """Resolve one exact Jira key without accepting partial or ambiguous searches."""
    key = jira_key(pr)
    if key is None:
        raise AnnotationError("no linked issue or Jira key in branch name")
    matches = options.api.request(
        "GET",
        "/search/issues?"
        + urlencode({"q": f"repo:{options.repo} is:issue {key}", "per_page": 100}),
    )
    if matches.get("incomplete_results") or matches["total_count"] > len(matches["items"]):
        raise AnnotationError("Jira issue search is incomplete; pass --issue NUMBER")
    matches = [
        item
        for item in matches["items"]
        if key in JIRA_KEY.findall(f"{item['title']} {item.get('body') or ''}")
    ]
    if len(matches) != 1:
        raise AnnotationError(
            f"Jira key {key} matched {len(matches)} GitHub issues; pass --issue NUMBER"
        )
    return matches[0]["number"]


def resolve_issue(pr: dict[str, Any], options: CheckOptions) -> dict[str, Any]:
    number = options.issue_override or issue_number(pr)
    if number is None:
        number = search_jira_issue(pr, options)
    result = options.api.request("GET", f"/repos/{options.repo}/issues/{number}")
    if "pull_request" in result:
        raise AnnotationError("development reference points to a pull request, not an issue")
    return {
        "id": result["node_id"],
        "number": result["number"],
        "title": result["title"],
        "body": result.get("body") or "",
        "milestone": result.get("milestone"),
        "labels": result.get("labels") or [],
        "assignees": result.get("assignees") or [],
        "projectItems": [],
    }


def names(items: list[dict[str, Any]] | None, field: str) -> set[str]:
    return {item[field] for item in items or []}


def closing_reference_page(data: dict[str, Any]) -> dict[str, Any]:
    """Require GitHub to return a closing-reference connection for the PR."""
    node = data.get("node")
    if not node or not node.get("closingIssuesReferences"):
        raise AnnotationError("GitHub did not return PR closing references")
    return node["closingIssuesReferences"]


def has_development_link(
    pr: dict[str, Any], issue_number_value: int, options: CheckOptions
) -> bool:
    if pr.get("baseRefName") == options.default_branch and issue_number_value in referenced_numbers(
        pr.get("body") or "", CLOSING_REF, pr["number"]
    ):
        return True
    cursor = None
    seen_cursors: set[str] = set()
    for _ in range(1000):
        data = options.api.graphql(
            "query($id:ID!,$after:String){ node(id:$id){ ... on PullRequest { "
            "closingIssuesReferences(first:100,after:$after){ nodes{number} pageInfo{hasNextPage endCursor} } } } }",
            {"id": pr["id"], "after": cursor},
        )
        result = closing_reference_page(data)
        if issue_number_value in {item["number"] for item in result["nodes"]}:
            return True
        if not result["pageInfo"]["hasNextPage"]:
            return False
        next_cursor = result["pageInfo"]["endCursor"]
        if not next_cursor or next_cursor in seen_cursors:
            raise AnnotationError("GitHub closing-reference pagination did not advance")
        seen_cursors.add(next_cursor)
        cursor = next_cursor
    raise AnnotationError("GitHub closing-reference pagination exceeds 1000 pages")


def milestone_changes(
    pr: dict[str, Any], issue: dict[str, Any], default_branch: str
) -> tuple[list[str], list[tuple[str, str]]]:
    if issue.get("number") is None:
        if pr.get("baseRefName") == default_branch and CLOSING_REF.findall(pr.get("body") or ""):
            return [
                "multiple issues referenced; milestone is ambiguous; closing references are present"
            ], []
        return ["no unambiguous issue; milestone and Development skipped"], []
    expected = issue.get("milestone")
    if expected is None:
        return ["issue has no milestone; milestone skipped"], []
    if (pr.get("milestone") or {}).get("number") != expected["number"]:
        return [], [("milestone", expected["title"])]
    return [], []


def changes(
    pr: dict[str, Any],
    issue: dict[str, Any],
    options: CheckOptions,
) -> tuple[list[str], list[tuple[str, str]]]:
    notes, fixes = milestone_changes(pr, issue, options.default_branch)
    issue_number_value = issue.get("number")
    for label in sorted(names(issue.get("labels"), "name") - names(pr.get("labels"), "name")):
        fixes.append(("label", label))
    current_projects = names(pr.get("projectItems"), "title")
    expected_projects = names(issue.get("projectItems"), "title")
    if options.project:
        expected_projects.add(options.project)
    for project_name in sorted(expected_projects - current_projects):
        fixes.append(("project", project_name))
    issue_assignees = names(issue.get("assignees"), "login")
    expected_assignees = issue_assignees or {pr["author"]["login"]}
    for assignee in sorted(expected_assignees - names(pr.get("assignees"), "login")):
        fixes.append(("assignee", assignee))
    if (
        issue_number_value is not None
        and options.include_development
        and not has_development_link(pr, issue_number_value, options)
    ):
        fixes.append(("development", str(issue_number_value)))
    return notes, fixes


def apply_fix(
    number: int,
    kind: str,
    value: str,
    pr: dict[str, Any],
    issue: dict[str, Any],
    options: CheckOptions,
) -> None:
    if kind == "development":
        options.api.graphql(
            "mutation($issue:ID!,$prs:[ID!]!){ addCloseIssueReferences(input:{issueId:$issue,pullRequestIds:$prs}){issue{id}} }",
            {"issue": issue["id"], "prs": [pr["id"]]},
        )
        return
    if kind == "milestone":
        options.api.request(
            "PATCH",
            f"/repos/{options.repo}/issues/{number}",
            {"milestone": issue["milestone"]["number"]},
        )
    elif kind == "label":
        options.api.request(
            "POST", f"/repos/{options.repo}/issues/{number}/labels", {"labels": [value]}
        )
    elif kind == "assignee":
        options.api.request(
            "POST",
            f"/repos/{options.repo}/issues/{number}/assignees",
            {"assignees": [value]},
        )
    elif kind == "project":
        if options.project_number is None:
            raise AnnotationError("adding an item requires --project NUMBER")
        owner = options.repo.split("/", 1)[0]
        options.api.request(
            "POST",
            f"/orgs/{owner}/projectsV2/{options.project_number}/items",
            {"type": "PullRequest", "id": pr["databaseId"]},
        )
    else:
        raise AnnotationError(f"unknown annotation kind: {kind}")


def load_pr(number: int, options: CheckOptions) -> dict[str, Any]:
    raw_pr = options.api.request("GET", f"/repos/{options.repo}/pulls/{number}")
    return {
        "id": raw_pr["node_id"],
        "databaseId": raw_pr["id"],
        "number": raw_pr["number"],
        "title": raw_pr["title"],
        "body": raw_pr.get("body") or "",
        "headRefName": raw_pr["head"]["ref"],
        "baseRefName": raw_pr["base"]["ref"],
        "author": {"login": raw_pr["user"]["login"]},
        "assignees": raw_pr.get("assignees") or [],
        "closingIssuesReferences": [],
        "milestone": raw_pr.get("milestone"),
        "labels": raw_pr.get("labels") or [],
        "projectItems": (
            [{"title": options.project}]
            if number in options.project_pr_numbers and options.project
            else []
        ),
        "url": raw_pr["html_url"],
    }


def report_changes(
    number: int,
    pr: dict[str, Any],
    issue: dict[str, Any],
    fixes: list[tuple[str, str]],
    options: CheckOptions,
) -> bool:
    """Report missing fields or apply them in order, stopping at the first failed write."""
    action = "fix" if options.fix else "missing"
    for kind, value in fixes:
        print(f"  {action}: {kind} {value}", flush=True)
        if options.fix:
            try:
                apply_fix(number, kind, value, pr, issue, options)
            except AnnotationError as error:
                print(f"  ERROR: {kind}: {error}", file=sys.stderr, flush=True)
                return False
    return True


def report_notes(notes: list[str]) -> None:
    """Report skipped annotation decisions before any attempted writes."""
    for note in notes:
        print(f"  note: {note}", flush=True)


def check_pr(number: int, options: CheckOptions) -> bool:
    pr = load_pr(number, options)
    try:
        issue = resolve_issue(pr, options)
        issue_label = f"issue #{issue['number']}"
    except AnnotationError as error:
        issue = {
            "id": "",
            "number": None,
            "title": "",
            "body": "",
            "milestone": None,
            "labels": [],
            "assignees": [],
            "projectItems": [],
        }
        issue_label = "no unambiguous issue"
        print(f"PR #{number}: note: {error}", flush=True)
    notes, fixes = changes(pr, issue, options)
    print(f"PR #{number} -> {issue_label} ({jira_key(pr) or 'no Jira key'})", flush=True)
    report_notes(notes)
    if options.fix and issue["number"] is None:
        return False
    if not report_changes(number, pr, issue, fixes, options):
        return False
    if not fixes and issue["number"] is not None:
        print("  OK", flush=True)
    return issue["number"] is not None and (not fixes or options.fix)


def list_pr_numbers(options: CheckOptions, state: str, limit: int | None) -> list[int]:
    api_state = state
    if state == "merged":
        api_state = "closed"
    pulls = options.api.pages(f"/repos/{options.repo}/pulls", {"state": api_state})
    if state in {"merged", "closed"}:
        pulls = [pr for pr in pulls if bool(pr.get("merged_at")) == (state == "merged")]
    numbers = [pr["number"] for pr in pulls]
    return numbers[:limit] if limit is not None else numbers


def validate_selection(parser: argparse.ArgumentParser, args: argparse.Namespace) -> None:
    """Require one selection mode and a single PR for an explicit issue override."""
    if args.all == bool(args.prs) or (args.issue and len(args.prs) != 1):
        parser.error("provide PR numbers or --all; --issue requires exactly one PR")


def validate_arguments(parser: argparse.ArgumentParser, args: argparse.Namespace) -> None:
    """Reject ambiguous selections and invalid execution bounds before API access."""
    validate_selection(parser, args)
    if args.limit is not None and args.limit < 1:
        parser.error("--limit must be positive")
    if not 1 <= args.workers <= 16:
        parser.error("--workers must be between 1 and 16")
    if args.issue is not None and args.issue < 1:
        parser.error("--issue must be positive")
    if any(number < 1 for number in args.prs):
        parser.error("PR numbers must be positive")


def parse_args(argv=None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("prs", nargs="*", type=int, metavar="PR", help="PR numbers")
    parser.add_argument(
        "--repo", type=repository, default="horocore/horo-engine", help="OWNER/REPO"
    )
    parser.add_argument("--project", help="also require this GitHub project number or title")
    parser.add_argument(
        "--issue",
        type=int,
        help="issue number for one PR if automatic lookup is ambiguous",
    )
    parser.add_argument("--all", action="store_true", help="check every PR, including merged PRs")
    parser.add_argument("--state", choices=("open", "closed", "merged", "all"), default="all")
    parser.add_argument(
        "--limit", type=int, help="optional maximum number of PRs to process with --all"
    )
    parser.add_argument("--workers", type=int, default=8, help="parallel PR checks (default: 8)")
    parser.add_argument("--fix", action="store_true", help="write missing/incorrect annotations")
    parser.add_argument(
        "--skip-development",
        action="store_true",
        help="skip Development links when GitHub GraphQL is unavailable",
    )
    args = parser.parse_args(argv)
    validate_arguments(parser, args)
    return args


def load_options(args: argparse.Namespace) -> CheckOptions:
    api = GitHub(github_token())
    default_branch = api.request("GET", f"/repos/{args.repo}")["default_branch"]
    options = CheckOptions(
        api,
        args.repo,
        default_branch,
        issue_override=args.issue,
        project=args.project,
        include_development=not args.skip_development,
        fix=args.fix,
    )
    if options.project and options.project.isdecimal():
        options.project_number = int(options.project)
        if options.project_number < 1:
            raise AnnotationError("--project number must be positive")
        owner = options.repo.split("/", 1)[0]
        path = f"/orgs/{owner}/projectsV2/{options.project_number}"
        options.project = api.request("GET", path)["title"]
        options.project_pr_numbers = {
            item["content"]["number"]
            for item in api.pages(path + "/items")
            if (item.get("content") or {}).get("node_id", "").startswith("PR_")
        }
    return options


def process_pr(number: int, options: CheckOptions) -> bool:
    try:
        return check_pr(number, options)
    except AnnotationError as error:
        print(f"PR #{number}: ERROR: {error}", file=sys.stderr)
        return False


def pr_main(argv=None) -> int:
    args = parse_args(argv)
    try:
        options = load_options(args)
        prs = args.prs
        if args.all:
            prs = list_pr_numbers(options, args.state, args.limit)
        success = True
        with ThreadPoolExecutor(max_workers=args.workers) as executor:
            futures = [executor.submit(process_pr, number, options) for number in prs]
            for future in as_completed(futures):
                success = future.result() and success
        return 0 if success else 1
    except (AnnotationError, json.JSONDecodeError) as error:
        print(f"ERROR: {error}", file=sys.stderr)
        return 1


# Evidence

EVIDENCE_WORKSPACE_EVIDENCE_ERROR = "Qualification evidence must remain inside the current workspace"


def evidence_workspace_path(value):
    """Reject traversal and resolved symlink escapes for both input and output evidence."""
    candidate = Path(value).resolve()
    try:
        candidate.relative_to(Path.cwd().resolve())
    except ValueError as error:
        raise argparse.ArgumentTypeError(EVIDENCE_WORKSPACE_EVIDENCE_ERROR) from error
    return candidate


def parse_evidence_arguments(description, *, argv=None, families=()):
    """Preserve the common discovery/JUnit CLI and require an explicit discovery output."""
    parser = argparse.ArgumentParser(description=description)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--discovery", type=evidence_workspace_path)
    mode.add_argument("--output-junit", type=evidence_workspace_path)
    parser.add_argument("--regex-output", type=evidence_workspace_path)
    if families:
        parser.add_argument("--family", choices=families, default=families[0])
    arguments = parser.parse_args(argv)
    if arguments.discovery is not None and arguments.regex_output is None:
        parser.error("--discovery requires --regex-output")
    return arguments


def write_case_regex(path, cases):
    """Recheck the actual sink, including direct callers and paths changed since argument parsing."""
    destination = Path(path).resolve()
    if not destination.is_relative_to(Path.cwd().resolve()):
        raise ValueError(EVIDENCE_WORKSPACE_EVIDENCE_ERROR)
    # CTest uses POSIX extended syntax, without Python noncapturing groups.
    pattern = "^(" + "|".join(re.escape(name) for name in sorted(cases)) + ")$"
    destination.write_text(pattern, encoding="utf-8")


# Headless XR contract qualification

# Pin the behaviors in the qualification matrix, while including newly discovered tests in each suite.
XR_INPUT_EVIDENCE = {
    "atomic action cutoff": "HoroXRActionBindingTests::An out-of-plan XR action cannot publish an earlier valid action in the same cutoff",
    "player isolation": "HoroXRActionBindingTests::Assigned XR actions remain with the exact host player and context through replacement",
    "cancelled binding": "HoroXRActionBindingTests::XR cancelled preparation releases exactly one registration after a real neutral commit",
    "binding conflicts": "HoroXRActionBindingTests::XR duplicate overrides and shared controls within one context are conflicts",
    "independent disconnect": "HoroXRActionBindingTests::XR loss withdraws only unavailable presses in a shared projection",
    "hand loss": "HoroXRRuntimeTests::Fake tracking focus loss cutoff errors and session loss revoke stale hand evidence",
    "haptic cancellation": "HoroEditorXrSetupModalTests::XR Setup queues and cancels only its exact session test",
    "gaze rejection": "HoroEditorXrSetupModalTests::XR Setup retains the consent scope on retry and follows current eye tracking after rejection",
    "hand confidence": "HoroXRCoreTests::Gesture policies cannot turn a fully lost hand into a candidate",
    "controller identity": "HoroXRActionBindingTests::XR projection refuses stale plan and session provenance before any Input candidate escapes",
    "partial tracking": "HoroXRSimulatorTests::Simulator replay preserves independent grip and aim loss on the same controller",
    "focus loss": "HoroXRSimulatorTests::Simulator preserves controller disconnects while input is unfocused",
    "fixed ticks": "HoroXRSimulatorTests::Fixed ticks receive only committed controller movement from a simulator replay",
    "replacement": "HoroXRSimulatorTests::Controller aim discovery replaces grip and action ownership once during capture and replay",
    "shutdown": "HoroXRSimulatorTests::Simulator replacement cannot report success after outgoing input requests shutdown",
    "unsupported output": "HoroXRRuntimeTests::Fake XR cannot promise cancellable haptics or replace a running script with a tracked interaction plan",
    "haptic receipts": "HoroEditorXrSetupModalTests::XR Setup distinguishes vibration admission failures and retains only accepted receipts",
    "gaze consent": "HoroEditorXrSetupModalTests::XR Setup offers separate gaze rendering consent and withdraws both uses together",
}


XR_FOUNDATION_EVIDENCE = {
    "session affinity": "HoroXRRuntimeTests::XR session rejects off-thread activation, event, admission and retirement",
    "frame ordering": "HoroXRRuntimeTests::XR frame gate rejects skipped and duplicate operations without advancing state",
    "loss retirement": "HoroXRRuntimeTests::XR loss and shutdown invalidate admission and retire exact resources once",
    "binding retirement": "HoroXRActionBindingTests::XR hot profile replacement unsupported profile and shutdown commit neutral boundaries",
    "public shutdown": "HoroXRFakeRuntimePublicHeaderConsumer",
    "loader lifetime": "HoroXRCoreTests::XR loader preflight revalidation fences replacement and shutdown",
    "owner identity": "HoroXRCoreTests::XR identities preserve exact owner generations and reject replacement",
    "pose spaces": "HoroXRCoreTests::XR poses reject replacement shutdown foreign spaces and stale origins",
    "unsupported views": "HoroXRApiTests::XR implementation admission rejects unsupported complete configurations without truncation",
    "profile matrix": "HoroXRRuntimeTests::XR required capability plans retain every unavailable state across both profiles",
    "partial initialization": "HoroXRRuntimeTests::XR activation rolls each failed candidate back in reverse order",
    "cancellation": "HoroXRRuntimeTests::XR cancellation rolls back only the interrupted preparation and never publishes it",
    "frame boundaries": "HoroXRRuntimeTests::XR frame admission rejects invalid unsupported stale and over-capacity inputs",
    "late completion": "HoroXRRuntimeTests::XR loss between image releases fences late completion until quiescent recovery",
    "restart": "HoroXRRuntimeTests::XR native Ready restarts the same retained owner across two complete cycles",
    "shutdown reentry": "HoroXRRuntimeTests::XR resource callbacks cannot replace or resurrect the publishing lifecycle",
    "controller identity": XR_INPUT_EVIDENCE["controller identity"],
}


XR_MIXED_REALITY_EVIDENCE = {
    "plane scope": "HoroXRCoreTests::XR plane snapshot enforces cadence age and exact World scope",
    "plane revocation": "HoroXRCoreTests::XR plane publication rejects entire invalid batches and revoked grants",
    "hit bounds": "HoroXRCoreTests::XR environment queries preserve finite plane bounds and deterministic source provenance",
    "anchor localization": "HoroXRRuntimeTests::XR spatial anchor publication exposes only fresh current localization",
    "anchor capacity": "HoroXRRuntimeTests::XR spatial anchors reject unsupported, malformed, full and stale operations atomically",
    "anchor replacement": "HoroXRRuntimeTests::XR spatial anchor replacement and revocation reject delayed scope and observation work",
    "anchor shutdown": "HoroXRRuntimeTests::XR canonical focus, idle, runtime replacement and shutdown fence live anchors",
    "light conversion": "HoroXRApiTests::XR light projection converts explicit working RGB and smooths only fresh retained channels",
    "light revocation": "HoroXRApiTests::XR light projection withdraws stale observations and fences replaced grants",
    "passthrough refusal": "HoroXRRuntimeTests::XR malformed, excessive and post-one requests publish no plan",
    "anchor persistence": "HoroXRAnchorPersistenceTests::XR durable anchor records restore through canonical Save with only an opaque protected lookup",
    "persistence revocation": "HoroXRAnchorPersistenceTests::XR anchor restore fails closed for absent providers, revocation and shutdown",
    "provider replacement": "HoroXRAnchorPersistenceTests::XR anchor persistence cannot follow a provider slot replaced during lookup",
}


XR_RENDERING_EVIDENCE = {
    "frame transaction": "HoroXRRuntimeTests::XR frame contract completes a bounded predicted rendering transaction",
    "unsupported projection": "HoroXRRuntimeTests::XR negotiation rejects each missing required projection feature with exact evidence",
    "quad admission": "HoroXRRuntimeTests::XR foveated inset projection admits exactly four views without stereo fallback",
    "quad routing": "HoroXRApiTests::Quad extraction keeps all projections and requires exact layer routing for instancing",
    "quad order": "HoroXRApiTests::Quad views require one peripheral and one inset per eye in runtime order",
    "image roles": "HoroXRApiTests::XR external targets preserve typed format usage extent and color depth roles",
    "image reuse": "HoroXRApiTests::XR view plans rebind an image only after release and reacquisition",
    "image loss": "HoroXRRuntimeTests::XR loss between image releases fences late completion until quiescent recovery",
    "release debt": "HoroXRRuntimeTests::XR frame image and submission failures retain release obligations",
    "empty frame": "HoroXRRuntimeTests::XR should-render false still begins and ends with zero layers and no image work",
    "recovery": "HoroXRRuntimeTests::Fake XR recovers from an end failure after view loss already aborted rendering",
    "reprojection fallback": "HoroXRRuntimeTests::XR project space-warp requests resolve to ordinary projection without provider evidence",
}


def require_xr_labels(name, labels):
    """Match complete labels in CTest discovery and any label metadata recorded during execution."""
    if not isinstance(labels, list) or "headless" not in labels or "xr" not in labels:
        raise ValueError(f"Missing headless XR labels: {name}")


def require_headless_xr(name, properties):
    """Reject disabled tests and registrations outside the headless XR labels."""
    if not isinstance(properties, list) or not all(isinstance(prop, dict) for prop in properties):
        raise ValueError(f"Missing XR test properties: {name}")
    if any(prop.get("name") == "DISABLED" and prop.get("value") for prop in properties):
        raise ValueError(f"Disabled XR test: {name}")
    if any(prop.get("name") in ("WILL_FAIL", "PASS_REGULAR_EXPRESSION") and prop.get("value") for prop in properties):
        raise ValueError(f"XR test overrides process exit status: {name}")
    labels = next((prop.get("value") for prop in properties if prop.get("name") == "LABELS"), None)
    require_xr_labels(name, labels)


def xr_registration(test, suites, standalone):
    """Accept Catch cases from selected suites and only explicitly required standalone tests."""
    name = test.get("name") if isinstance(test, dict) else None
    if not isinstance(name, str):
        raise ValueError("Missing XR registration name")
    suite, _, case = name.partition("::")
    if name not in standalone and (suite not in suites or not case):
        raise ValueError(f"Unexpected XR registration: {name}")
    require_headless_xr(name, test.get("properties"))
    command = test.get("command")
    if not isinstance(command, list) or not command or not isinstance(command[0], str) or not command[0]:
        raise ValueError(f"Missing XR test command: {name}")
    executable = command[0].replace("\\", "/").rsplit("/", 1)[-1]
    if executable not in (suite, suite + ".exe"):
        raise ValueError(f"Wrong XR test executable: {name}")
    # Mirror CatchAddTests.cmake. A bare comma is a filter union, not one literal test name.
    for delimiter in "\\,[];":
        case = case.replace(delimiter, "\\" + delimiter)
    expected_args = [] if name in standalone else [case]
    if command[1:] != expected_args:
        raise ValueError(f"Unexpected XR test arguments: {name}")
    return name


def xr_discovery(document, evidence):
    """Require each matrix scenario, including when another case from the same suite still exists."""
    suites = {name.partition("::")[0] for name in evidence.values() if "::" in name}
    standalone = {name for name in evidence.values() if "::" not in name}
    tests = document.get("tests") if isinstance(document, dict) else None
    if not isinstance(tests, list):
        raise ValueError("Expected CTest JSON discovery for XR")
    names = set()
    for test in tests:
        name = xr_registration(test, suites, standalone)
        if name in names:
            raise ValueError(f"Duplicate XR registration: {name}")
        names.add(name)
    missing = [area for area, name in evidence.items() if name not in names]
    if missing:
        raise ValueError(f"Missing XR coverage: {', '.join(missing)}")
    return names


def xr_execution(report, expected):
    """Match actual CTest results to discovery, including unpinned cases added to the selected suites."""
    from defusedxml import ElementTree
    from defusedxml.common import DefusedXmlException

    try:
        suite = ElementTree.parse(report, forbid_dtd=True).getroot()
    except (ElementTree.ParseError, DefusedXmlException) as error:
        raise ValueError("Invalid XR JUnit report") from error
    if suite.tag != "testsuite" or suite.get("tests") != str(len(expected)) or suite.find(".//testsuite") is not None:
        raise ValueError("XR suite size differs from discovery")
    for field in ("failures", "errors", "disabled", "skipped"):
        if suite.get(field, "0") != "0":
            raise ValueError(f"XR suite has nonzero {field}")
    results = list(suite.iter("testcase"))
    if len(results) != len(expected) or {case.get("name") for case in results} != expected:
        raise ValueError("XR execution differs from discovery")
    for case in results:
        # Older CTest output omits label properties. When present they must agree with discovery.
        for prop in case.findall("./properties/property[@name='cmake_labels']"):
            require_xr_labels(case.get("name"), prop.get("value", "").split(";"))
        if case.get("status") != "run" or any(case.find(tag) is not None for tag in ("failure", "error", "skipped")):
            raise ValueError(f"XR test did not pass: {case.get('name')}")


def xr_headless_main(matrix, evidence, argv=None):
    """Verify local headless coverage without making a native device qualification claim."""
    parser = argparse.ArgumentParser(description=f"Verify headless XR {matrix} evidence from CTest discovery and JUnit.")
    parser.add_argument("--discovery", required=True, type=evidence_workspace_path)
    parser.add_argument("--output-junit", required=True, type=evidence_workspace_path)
    args = parser.parse_args(argv)
    expected = xr_discovery(json.loads(args.discovery.read_text(encoding="utf-8-sig")), evidence)
    xr_execution(args.output_junit, expected)
    print(f"XR {matrix}: {len(expected)} headless cases passed. Physical device evidence not evaluated.")


# Scene

#!/usr/bin/env python3


# Resolve the trusted sibling identically for direct CLI and file-spec loading.


SCENE_WORKSPACE_EVIDENCE_ERROR = EVIDENCE_WORKSPACE_EVIDENCE_ERROR

SCENE_PREFIX = "HoroSceneRuntimeConversionTests::"
SCENE_CASES = frozenset(SCENE_PREFIX + name for name in (
    "Expansion allocation failure never evicts the prior exact immutable candidate",
    "Scene encoding admission reports each allocation failure without accepting invalid authored bytes",
    "Canonical serialization survives every production allocation failure",
    "Canonical moves retire every wire alternative without allocation - OrderedWireValue",
    "Canonical moves retire every wire alternative without allocation - SortedWireValue",
    "Resolver admission computes actual immutable evidence transactionally under every allocation failure",
    "Recursive canonical copies preserve source and destination at every allocation failure - OrderedWireValue",
    "Recursive canonical copies preserve source and destination at every allocation failure - SortedWireValue",
    "Cache pressure after validated worker completion does not discard complete Scene output",
    "Cancellation during completion memoization cannot publish a validated definition",
)) | frozenset({
    "HoroEditorPrefabDocumentSessionTests::Source layer preparation preserves source revision and history at each injected allocation failure",
    "HoroFoundationJsonTests::Canonical writer cross-policy conversion unwinds every nested allocation safely",
    "HoroFoundationJsonTests::Canonical DOM bridge preserves exact values and unwinds every conversion allocation safely",
    "HoroFoundationJsonTests::Owned JSON move replacement and nested retirement allocate nothing even with the next allocation armed",
    "HoroFoundationJsonTests::Owned JSON reader unwinds every partial valid construction and malformed validation allocation",
    "HoroFoundationJsonTests::Owned parsed JSON retirement allocates nothing with the next allocation armed",
    "HoroPrefabPersistenceTests::Dynamic prefab public codec preserves input at every actual decode allocation failure",
    "HoroPrefabPersistenceTests::Canonical typed override parser safely retires successful and malformed DOMs under every allocation fault",
    "HoroPrefabPersistenceTests::Every actual dynamic prefab adapter preparation allocation fails without changing installed live state",
    "HoroPrefabPersistenceTests::Every actual private Scene prefab reconstruction allocation preserves the last published world",
    "HoroGameplayRuntimeTests::Actual allocation failure during post-publication cleanup cannot roll back committed Scene",
    "HoroSceneRuntimeConversionTests::Scene prefab capture allocation failure and cancellation preserve canonical expansion",
})
NAVIGATION_PREFIX = "HoroNavigationProjectSettingsTests::"
NAVIGATION_PHASES = {
    NAVIGATION_PREFIX + "Every navigation commit allocation failure precedes all owner publication": "commit",
    NAVIGATION_PREFIX + "Every navigation grouped replay allocation failure preserves all owner histories": "replay",
    NAVIGATION_PREFIX + "Scene decoding releases completed DOM without allocating during retirement": "scene",
}
NAVIGATION_CASES = frozenset(NAVIGATION_PHASES)


COLLISION_PHASES = {
    "HoroProjectCollisionSettingsTests::Native registry inventory recovers after every one-shot allocation failure": "inventory",
    "HoroProjectCollisionSettingsTests::Collision path admission propagates every allocation failure before owner publication": "paths",
    "HoroProjectCollisionSettingsTests::Collision history publication exhaustively rolls back every one-shot allocation failure": "commit",
    "HoroProjectCollisionSettingsTests::Canonical Scene decoder unwinds every single allocation failure without terminating completed DOM cleanup": "scene",
}
SIDECAR_CASE = ("HoroProjectCollisionSettingsTests::Canonical sidecar decoding unwinds every allocation "
                "across valid invalid and deep compound DOMs")
SIDECAR_PHASES = ("valid", "duplicate", "malformed", "deep")
COLLISION_CASES = frozenset((*COLLISION_PHASES, SIDECAR_CASE))


def scene_verify_discovery(document, cases=SCENE_CASES):
    """Require every exact case and refuse a disabled replacement for executable evidence."""
    tests = document.get("tests", [])
    families = {name.split(" - ", 1)[0] for name in cases}
    selected = [test for test in tests if any(
        test.get("name") == family or test.get("name", "").startswith(family + " - ")
        for family in families
    )]
    names = [test["name"] for test in selected]
    if len(names) != len(cases) or set(names) != cases:
        raise ValueError(f"Scene allocation discovery differs: missing={sorted(cases - set(names))}")
    for test in selected:
        if any(prop.get("name") == "DISABLED" and prop.get("value") for prop in test.get("properties", [])):
            raise ValueError(f"Scene allocation test is disabled: {test['name']}")

def scene_verify_junit(path, cases=SCENE_CASES):
    """Count actual cases rather than assertions and reject every skipped or failed execution."""
    from defusedxml import ElementTree
    from defusedxml.common import DefusedXmlException
    path = Path(path).resolve()
    if not path.is_relative_to(Path.cwd().resolve()):
        raise ValueError(SCENE_WORKSPACE_EVIDENCE_ERROR)
    root = ElementTree.parse(path).getroot()
    executed = list(root.iter("testcase"))
    names = [case.get("name") for case in executed]
    if len(executed) != len(cases) or set(names) != cases:
        raise ValueError(f"Scene allocation execution differs: expected {len(cases)}, got {len(executed)}")
    for case in executed:
        failed = any(case.find(tag) is not None for tag in ("failure", "error", "skipped"))
        if failed or case.get("status") in ("notrun", "disabled"):
            raise ValueError(f"Scene allocation test did not pass: {case.get('name')}")
    if cases == NAVIGATION_CASES:
        verify_navigation_positions(executed)
    for suite in root.iter("testsuite"):
        for field in ("failures", "errors", "skipped", "disabled"):
            if int(suite.get(field, "0")):
                raise ValueError(f"Scene allocation suite has nonzero {field}")


def verify_navigation_positions(executed):
    """Require completed evidence for every measured allocation, without a platform-specific upper bound."""
    for case in executed:
        if case.get("status") != "run":
            raise ValueError(f"Navigation allocation case did not execute: {case.get('name')}")
        phase = NAVIGATION_PHASES[case.get("name")]
        pattern = rf"\[navigation-allocation\] {phase} measured=(\d+) completed=(\d+)"
        markers = re.findall(pattern, "".join(case.itertext()))
        if len(markers) != 1 or int(markers[0][0]) == 0 or markers[0][0] != markers[0][1]:
            raise ValueError(f"Navigation fault positions incomplete: {phase}")


def scene_write_regex(path, cases=SCENE_CASES):
    """Write only resolved workspace evidence, including for direct non-CLI callers."""
    write_case_regex(path, cases)


def verify_collision_positions(path):
    """Require proof of every measured failure position, including probes above Debug-sized budgets."""
    from defusedxml import ElementTree
    from defusedxml.common import DefusedXmlException
    scene_verify_junit(path, COLLISION_CASES)
    for case in ElementTree.parse(path).getroot().iter("testcase"):
        sidecar = case.get("name") == SIDECAR_CASE
        phases = SIDECAR_PHASES if sidecar else (COLLISION_PHASES[case.get("name")],)
        prefix = "collision-sidecar-allocation" if sidecar else "collision-allocation"
        output = "".join(case.itertext())
        for phase in phases:
            positions = re.findall(r"\[" + prefix + r"\] " + phase + r" measured=(\d+) completed=(\d+)", output)
            if case.get("status") != "run" or len(positions) != 1:
                raise ValueError("Collision allocation execution has no unique complete position proof")
            measured, completed = map(int, positions[0])
            if measured == 0 or completed != measured:
                raise ValueError("Collision allocation sweep did not execute every measured position")


def scene_main(argv=None):
    """Validate discovery before execution, or validate the resulting exact Release JUnit."""
    args = parse_evidence_arguments(__doc__, argv=argv, families=("scene", "navigation", "collision"))
    cases = {"scene": SCENE_CASES, "navigation": NAVIGATION_CASES, "collision": COLLISION_CASES}[args.family]
    if args.discovery:
        scene_verify_discovery(json.loads(args.discovery.read_text(encoding="utf-8-sig")), cases)
        scene_write_regex(args.regex_output, cases)
    else:
        if args.family == "collision":
            verify_collision_positions(args.output_junit)
        else:
            scene_verify_junit(args.output_junit, cases)
        print(f"{args.family} allocation qualification: {len(cases)} cases passed; zero failures, errors or skips.")


# Character

#!/usr/bin/env python3


# Resolve the trusted sibling identically for direct CLI and file-spec loading.


CHARACTER_WORKSPACE_EVIDENCE_ERROR = EVIDENCE_WORKSPACE_EVIDENCE_ERROR
CHARACTER_PREFIX = "HoroPhysicsTests::"
CHARACTER_CASES = frozenset({CHARACTER_PREFIX + "Character preparation allocation failures roll back every retained storage stage"})


def character_verify_discovery(document):
    """Require every exact case and refuse a disabled replacement for executable evidence."""
    tests = document.get("tests", [])
    families = {name.split(" - ", 1)[0] for name in CHARACTER_CASES}
    selected = [test for test in tests if any(
        test.get("name") == family or test.get("name", "").startswith(family + " - ")
        for family in families
    )]
    names = [test["name"] for test in selected]
    if len(names) != len(CHARACTER_CASES) or set(names) != CHARACTER_CASES:
        raise ValueError(f"Character allocation discovery differs: missing={sorted(CHARACTER_CASES - set(names))}")
    for test in selected:
        if any(prop.get("name") == "DISABLED" and prop.get("value") for prop in test.get("properties", [])):
            raise ValueError(f"Character allocation test is disabled: {test['name']}")


def character_verify_junit(path):
    """Count actual cases rather than assertions and reject every skipped or failed execution."""
    from defusedxml import ElementTree as element_tree
    from defusedxml.common import DefusedXmlException
    path = Path(path).resolve()
    if not path.is_relative_to(Path.cwd().resolve()):
        raise ValueError(CHARACTER_WORKSPACE_EVIDENCE_ERROR)
    root = element_tree.parse(path).getroot()
    cases = list(root.iter("testcase"))
    names = [case.get("name") for case in cases]
    if len(cases) != len(CHARACTER_CASES) or set(names) != CHARACTER_CASES:
        raise ValueError(f"Character allocation execution differs: expected {len(CHARACTER_CASES)}, got {len(cases)}")
    for case in cases:
        failed = any(case.find(tag) is not None for tag in ("failure", "error", "skipped"))
        if failed or case.get("status") in ("notrun", "disabled"):
            raise ValueError(f"Character allocation test did not pass: {case.get('name')}")
    for suite in root.iter("testsuite"):
        for field in ("failures", "errors", "skipped", "disabled"):
            if int(suite.get(field, "0")):
                raise ValueError(f"Character allocation suite has nonzero {field}")


def character_write_regex(path):
    """Write only resolved workspace evidence, including for direct non-CLI callers."""
    write_case_regex(path, CHARACTER_CASES)


def character_main(argv=None):
    """Validate discovery before execution, or validate the resulting exact Release JUnit."""
    args = parse_evidence_arguments(__doc__, argv=argv)
    if args.discovery:
        character_verify_discovery(json.loads(args.discovery.read_text(encoding="utf-8-sig")))
        character_write_regex(args.regex_output)
    else:
        character_verify_junit(args.output_junit)
        print(f"Character allocation qualification: {len(CHARACTER_CASES)} cases passed; zero failures, errors or skips.")


# Extension

#!/usr/bin/env python3


# Resolve the trusted sibling identically for direct CLI and file-spec loading.


EXTENSION_PREFIX = "HoroExtensionManagerAllocationTests::"
WORKSPACE_CASE = "HoroWorkspaceLayoutPersistenceTests::Split parsing releases every owned allocation when any allocation fails"
EXTENSION_CASES = {
    WORKSPACE_CASE:
        ("workspace-allocation", 1),
    EXTENSION_PREFIX + "Every recovery admission allocation failure precedes native callbacks and preserves independent status":
        ("recovery-admission-allocation", 1),
    EXTENSION_PREFIX + "Completed manifest DOM retirement preserves every allocation failure on valid and rejected schemas":
        ("manifest-allocation", 3),
}


def extension_verify_discovery(document):
    """Require all exact enabled executable cases before CTest filtering."""
    selected = [test for test in document.get("tests", [])
                if test.get("name", "").startswith(EXTENSION_PREFIX) or test.get("name") == WORKSPACE_CASE]
    if len(selected) != len(EXTENSION_CASES) or {test["name"] for test in selected} != set(EXTENSION_CASES):
        raise ValueError("Extension allocation discovery must contain all exact cases")
    for test in selected:
        if any(prop.get("name") == "DISABLED" and prop.get("value") for prop in test.get("properties", [])):
            raise ValueError(f"Extension allocation case is disabled: {test['name']}")


def verify_case(case):
    """Validate one actual successful case and every required nonzero completed sweep."""
    if any(case.find(tag) is not None for tag in ("failure", "error", "skipped")) or case.get("status") in ("notrun", "disabled"):
        raise ValueError(f"Extension allocation case did not pass: {case.get('name')}")
    marker, expected = EXTENSION_CASES[case.get("name")]
    output = "".join(case.itertext())
    if marker == "workspace-allocation":
        measured = re.findall(r"\[workspace-allocation\] measured=(\d+)", output)
        completed = re.findall(r"\[workspace-allocation\] completed=(\d+)", output)
        if len(measured) != expected or len(completed) != expected:
            raise ValueError("Workspace allocation full-sweep evidence is missing or duplicated")
        counts = list(zip(measured, completed))
    else:
        counts = re.findall(r"\[" + re.escape(marker) + r"\] measured=(\d+) completed=(\d+)", output)
    if len(counts) != expected or any(int(measured) == 0 or measured != completed for measured, completed in counts):
        raise ValueError(f"Extension allocation full-sweep evidence differs: {case.get('name')}")


def extension_verify_junit(path):
    """Reject absent execution, failed/skipped cases, or incomplete/nonmeasured sweeps."""
    from defusedxml import ElementTree as element_tree
    from defusedxml.common import DefusedXmlException
    root = element_tree.parse(path).getroot()
    cases = list(root.iter("testcase"))
    if len(cases) != len(EXTENSION_CASES) or {case.get("name") for case in cases} != set(EXTENSION_CASES):
        raise ValueError("Extension allocation execution must contain all exact cases")
    for case in cases:
        verify_case(case)
    for suite in root.iter("testsuite"):
        if any(int(suite.get(field, "0")) for field in ("failures", "errors", "skipped", "disabled")):
            raise ValueError("Extension allocation suite contains failures, errors or skips")


def extension_main(argv=None):
    """Verify discovery before execution, or validate the exact Release JUnit afterward."""
    args = parse_evidence_arguments(__doc__, argv=argv)
    if args.discovery:
        extension_verify_discovery(json.loads(args.discovery.read_text(encoding="utf-8-sig")))
        write_case_regex(args.regex_output, EXTENSION_CASES)
    else:
        extension_verify_junit(args.output_junit)
        print("Extension allocation qualification: three cases and all five nonzero measured sweeps completed; zero failures, errors or skips.")


# Save

SAVE_CASES = {
    "Lifecycle allocation failure after visibility preserves publication knowledge": "lifecycle",
    "Retention allocation failure after selection preserves publication and binding ownership": "retention",
}
SAVE_PREFIX = "HoroRuntimeSaveSlotLifecycleTests::"


def verify_report(path: Path) -> None:
    """Reject missing, skipped, failed or incompletely exercised allocation cases."""
    import defusedxml.ElementTree as etree
    report = path.resolve()
    if not report.is_relative_to(Path.cwd().resolve()):
        raise ValueError("Qualification report must be inside the current workspace")
    data = report.read_bytes()
    root = etree.fromstring(data, forbid_dtd=True)
    if root.tag != "testsuite" or any(root.get(key) != value for key, value in
                                     (("tests", "2"), ("failures", "0"), ("skipped", "0"))):
        raise ValueError("Qualification suite must report two tests with zero failures and skips")
    if root.get("errors", "0") != "0" or root.get("disabled", "0") != "0":
        raise ValueError("Qualification suite contains errors or disabled cases")
    cases = list(root.iter("testcase"))
    expected = {SAVE_PREFIX + name for name in SAVE_CASES}
    if len(cases) != 2 or {case.get("name") for case in cases} != expected:
        raise ValueError("Qualification requires exactly the two named Save allocation cases")
    for case in cases:
        if case.get("status") != "run" or any(case.find(tag) is not None for tag in ("skipped", "failure", "error")):
            raise ValueError(f"Qualification case did not pass: {case.get('name')}")
        phase = SAVE_CASES[case.get("name", "").removeprefix(SAVE_PREFIX)]
        output = "".join(case.itertext())
        require_variants(output, phase)


def require_variants(output: str, phase: str) -> None:
    """Require both generator paths through recovery and completed fixture cleanup."""
    markers = []
    for variant in ("success", "failure"):
        markers.extend((f"{phase}-sync-{variant}", f"{phase}-failure-reset",
                        f"{phase}-reopen-returned", f"{phase}-reconcile-returned",
                        f"{phase}-fixture-cleanup-next", "fixture-scope-exited"))
    cursor = 0
    for marker in markers:
        literal = f"[save-allocation] {marker}"
        position = output.find(literal, cursor)
        if position < 0:
            raise ValueError(f"Incomplete {phase} variant evidence: {marker}")
        cursor = position + len(literal)


def save_workspace_path(value: str) -> Path:
    """Keep CLI report reads inside the caller's explicit workspace, including symlink resolution."""
    root = Path.cwd().resolve()
    candidate = Path(value).resolve()
    try:
        candidate.relative_to(root)
    except ValueError as error:
        raise argparse.ArgumentTypeError("Qualification report must be inside the current workspace") from error
    return candidate


def save_main(argv=None) -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("report", type=save_workspace_path)
    args = parser.parse_args(argv)
    verify_report(args.report)
    print("Save allocation qualification: 2 passed cases, both variants completed, zero skips")


# Dev

#!/usr/bin/env python3


REPOSITORY_ROOT = Path(__file__).resolve().parents[1]
DEFAULT_ENV_FILE_NAME = ".env.local"
DEFAULT_ENV_FILE = REPOSITORY_ROOT / DEFAULT_ENV_FILE_NAME
DEFAULT_BUILD_DIRECTORY = REPOSITORY_ROOT / "build" / "dev-editor"
DEFAULT_CI_BUILD_DIRECTORY = REPOSITORY_ROOT / "build" / "ci"
_ENVIRONMENT_KEY = re.compile(r"^[A-Za-z_]\w*$", re.ASCII)

# Diagnostic Item String Constants (Sonar S1192)
_TOOLCHAIN_COMPILER_NAME = "C++ Compiler"
_TOOLCHAIN_CMAKE_NAME = "CMake"
_TOOLCHAIN_NINJA_NAME = "Ninja Generator"
_TOOLCHAIN_CLANG_FORMAT_NAME = "clang-format"
_TOOLCHAIN_CCACHE_NAME = "ccache"
_PYTHON_PYTEST_NAME = "pytest Module"
_GRAPHICS_DISPLAY_NAME = "Interactive Display"
_SONAR_TOKEN_ENV_KEY = "HORO_SONAR_TOKEN"
_SONAR_DEFAULT_COMPILE_COMMANDS = "build/ci/compile_commands.json"

_CPP_EXTENSIONS = {".h", ".hpp", ".cpp", ".c", ".cc", ".cxx", ".mm", ".m"}
_EXCLUDED_PATH_PARTS = {"vendor", "build", "deprecated", ".horo", ".venv"}


class ConfigurationError(ValueError):
    """Raised when the local developer configuration is invalid."""


class CheckStatus(Enum):
    """Status level for an environment check item."""

    OK = "OK"
    WARN = "WARN"
    ERROR = "ERROR"
    INFO = "INFO"


@dataclass
class DoctorItem:
    """Single diagnostic report entry."""

    category: str
    name: str
    status: CheckStatus
    message: str
    details: str | None = None


@dataclass
class DoctorReport:
    """Aggregated doctor diagnostic report."""

    items: list[DoctorItem] = field(default_factory=list)

    def add(
        self,
        category: str,
        name: str,
        status: CheckStatus,
        message: str,
        details: str | None = None,
    ) -> None:
        """Append an item to the report."""
        self.items.append(DoctorItem(category, name, status, message, details))

    @property
    def has_errors(self) -> bool:
        """Return true if any critical check failed."""
        return any(item.status == CheckStatus.ERROR for item in self.items)

    @property
    def has_warnings(self) -> bool:
        """Return true if any warning check occurred."""
        return any(item.status == CheckStatus.WARN for item in self.items)

    def to_dict(self) -> dict[str, object]:
        """Serialize report to a plain dictionary for JSON export."""
        return {
            "has_errors": self.has_errors,
            "has_warnings": self.has_warnings,
            "checks": [
                {
                    "category": item.category,
                    "name": item.name,
                    "status": item.status.value,
                    "message": item.message,
                    "details": item.details,
                }
                for item in self.items
            ],
        }

    def _render_summary(self, use_color: bool) -> str:
        """Format the summary line based on error and warning state."""
        if self.has_errors:
            return (
                "\033[31mStatus: Critical issues found. Please address the errors above.\033[0m"
                if use_color
                else "Status: Critical issues found. Please address the errors above."
            )
        if self.has_warnings:
            return (
                "\033[33mStatus: Ready with warnings.\033[0m"
                if use_color
                else "Status: Ready with warnings."
            )
        return (
            "\033[32mStatus: All development environment checks passed!\033[0m"
            if use_color
            else "Status: All development environment checks passed!"
        )

    def render(self, use_color: bool = True) -> str:
        """Format the report into a clean, human-readable terminal string."""
        encoding = getattr(sys.stdout, "encoding", "") or ""
        supports_unicode = "utf" in encoding.lower()

        ok_sym = "[✓]" if supports_unicode else "[OK]"
        warn_sym = "[!]"
        err_sym = "[✗]" if supports_unicode else "[FAIL]"
        info_sym = "[i]"

        symbols = {
            CheckStatus.OK: (f"\033[32m{ok_sym}\033[0m" if use_color else ok_sym),
            CheckStatus.WARN: (f"\033[33m{warn_sym}\033[0m" if use_color else warn_sym),
            CheckStatus.ERROR: (f"\033[31m{err_sym}\033[0m" if use_color else err_sym),
            CheckStatus.INFO: (f"\033[36m{info_sym}\033[0m" if use_color else info_sym),
        }

        lines: list[str] = ["Horo Developer Doctor Report", "============================", ""]
        current_category: str | None = None

        for item in self.items:
            if item.category != current_category:
                current_category = item.category
                lines.append(f"== {current_category} ==")

            sym = symbols.get(item.status, "[?]")
            line = f" {sym} {item.name}: {item.message}"
            if item.details:
                line += f" ({item.details})"
            lines.append(line)

        lines.append("")
        lines.append(self._render_summary(use_color))
        return "\n".join(lines)


def _parse_dotenv_line(path: Path, line_number: int, line: str) -> tuple[str, str] | None:
    """Parse one single line from a dotenv file."""
    if not line or line.startswith("#"):
        return None
    if line.startswith("export ") or "=" not in line:
        raise ConfigurationError(f"{path}:{line_number}: expected KEY=value")
    key, raw_value = line.split("=", 1)
    if not _ENVIRONMENT_KEY.fullmatch(key):
        raise ConfigurationError(f"{path}:{line_number}: invalid environment key {key!r}")
    value = raw_value.strip()
    if "$(" in value or "${" in value or "`" in value:
        raise ConfigurationError(f"{path}:{line_number}: environment expansion and commands are not supported")
    if value.startswith(("\"", "'")):
        if len(value) < 2 or value[-1] != value[0]:
            raise ConfigurationError(f"{path}:{line_number}: unterminated quoted value")
        return key, value[1:-1]
    if any(character.isspace() for character in value):
        raise ConfigurationError(f"{path}:{line_number}: values containing whitespace must be quoted")
    return key, value


def parse_dotenv(path: Path) -> dict[str, str]:
    """Parse the intentionally small, non-executable developer dotenv grammar."""
    if not path.exists():
        return {}

    values: dict[str, str] = {}
    for line_number, raw_line in enumerate(path.read_text(encoding="utf-8").splitlines(), start=1):
        parsed = _parse_dotenv_line(path, line_number, raw_line.strip())
        if parsed is not None:
            key, value = parsed
            if key in values:
                raise ConfigurationError(f"{path}:{line_number}: duplicate environment key {key!r}")
            values[key] = value
    return values


def _compiler_cache_arguments(
    compiler_launcher: str | None,
    msvc_debug_information_format: str | None,
) -> list[str]:
    """Configure both language launchers and cache-compatible MSVC debug output."""
    arguments = []
    if compiler_launcher:
        arguments.extend([
            f"-DCMAKE_C_COMPILER_LAUNCHER={compiler_launcher}",
            f"-DCMAKE_CXX_COMPILER_LAUNCHER={compiler_launcher}",
        ])
    if msvc_debug_information_format:
        arguments.append(f"-DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT={msvc_debug_information_format}")
    return arguments


def configure_command(
    build_directory: Path = DEFAULT_BUILD_DIRECTORY,
    build_type: str = "Debug",
    testing: bool = False,
    editor_gui: bool = True,
    render_opengl: bool = True,
    render_metal: bool | None = None,
    telemetry: bool = True,
    imgui_ui_tests: bool = False,
    compiler_launcher: str | None = None,
    msvc_debug_information_format: str | None = None,
    extra_cmake_args: Sequence[str] | None = None,
    isolated_profile: str | None = None,
) -> list[str]:
    """Build the typed, parameterizable CMake configure command."""
    if render_metal is None:
        render_metal = sys.platform == "darwin" and editor_gui

    command = [
        "cmake",
        "-S",
        str(REPOSITORY_ROOT),
        "-B",
        str(build_directory),
        "-G",
        "Ninja",
        f"-DCMAKE_BUILD_TYPE={build_type}",
    ]
    testing_option = f"-DBUILD_TESTING={'ON' if testing else 'OFF'}"
    if isolated_profile is None:
        command.extend([
            f"-DHORO_BUILD_EDITOR_GUI={'ON' if editor_gui else 'OFF'}",
            f"-DHORO_BUILD_RENDER_OPENGL={'ON' if render_opengl else 'OFF'}",
            f"-DHORO_BUILD_RENDER_METAL={'ON' if render_metal else 'OFF'}",
            testing_option,
            f"-DHORO_ENABLE_TELEMETRY={'ON' if telemetry else 'OFF'}",
            f"-DHORO_ENABLE_IMGUI_UI_TESTS={'ON' if imgui_ui_tests else 'OFF'}",
        ])
    command.extend(_compiler_cache_arguments(compiler_launcher, msvc_debug_information_format))
    if extra_cmake_args:
        command.extend(extra_cmake_args)
    if isolated_profile is not None:
        command.extend([testing_option, f"-D{isolated_profile}=ON"])
    return command


def build_command(
    build_directory: Path = DEFAULT_BUILD_DIRECTORY,
    target: str | Sequence[str] | None = "HoroEditor",
    parallel: bool = True,
    jobs: int | None = None,
) -> list[str]:
    """Build the project or selected targets incrementally."""
    command = ["cmake", "--build", str(build_directory)]
    if target:
        command.extend(["--target", *([target] if isinstance(target, str) else target)])
    if parallel:
        command.append("--parallel")
        if jobs is not None:
            command.append(str(jobs))
    return command


def editor_executable(build_directory: Path = DEFAULT_BUILD_DIRECTORY, platform_name: str = sys.platform) -> Path:
    """Return the directly executable editor path for the host platform."""
    if platform_name == "darwin":
        return build_directory / "apps" / "HoroEditor.app" / "Contents" / "MacOS" / "HoroEditor"
    if platform_name == "win32":
        return build_directory / "apps" / "HoroEditor.exe"
    return build_directory / "apps" / "HoroEditor"


class _RunnerConsole:
    """Small append-only terminal display; child diagnostics keep their original streams."""

    def __init__(self) -> None:
        self.width = max(16, min(78, shutil.get_terminal_size((80, 24)).columns - 4))
        self.color = sys.stdout.isatty() and "NO_COLOR" not in os.environ and os.environ.get("TERM") != "dumb"

    def paint(self, text: str, style: str) -> str:
        return f"\033[{style}m{text}\033[0m" if self.color else text

    def banner(self) -> None:
        logo = (
            r" _   _  ___  ____   ___ ",
            r"| | | |/ _ \|  _ \ / _ \ ",
            r"| |_| | | | | |_) | | | |",
            r"|  _  | |_| |  _ <| |_| |",
            r"|_| |_|\___/|_| \_\\___/",
            "       E N G I N E",
        )
        print()
        for line in logo if self.width >= 28 else ("HORO ENGINE",):
            print("  " + self.paint(line, "1;36"))
        print("\n  " + self.paint("DEVELOPER RUNNER", "1"))

    @staticmethod
    def value_style(value: str) -> str:
        """Classify flag values for consistent console emphasis."""
        if value.startswith("ON"):
            return "1;32"
        if value == "OFF":
            return "2"
        return "1"

    def panel(self, title: str, rows: Sequence[tuple[str, str]]) -> None:
        content_width = self.width - 4
        label_width = 16
        heading = f" {title} "[:self.width - 2].ljust(self.width - 2, "-")
        compact = content_width < 36
        wrap_width = content_width if compact else content_width - label_width - 1
        print("  " + self.paint("+" + heading + "+", "2"))
        for label, value in rows:
            lines = textwrap.wrap(f"{label}: {value}" if compact else value,
                                  width=wrap_width) or [""]
            style = self.value_style(value)
            for index, line in enumerate(lines):
                displayed_label = label if index == 0 else ""
                prefix = "" if compact else f"{displayed_label:<{label_width}} "
                padding = " " * (content_width - len(prefix) - len(line))
                print("  " + self.paint("| ", "2") + self.paint(prefix, "2") + self.paint(line, style)
                      + padding + self.paint(" |", "2"))
        print("  " + self.paint("+" + "-" * (self.width - 2) + "+", "2"))

    def stage(self, number: int, title: str) -> None:
        print("\n  " + self.paint(f"[{number}/3]", "1;36") + " " + self.paint(title.upper(), "1") + "\n", flush=True)

    def run_step(self, number: int, title: str, command: Sequence[str], env: Mapping[str, str] | None) -> int:
        self.stage(number, title)
        started = time.monotonic()
        code = execute_subprocess(command, env=env)
        status = self.paint("[OK]", "1;32") if code == 0 else self.paint(f"[FAIL {code}]", "1;31")
        print(f"\n  {status} {title} / {time.monotonic() - started:.1f}s", flush=True)
        return code


def print_summary(build_directory: Path = DEFAULT_BUILD_DIRECTORY,
                  *, live_ui: bool = False, theme_file: Path | None = None) -> _RunnerConsole:
    """Print the effective non-secret developer configuration."""
    try:
        displayed_build_directory = build_directory.relative_to(REPOSITORY_ROOT)
    except ValueError:
        displayed_build_directory = build_directory
    console = _RunnerConsole()
    console.banner()
    console.panel("SESSION", [
        ("Target", "HoroEditor"),
        ("Build type", "Debug"),
        ("Host", f"{platform.system()} / {platform.machine()}"),
        ("Build directory", str(displayed_build_directory)),
    ])
    theme_source = str(theme_file) if theme_file is not None else os.environ.get("HORO_THEME_OVERRIDE", "")
    live_rows = [("Live C++", "ON / RCC++" if live_ui else "OFF"),
                 ("Live theme", "ON / JSON" if theme_source else "OFF")]
    if theme_source:
        live_rows.append(("Theme file", theme_source))
    console.panel("LIVE DEVELOPMENT", live_rows)
    console.panel("DIAGNOSTICS", [("Logs / metrics / profiler", "LOCAL")])
    sys.stdout.flush()
    return console


def execute_subprocess(command: Sequence[str], cwd: Path = REPOSITORY_ROOT, env: Mapping[str, str] | None = None) -> int:
    """Run a subprocess with clear error reporting and interrupt handling."""
    try:
        # Arguments are passed directly as an argv sequence; no command shell parses caller-provided values.
        return run(command, cwd=cwd, env=env)
    except FileNotFoundError as error:
        print(f"error: command not found: {error.filename or command[0]}", file=sys.stderr)
        return 127
    except CleanupError as error:
        record_cleanup_failure(REPOSITORY_ROOT)
        print(f"error: subprocess cleanup was not confirmed; further builds are blocked: {error}", file=sys.stderr)
        return 126
    except OSError as error:
        print(f"error: failed to execute '{command[0]}': {error}", file=sys.stderr)
        return 126
    except KeyboardInterrupt as error:
        if isinstance(error.__cause__, CleanupError):
            record_cleanup_failure(REPOSITORY_ROOT)
            print("error: interrupted cleanup was not confirmed; further builds are blocked", file=sys.stderr)
        return 130
    except SystemExit as error:
        if isinstance(error.__cause__, CleanupError):
            record_cleanup_failure(REPOSITORY_ROOT)
            print("error: exiting cleanup was not confirmed; further builds are blocked", file=sys.stderr)
        raise


def _cached_compiler_flags(build_directory: Path) -> dict[str, str]:
    """Read previously configured language flags before adding path normalization."""
    cache = build_directory / "CMakeCache.txt"
    if not cache.is_file():
        return {}
    values = {}
    for line in cache.read_text(encoding="utf-8").splitlines():
        match = re.match(r"(CMAKE_C(?:XX)?_FLAGS):[^=]+=(.*)", line)
        if match:
            values[match[1]] = match[2]
    return values


def _cache_configure_arguments(command: Sequence[str], build_directory: Path, source: Path) -> list[str]:
    """Preserve user flags while normalizing debug paths for cross-worktree reuse."""
    result = list(command)
    result.append("-DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON")
    if sys.platform == "win32":
        return result
    values: dict[str, str] = {}
    values.update(_cached_compiler_flags(build_directory))
    for argument in command:
        match = re.match(r"-D(CMAKE_C(?:XX)?_FLAGS)(?::[^=]+)?=(.*)", argument)
        if match:
            values[match[1]] = match[2]
    for language, variable in (("C", "CFLAGS"), ("CXX", "CXXFLAGS")):
        key = f"CMAKE_{language}_FLAGS"
        flags = values.get(key, os.environ.get(variable, ""))
        for directory in (source.resolve(), build_directory.resolve()):
            mapping = f"-fdebug-prefix-map={directory}=."
            if mapping not in shlex.split(flags):
                # CMake forwards flag strings through its try-compile parser;
                # double quotes preserve a path with spaces at both boundaries.
                quoted = '"' + mapping.replace("\\", "\\\\").replace('"', '\\"').replace("$", "\\$").replace("`", "\\`") + '"'
                flags = f"{flags} {quoted}".strip()
        result.append(f"-D{key}={flags}")
    return result


def _uses_explicit_cache(command: Sequence[str], launcher: str | None, check_environment: bool = True) -> bool:
    """Keep explicit launcher, PCH and cache-environment choices authoritative."""
    return bool(launcher) or any(
        argument.startswith(("-DCMAKE_C_COMPILER_LAUNCHER", "-DCMAKE_CXX_COMPILER_LAUNCHER"))
        or (argument.startswith("-DHORO_ENGINE_ENABLE_PCH") and _cmake_enabled(argument.rsplit("=", 1)[-1]))
        or (argument.startswith("-DCMAKE_DISABLE_PRECOMPILE_HEADERS") and not _cmake_enabled(argument.rsplit("=", 1)[-1]))
        for argument in command
    ) or (check_environment and any(key.startswith(("CCACHE_", "SCCACHE_")) for key in os.environ))


def _cmake_enabled(value: str) -> bool:
    """Interpret explicit CMake false constants; other cache strings are true."""
    normalized = value.upper()
    return normalized not in ("", "0", "OFF", "NO", "FALSE", "N", "IGNORE", "NOTFOUND") and not normalized.endswith("-NOTFOUND")


def _configure_and_build(command: Sequence[str], build_directory: Path, target: str | Sequence[str] | None,
                         compiler_launcher: str | None = None, use_cache: bool = True,
                         jobs: int = 2, clean: bool = False, console: _RunnerConsole | None = None,
                         reuse_configuration: bool = False) -> int:
    """Lease a completed main checkpoint for the complete configure/build lifecycle."""
    try:
        with heavy_build_lock(REPOSITORY_ROOT):
            if clean and build_directory.exists():
                print(f"Cleaning build directory {build_directory}...", flush=True)
                shutil.rmtree(build_directory)
            automatic = use_cache and sys.platform != "win32" and not _uses_explicit_cache(command, compiler_launcher)
            context = automatic_cache(REPOSITORY_ROOT) if automatic else nullcontext(None)
            with context as binding:
                arguments, environment = list(command), None
                if binding:
                    print(f"Using main cache {binding.main_commit[:12]} ({binding.generation})", flush=True)
                    arguments.extend(_compiler_cache_arguments(binding.launcher, None))
                    arguments = _cache_configure_arguments(arguments, build_directory, REPOSITORY_ROOT)
                    environment = binding.env
                cache = _reusable_configure_cache(build_directory, arguments) if reuse_configuration else None
                build = build_command(build_directory, target, jobs=jobs)
                if cache is None:
                    if not console:
                        print(f"Configuring project in {build_directory}...", flush=True)
                    code = console.run_step(1, "Configure", arguments, environment) if console else execute_subprocess(arguments, env=environment)
                    if code:
                        return code
                else:
                    build[0] = cache.get("CMAKE_COMMAND") or build[0]
                    if console:
                        console.stage(1, "Reuse configuration")
                    print(f"Reusing CMake configuration in {build_directory}...", flush=True)
                if not console:
                    names = target if isinstance(target, str) else ", ".join(target or ())
                    print(f"Building {names or 'all targets'}...", flush=True)
                return console.run_step(2, "Build", build, environment) if console else execute_subprocess(build, env=environment)
    except (CacheError, OSError, ValueError) as error:
        print(f"error: local build setup failed: {error}", file=sys.stderr)
        return 2


def run_editor(editor_arguments: Sequence[str], build_directory: Path = DEFAULT_BUILD_DIRECTORY,
               theme_file: Path | None = None, live_ui: bool = False) -> int:
    """Build and launch HoroEditor, reusing a matching Ninja configuration."""
    if theme_file is not None:
        theme_file = theme_file.resolve()
        if not theme_file.is_file():
            print(f"error: theme file not found: {theme_file}", file=sys.stderr)
            return 2
    if live_ui and sys.platform not in ("win32", "darwin"):
        print("error: --live-ui requires native Windows x64/MSVC or macOS/AppleClang", file=sys.stderr)
        return 2
    options = [f"-DHORO_EDITOR_LIVE_UI={'ON' if live_ui else 'OFF'}"]
    # Native selection happens before window creation. Leave catalog validation
    # and tracking-root admission with the editor's existing bootstrap.
    if any(arg == "--xr-edit" or arg.startswith("--xr-host-") for arg in editor_arguments):
        if sys.platform not in ("win32", "linux"):
            print("error: native XR Play requires the Windows or Linux Vulkan editor", file=sys.stderr)
            return 2
        if "--xr-simulator" in editor_arguments:
            print("error: select either native XR or the simulator", file=sys.stderr)
            return 2
        renderers = []
        for index, arg in enumerate(editor_arguments):
            if arg.startswith("--renderer="):
                renderers.append(arg.partition("=")[2])
            elif arg == "--renderer":
                renderers.append(editor_arguments[index + 1] if index + 1 < len(editor_arguments) else "")
        if renderers and renderers != ["vulkan"]:
            print("error: native XR Play requires one Vulkan renderer", file=sys.stderr)
            return 2
        if not renderers:
            editor_arguments = [*editor_arguments, "--renderer=vulkan"]
        options.extend(["-DHORO_BUILD_RENDER_VULKAN=ON", "-DHORO_BUILD_XR_OPENXR=ON"])
        if build_directory == DEFAULT_BUILD_DIRECTORY:
            build_directory = build_directory.with_name("dev-editor-xr")
    console = print_summary(build_directory, live_ui=live_ui, theme_file=theme_file)

    build_code = _configure_and_build(
        configure_command(build_directory=build_directory, extra_cmake_args=options),
        build_directory, "HoroEditor", console=console, reuse_configuration=True,
    )
    if build_code != 0:
        return build_code


    executable = editor_executable(build_directory)
    if not executable.is_file():
        print(f"error: HoroEditor executable was not produced at {executable}", file=sys.stderr)
        return 1

    console.stage(3, "Launch")
    if live_ui:
        print("  Live C++: save a registered GUI .cpp to recompile and reload.\n", flush=True)
    environment = dict(os.environ)
    if theme_file is not None:
        environment["HORO_THEME_OVERRIDE"] = str(theme_file)
    return execute_subprocess(
        [str(executable), *editor_arguments],
        cwd=REPOSITORY_ROOT,
        env=environment,
    )


def run_build(
    target: str | Sequence[str] | None = None,
    build_directory: Path = DEFAULT_BUILD_DIRECTORY,
    build_type: str = "Debug",
    testing: bool = True,
    imgui_ui_tests: bool = False,
    clean: bool = False,
    compiler_launcher: str | None = None,
    msvc_debug_information_format: str | None = None,
    extra_cmake_args: Sequence[str] | None = None,
    fetchcontent_base_dir: Path | None = None,
    use_cache: bool = True,
    jobs: int = 2,
    isolated_profile: str | None = None,
) -> int:
    """Configure and build the repository or a specific target."""
    cmake_arguments = list(extra_cmake_args or ())
    if fetchcontent_base_dir is not None:
        cmake_arguments.insert(0, f"-DFETCHCONTENT_BASE_DIR={fetchcontent_base_dir.resolve()}")
    cfg_cmd = configure_command(
        build_directory=build_directory,
        build_type=build_type,
        testing=testing,
        editor_gui=True,
        render_opengl=True,
        render_metal=(sys.platform == "darwin"),
        telemetry=True,
        imgui_ui_tests=imgui_ui_tests,
        compiler_launcher=compiler_launcher,
        msvc_debug_information_format=msvc_debug_information_format,
        extra_cmake_args=cmake_arguments,
        isolated_profile=isolated_profile,
    )
    reuse_configuration = not any((
        clean, compiler_launcher, msvc_debug_information_format, cmake_arguments,
    ))
    return _configure_and_build(
        cfg_cmd, build_directory, target, compiler_launcher, use_cache, jobs, clean,
        reuse_configuration=reuse_configuration,
    )


@dataclass(frozen=True)
class TestBuildCacheOptions:
    """Local checkpoint policy and compilation concurrency for test builds."""

    use_cache: bool = True
    jobs: int = 2


_BUILD_PROFILE_MANIFEST = REPOSITORY_ROOT / "cmake" / "isolated-build-profiles.json"
_ISOLATED_BUILD_PROFILES = json.loads(_BUILD_PROFILE_MANIFEST.read_text(encoding="utf-8"))
_MODULE_BUILDS = {profile["name"]: (profile["flag"], profile["target"])
                  for profile in _ISOLATED_BUILD_PROFILES if "target" in profile}
_MODULE_IMPACT_OWNERS = {profile["name"]: frozenset((profile["target"], *profile.get("impact_owners", ())))
                         for profile in _ISOLATED_BUILD_PROFILES if "target" in profile}
_ISOLATED_BUILD_FLAGS = tuple(profile["flag"] for profile in _ISOLATED_BUILD_PROFILES)
_NINJA_PUBLIC_HEADER_CHECK = "HORO_NINJA_PUBLIC_HEADER_CHECK_V1"
_CONFIGURE_BOOLEAN_OPTIONS = {
    "BUILD_TESTING", "CMAKE_DISABLE_PRECOMPILE_HEADERS", "HORO_BUILD_EDITOR_GUI",
    "HORO_BUILD_RENDER_OPENGL", "HORO_BUILD_RENDER_METAL", "HORO_ENABLE_TELEMETRY",
    "HORO_ENABLE_IMGUI_UI_TESTS", "HORO_EDITOR_LIVE_UI", *_ISOLATED_BUILD_FLAGS,
}


def _configured_build_cache(directory: Path) -> dict[str, str]:
    """Read the relevant cache entries and verify this checkout owns the build."""
    keys = {"CMAKE_HOME_DIRECTORY", "CMAKE_CACHEFILE_DIR", "CMAKE_GENERATOR", "CMAKE_MAKE_PROGRAM",
            "CMAKE_COMMAND", "CMAKE_CTEST_COMMAND", "CMAKE_BUILD_TYPE", "CMAKE_SUPPRESS_REGENERATION",
            "CMAKE_C_COMPILER_LAUNCHER", "CMAKE_CXX_COMPILER_LAUNCHER", "CMAKE_C_FLAGS", "CMAKE_CXX_FLAGS",
            _NINJA_PUBLIC_HEADER_CHECK, *_CONFIGURE_BOOLEAN_OPTIONS}
    cache = {}
    for line in (directory / "CMakeCache.txt").read_text(encoding="utf-8").splitlines():
        name, _, setting = line.partition(":")
        if name in keys:
            cache[name] = setting.partition("=")[2]
    source = Path(cache.get("CMAKE_HOME_DIRECTORY", ""))
    recorded_directory = Path(cache.get("CMAKE_CACHEFILE_DIR", ""))
    if not source.is_absolute() or source.resolve() != REPOSITORY_ROOT.resolve():
        raise ValueError("CMake cache belongs to a different source checkout")
    if not recorded_directory.is_absolute() or recorded_directory.resolve() != directory:
        raise ValueError("CMake cache belongs to a different build directory")
    return cache


def _reusable_configure_cache(directory: Path, configure_arguments: Sequence[str]) -> dict[str, str] | None:
    """Reuse a complete Ninja graph only when every managed setting still matches."""
    files = ("CMakeCache.txt", "build.ninja", "CMakeFiles/rules.ninja")
    if not all((directory / file).is_file() for file in files):
        return None
    cache = _configured_build_cache(directory.resolve())
    if cache.get("CMAKE_GENERATOR") != "Ninja" or _cmake_enabled(cache.get("CMAKE_SUPPRESS_REGENERATION", "")):
        return None
    if any(cache.get(tool) and not Path(cache[tool]).is_file() for tool in ("CMAKE_COMMAND", "CMAKE_MAKE_PROGRAM")):
        return None

    expected = dict(argument[2:].split("=", 1) for argument in configure_arguments if argument.startswith("-D"))
    expected.update({flag: expected.get(flag, "OFF") for flag in _ISOLATED_BUILD_FLAGS})
    for name, value in expected.items():
        actual = cache.get(name, "")
        matches = _cmake_enabled(actual) == _cmake_enabled(value) if name in _CONFIGURE_BOOLEAN_OPTIONS else actual == value
        if not matches:
            return None
    if _cmake_enabled(expected["BUILD_TESTING"]) and not (directory / "CTestTestfile.cmake").is_file():
        return None
    return cache


def _module_build_directory(
    module: str, directory: Path | None, *, clean: bool = False,
) -> tuple[Path, dict[str, str]]:
    """Select an isolated profile and prevent repurposing another build tree."""
    flag, _ = _MODULE_BUILDS[module]
    directory = (directory or REPOSITORY_ROOT / "build" / "modules" / module).resolve()
    if directory in (REPOSITORY_ROOT.resolve(), *REPOSITORY_ROOT.resolve().parents):
        raise ValueError("module builds require an output directory separate from the source checkout")
    cache = {}
    if (directory / "CMakeCache.txt").is_file():
        cache = _configured_build_cache(directory)
        enabled_flags = {name for name in _ISOLATED_BUILD_FLAGS if _cmake_enabled(cache.get(name, ""))}
        if enabled_flags != {flag}:
            raise ValueError(f"{directory} is not configured for {module}; choose a separate -B directory")
    elif clean and directory.is_dir() and any(directory.iterdir()):
        raise ValueError(f"cannot clean unconfigured directory {directory}; choose a separate -B directory")

    return directory, cache


_CMAKE_OBJECT_OWNER = re.compile(r"(?:^|/)CMakeFiles/([A-Za-z0-9_][A-Za-z0-9_.+-]*)\.dir/")
_TRANSLATION_UNIT_SUFFIXES = {".c", ".cc", ".cpp", ".cxx", ".m", ".mm"}
_HEADER_SUFFIXES = {".h", ".hh", ".hpp", ".hxx", ".inl", ".ipp", ".tpp"}


def _configured_ninja(cache: Mapping[str, str], *, single_config: bool = False) -> Path:
    if single_config and cache.get("CMAKE_GENERATOR") != "Ninja":
        raise ValueError("--source requires a single-config Ninja build directory")
    ninja = Path(cache.get("CMAKE_MAKE_PROGRAM", ""))
    if not ninja.is_absolute() or not ninja.is_file():
        raise ValueError("the configured Ninja executable is missing")
    return ninja


def _ninja_log_tool_arguments(ninja: Path, tool: str, manifest: Path | None) -> list[str]:
    arguments = [str(ninja)]
    if manifest:
        arguments.extend(("-n", "-f", str(manifest)))
    return [*arguments, "-t", tool]


def _ninja_dependency_lines(directory: Path, ninja: Path, targets: Sequence[str] = (),
                            manifest: Path | None = None) -> Iterator[str]:
    """Read Ninja's compiler dependency log without buffering the whole checkout."""
    command = _ninja_log_tool_arguments(ninja, "deps", manifest)
    batches = _ninja_target_batches(command, targets, portable_limit=True)
    batch = next(batches, [])
    # Ninja loads the log for each invocation. Stream it once for large selections.
    if next(batches, None) is None:
        command.extend(batch)
    with subprocess.Popen(command, cwd=directory, stdout=subprocess.PIPE,
                          encoding="utf-8", errors="replace") as process:
        assert process.stdout is not None
        yield from process.stdout
        if process.wait():
            raise ValueError("Ninja could not read compiler dependencies. Use --target for this build")


def _configured_ninja_targets(directory: Path, ninja: Path) -> set[str]:
    """Read generated target names, including explicit aliases outside all."""
    listing = subprocess.run([str(ninja), "-t", "targets", "all"], cwd=directory,
                             capture_output=True, encoding="utf-8", errors="replace", check=False)
    if listing.returncode:
        raise ValueError("Ninja could not read configured targets. Use --target for this build")
    return {line.partition(": ")[0] for line in listing.stdout.splitlines()}


def _recorded_header_outputs(directory: Path, ninja: Path, headers: Mapping[Path, Path],
                             allowed_outputs: set[str] | None = None) -> set[str]:
    """Find configured object and PCH outputs with recorded include dependencies."""
    candidates = allowed_outputs if allowed_outputs is not None else _configured_ninja_targets(directory, ninja)
    objects = {os.path.normcase(output.replace("\\", "/")): output for output in candidates
               if output.endswith((".o", ".obj", ".pch", ".gch")) and _CMAKE_OBJECT_OWNER.search(output.replace("\\", "/"))}

    missing = {os.path.normcase(path): supplied for path, supplied in headers.items()}
    header_paths = set(missing)
    header_names = {os.path.normcase(path.name) for path in headers}
    outputs = set()
    current_output = None
    dependency_targets = sorted(objects.values()) if allowed_outputs is not None else []
    for line in _ninja_dependency_lines(directory, ninja, dependency_targets):
        if not line.startswith("    "):
            output, marker, status = line.rstrip().partition(": #deps ")
            current_output = objects.get(os.path.normcase(output.replace("\\", "/"))) if marker and status.endswith("(VALID)") else None
            continue
        if current_output is None:
            continue
        dependency = line[4:].rstrip("\r\n")
        if os.path.normcase(os.path.basename(dependency)) not in header_names:
            continue
        path = os.path.normcase(os.path.normpath(os.path.join(directory, dependency)))
        if path in header_paths:
            outputs.add(current_output)
            missing.pop(path, None)
    if missing:
        paths = ", ".join(map(str, missing.values()))
        raise ValueError(f"no recorded compiler consumers for {paths}. Build a consumer first or use --target")
    return outputs


def _checked_checkout_source(supplied: Path) -> Path:
    checkout = REPOSITORY_ROOT.resolve()
    source = (checkout / supplied).resolve()
    if not source.is_relative_to(checkout) or not source.is_file():
        raise ValueError(f"source is not a file in this checkout: {supplied}")
    return source


def _ninja_query_compile_outputs(stdout: str) -> dict[str, set[str]]:
    outputs: dict[str, set[str]] = {}
    current = None
    reading_outputs = False
    for line in stdout.splitlines():
        if line and not line[0].isspace():
            key = os.path.normcase(line.removesuffix(":"))
            current = outputs.setdefault(key, set())
            reading_outputs = False
        elif line == "  outputs:":
            reading_outputs = current is not None
        elif reading_outputs and current is not None and line.startswith("    "):
            output = line.strip().replace("\\", "/")
            if output.endswith((".o", ".obj")) and _CMAKE_OBJECT_OWNER.search(output):
                current.add(output)
    return outputs


def _query_ninja_compile_outputs(directory: Path, ninja: Path, sources: Mapping[Path, Path],
                                 manifest: Path | None = None) -> dict[Path, list[str]]:
    """Query translation units together, preserving per-source ownership and failing on incomplete batches."""
    native_sources = {source.as_posix(): supplied for supplied, source in sources.items()}
    resolved: dict[str, list[str]] = {}
    command = _ninja_log_tool_arguments(ninja, "query", manifest)
    for batch in _ninja_target_batches(command, list(native_sources)):
        result = subprocess.run([*command, *batch], cwd=directory, capture_output=True, encoding="utf-8", errors="replace", check=False)
        queried = _ninja_query_compile_outputs(result.stdout)
        for source in batch:
            outputs = queried.get(os.path.normcase(source))
            if not outputs:
                supplied = native_sources[source]
                raise ValueError(f"no configured CMake compile target for {supplied}. Check the selected build profile or use --target")
            resolved[source] = sorted(outputs)
        if result.returncode:
            raise ValueError(result.stderr.strip() or "Ninja could not query the configured compile targets")
    return {supplied: resolved[source.as_posix()] for supplied, source in sources.items()}


def _configured_source_outputs(directory: Path, ninja: Path, sources: Sequence[Path],
                               allowed_outputs: set[str] | None = None) -> list[str]:
    """Resolve object outputs directly from source queries and recorded header consumers."""
    outputs = set()
    headers = {}
    units = {}
    for supplied in dict.fromkeys(sources):
        source = _checked_checkout_source(supplied)
        suffix = source.suffix.lower()
        if suffix in _HEADER_SUFFIXES:
            headers[source] = supplied
            continue
        if suffix not in _TRANSLATION_UNIT_SUFFIXES:
            raise ValueError(f"expected a C, C++ or Objective-C file: {supplied}. Use --target for configuration files")
        units[supplied] = source
    allowed_keys = None if allowed_outputs is None else {os.path.normcase(output) for output in allowed_outputs}
    for supplied, source_outputs in _query_ninja_compile_outputs(directory, ninja, units).items():
        if allowed_keys is not None:
            source_outputs = [output for output in source_outputs if os.path.normcase(output) in allowed_keys]
            if not source_outputs:
                raise ValueError(f"no compile outputs inside the selected target for {supplied}")
        outputs.update(source_outputs)
    if headers:
        outputs.update(_recorded_header_outputs(directory, ninja, headers, allowed_outputs))
    return sorted(outputs)


def _source_output_targets(outputs: Sequence[str]) -> list[str]:
    """Return the CMake targets owning known Ninja compile outputs."""
    return sorted({match.group(1) for output in outputs if (match := _CMAKE_OBJECT_OWNER.search(output.replace("\\", "/")))})


def _invoke_configured_build(directory: Path, cache: Mapping[str, str], targets: Sequence[str], jobs: int) -> int:
    command = build_command(directory, None, jobs=jobs)
    command[0] = cache.get("CMAKE_COMMAND") or command[0]
    return execute_subprocess([*command, "--target", *targets])


def _ninja_target_batches(command: Sequence[str], targets: Sequence[str], *,
                          portable_limit: bool = False) -> Iterator[list[str]]:
    if not targets:
        return
    if os.name != "nt" and not portable_limit:
        yield list(targets)
        return

    def argument_units(arguments: Sequence[str]) -> int:
        if os.name == "nt":
            return len(subprocess.list2cmdline(arguments).encode("utf-16-le")) // 2
        return sum(len(os.fsencode(argument)) + 9 for argument in arguments)

    # Stay below CreateProcess's limit and keep optional POSIX queries bounded.
    limit = 30_000
    prefix_length = argument_units(command)
    batch: list[str] = []
    length = prefix_length
    for target in targets:
        argument_length = argument_units([target]) + 1
        if batch and length + argument_length > limit:
            yield batch
            batch = []
            length = prefix_length
        batch.append(target)
        length += argument_length
    yield batch


def _compile_ninja_outputs(directory: Path, ninja: Path, outputs: Sequence[str], jobs: int) -> int:
    print(f"Building {len(outputs)} compile outputs", flush=True)
    command = [str(ninja), "-j", str(jobs), "--"]
    for batch in _ninja_target_batches(command, outputs):
        if status := execute_subprocess([*command, *batch], cwd=directory):
            return status
    return 0


def _build_configured_targets(build_directory: Path, targets: Sequence[str], jobs: int, *, testing: bool = False,
                              sources: Sequence[Path] = (), compile_only: bool = False,
                              within_target: str | None = None) -> tuple[int, str]:
    """Build named targets and return the status and matching CTest executable."""
    try:
        with heavy_build_lock(REPOSITORY_ROOT):
            directory = build_directory.resolve()
            if testing and not (directory / "CTestTestfile.cmake").is_file():
                raise ValueError("target testing requires a configured CTest directory")
            cache = _configured_build_cache(directory)
            if testing and not _cmake_enabled(cache.get("BUILD_TESTING", "")):
                raise ValueError("CMake cache has BUILD_TESTING disabled")
            ctest = cache.get("CMAKE_CTEST_COMMAND") or "ctest"
            if sources:
                ninja = _configured_ninja(cache, single_config=True)
                if within_target and _cmake_enabled(cache.get("CMAKE_SUPPRESS_REGENERATION", "")):
                    raise ValueError("automatic CMake regeneration is disabled for this build")
                # Resolve ownership after Ninja refreshes changed CMake inputs.
                status = execute_subprocess([str(ninja), "build.ninja"], cwd=directory)
                if status:
                    return status, ctest
                allowed_outputs = _configured_target_compile_outputs(directory, ninja, within_target) if within_target else None
                outputs = _configured_source_outputs(directory, ninja, sources, allowed_outputs)
                if compile_only:
                    return _compile_ninja_outputs(directory, ninja, outputs, jobs), ctest
                targets = _source_output_targets(outputs)
                print(f"Building source targets: {', '.join(targets)}", flush=True)
            return _invoke_configured_build(directory, cache, targets, jobs), ctest
    except (CacheError, OSError, ValueError) as error:
        kind = "test targets" if testing else "targets"
        print(f"error: cannot build {kind} in {build_directory}: {error}", file=sys.stderr)
        return 2, "ctest"


def _ninja_object_paths(graph: str, *, include_pch: bool = False) -> set[str]:
    suffixes = "o|obj|pch|gch" if include_pch else "o|obj"
    node = re.compile(rf'^\s*"[^"]+"\s+\[label="([^"]+\.(?:{suffixes}))"\]$', re.MULTILINE)
    return {path for match in node.finditer(graph) if _CMAKE_OBJECT_OWNER.search(path := match.group(1).replace("\\", "/"))}


def _configured_target_compile_outputs(directory: Path, ninja: Path, target: str) -> set[str]:
    result = subprocess.run([str(ninja), "-t", "graph", target], cwd=directory, capture_output=True,
                            encoding="utf-8", errors="replace", check=False)
    if result.returncode:
        raise ValueError(result.stderr.strip() or f"Ninja could not read target {target}")
    outputs = _ninja_object_paths(result.stdout, include_pch=True)
    if not outputs:
        raise ValueError(f"target {target} has no recognized CMake compile outputs")
    return outputs


def _ninja_object_counts(outputs: set[str]) -> Counter[str]:
    """Count distinct selected CMake object outputs by their owner."""
    return Counter(match.group(1) for path in outputs if (match := _CMAKE_OBJECT_OWNER.search(path)))


def _ninja_compile_times(build_directory: Path, outputs: set[str]) -> dict[str, int]:
    """Return Ninja's latest recorded elapsed milliseconds for selected objects."""
    selected = {os.path.normcase(output): output for output in outputs}
    elapsed: dict[str, int] = {}
    with (build_directory / ".ninja_log").open(encoding="utf-8", errors="replace") as log:
        if log.readline().strip() not in {"# ninja log v5", "# ninja log v6", "# ninja log v7"}:
            raise ValueError("unrecognized Ninja build log format")
        for line in log:
            if not line.endswith("\n"):
                break
            fields = line.rstrip("\n").split("\t")
            if len(fields) != 5:
                continue
            start, end, _, path, _ = fields
            output = selected.get(os.path.normcase(path.replace("\\", "/")))
            if output is not None and start.isdecimal() and end.isdecimal():
                duration = int(end) - int(start)
                if duration >= 0:
                    elapsed[output] = duration
    return elapsed


def _print_compile_timings(directory: Path, outputs: set[str], scope: str) -> None:
    elapsed = _ninja_compile_times(directory, outputs)
    by_owner: Counter[str] = Counter()
    counts: Counter[str] = Counter()
    for path, duration in elapsed.items():
        if owner := _CMAKE_OBJECT_OWNER.search(path):
            by_owner[owner.group(1)] += duration
            counts[owner.group(1)] += 1
    print(f"Recorded compiler job time for {len(elapsed)}/{len(outputs)} objects in {scope}")
    print("      time  objects  target")
    for name, duration in sorted(by_owner.items(), key=lambda item: (-item[1], item[0])):
        print(f"{duration / 1000:>10.3f} s  {counts[name]:>6}  {name}")


def _print_header_fanout(directory: Path, ninja: Path, outputs: set[str], scope: str) -> None:
    """Rank checkout headers by distinct recorded CMake object consumers."""
    remaining = {os.path.normcase(output) for output in outputs}
    checkout = REPOSITORY_ROOT.resolve()
    header_paths: dict[str, Path | None] = {}
    consumers: Counter[Path] = Counter()
    current: set[Path] | None = None

    for line in _ninja_dependency_lines(directory, ninja):
        if not line.startswith("    "):
            if current is not None:
                consumers.update(current)
            output, marker, status = line.rstrip().partition(": #deps ")
            key = os.path.normcase(output.replace("\\", "/"))
            current = None
            if marker and status.endswith("(VALID)") and key in remaining:
                remaining.remove(key)
                current = set()
            continue
        if current is None:
            continue
        dependency = line[4:].rstrip("\r\n")
        if dependency not in header_paths:
            path = Path(os.path.normpath(directory / dependency))
            relative = path.relative_to(checkout) if path.is_relative_to(checkout) else None
            is_checkout_header = (relative is not None and relative.suffix.lower() in _HEADER_SUFFIXES
                                  and relative.parts[0] in {"include", "src", "apps", "tests"})
            header_paths[dependency] = relative if is_checkout_header else None
        if header := header_paths[dependency]:
            current.add(header)
    if current is not None:
        consumers.update(current)

    print(f"Recorded header dependencies for {len(outputs) - len(remaining)}/{len(outputs)} objects in {scope}")
    print(" objects  checkout header")
    for header, count in sorted(consumers.items(), key=lambda item: (-item[1], item[0].as_posix()))[:20]:
        print(f"{count:>8}  {header.as_posix()}")


def run_build_graph(build_directory: Path, targets: Sequence[str], *, dot: bool = False, timings: bool = False,
                    header_fanout: bool = False, sources: Sequence[Path] = (), direct: bool = False) -> int:
    """Inspect the configured Ninja target graph without configuring or compiling."""
    try:
        directory = build_directory.resolve()
        if direct and dot:
            raise ValueError("graph --direct cannot be combined with --dot")
        cache = _configured_build_cache(directory)
        if cache.get("CMAKE_GENERATOR") not in {"Ninja", "Ninja Multi-Config"}:
            raise ValueError("graph requires a Ninja build directory")
        ninja = _configured_ninja(cache, single_config=bool(sources))
        if sources:
            targets = _source_output_targets(_configured_source_outputs(directory, ninja, sources))
        result = subprocess.run([str(ninja), "-t", "graph", *targets], cwd=directory,
                                capture_output=True, encoding="utf-8", errors="replace", check=False)
        if result.returncode:
            print(result.stderr, file=sys.stderr, end="")
            return result.returncode
        if dot:
            print(result.stdout, end="")
            return 0
        outputs = _ninja_object_paths(result.stdout)
        scope = ", ".join(targets)
        if direct:
            owners = set(targets)
            outputs = {path for path in outputs if (match := _CMAKE_OBJECT_OWNER.search(path)) and match.group(1) in owners}
            scope += " (direct targets only)"
        if timings:
            _print_compile_timings(directory, outputs, scope)
        elif header_fanout:
            _print_header_fanout(directory, ninja, outputs, scope)
        else:
            counts = _ninja_object_counts(outputs)
            print(f"{counts.total()} CMake object outputs in {scope}")
            for name, count in sorted(counts.items(), key=lambda item: (-item[1], item[0])):
                print(f"{count:>6}  {name}")
        return 0
    except (OSError, ValueError) as error:
        print(f"error: cannot inspect the build graph in {build_directory}: {error}", file=sys.stderr)
        return 2


_NINJA_IMPACT_NODE = re.compile(r'^"([^"]+)" \[label="([^"]+)"(, shape=ellipse)?\]$')
_NINJA_IMPACT_EDGE = re.compile(r'^"([^"]+)" -> "([^"]+)"(?: \[(?:label=" ([^"]+)"|.*)\])?$')
_NINJA_GRAPH_LAYOUT = {'digraph ninja {', 'rankdir="LR"', 'node [fontsize=10, shape=box, height=0.25]',
                       'edge [fontsize=10]', '}'}
_NINJA_IMPACT_LINK_RULE = re.compile(r"(?:C|CXX|OBJC|OBJCXX)_(EXECUTABLE|SHARED_LIBRARY|MODULE_LIBRARY)_LINKER__(.+)")
_IMPACT_GRAPH_FILES = ("CMakeCache.txt", "build.ninja", "CMakeFiles/rules.ninja")
_FORWARDED_HEADER_INVENTORY = "target-includes/forwarded-headers.txt"
_NINJA_LOG_FILES = (".ninja_deps", ".ninja_log")


def _impact_file_signature(path: Path) -> tuple[int, int, int, int, int] | None:
    try:
        info = path.stat()
    except FileNotFoundError:
        return None
    if not stat.S_ISREG(info.st_mode):
        raise ValueError(f"configured graph snapshot input is not a regular file: {path}")
    return info.st_dev, info.st_ino, info.st_size, info.st_mtime_ns, info.st_ctime_ns


@dataclass
class _ImpactSnapshot:
    signatures: dict[Path, tuple[int, int, int, int, int] | None] = field(default_factory=dict)

    def watch(self, directory: Path, files: Sequence[str] = (*_IMPACT_GRAPH_FILES, _FORWARDED_HEADER_INVENTORY)) -> None:
        for name in files:
            path = directory / name
            if path not in self.signatures:
                self.signatures[path] = _impact_file_signature(path)

    def require_graph(self, directory: Path) -> None:
        self.watch(directory)
        if not all(self.signatures[directory / name] is not None for name in _IMPACT_GRAPH_FILES):
            raise ValueError(f"no configured Ninja graph snapshot in {directory}. Retry after the active build")

    def verify(self) -> None:
        for path, signature in self.signatures.items():
            if _impact_file_signature(path) != signature:
                raise ValueError(f"{path} changed while reading the configured graph snapshot. Retry after the active build")


@contextlib.contextmanager
def _impact_lease(*, executing: bool) -> Iterator[_ImpactSnapshot | None]:
    with contextlib.ExitStack() as stack:
        try:
            stack.enter_context(heavy_build_lock(REPOSITORY_ROOT, blocking=executing))
        except BlockingIOError:
            if executing:
                raise
            print("Build lease is busy. Reading a configured graph snapshot.", file=sys.stderr)
            yield _ImpactSnapshot()
        else:
            yield None


@contextlib.contextmanager
def _impact_snapshot_manifest(directory: Path, *, include_logs: bool) -> Iterator[Path]:
    # Ninja can repair even a log read by `-t query` or `-t deps`. Redirect
    # those tools to private files while keeping the real cwd for path lookup.
    with tempfile.TemporaryDirectory(prefix="horo-impact-snapshot-") as temporary:
        scratch = Path(temporary).resolve()
        manifest = scratch / "snapshot.ninja"
        builddir = scratch.as_posix().replace("$", "$$")
        if "\n" in builddir or "\r" in builddir:
            raise ValueError("Ninja cannot use this temporary directory for the configured graph snapshot")
        manifest.write_text(f"include build.ninja\nbuilddir = {builddir}\n", encoding="utf-8")
        if include_logs:
            for name in _NINJA_LOG_FILES:
                try:
                    shutil.copyfile(directory / name, scratch / name)
                except FileNotFoundError:
                    pass
        logs = [_impact_file_signature(scratch / name) for name in _NINJA_LOG_FILES]
        yield manifest
        if [_impact_file_signature(scratch / name) for name in _NINJA_LOG_FILES] != logs:
            raise ValueError("Ninja changed the private logs while reading compiler records. Retry after the active build")


def _parse_ninja_impact_graph(graph: str, *, strict: bool = False) -> tuple[dict[str, str], dict[str, str], dict[str, list[str]]]:
    paths: dict[str, str] = {}
    rules = {}
    dependents: dict[str, list[str]] = {}
    for line in graph.splitlines():
        if match := _NINJA_IMPACT_NODE.fullmatch(line):
            node, label, is_rule = match.groups()
            if is_rule:
                rules[node] = label
            else:
                paths[node] = label.replace("\\", "/")
        elif match := _NINJA_IMPACT_EDGE.fullmatch(line):
            dependency, consumer, compact_rule = match.groups()
            dependents.setdefault(dependency, []).append(consumer)
            if compact_rule:
                rules[consumer] = compact_rule
        elif strict and line not in _NINJA_GRAPH_LAYOUT:
            raise ValueError("unrecognized Ninja graph entry")

    return paths, rules, dependents


def _ninja_impact_prerequisites(dependents: Mapping[str, Sequence[str]]) -> dict[str, list[str]]:
    prerequisites: dict[str, list[str]] = {}
    for dependency, consumers in dependents.items():
        for consumer in consumers:
            prerequisites.setdefault(consumer, []).append(dependency)
    return prerequisites


def _impact_graph_consumers(graph: str, outputs: Sequence[str],
                            configuration: str) -> tuple[list[str], list[str], list[str]]:
    """Walk Ninja's reverse graph from exact objects to executable and loadable linker rules."""
    paths, rules, dependents = _parse_ninja_impact_graph(graph)
    labels = {path: node for node, path in paths.items()}
    if not labels or not rules:
        raise ValueError("Ninja did not return a recognizable default build graph")
    pending = []
    for output in outputs:
        node = labels.get(output.replace("\\", "/"))
        if node is None:
            raise ValueError(f"compile output is outside the default build graph: {output}")
        pending.append(node)

    visited = set()
    executables: set[str] = set()
    loadable_libraries: set[str] = set()
    executable_artifacts: set[str] = set()
    suffix = f"_{configuration}"
    while pending:
        node = pending.pop()
        if node in visited:
            continue
        visited.add(node)
        rule = rules.get(node, "")
        if match := _NINJA_IMPACT_LINK_RULE.fullmatch(rule):
            kind, target = match.groups()
            if not target.endswith(suffix):
                raise ValueError(f"unrecognized configured link rule: {rule}")
            name = target.removesuffix(suffix)
            if kind == "EXECUTABLE":
                executables.add(name)
                # Compact rules label a direct edge. Other rules own one or more output nodes.
                artifacts = (node,) if node in paths else dependents.get(node, ())
                executable_artifacts.update(paths[artifact] for artifact in artifacts if artifact in paths)
            else:
                loadable_libraries.add(name)
        pending.extend(dependents.get(node, ()))
    return sorted(executables), sorted(loadable_libraries), sorted(executable_artifacts)


def _impact_git_paths(base: str | None) -> list[Path]:
    """Select a PR diff or only local edits, including both sides of moves."""
    def git(*args: str) -> bytes:
        return subprocess.check_output(["git", *args], cwd=REPOSITORY_ROOT)

    if base is None:
        # With rename detection disabled, every record is one status and one path.
        records = git("--no-optional-locks", "status", "--porcelain=v1", "--untracked-files=all", "-z", "--no-renames").split(b"\0")
        if records.pop() or any(len(record) < 4 or record[2:3] != b" " for record in records):
            raise ValueError("Git returned an invalid worktree status record")
        names = (record[3:] for record in records)
    else:
        base_oid = git("rev-parse", "--verify", "--end-of-options", f"{base}^{{commit}}").decode("ascii").strip()
        diff = ("diff", "--name-only", "-z", "--no-renames")
        changes = (git(*diff, f"{base_oid}...HEAD", "--"), git(*diff, "HEAD", "--"),
                   git("ls-files", "--others", "--exclude-standard", "-z"))
        names = (name for chunk in changes for name in chunk.split(b"\0") if name)
    return sorted({Path(os.fsdecode(name)) for name in names})


def _impact_documentation(paths: Sequence[Path]) -> set[Path]:
    return {path for path in paths if path.parts[:2] in {("docs", "architecture"), ("docs", "adr")}
            and path.suffix.lower() == ".md"}


@dataclass
class BuildImpactPlan:
    files: list[str]
    within_targets: tuple[str, ...] = ()
    owners: dict[str, list[str]] = field(default_factory=dict)
    compile_outputs: list[str] = field(default_factory=list)
    executable_consumers: list[str] = field(default_factory=list)
    loadable_library_consumers: list[str] = field(default_factory=list)
    executable_artifacts: list[str] = field(default_factory=list)
    build_targets: list[str] = field(default_factory=list)
    reasons: list[str] = field(default_factory=list)
    documentation: list[str] = field(default_factory=list)
    fallback_compile_outputs: list[str] | None = None

    def report(self) -> dict[str, Any]:
        scope = "full-profile" if self.reasons else "focused"
        details = asdict(self)
        details.pop("within_targets")
        if self.fallback_compile_outputs is None:
            details.pop("fallback_compile_outputs")
        report = {"scope": scope, "within_target": self.within_targets[0] if len(self.within_targets) == 1 else None, **details}
        if len(self.within_targets) > 1:
            report["within_targets"] = list(self.within_targets)
        return report


class _UnverifiedCompilerCoverage(ValueError):
    """Retains a conservative object selection when the exact scope is unknown."""

    def __init__(self, reason: str, compile_outputs: Iterable[str]) -> None:
        super().__init__(reason)
        self.compile_outputs = sorted(compile_outputs)


def _impact_compile_inputs(graph: str) -> tuple[dict[str, list[str]], list[str]]:
    """Find primary compiler inputs and CMake PCH side outputs in the selected graph."""
    paths, rules, dependents = _parse_ninja_impact_graph(graph)
    prerequisites = _ninja_impact_prerequisites(dependents)

    inputs = {}
    pch_side_outputs = []
    suffixes = _TRANSLATION_UNIT_SUFFIXES | _HEADER_SUFFIXES
    for node, path in paths.items():
        if not path.endswith((".o", ".obj", ".pch", ".gch")) or not _CMAKE_OBJECT_OWNER.search(path):
            continue
        dependencies = prerequisites.get(node, ())
        # CMake models a companion MSVC PCH as a phony node for the object
        # that creates it. Ninja stores include dependencies on the object.
        if (path.endswith(".pch") and rules.get(node) == "phony" and len(dependencies) == 1
                and paths.get(dependencies[0]) == path.removesuffix(".pch") + ".obj"):
            pch_side_outputs.append(path)
            continue
        producers = [node, *dependencies]
        inputs[path] = [
            paths[source] for producer in producers
            if "_COMPILER__" in rules.get(producer, "")
            for source in prerequisites.get(producer, ())
            if source in paths and Path(paths[source]).suffix.lower() in suffixes
        ]
    return inputs, pch_side_outputs


def _ninja_manifest_path(path: str) -> str:
    if re.search(r"[\r\n\t|#]", path):
        raise ValueError(f"unsupported path in a Ninja manifest: {path!r}")
    return path.replace("$", "$$").replace(" ", "$ ").replace(":", "$:")


def _ninja_objects_are_current(directory: Path, ninja: Path, outputs: Sequence[str]) -> bool:
    """Ask Ninja to verify commands and inputs against its build and dependency logs."""
    try:
        inputs = " ".join(_ninja_manifest_path(output) for output in outputs)
    except ValueError:
        return False
    target = "__horo_compile_impact_probe__"
    with tempfile.TemporaryDirectory(prefix="horo-impact-probe-") as temporary:
        manifest = Path(temporary) / "probe.ninja"
        # The caller refreshed build.ninja. A distinct entry point lets a dry run
        # reach the requested objects instead of simulating CMake regeneration.
        manifest.write_text(f"include build.ninja\nbuild {target}: phony {inputs}\n", encoding="utf-8")
        probe = subprocess.run([str(ninja), "-f", str(manifest), "-n", target], cwd=directory, check=False,
                               capture_output=True, encoding="utf-8", errors="replace")
    return probe.returncode == 0 and not probe.stderr.strip() and probe.stdout.strip() == "ninja: no work to do."


def _impact_pch_consumers(graph: str, selected: set[str], pch_side_outputs: Sequence[str],
                          objects: Mapping[str, Sequence[str]]) -> set[str]:
    """Include compile outputs downstream of a rebuilt precompiled header."""
    headers = {path for path in selected if path.endswith((".pch", ".gch"))}
    headers.update(path for path in pch_side_outputs if path.removesuffix(".pch") + ".obj" in selected)
    if not headers:
        return set()
    paths, _, dependents = _parse_ninja_impact_graph(graph)
    pending = [node for node, path in paths.items() if path in headers]
    visited = set()
    consumers = set()
    while pending:
        node = pending.pop()
        if node in visited:
            continue
        visited.add(node)
        if (path := paths.get(node)) is not None and path in objects:
            consumers.add(path)
        pending.extend(dependents.get(node, ()))
    return consumers


def _impact_header_outputs(directory: Path, ninja: Path, graph: str,
                           supplied_headers: Sequence[Path], *, target_scoped: bool = False,
                           selected_sources: Iterable[str] = (),
                           snapshot_manifest: Path | None = None,
                           record_dependency: Callable[[str, str], None] | None = None) -> dict[Path, set[str]]:
    """Select header consumers when complete records establish coverage outside the build selection.

    The optional observer receives compiler inputs while traversing the records.
    Use its observations only after verification returns successfully.
    """
    canonical_paths: dict[Path | str, str] = {}

    def normalized(path: Path | str) -> str:
        if path not in canonical_paths:
            canonical_paths[path] = os.path.normcase((directory / path).resolve())
        return canonical_paths[path]

    changed: dict[str, Path] = {}
    checkout = REPOSITORY_ROOT.resolve()
    for header in supplied_headers:
        path = (checkout / header).resolve()
        if not path.is_relative_to(checkout) or not path.is_file():
            raise ValueError(f"header is not a file in this checkout: {header}")
        changed[normalized(path)] = header

    inputs, pch_side_outputs = _impact_compile_inputs(graph)
    if not inputs:
        raise ValueError("configured profile has no compiler outputs to verify header coverage")
    remaining = {os.path.normcase(path): path for path in inputs}
    selected_outputs = set(selected_sources)
    outputs = {header: set() for header in supplied_headers}
    timestamps: dict[str, int] = {}
    stale: dict[str, str] = {}

    def timestamp(path: str) -> int:
        if path not in timestamps:
            timestamps[path] = Path(path).stat().st_mtime_ns
        return timestamps[path]

    def check_input(path: str, object_path: str, compiled_at: int) -> None:
        if object_path in selected_outputs or object_path in stale:
            return
        try:
            dependency = normalized(path)
            if dependency not in changed and timestamp(dependency) > compiled_at:
                stale[object_path] = f"compiler record predates {path} for {object_path}"
        except OSError as error:
            stale[object_path] = f"compiler dependency freshness could not be verified for {object_path} at {path}: {error}"

    current = None
    compiled_at = 0
    older_records: set[str] = set()
    try:
        for path in pch_side_outputs:
            if not (directory / path).is_file():
                raise ValueError(f"configured precompiled header is missing: {path}")
        manifests = [Path(normalized(file)) for file in ("build.ninja", "CMakeFiles/rules.ninja")]
        manifest_times = [timestamp(str(path)) for path in manifests]
        configured_at = max(manifest_times)
        dependency_targets = list(inputs) if target_scoped else []
        for line in _ninja_dependency_lines(directory, ninja, dependency_targets, snapshot_manifest):
            if not line.startswith("    "):
                path, marker, status = line.rstrip().partition(": #deps ")
                key = os.path.normcase(path.replace("\\", "/"))
                current = remaining.pop(key, None) if marker and status.endswith("(VALID)") else None
                if current is not None:
                    if not inputs[current]:
                        raise ValueError(f"cannot establish primary compiler input for {current}")
                    try:
                        compiled_at = timestamp(normalized(current))
                    except OSError as error:
                        stale[current] = f"compiler output freshness could not be verified for {current}: {error}"
                        continue
                    if compiled_at < configured_at:
                        older_records.add(current)
                    for source in inputs[current]:
                        check_input(source, current, compiled_at)
                continue
            if current is None:
                continue
            dependency = line[4:].rstrip("\r\n")
            canonical_dependency = normalized(dependency)
            if record_dependency is not None:
                record_dependency(current, canonical_dependency)
            if header := changed.get(canonical_dependency):
                outputs[header].add(current)
                selected_outputs.add(current)
            else:
                check_input(dependency, current, compiled_at)

        # The compile selection is the union of the supplied sources and header
        # consumers. Only objects outside that union need renewed proof of coverage.
        for consumers in outputs.values():
            consumers.update(_impact_pch_consumers(graph, consumers, pch_side_outputs, inputs))
            selected_outputs.update(consumers)
        unselected_stale = {path: reason for path, reason in stale.items() if path not in selected_outputs}
        unverified = set(unselected_stale)
        reason = next(iter(unselected_stale.values()), "")
        unselected = sorted(older_records.difference(selected_outputs, unverified))
        # Older records need a Ninja dry run, which can create build outputs
        # such as response files even when it does not run commands.
        if unselected and (snapshot_manifest or not _ninja_objects_are_current(directory, ninja, unselected)):
            unverified.update(unselected)
            reason = reason or ("compiler record predates the configured Ninja graph and Ninja could not verify current "
                                f"commands and inputs among {len(unselected)} unselected outputs")
        if [path.stat().st_mtime_ns for path in manifests] != manifest_times:
            raise ValueError("configured Ninja graph changed during compiler dependency verification")
    except OSError as error:
        raise ValueError(f"compiler dependency freshness could not be verified: {error}") from error

    unrecorded = set(remaining.values()).difference(selected_outputs)
    if unrecorded:
        unverified.update(unrecorded)
        reason = reason or f"valid compiler dependency records are missing for {len(unrecorded)} of {len(inputs)} outputs"
    if unverified:
        recovery_outputs = selected_outputs | unverified
        recovery_outputs.update(_impact_pch_consumers(graph, recovery_outputs, pch_side_outputs, inputs))
        raise _UnverifiedCompilerCoverage(reason, recovery_outputs)
    if not target_scoped:
        missing = [str(header) for header, consumers in outputs.items() if not consumers]
        if missing:
            raise ValueError(f"no configured consumers recorded for {', '.join(missing)}")
    return outputs


def _refresh_impact_ninja(directory: Path, cache: Mapping[str, str]) -> Path:
    """Refresh the configured Ninja manifest before resolving object paths."""
    if _cmake_enabled(cache.get("CMAKE_SUPPRESS_REGENERATION", "")):
        raise ValueError("automatic CMake regeneration is disabled for this build")
    ninja = _configured_ninja(cache, single_config=True)
    # Ninja refreshes its manifest before CMake's built-in help target.
    # Requesting the manifest itself repeats its forced glob checks.
    for target in ("help", "build.ninja"):
        refreshed = subprocess.run([str(ninja), target], cwd=directory, check=False,
                                   capture_output=True, encoding="utf-8", errors="replace")
        if not refreshed.returncode:
            return ninja
        if target != "help" or "ninja: error: unknown target 'help'" not in refreshed.stderr:
            break
    diagnostic = "\n".join(filter(None, (refreshed.stdout.strip(), refreshed.stderr.strip())))
    raise ValueError(diagnostic or "Ninja could not refresh the graph")


def _compile_impact_fallback(directory: Path, cache: Mapping[str, str], target: str, jobs: int) -> int:
    """Compile the selected target's prerequisites without requesting its link edge."""
    ninja = _refresh_impact_ninja(directory, cache)
    graph = subprocess.check_output([str(ninja), "-t", "graph", target], cwd=directory,
                                    encoding="utf-8", errors="replace")
    outputs = sorted(_ninja_object_paths(graph, include_pch=True))
    if not outputs:
        raise ValueError(f"fallback target {target} has no recognized CMake compile outputs")
    print(f"Compiling fallback target {target} without linking affected consumers", flush=True)
    return _compile_ninja_outputs(directory, ninja, outputs, jobs)


def _resolve_configured_impact(directory: Path, cache: Mapping[str, str], paths: Sequence[Path],
                               plan: BuildImpactPlan, *, compile_only: bool = False,
                               snapshot_manifest: Path | None = None) -> None:
    """Populate a plan from a refreshed graph or a read-only configured graph."""
    if _cmake_enabled(cache.get("CMAKE_SUPPRESS_REGENERATION", "")):
        plan.reasons.append("automatic CMake regeneration is disabled for this build")
        return

    ninja = (_configured_ninja(cache, single_config=True) if snapshot_manifest
             else _refresh_impact_ninja(directory, cache))

    headers = [path for path in paths if path.suffix.lower() in _HEADER_SUFFIXES]
    try:
        units = {path: _checked_checkout_source(path) for path in paths if path not in headers}
        queried = _query_ninja_compile_outputs(directory, ninja, units, snapshot_manifest)
    except ValueError as error:
        plan.reasons.append(str(error))
        return
    graph = ""
    if headers or not compile_only or plan.within_targets:
        graph = subprocess.check_output([str(ninja), "-t", "graph", *(plan.within_targets or ("all",))], cwd=directory,
                                        encoding="utf-8", errors="replace")
    allowed_outputs = _ninja_object_paths(graph) if plan.within_targets else None
    if allowed_outputs is not None and not allowed_outputs:
        plan.reasons.append(f"no recognized CMake compile outputs for {', '.join(plan.within_targets)}")
        return
    selected_sources: set[str] = set()
    for path, source_outputs in queried.items():
        if allowed_outputs is not None:
            source_outputs = sorted(allowed_outputs.intersection(source_outputs))
        if source_outputs:
            selected_sources.update(source_outputs)
            plan.owners[path.as_posix()] = _source_output_targets(source_outputs)

    outputs = set(selected_sources)
    try:
        if headers:
            header_outputs = _impact_header_outputs(directory, ninja, graph, headers,
                                                    target_scoped=bool(plan.within_targets),
                                                    selected_sources=selected_sources,
                                                    snapshot_manifest=snapshot_manifest)
            for header, consumers in header_outputs.items():
                if consumers:
                    outputs.update(consumers)
                    plan.owners[header.as_posix()] = _source_output_targets(consumers)
        plan.compile_outputs = sorted(outputs)
        if compile_only or not plan.compile_outputs:
            return
        (plan.executable_consumers, plan.loadable_library_consumers,
         plan.executable_artifacts) = _impact_graph_consumers(graph, plan.compile_outputs, cache.get("CMAKE_BUILD_TYPE", ""))
    except _UnverifiedCompilerCoverage as error:
        plan.reasons.append(str(error))
        if allowed_outputs and allowed_outputs.difference(error.compile_outputs):
            plan.fallback_compile_outputs = error.compile_outputs
        return
    except ValueError as error:
        plan.reasons.append(str(error))
        return
    owners = {owner for group in plan.owners.values() for owner in group}
    plan.build_targets = sorted(owners.union(plan.executable_consumers, plan.loadable_library_consumers))


def _impact_test_indices(directory: Path, model: Mapping[str, Any], artifacts: Sequence[str],
                         *, require_all_executables: bool = False) -> list[int]:
    """Match direct CTest commands by executable path in the ordered discovery model."""
    if model.get("kind") != "ctestInfo" or not isinstance(model.get("tests"), list):
        raise ValueError("CTest did not return a recognizable test inventory")
    executables = {(directory / path).resolve(): path for path in artifacts}
    indices = []
    tested = set()
    for index, test in enumerate(model["tests"], start=1):
        command = test.get("command", ())
        if not command:
            continue
        executable = (directory / command[0]).resolve()
        if executable not in executables:
            continue
        properties = {prop["name"]: prop["value"] for prop in test.get("properties", ())}
        if "gui" in properties.get("LABELS", ()) or properties.get("DISABLED") is True:
            continue
        indices.append(index)
        tested.add(executable)
    if require_all_executables and (missing := executables.keys() - tested):
        paths = ", ".join(sorted(executables[path] for path in missing))
        raise ValueError(f"no eligible CTest cases for affected executables: {paths}")
    return indices


def _run_impact_tests(directory: Path, cache: Mapping[str, str], plan: BuildImpactPlan,
                      fallback_label: str | None, *, test_preset: str | None = None,
                      full_profile: bool = False, require_all_executables: bool = False) -> int:
    ctest = cache.get("CMAKE_CTEST_COMMAND") or "ctest"
    command = [ctest, "--test-dir", str(directory)]
    if test_preset:
        command.extend(["--preset", test_preset])
    run = [*command, "--output-on-failure", "--no-tests=error"]
    if fallback_label:
        return execute_subprocess([*run, "-L", f"^{re.escape(fallback_label)}$", "-LE", "^gui$"])
    if full_profile:
        return execute_subprocess(run)
    # An index file keeps the argument list bounded and supports the minimum CMake version.
    with tempfile.TemporaryDirectory(prefix="horo-impact-") as temporary:
        scratch = Path(temporary)
        # CTest may write the preset's JUnit report even during discovery.
        discovery_output = ["--output-junit", str(scratch / "discovery.xml")] if test_preset else []
        result = subprocess.check_output([*command, *discovery_output, "--show-only=json-v1"], cwd=REPOSITORY_ROOT,
                                         encoding="utf-8", errors="replace")
        indices = _impact_test_indices(directory, json.loads(result), plan.executable_artifacts,
                                       require_all_executables=require_all_executables)
        if not indices:
            raise ValueError("no eligible CTest cases directly use the affected executables")
        selection = scratch / "ctest-indices.txt"
        selection.write_text("0,0,0," + ",".join(map(str, indices)) + "\n", encoding="ascii")
        print(f"Running {len(indices)} affected CTest cases...", flush=True)
        return execute_subprocess([*run, "-I", str(selection)])


def _impact_reference_comparison(directory: Path, cache: Mapping[str, str], selected: Sequence[str],
                                 reference: str) -> dict[str, str | int]:
    ninja = _configured_ninja(cache, single_config=True)

    def objects(targets: Sequence[str]) -> set[str]:
        graph = subprocess.check_output([str(ninja), "-t", "graph", *targets], cwd=directory,
                                        encoding="utf-8", errors="replace")
        return _ninja_object_paths(graph)

    baseline = objects([reference])
    impacted = objects(selected) if selected else set()
    return {
        "reference_target": reference,
        "reference_objects": len(baseline),
        "affected_objects": len(impacted),
        "shared_objects": len(impacted & baseline),
        "reference_only_objects": len(baseline - impacted),
        "affected_only_objects": len(impacted - baseline),
    }


def _impact_compile_graph(directory: Path, outputs: Sequence[str]) -> dict[str, Any]:
    """Count the CMake objects in the selected Ninja object graph, including order-only prerequisites."""
    objects: set[str] = set()
    if outputs:
        ninja = _configured_ninja(_configured_build_cache(directory), single_config=True)
        command = [str(ninja), "-t", "graph"]
        for batch in _ninja_target_batches(command, outputs):
            graph = subprocess.check_output([*command, *batch], cwd=directory, encoding="utf-8", errors="replace")
            objects.update(_ninja_object_paths(graph))

    selected = {output.replace("\\", "/") for output in outputs}
    prerequisites = objects - selected
    owners = Counter(match.group(1) for path in prerequisites if (match := _CMAKE_OBJECT_OWNER.search(path)))
    return {
        "selected_objects": len(objects & selected),
        "prerequisite_objects": len(prerequisites),
        "prerequisite_objects_by_owner": dict(sorted(owners.items())),
    }


def _impact_has_tests(directory: Path, cache: Mapping[str, str]) -> bool:
    return _cmake_enabled(cache.get("BUILD_TESTING", "")) and (directory / "CTestTestfile.cmake").is_file()


def _configure_impact_module(directory: Path, flag: str, cache: Mapping[str, str], *, test: bool) -> None:
    """Prepare a module graph without building any of its targets."""
    if not cache:
        command = configure_command(directory, testing=True, isolated_profile=flag)
    else:
        _configured_ninja(cache, single_config=True)
        needs_tests = test and not _impact_has_tests(directory, cache)
        if not needs_tests and all((directory / file).is_file() for file in ("build.ninja", "CMakeFiles/rules.ninja")):
            return
        command = [cache.get("CMAKE_COMMAND") or "cmake", "-S", str(REPOSITORY_ROOT), "-B", str(directory)]
        if needs_tests:
            command.append("-DBUILD_TESTING=ON")
    result = subprocess.run(command, cwd=REPOSITORY_ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            encoding="utf-8", errors="replace", check=False)
    print(result.stdout, end="", file=sys.stderr)
    result.check_returncode()


def _configured_forwarded_headers(directory: Path, *, required: bool = False) -> set[str]:
    """Read the source paths staged by the current CMake configuration."""
    inventory = directory / _FORWARDED_HEADER_INVENTORY
    try:
        return {os.path.normcase(line) for line in inventory.read_text(encoding="utf-8").splitlines() if line}
    except FileNotFoundError:
        if required:
            raise ValueError(f"missing staged header inventory in {directory}") from None
        return set()


def _configured_module_source_owners(directory: Path, graph: str, requested: Iterable[str]) -> dict[str, set[str]]:
    """Find exact compiler target names for the requested source paths."""
    owners: dict[str, set[str]] = {source: set() for source in requested}
    if len(owners) == 1:
        filename = os.path.basename(next(iter(owners)))
        # A matching source label must contain its filename. Resolve possible
        # matches through the exact dependency graph, including name collisions.
        if filename not in os.path.normcase(graph):
            return owners

    inputs, _ = _impact_compile_inputs(graph)
    for output, paths in inputs.items():
        owner = _CMAKE_OBJECT_OWNER.search(output)
        if owner is None:
            continue
        for path in paths:
            source = os.path.normcase(os.path.abspath(directory / path))
            if source in owners:
                owners[source].add(owner.group(1))
    return owners


def _prefer_impact_module_owners(matches: dict[Path, set[str]],
                                 candidates: Mapping[Path, Mapping[str, frozenset[str]]]) -> dict[Path, frozenset[str]]:
    """Prefer the declared owner profile only for equivalent compile target sets."""
    expected = {}
    for path, modules in candidates.items():
        sets = set(modules.values())
        if len(modules) < 2 or len(sets) != 1:
            continue
        owners = sets.pop()
        preferred = [module for module in modules if owners <= _MODULE_IMPACT_OWNERS.get(module, frozenset())]
        if len(preferred) == 1:
            matches[path] = {preferred[0]}
            expected[path] = owners
    return expected


def _ninja_regeneration_inputs(graph: str, stamp: str) -> tuple[list[str], int] | None:
    """Recognize a manifest whose only generated input is the inventory check."""
    paths, rules, dependents = _parse_ninja_impact_graph(graph, strict=True)
    prerequisites = _ninja_impact_prerequisites(dependents)
    manifest = next((node for node, path in paths.items() if path == "build.ninja"), None)
    producers = prerequisites.get(manifest, ()) if manifest else ()
    if len(producers) != 1:
        return None
    generator = producers[0]
    if rules.get(generator) != "RERUN_CMAKE":
        return None

    inputs = []
    for node in prerequisites.get(generator, ()):
        path = paths.get(node)
        if not path or node in rules:
            return None
        producers = prerequisites.get(node, ())
        if producers or path == stamp:
            expected_rule = "CUSTOM_COMMAND" if path == stamp else "phony"
            if len(producers) != 1 or rules.get(producers[0]) != expected_rule or prerequisites.get(producers[0]):
                return None
        inputs.append(path)
    if stamp not in inputs or "CMakeCache.txt" not in inputs:
        return None
    return inputs, len(dependents[generator])


@dataclass(frozen=True)
class _ImpactPublicHeaderInventory:
    cmake: str
    receipt: bytes
    stamp: bytes


def _current_impact_header_inventory(directory: Path, ninja: Path, cache: Mapping[str, str],
                                     verified: _ImpactPublicHeaderInventory | None) -> _ImpactPublicHeaderInventory | None:
    """Check whether CMake would reuse the verified inventory and keep this manifest."""
    stamp = Path(cache.get(_NINJA_PUBLIC_HEADER_CHECK, ""))
    cmake = cache.get("CMAKE_COMMAND", "")
    if not stamp.parts or stamp.anchor or ".." in stamp.parts or not cmake:
        return None
    try:
        include_root = directory / "target-includes"
        receipt = (include_root / "public-header-inventory.cache").read_bytes()
        stamp_contents = (directory / stamp).read_bytes()
        inventory = _ImpactPublicHeaderInventory(cmake, receipt, stamp_contents)
        if not receipt or stamp_contents not in (b"valid\n", b"valid\r\n"):
            return None
        if (verified is not None and inventory != verified) or not (include_root / "public-headers.txt").is_file():
            return None

        manifest = directory / "build.ninja"
        manifest_time = manifest.stat().st_mtime_ns
        graph = subprocess.check_output([str(ninja), "-t", "graph", "build.ninja"], cwd=directory,
                                        encoding="utf-8", errors="strict", stderr=subprocess.DEVNULL)
        regeneration = _ninja_regeneration_inputs(graph, stamp.as_posix())
        if not regeneration:
            return None
        inputs, output_count = regeneration
        oldest_output = manifest_time
        if output_count > 1:
            # CMake can regenerate several files together. Ninja's DOT tool
            # may leave sibling output IDs unlabeled, so query the rule itself.
            output = subprocess.check_output([str(ninja), "-t", "targets", "rule", "RERUN_CMAKE"], cwd=directory,
                                             encoding="utf-8", errors="strict", stderr=subprocess.DEVNULL)
            outputs = set(output.splitlines())
            if len(outputs) != output_count or "build.ninja" not in outputs:
                return None
            oldest_output = min((directory / path).stat().st_mtime_ns for path in outputs)
        for path in inputs:
            input_file = (directory / path).stat()
            if not stat.S_ISREG(input_file.st_mode) or input_file.st_mtime_ns > oldest_output:
                return None
        return inventory if manifest.stat().st_mtime_ns == manifest_time else None
    except (OSError, ValueError, subprocess.CalledProcessError):
        return None


def _configured_impact_module_profiles(snapshot: _ImpactSnapshot | None) -> Iterator[tuple[str, Path, dict[str, str]]]:
    """Collect configured profiles and register snapshot inputs on the caller's thread."""
    if snapshot:
        # Unselected or newly configured profiles can change the owner choice.
        for module in _MODULE_BUILDS:
            snapshot.watch(REPOSITORY_ROOT / "build" / "modules" / module)
    for module in _MODULE_BUILDS:
        try:
            directory, cache = _module_build_directory(module, None)
        except ValueError:
            continue
        except OSError:
            if snapshot:
                raise
            continue
        if (cache.get("CMAKE_GENERATOR") != "Ninja" or not (directory / "build.ninja").is_file()
                or _cmake_enabled(cache.get("CMAKE_SUPPRESS_REGENERATION", ""))):
            continue
        if snapshot:
            try:
                snapshot.require_graph(directory)
            except (OSError, ValueError) as error:
                raise ValueError(f"cannot verify the configured {module} graph; select --module NAME or -B explicitly: {error}") from error
        yield module, directory, cache


def _verified_impact_module_graph(profile: tuple[str, Path, dict[str, str]], *, read_only: bool,
                                  inventory: _ImpactPublicHeaderInventory | None) -> tuple[str, Path, Path]:
    module, directory, cache = profile
    try:
        ninja = _configured_ninja(cache, single_config=True)
        if not read_only and (inventory is None or _current_impact_header_inventory(directory, ninja, cache, inventory) is None):
            ninja = _refresh_impact_ninja(directory, cache)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        raise ValueError(f"cannot verify the configured {module} graph; select --module NAME or -B explicitly: {error}") from error
    return module, directory, ninja


def _scan_impact_module_profiles(
    scan: Callable[[tuple[str, Path, Path]], tuple[str, set[str], dict[str, set[str]]]],
    snapshot: _ImpactSnapshot | None, jobs: int,
) -> Iterator[tuple[str, set[str], dict[str, set[str]]]]:
    """Verify one inventory first, then share a worker budget across independent profile checks."""
    configured = iter(list(_configured_impact_module_profiles(snapshot)))
    read_only = snapshot is not None
    inventory = None
    if not read_only:
        # Establish a reusable inventory receipt before letting other profiles
        # check it concurrently. Legacy profiles still get their own full refresh.
        for profile in configured:
            graph = _verified_impact_module_graph(profile, read_only=False, inventory=None)
            _, directory, ninja = graph
            inventory = _current_impact_header_inventory(directory, ninja, _configured_build_cache(directory), None)
            yield scan(graph)
            if inventory is not None:
                break

    def probe(profile: tuple[str, Path, dict[str, str]]) -> tuple[str, set[str], dict[str, set[str]]]:
        return scan(_verified_impact_module_graph(profile, read_only=read_only, inventory=inventory))

    workers = min(2, jobs) if read_only else jobs
    profiles = list(configured)
    if workers <= 1 or len(profiles) <= 1:
        yield from map(probe, profiles)
        return
    # Each worker refreshes and reads one build directory at a time. The
    # caller retains the build lease until every active worker has finished.
    with ThreadPoolExecutor(max_workers=workers) as executor:
        pending = [executor.submit(probe, profile) for profile in profiles]
        try:
            for result in pending:
                yield result.result()
        finally:
            for result in pending:
                result.cancel()


def _configured_impact_scope_graph(directory: Path, ninja: Path, boundaries: Sequence[str]) -> str | None:
    """Read compile prerequisites, or return None for an absent requested target."""
    graph = subprocess.run([str(ninja), "-t", "graph", *(boundaries or ("all",))], cwd=directory,
                           capture_output=True, encoding="utf-8", errors="replace", check=False)
    if not graph.returncode:
        return graph.stdout

    diagnostic = graph.stderr.strip()
    missing_target = re.fullmatch(r"ninja: error: unknown target '([^']+)'(?:, did you mean '.*'\?)?", diagnostic)
    if missing_target and missing_target[1] in boundaries:
        return None
    raise ValueError(diagnostic or "Ninja could not read the configured compile graph")


def _route_impact_modules(
    sources: Sequence[Path], snapshot: _ImpactSnapshot | None = None, *, jobs: int, product_graph: bool = False,
    within_targets: Sequence[str] = (),
) -> tuple[dict[str | None, list[Path]], dict[Path, frozenset[str]]]:
    """Group inputs by configured ownership, staged visibility and requested target boundaries."""
    supported = _TRANSLATION_UNIT_SUFFIXES | _HEADER_SUFFIXES
    native_sources = [path for path in sources if path.suffix.lower() in supported]
    if not product_graph and len(native_sources) != len(sources):
        unsupported = [path.as_posix() for path in sources if path.suffix.lower() not in supported]
        raise ValueError(f"select --module NAME or -B for these inputs: {', '.join(unsupported)}")
    if not sources:
        return {}, {}
    if not native_sources:
        return {None: list(sources)}, {}
    matches: dict[Path, set[str]] = {path: set() for path in native_sources}
    checkout = REPOSITORY_ROOT.resolve()
    units: dict[Path, str] = {}
    headers: dict[Path, str] = {}
    for path in native_sources:
        canonical = _checked_checkout_source(path)
        if path.suffix.lower() in _HEADER_SUFFIXES:
            headers[path] = os.path.normcase(canonical.relative_to(checkout))
        else:
            units[path] = os.path.normcase(canonical)

    requested_boundaries = set(within_targets)
    header_paths = set(headers.values())

    def scan(profile: tuple[str, Path, Path]) -> tuple[str, set[str], dict[str, set[str]]]:
        module, directory, ninja = profile
        try:
            staged = _configured_forwarded_headers(directory, required=snapshot is not None) if headers else set()
            configured = {}
            if units:
                graph = _configured_impact_scope_graph(directory, ninja, within_targets)
                if graph is None:
                    return module, set(), {}
                configured = _configured_module_source_owners(directory, graph, units.values())
            if requested_boundaries and (not staged.isdisjoint(header_paths) or any(configured.values())):
                if requested_boundaries.difference(_configured_ninja_targets(directory, ninja)):
                    return module, set(), {}
            return module, staged, configured
        except (OSError, ValueError, subprocess.CalledProcessError) as error:
            raise ValueError(f"cannot verify the configured {module} graph; select --module NAME or -B explicitly: {error}") from error

    candidates: dict[Path, dict[str, frozenset[str]]] = {path: {} for path in units}
    for module, staged, configured in _scan_impact_module_profiles(scan, snapshot, jobs):
        for path, source in headers.items():
            if source in staged:
                matches[path].add(module)
        for path, source in units.items():
            if owners := configured.get(source):
                matches[path].add(module)
                candidates[path][module] = frozenset(owners)

    remaining = [path for path in sources if not matches.get(path)]
    if remaining and not product_graph:
        path = remaining[0]
        if within_targets:
            boundaries = ", ".join(within_targets)
            raise ValueError(f"no configured module covers {path.as_posix()} with all requested targets ({boundaries}); "
                             "select --module NAME or -B explicitly")
        if path in headers:
            raise ValueError(f"no configured module stages {path.as_posix()}; select --module NAME or -B explicitly")
        raise ValueError(f"no configured module covers {path}; select --module NAME or -B explicitly")

    matches = {path: modules for path, modules in matches.items() if modules}
    # Whole-profile owners cannot establish equivalent compile scope within a boundary.
    expected = {} if within_targets else _prefer_impact_module_owners(matches, candidates)
    common = set.intersection(*matches.values()) if matches else set()
    groups: dict[str | None, list[Path]] = {}
    if len(common) == 1:
        groups[common.pop()] = list(matches)
    elif common:
        raise ValueError(f"multiple configured modules cover the supplied sources: {', '.join(sorted(common))}; select --module NAME")
    else:
        for path, modules in matches.items():
            if len(modules) != 1:
                raise ValueError(f"multiple configured modules cover {path}: {', '.join(sorted(modules))}; select --module NAME")
            groups.setdefault(modules.pop(), []).append(path)
    if remaining:
        groups[None] = remaining
    return groups, expected


def _execute_build_impact(directory: Path, plan: BuildImpactPlan, *, compile_only: bool, test: bool, jobs: int,
                          fallback_target: str | None, fallback_label: str | None, test_preset: str | None,
                          require_all_executables: bool) -> int:
    if plan.reasons:
        print(json.dumps(plan.report(), indent=2), file=sys.stderr)
        if compile_only:
            if fallback_target:
                cache = _configured_build_cache(directory)
                if plan.within_targets == (fallback_target,) and plan.fallback_compile_outputs:
                    ninja = _configured_ninja(cache, single_config=True)
                    print(f"Compiling fallback target {fallback_target} using the available dependency records", flush=True)
                    return _compile_ninja_outputs(directory, ninja, plan.fallback_compile_outputs, jobs)
                return _compile_impact_fallback(directory, cache, fallback_target, jobs)
            print("error: exact compile scope is unresolved; supply --fallback-target to compile a known graph",
                  file=sys.stderr)
            return 2
        if not fallback_target:
            print("error: full-profile build required; supply --fallback-target", file=sys.stderr)
            return 2
        if test and not (fallback_label or test_preset):
            print("error: full-profile test scope requires --fallback-label or --test-preset", file=sys.stderr)
            return 2
    if compile_only and plan.compile_outputs:
        ninja = _configured_ninja(_configured_build_cache(directory), single_config=True)
        return _compile_ninja_outputs(directory, ninja, plan.compile_outputs, jobs)
    targets = [fallback_target] if plan.reasons and fallback_target else plan.build_targets
    if not targets:
        if require_all_executables:
            raise ValueError("no affected targets in the focused test plan")
        scope = ", ".join(plan.within_targets)
        print(f"No changes affect {scope} in this build." if scope else "No changed build inputs.")
        return 0
    cache = _configured_build_cache(directory)
    if test and not _impact_has_tests(directory, cache):
        raise ValueError("impact --test requires a configured CTest directory with BUILD_TESTING enabled")
    print(f"Building {'fallback' if plan.reasons else 'affected'} targets: {', '.join(targets)}", flush=True)
    status = _invoke_configured_build(directory, cache, targets, jobs)
    if status or not test:
        return status
    return _run_impact_tests(directory, cache, plan, fallback_label if plan.reasons else None,
                             test_preset=test_preset, full_profile=bool(plan.reasons),
                             require_all_executables=require_all_executables)


def run_build_impact(build_directory: Path | None, *, base: str | None, sources: Sequence[Path], dirty: bool = False,
                     build: bool = False, test: bool = False, fallback_target: str | None = None,
                     fallback_label: str | None = None, test_preset: str | None = None,
                     require_all_executables: bool = False,
                     compare_target: str | None = None, compile_only: bool = False, compile_graph: bool = False,
                     within_targets: Sequence[str] = (), jobs: int = 2, module: str | None = None) -> int:
    """Plan changed-file targets, using a snapshot only for a contended report."""
    executing = build or test or compile_only
    try:
        with _impact_lease(executing=executing) as snapshot:
            automatic = module == "auto"
            if not module and build_directory is None:
                raise ValueError("impact requires -B or --module")
            git_base = None if dirty else base or "origin/main"
            paths = list(dict.fromkeys(sources)) if sources else _impact_git_paths(git_base)
            documentation = _impact_documentation(paths)
            if automatic:
                routes, expected_owners = _route_impact_modules(
                    [path for path in paths if path not in documentation], snapshot, jobs=jobs,
                    product_graph=build_directory is not None, within_targets=within_targets,
                )
            else:
                routes, expected_owners = {module: paths}, {}
            if len(routes) != 1 and compare_target:
                raise ValueError("--compare-target requires one graph; select --module NAME or use -B without --module auto")
            plans = []
            reports = []
            for name, group in routes.items():
                output_override = None if automatic and name else build_directory
                if snapshot:
                    snapshot.watch(output_override or REPOSITORY_ROOT / "build" / "modules" / name)
                if name:
                    directory, module_cache = _module_build_directory(name, output_override)
                else:
                    assert build_directory is not None
                    directory, module_cache = build_directory.resolve(), {}
                product = automatic and name is None
                group_docs = documentation.intersection(group)
                build_paths = [path for path in group if path not in group_docs]
                plan = BuildImpactPlan(
                    files=[path.as_posix() for path in group],
                    within_targets=tuple(within_targets),
                    documentation=sorted(path.as_posix() for path in group_docs),
                    reasons=[f"{path.as_posix()}: requires configured-profile validation"
                             for path in build_paths if path.suffix.lower() not in (_TRANSLATION_UNIT_SUFFIXES | _HEADER_SUFFIXES)],
                )
                needs_graph = not plan.reasons and (build_paths or compare_target)
                needs_fallback = plan.reasons and fallback_target and executing
                if snapshot and (needs_graph or product):
                    snapshot.require_graph(directory)
                elif name and (needs_graph or needs_fallback):
                    flag, _ = _MODULE_BUILDS[name]
                    _configure_impact_module(directory, flag, module_cache, test=test)
                if product:
                    product_cache = _configured_build_cache(directory)
                    if any(_cmake_enabled(product_cache.get(flag, "")) for flag in _ISOLATED_BUILD_FLAGS):
                        raise ValueError(f"{directory} is configured for an isolated module; choose a product build directory")
                    ninja = _configured_ninja(product_cache, single_config=True)
                    if within_targets:
                        if not snapshot:
                            ninja = _refresh_impact_ninja(directory, product_cache)
                        missing = set(within_targets).difference(_configured_ninja_targets(directory, ninja))
                        if missing:
                            raise ValueError(f"configured product graph lacks requested targets ({', '.join(sorted(missing))})")
                    if test and not _impact_has_tests(directory, product_cache):
                        raise ValueError("impact --test requires a configured CTest directory with BUILD_TESTING enabled")
                    print(f"Selected configured product build: {directory}", file=sys.stderr)
                elif automatic:
                    print(f"Selected configured module: {name}", file=sys.stderr)
                if build_paths and not plan.reasons:
                    manifest = nullcontext()
                    if snapshot:
                        include_logs = any(path.suffix.lower() in _HEADER_SUFFIXES for path in build_paths)
                        if include_logs:
                            snapshot.watch(directory, _NINJA_LOG_FILES)
                        manifest = _impact_snapshot_manifest(directory, include_logs=include_logs)
                    with manifest as snapshot_manifest:
                        _resolve_configured_impact(directory, _configured_build_cache(directory), build_paths, plan,
                                                   compile_only=compile_only, snapshot_manifest=snapshot_manifest)
                    for path in build_paths:
                        if path in expected_owners and expected_owners[path] != set(plan.owners.get(path.as_posix(), ())):
                            stage = "snapshot read" if snapshot else "graph refresh"
                            plan.reasons.append(f"compiler ownership changed for {path.as_posix()} during {stage}")
                    if snapshot and plan.reasons:
                        raise ValueError(f"configured graph snapshot cannot establish impact for {directory}. "
                                         f"{'. '.join(plan.reasons)}. Retry after the active build")
                plans.append((directory, plan))
                report = plan.report()
                if automatic:
                    report["module"] = name
                    if build_directory is not None:
                        report["build_directory"] = str(directory)
                if not executing and not plan.reasons:
                    if compare_target:
                        report["comparison"] = _impact_reference_comparison(
                            directory, _configured_build_cache(directory), plan.build_targets, compare_target)
                    if compile_graph:
                        report["compile_graph"] = _impact_compile_graph(directory, plan.compile_outputs)
                reports.append(report)
            unresolved = any(plan.reasons for _, plan in plans)
            report = reports[0] if len(reports) == 1 else {
                "scope": "unresolved" if unresolved else "focused",
                "modules": reports,
            }
            if automatic:
                report["files"] = [path.as_posix() for path in paths]
                report["documentation"] = sorted(path.as_posix() for path in documentation)
            if not executing:
                if snapshot:
                    snapshot.verify()
                    report["graph_source"] = "configured-snapshot"
                print(json.dumps(report, indent=2))
                return 0
            if automatic and unresolved:
                print(json.dumps(report, indent=2), file=sys.stderr)
                return 2
            if not plans:
                print("No changed build inputs.")
            for directory, plan in plans:
                status = _execute_build_impact(
                    directory, plan, compile_only=compile_only, test=test, jobs=jobs, fallback_target=fallback_target,
                    fallback_label=fallback_label, test_preset=test_preset, require_all_executables=require_all_executables,
                )
                if status:
                    return status
            return 0
    except (CacheError, OSError, ValueError, subprocess.CalledProcessError) as error:
        print(f"error: cannot process build impact in {build_directory or module}: {error}", file=sys.stderr)
        return 2


def _verify_ctest_suites(command: Sequence[str], suites: Sequence[str]) -> None:
    """Ensure every requested suite is present after the CTest filters."""
    output = subprocess.check_output([*command, "--show-only=json-v1"], encoding="utf-8", errors="replace")
    inventory = json.loads(output)
    if not isinstance(inventory, dict) or inventory.get("kind") != "ctestInfo" or not isinstance(inventory.get("tests"), list):
        raise ValueError("CTest did not return a recognizable test inventory")
    available = {
        test["name"].split("::", 1)[0]
        for test in inventory["tests"]
        if not any(prop["name"] == "DISABLED" and prop["value"] is True for prop in test.get("properties", ()))
    }
    if missing := [suite for suite in suites if suite not in available]:
        raise ValueError(f"no CTest cases remain for {', '.join(missing)}")


def run_tests(
    regex: str | None = None,
    exclude: str | None = None,
    gui: bool = False,
    build_directory: Path = DEFAULT_CI_BUILD_DIRECTORY,
    build_type: str = "Debug",
    junit: Path | None = None,
    compiler_launcher: str | None = None,
    msvc_debug_information_format: str | None = None,
    extra_ctest_args: Sequence[str] | None = None,
    fetchcontent_base_dir: Path | None = None,
    skip_build: bool = False,
    cache_options: TestBuildCacheOptions = TestBuildCacheOptions(),
    extra_cmake_args: Sequence[str] | None = None,
    build_targets: Sequence[str] = (),
    isolated_profile: str | None = None,
    test_suites: Sequence[str] = (),
) -> int:
    """Build unless explicitly skipped, then execute CTest with optional filters."""
    ctest = "ctest"
    if build_targets:
        build_directory = build_directory.absolute()
        build_code, ctest = _build_configured_targets(build_directory, build_targets, cache_options.jobs, testing=True)
        if build_code != 0:
            return build_code
    elif skip_build:
        if not (build_directory / "CTestTestfile.cmake").is_file():
            print(f"error: --skip-build requires a configured test directory: {build_directory}", file=sys.stderr)
            return 2
    else:
        build_code = run_build(
            target=test_suites if isolated_profile else None,
            build_directory=build_directory,
            build_type=build_type,
            testing=True,
            imgui_ui_tests=gui,
            compiler_launcher=compiler_launcher,
            msvc_debug_information_format=msvc_debug_information_format,
            fetchcontent_base_dir=fetchcontent_base_dir,
            use_cache=cache_options.use_cache,
            jobs=cache_options.jobs,
            extra_cmake_args=extra_cmake_args,
            isolated_profile=isolated_profile,
        )
        if build_code != 0:
            return build_code
        if isolated_profile and (build_directory / "CMakeCache.txt").is_file():
            cache = _configured_build_cache(build_directory.resolve())
            ctest = cache.get("CMAKE_CTEST_COMMAND") or ctest

    ctest_command = [ctest, "--test-dir", str(build_directory), "--output-on-failure"]
    if skip_build or build_targets or isolated_profile:
        ctest_command.append("--no-tests=error")
    if not gui:
        ctest_command.extend(["-LE", "gui"])
    if regex:
        ctest_command.extend(["-R", regex])
    if exclude:
        ctest_command.extend(["-E", exclude])
    if len(test_suites) > 1:
        try:
            _verify_ctest_suites(ctest_command, test_suites)
        except (OSError, ValueError, subprocess.CalledProcessError) as error:
            print(f"error: cannot select test suites in {build_directory}: {error}", file=sys.stderr)
            return 2
    if junit:
        junit.parent.mkdir(parents=True, exist_ok=True)
        ctest_command.extend(["--output-junit", str(junit)])
    if extra_ctest_args:
        ctest_command.extend(extra_ctest_args)

    print(f"Running CTest suite in {build_directory}...", flush=True)
    return execute_subprocess(ctest_command)


def run_check(
    regex: str | None = None,
    gui: bool = False,
    build_directory: Path = DEFAULT_CI_BUILD_DIRECTORY,
    junit: Path | None = None,
    compiler_launcher: str | None = None,
    msvc_debug_information_format: str | None = None,
    fetchcontent_base_dir: Path | None = None,
    use_cache: bool = True,
    jobs: int = 2,
    extra_cmake_args: Sequence[str] | None = None,
) -> int:
    """Run full CI-parity check: configure all components, compile all targets, run test suite."""
    print("==================================================", flush=True)
    print("  Horo Engine CI Parity Verification Pass", flush=True)
    print("==================================================", flush=True)
    return run_tests(
        regex=regex,
        gui=gui,
        build_directory=build_directory,
        junit=junit,
        compiler_launcher=compiler_launcher,
        msvc_debug_information_format=msvc_debug_information_format,
        fetchcontent_base_dir=fetchcontent_base_dir,
        cache_options=TestBuildCacheOptions(use_cache, jobs),
        extra_cmake_args=extra_cmake_args,
    )


def _is_formattable(path: Path) -> bool:
    """Return true if path is a repository C++ source and not third-party."""
    try:
        relative = path.relative_to(REPOSITORY_ROOT) if path.is_absolute() else path
    except ValueError:
        return False
    return relative.suffix in _CPP_EXTENSIONS and not any(part in _EXCLUDED_PATH_PARTS for part in relative.parts)


def _collect_format_candidates(files: Sequence[str] | None, staged: bool) -> list[Path]:
    """Resolve file paths to format based on staged flag or explicit arguments."""
    if files:
        return [p for f in files if (p := Path(f).resolve()).is_file() and p.suffix in _CPP_EXTENSIONS]

    if staged:
        proc = subprocess.run(
            ["git", "diff", "--cached", "--name-only", "--diff-filter=ACMR"],
            cwd=REPOSITORY_ROOT,
            capture_output=True,
            text=True,
            check=False,
        )
        candidates = [REPOSITORY_ROOT / line.strip() for line in proc.stdout.splitlines() if line.strip()]
    else:
        proc = subprocess.run(["git", "ls-files"], cwd=REPOSITORY_ROOT, capture_output=True, text=True, check=False)
        candidates = [REPOSITORY_ROOT / line.strip() for line in proc.stdout.splitlines() if line.strip()]

    return [p for p in candidates if _is_formattable(p) and p.is_file()]


def _find_clang_format() -> str | None:
    """Resolve clang-format binary, preferring native executable over batch/cmd wrappers on Windows."""
    if sys.platform == "win32":
        exe = shutil.which("clang-format.exe")
        if exe:
            return exe
    return shutil.which("clang-format")


def _apply_format_chunk(clang_format_bin: str, chunk: list[str], check: bool) -> int:
    """Apply or verify clang-format on one chunk of files. Returns 0 on success."""
    if check:
        result = execute_subprocess([clang_format_bin, "--dry-run", "--Werror", *chunk])
        if result != 0:
            print("Formatting violations detected in above files.", file=sys.stderr)
            return 1
        return 0
    return execute_subprocess([clang_format_bin, "-i", *chunk])


def _partially_staged_files(paths: Sequence[Path]) -> list[Path]:
    """Return staged targets whose working-tree contents differ from the index."""
    relative_paths = [os.path.relpath(path, REPOSITORY_ROOT) for path in paths]
    proc = subprocess.run(
        ["git", "diff", "--name-only", "--diff-filter=ACMR", "--", *relative_paths],
        cwd=REPOSITORY_ROOT,
        capture_output=True,
        text=True,
        check=False,
    )
    if proc.returncode != 0:
        detail = proc.stderr.strip() or "git diff failed"
        raise RuntimeError(f"Could not inspect unstaged changes: {detail}")
    return [REPOSITORY_ROOT / line for line in proc.stdout.splitlines() if line]


def _validate_staged_format(target_files: Sequence[Path]) -> bool:
    try:
        partially_staged = _partially_staged_files(target_files)
    except RuntimeError as error:
        print(f"error: {error}", file=sys.stderr)
        return False
    if partially_staged:
        print(
            "error: refusing to format partially staged files; stage or stash their unstaged changes first:",
            file=sys.stderr,
        )
        for path in partially_staged:
            print(f"  {os.path.relpath(path, REPOSITORY_ROOT)}", file=sys.stderr)
        return False
    return True


def run_format(files: Sequence[str] | None = None, staged: bool = False, check: bool = False) -> int:
    """Format C++ source files with clang-format, with support for staged commits and dry-run check."""
    clang_format_bin = _find_clang_format()
    if not clang_format_bin:
        print("error: clang-format not found in PATH", file=sys.stderr)
        return 127

    target_files = _collect_format_candidates(files, staged)
    if not target_files:
        print("No matching C++ files to format.")
        return 0

    if staged and not check and not _validate_staged_format(target_files):
        return 1

    file_paths = [str(f) for f in target_files]
    chunk_size = 50
    chunks = [file_paths[i:i + chunk_size] for i in range(0, len(file_paths), chunk_size)]

    for chunk in chunks:
        code = _apply_format_chunk(clang_format_bin, chunk, check)
        if code != 0:
            return code

    if staged and not check:
        for chunk in chunks:
            subprocess.run(["git", "add", *chunk], cwd=REPOSITORY_ROOT, check=False)  # noqa: S603

    if check:
        print(f"All {len(target_files)} file(s) correctly formatted.")
    else:
        print(f"Successfully formatted {len(target_files)} file(s).")
    return 0


def _check_tool_version(
    report: DoctorReport,
    category: str,
    name: str,
    binary_candidates: Sequence[str | None],
    version_flag: str = "--version",
    missing_status: CheckStatus = CheckStatus.ERROR,
    missing_message: str | None = None,
) -> str | None:
    """Find a candidate binary, execute its version flag, and record diagnostic output."""
    found_bin: str | None = None
    for cand in binary_candidates:
        if cand and shutil.which(cand):
            found_bin = cand
            break

    if not found_bin:
        msg = missing_message or f"{name} not found in PATH"
        report.add(category, name, missing_status, msg)
        return None

    try:
        kwargs = {}
        if sys.platform == "win32" and found_bin.lower().endswith((".cmd", ".bat")):
            kwargs["shell"] = True
        proc = subprocess.run([found_bin, version_flag], capture_output=True, text=True, check=False, **kwargs)
        first_line = proc.stdout.splitlines()[0] if proc.stdout else "available"
        report.add(category, name, CheckStatus.OK, first_line, details=f"binary: {found_bin}")
        return found_bin
    except OSError as error:
        report.add(category, name, CheckStatus.ERROR, f"Failed to execute {name}: {error}")
        return None


def check_compiler(report: DoctorReport) -> None:
    """Verify C++ compiler availability and C++20 support."""
    cxx_env = os.environ.get("CXX")
    candidates = [cxx_env] if cxx_env else ["clang++", "g++", "cl.exe", "c++"]
    _check_tool_version(
        report,
        "Toolchain",
        _TOOLCHAIN_COMPILER_NAME,
        candidates,
        missing_message="No C++ compiler found in PATH or $CXX",
    )


def check_cmake(report: DoctorReport) -> None:
    """Verify CMake and Ninja build generator availability."""
    _check_tool_version(report, "Toolchain", _TOOLCHAIN_CMAKE_NAME, ["cmake"])
    _check_tool_version(
        report,
        "Toolchain",
        _TOOLCHAIN_NINJA_NAME,
        ["ninja"],
        missing_status=CheckStatus.WARN,
        missing_message="ninja not found; CMake may fall back to make/msbuild",
    )


def check_format_tool(report: DoctorReport) -> None:
    """Check if clang-format is available for code formatting."""
    _check_tool_version(
        report,
        "Toolchain",
        _TOOLCHAIN_CLANG_FORMAT_NAME,
        ["clang-format.exe", "clang-format"],
        missing_status=CheckStatus.WARN,
        missing_message="clang-format not found; pre-commit format check will be skipped",
    )


def check_ccache(report: DoctorReport) -> None:
    """Check if ccache is available for build acceleration."""
    _check_tool_version(
        report,
        "Toolchain",
        _TOOLCHAIN_CCACHE_NAME,
        ["ccache"],
        missing_status=CheckStatus.WARN,
        missing_message="ccache not found; installing ccache will significantly speed up rebuilds",
    )


def check_python_environment(report: DoctorReport) -> None:
    """Check Python version and test runners (pytest / .venv)."""
    py_ver = f"{sys.version_info.major}.{sys.version_info.minor}.{sys.version_info.micro}"
    report.add("Python", "Interpreter", CheckStatus.OK, f"Python {py_ver} ({sys.executable})")

    venv_path = REPOSITORY_ROOT / ".venv"
    if venv_path.is_dir():
        report.add("Python", "Virtual Environment", CheckStatus.OK, f".venv present at {venv_path}")
    else:
        report.add("Python", "Virtual Environment", CheckStatus.INFO, ".venv not found in repository root")

    pytest_found = False
    try:
        import pytest  # noqa: F401
        report.add("Python", _PYTHON_PYTEST_NAME, CheckStatus.OK, f"pytest {pytest.__version__} installed")
        pytest_found = True
    except ImportError:
        pass

    if not pytest_found and venv_path.is_dir():
        venv_pytest = venv_path / "bin" / "pytest"
        if venv_pytest.is_file():
            report.add("Python", _PYTHON_PYTEST_NAME, CheckStatus.OK, f"pytest available via .venv ({venv_pytest})")
            pytest_found = True

    if not pytest_found:
        report.add("Python", _PYTHON_PYTEST_NAME, CheckStatus.WARN, "pytest not found; python test suite will be skipped in CTest")


def _check_darwin_graphics(report: DoctorReport) -> None:
    """Check macOS Metal, OpenGL, and window server status."""
    sdk_path = "/System/Library/Frameworks"
    metal_present = Path(f"{sdk_path}/Metal.framework").exists() or Path("/Applications/Xcode.app").exists()
    if metal_present:
        report.add("Graphics", "Metal API", CheckStatus.OK, "Apple Metal framework available")
    else:
        report.add("Graphics", "Metal API", CheckStatus.WARN, "Metal framework not found in standard system path")

    opengl_present = Path(f"{sdk_path}/OpenGL.framework").exists()
    if opengl_present:
        report.add("Graphics", "OpenGL API", CheckStatus.OK, "Apple OpenGL framework available")
    else:
        report.add("Graphics", "OpenGL API", CheckStatus.INFO, "OpenGL framework legacy path")

    has_pgrep = shutil.which("pgrep")
    window_server_active = False
    if has_pgrep:
        ws_proc = subprocess.run(["pgrep", "-x", "WindowServer"], capture_output=True, check=False)
        window_server_active = (ws_proc.returncode == 0)

    is_remote_ssh = "SSH_CLIENT" in os.environ or "SSH_CONNECTION" in os.environ
    if window_server_active and not is_remote_ssh:
        report.add("Graphics", _GRAPHICS_DISPLAY_NAME, CheckStatus.OK, "Interactive WindowServer session active")
    else:
        report.add("Graphics", _GRAPHICS_DISPLAY_NAME, CheckStatus.INFO, "Headless or remote session")


def _check_linux_graphics(report: DoctorReport) -> None:
    """Check Linux display and graphics environment."""
    display = os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY")
    if display:
        report.add("Graphics", _GRAPHICS_DISPLAY_NAME, CheckStatus.OK, f"Display server active ({display})")
    else:
        report.add("Graphics", _GRAPHICS_DISPLAY_NAME, CheckStatus.INFO, "Headless display environment (DISPLAY not set)")


def check_platform_and_graphics(report: DoctorReport) -> None:
    """Verify host graphics and display environment capabilities."""
    current_os = platform.system()
    arch = platform.machine()
    report.add("Platform", "Host System", CheckStatus.OK, f"{current_os} {platform.release()} ({arch})")

    if current_os == "Darwin":
        _check_darwin_graphics(report)
    elif current_os == "Linux":
        _check_linux_graphics(report)


def check_local_configuration(report: DoctorReport) -> None:
    """Check the optional local developer tool configuration without network access."""
    env_file = DEFAULT_ENV_FILE
    if env_file.exists():
        try:
            parse_dotenv(env_file)
            report.add("Configuration", DEFAULT_ENV_FILE_NAME, CheckStatus.OK, "Valid configuration file parsed")
        except ConfigurationError as error:
            report.add("Configuration", DEFAULT_ENV_FILE_NAME, CheckStatus.ERROR, f"Syntax/validation error: {error}")
    else:
        report.add("Configuration", DEFAULT_ENV_FILE_NAME, CheckStatus.INFO, f"No local {DEFAULT_ENV_FILE_NAME} file (using defaults)")


def _find_sonar_scanner() -> Path | None:
    """Locate the SonarScanner executable under tools/sonar-scanner-*/bin/ or in system PATH."""
    tools_dir = REPOSITORY_ROOT / "tools"
    if tools_dir.is_dir():
        for entry in sorted(tools_dir.iterdir(), reverse=True):
            if not entry.is_dir() or not entry.name.startswith("sonar-scanner"):
                continue
            bin_dir = entry / "bin"
            for candidate in ("sonar-scanner.bat", "sonar-scanner.cmd", "sonar-scanner"):
                exe = bin_dir / candidate
                if exe.is_file():
                    return exe
    if system_scanner := shutil.which("sonar-scanner"):
        return Path(system_scanner)
    return None


def _persist_sonar_token(token: str) -> None:
    """Append or update the sonar token in the repository-owned local environment file."""
    key = _SONAR_TOKEN_ENV_KEY
    if DEFAULT_ENV_FILE.exists():
        lines = DEFAULT_ENV_FILE.read_text(encoding="utf-8").splitlines(keepends=True)
        new_lines: list[str] = []
        replaced = False
        for line in lines:
            if line.startswith((f"{key}=", f"{key} =")):  # noqa: S8513
                new_lines.append(f"{key}={token}\n")
                replaced = True
            else:
                new_lines.append(line)
        if not replaced:
            if new_lines and not new_lines[-1].endswith("\n"):
                new_lines.append("\n")
            new_lines.append(f"{key}={token}\n")
        DEFAULT_ENV_FILE.write_text("".join(new_lines), encoding="utf-8")  # NOSONAR(S2083, S8707)
    else:
        DEFAULT_ENV_FILE.write_text(f"{key}={token}\n", encoding="utf-8")  # NOSONAR(S8707)


def _resolve_sonar_token(cli_token: str | None, env_file: Path = DEFAULT_ENV_FILE) -> str | None:
    """Resolve the SonarCloud token using the priority chain: CLI arg → env/dotenv → interactive prompt.

    When the token is obtained interactively, the user is offered the option to
    persist it to the local .env file so it is available in future runs.
    """
    # 1. Explicit CLI argument takes priority.
    if cli_token:
        return cli_token.strip()

    # 2. Environment variable / .env.local file.
    dotenv = parse_dotenv(env_file)
    from_env = os.environ.get(_SONAR_TOKEN_ENV_KEY) or dotenv.get(_SONAR_TOKEN_ENV_KEY)
    if from_env and from_env.strip():
        return from_env.strip()

    # 3. Interactive prompt — only if stdin is a TTY.
    if not sys.stdin.isatty():
        print(
            f"error: SonarCloud token not found. Set {_SONAR_TOKEN_ENV_KEY} in the environment, "
            f"{DEFAULT_ENV_FILE_NAME}, or pass --token.",
            file=sys.stderr,
        )
        return None

    print(f"SonarCloud token not found in environment or {DEFAULT_ENV_FILE_NAME}.")
    print(f"Set {_SONAR_TOKEN_ENV_KEY} in {DEFAULT_ENV_FILE_NAME} to skip this prompt in future runs.")
    try:
        token = input("Enter SonarCloud token: ").strip()
    except (EOFError, KeyboardInterrupt):
        print("", file=sys.stderr)
        return None

    if not token:
        print("error: empty token provided.", file=sys.stderr)
        return None

    # Offer to persist.
    try:
        answer = input(f"Save token to {DEFAULT_ENV_FILE_NAME} for future runs? [y/N] ").strip().lower()
    except (EOFError, KeyboardInterrupt):
        answer = ""
    if answer in {"y", "yes"}:
        try:
            _persist_sonar_token(token)
            print(f"Token saved to {DEFAULT_ENV_FILE_NAME}.")
        except OSError as error:
            print(f"warning: could not persist token: {error}", file=sys.stderr)

    return token


def run_sonar(
    token: str | None = None,
    pr_key: str | None = None,
    compile_commands: Path | None = None,
    env_file: Path = DEFAULT_ENV_FILE,
    extra_sonar_args: Sequence[str] | None = None,
) -> int:
    """Run the local SonarScanner against the current working tree and upload results to SonarCloud."""
    # Resolve token.
    resolved_token = _resolve_sonar_token(token, env_file)
    if not resolved_token:
        return 2

    # Locate scanner executable.
    scanner = _find_sonar_scanner()
    if scanner is None:
        print(
            "error: SonarScanner not found under tools/sonar-scanner-*/bin/.\n"
            "       Download from https://docs.sonarsource.com/sonarcloud/advanced-setup/ci-based-analysis/sonarscanner-cli/",
            file=sys.stderr,
        )
        return 127

    # Resolve compile-commands path.
    cc_path = compile_commands if compile_commands is not None else REPOSITORY_ROOT / _SONAR_DEFAULT_COMPILE_COMMANDS
    if not cc_path.is_file():
        print(
            f"error: compile_commands.json not found at {cc_path}.\n"
            "       Run 'python scripts/dev.py test' first to build the CI configuration.",
            file=sys.stderr,
        )
        return 1

    command: list[str] = [
        str(scanner),
        f"-Dsonar.token={resolved_token}",
        f"-Dsonar.cfamily.compile-commands={cc_path}",
    ]
    if pr_key:
        command.append(f"-Dsonar.pullrequest.key={pr_key}")
    if extra_sonar_args:
        command.extend(extra_sonar_args)

    print("Running SonarScanner...", flush=True)
    if pr_key:
        print(f"  Pull request: {pr_key}", flush=True)
    print(f"  Compile commands: {cc_path}", flush=True)
    print(f"  Scanner: {scanner}", flush=True)
    print()

    return execute_subprocess(command)


def run_doctor() -> DoctorReport:
    """Execute all diagnostic checks and assemble the report."""
    report = DoctorReport()
    check_compiler(report)
    check_cmake(report)
    check_format_tool(report)
    check_ccache(report)
    check_python_environment(report)
    check_platform_and_graphics(report)
    check_local_configuration(report)
    return report


_EPILOG_EXAMPLES = """examples:
  python3 scripts/dev.py doctor             Diagnose development toolchain and local configuration
  python3 scripts/dev.py test               Run unit and integration test suite
  python3 scripts/dev.py test Scene         Run tests matching 'Scene'
  python3 scripts/dev.py check              Run full CI-parity verification pass
  python3 scripts/dev.py format --staged    Format git-staged C++ source files
  python3 scripts/dev.py build HoroEditor   Build specific target
  python3 scripts/dev.py sonar              Run local SonarScanner and upload to SonarCloud
  python3 scripts/dev.py sonar --pr 47      Run scan against pull request #47
  python3 scripts/dev.py run editor         Configure, build, and launch HoroEditor
  python3 scripts/dev.py help <command>     Show detailed options for a subcommand
"""


def _positive_jobs(value: str) -> int:
    """Reject an unbounded or invalid compile parallelism request."""
    jobs = int(value)
    if jobs < 1:
        raise argparse.ArgumentTypeError("jobs must be at least 1")
    return jobs


def _cmake_target(value: str) -> str:
    """Recognize a CMake target name rather than another build option."""
    if not re.fullmatch(r"[A-Za-z0-9_][A-Za-z0-9_.+-]*", value):
        raise argparse.ArgumentTypeError("expected a CMake target name")
    return value


def run_cache_prepare(parsed: argparse.Namespace) -> int:
    """Populate a new checkpoint from an isolated, pinned origin/main checkout."""
    if sys.platform == "win32":
        print("error: managed main checkpoints currently require macOS or Linux; use an explicit Windows compiler launcher", file=sys.stderr)
        return 2
    if any(not argument.startswith("-D") for argument in parsed.cmake_arg):
        print("error: cache prepare accepts only -DNAME=value overrides; source and build directories are managed", file=sys.stderr)
        return 2
    if _uses_explicit_cache(parsed.cmake_arg, None, check_environment=False):
        print("error: cache prepare cannot override its managed launcher or enable PCH", file=sys.stderr)
        return 2
    if not parsed.offline:
        code = execute_subprocess(["git", "-C", str(REPOSITORY_ROOT), "fetch", "origin", "main"])
        if code:
            return code

    def build_main(source: Path, directory: Path, binding: CacheBinding) -> int:
        arguments = configure_command(
            build_directory=directory, build_type=parsed.type,
            testing=not parsed.no_testing, compiler_launcher=binding.launcher,
            telemetry=True,
            extra_cmake_args=parsed.cmake_arg,
        )
        arguments[2] = str(source)
        if parsed.fetchcontent_base_dir:
            arguments.append(f"-DFETCHCONTENT_BASE_DIR={parsed.fetchcontent_base_dir.resolve()}")
        arguments = _cache_configure_arguments(arguments, directory, source)
        with heavy_build_lock(REPOSITORY_ROOT):
            code = execute_subprocess(arguments, cwd=source, env=binding.env)
            if code:
                return code
            return execute_subprocess(build_command(directory, parsed.target, jobs=parsed.jobs), cwd=source, env=binding.env)

    try:
        code = prepare_cache(REPOSITORY_ROOT, build_main, max_size=parsed.max_size)
        if code == 0:
            print(json.dumps(status(REPOSITORY_ROOT), indent=2))
        return code
    except (CacheError, OSError, ValueError) as error:
        print(f"error: cache preparation failed: {error}", file=sys.stderr)
        return 2


def _add_compiler_cache_arguments(parser: argparse.ArgumentParser) -> None:
    """Add dependency-directory and compiler-cache options shared by build commands."""
    parser.add_argument(
        "--fetchcontent-base-dir",
        type=Path,
        default=None,
        help="directory for CMake FetchContent dependencies",
    )
    parser.add_argument(
        "--compiler-launcher",
        default=None,
        help="CMake compiler launcher executable (for example sccache)",
    )
    parser.add_argument(
        "--msvc-debug-information-format",
        choices=("Embedded", "ProgramDatabase", "EditAndContinue"),
        default=None,
        help="select the MSVC debug information representation",
    )
    parser.add_argument("-j", "--jobs", type=_positive_jobs, default=2, help="compiler jobs (default: 2)")
    parser.add_argument("--no-cache", action="store_true", help="disable automatic main checkpoint discovery")
    parser.add_argument("--cmake-arg", action="append", default=[], help="extra configure argument; use --cmake-arg=-DNAME=value")


def create_argument_parser() -> argparse.ArgumentParser:
    """Create the developer command-line interface argument parser."""
    parser = argparse.ArgumentParser(
        description=__doc__,
        epilog=_EPILOG_EXAMPLES,
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    commands = parser.add_subparsers(dest="command", required=False)

    cache = commands.add_parser("cache", help="prepare or inspect a main-derived compiler checkpoint")
    cache_commands = cache.add_subparsers(dest="cache_command", required=True)
    cache_commands.add_parser("status", help="show the current completed main checkpoint")
    prepare = cache_commands.add_parser("prepare", help="build pinned origin/main and atomically publish a checkpoint")
    prepare.add_argument("--target", default=None, help="optional target to warm (default: all targets)")
    prepare.add_argument("--type", default="Debug", choices=("Debug", "Release", "RelWithDebInfo"))
    prepare.add_argument("--max-size", default="4G", help="compiler-cache budget per generation (default: 4G)")
    prepare.add_argument("--offline", action="store_true", help="use the existing origin/main ref without fetching")
    prepare.add_argument("--no-testing", action="store_true")
    prepare.add_argument("--fetchcontent-base-dir", type=Path, default=None)
    prepare.add_argument("--cmake-arg", action="append", default=[], help="extra configure argument; use --cmake-arg=-DNAME=value")
    prepare.add_argument("-j", "--jobs", type=_positive_jobs, default=2)

    for name in TOOL_COMMANDS:
        commands.add_parser(name, add_help=False, help="delivery and CI operation (use command --help)")
    commands.add_parser("hook", add_help=False, help="run optional pre-commit or pre-push checks")

    # run command
    run = commands.add_parser("run", help="configure, build, and run a supported target")
    run.add_argument("target_or_args", nargs="*", default=[], help="target (default 'editor') or arguments forwarded")
    run.add_argument("--theme-file", type=Path, default=None, help="load and live-reload an external theme JSON in Debug")
    run.add_argument("--live-ui", action="store_true", help="enable the RCC++ live GUI presentation (Windows/MSVC or macOS/AppleClang Debug)")

    # doctor command
    doc = commands.add_parser("doctor", help="diagnose toolchain, graphics, and environment health")
    doc.add_argument("--json", action="store_true", help="output report as structured JSON")
    doc.add_argument("--no-color", action="store_true", help="disable ANSI color formatting")

    # build command
    bld = commands.add_parser("build", help="configure and build all targets or a specific target")
    bld.add_argument("target", nargs="?", default=None, help="specific target name to build (e.g. HoroEditor, HoroEditorUiAutomationTests)")
    build_selector = bld.add_mutually_exclusive_group()
    build_selector.add_argument("--target", dest="configured_targets", type=_cmake_target, action="append", default=[],
                                help="build a target in the configured -B directory (repeatable)")
    build_selector.add_argument("--source", type=Path, action="append", default=[],
                                help="build targets for this checkout source or recorded header in the configured -B directory (repeatable)")
    build_selector.add_argument("--module", choices=_MODULE_BUILDS, help="configure and build an isolated module")
    bld.add_argument("--compile-only", action="store_true",
                     help="with --source, compile the matching Ninja object and PCH outputs without linking")
    bld.add_argument("--within-target", type=_cmake_target,
                     help="limit --source --compile-only to the selected target's Ninja graph")
    bld.add_argument("-B", "--dir", type=Path, help="build output directory")
    bld.add_argument("--type", choices=("Debug", "Release", "RelWithDebInfo"), help="CMake build type (default: Debug)")
    bld.add_argument("--clean", action="store_true", help="clean build directory before configuring")
    bld.add_argument("--no-testing", action="store_true", help="disable building tests")
    _add_compiler_cache_arguments(bld)

    graph = commands.add_parser("graph", help="inspect the dependency graph of configured Ninja targets")
    graph.add_argument("-B", "--dir", required=True, type=Path, help="configured Ninja build directory")
    graph_selector = graph.add_mutually_exclusive_group(required=True)
    graph_selector.add_argument("--target", type=_cmake_target, action="append", default=[], help="target to inspect (repeatable)")
    graph_selector.add_argument("--source", type=Path, action="append", default=[],
                                help="checkout source or recorded header whose targets to inspect (repeatable)")
    graph_format = graph.add_mutually_exclusive_group()
    graph_format.add_argument("--dot", action="store_true", help="emit the full Ninja graph in DOT format")
    graph_format.add_argument("--timings", action="store_true", help="rank graph owners by their recorded compiler job time")
    graph_format.add_argument("--header-fanout", action="store_true", help="rank checkout headers by recorded object consumers")
    graph.add_argument("--direct", action="store_true", help="include only objects owned by the selected CMake targets")

    impact = commands.add_parser("impact", help="report or build the targets affected by changed files")
    impact.add_argument("-B", "--dir", type=Path,
                        help="configured Ninja build directory (product graph for unmatched inputs with --module auto)")
    impact.add_argument("--module", choices=sorted({"auto", *_MODULE_BUILDS}),
                        help="select an isolated Ninja profile, or route changed sources and staged headers with auto")
    impact_selector = impact.add_mutually_exclusive_group()
    impact_selector.add_argument("--base", help="PR base ref (default: origin/main)")
    impact_selector.add_argument("--dirty", action="store_true", help="staged, unstaged, and unignored untracked changes")
    impact_selector.add_argument("--source", type=Path, action="append", default=[],
                                 help="explicit changed source or header (repeatable)")
    impact_action = impact.add_mutually_exclusive_group()
    impact_action.add_argument("--compile-only", action="store_true", help="compile affected objects without linking consumers")
    impact_action.add_argument("--compile-graph", action="store_true",
                               help="report the selected objects and their Ninja prerequisites without compiling")
    impact_action.add_argument("--build", action="store_true", help="build the selected targets")
    impact_action.add_argument("--test", action="store_true", help="build and run affected CTest cases")
    impact.add_argument("--within-target", type=_cmake_target, action="append", default=[],
                        help="limit affected outputs and consumers to these target graphs (repeatable). "
                             "With auto, require every named target in the selected profile.")
    impact.add_argument("--fallback-target", type=_cmake_target, help="profile validation target for an unresolved scope")
    impact_test_scope = impact.add_mutually_exclusive_group()
    impact_test_scope.add_argument("--fallback-label", help="exact CTest label for an unresolved test scope")
    impact_test_scope.add_argument("--test-preset", help="CTest preset for discovery, focused execution, and fallback")
    impact.add_argument("--require-all-test-executables", action="store_true",
                        help="require an eligible direct CTest case for each affected executable")
    impact.add_argument("--compare-target", type=_cmake_target, help="reference target for a report-only object comparison")
    impact.add_argument("-j", "--jobs", type=_positive_jobs, default=2,
                        help="compiler jobs and automatic graph-check budget (default: 2)")

    # test command
    tst = commands.add_parser("test", help="configure with tests, compile, and run CTest suite")
    tst.add_argument("regex", nargs="?", default=None, help="test name filter regex (passed to ctest -R)")
    tst.add_argument("-R", "--regex-flag", dest="regex_opt", default=None, help="explicit regex filter option")
    tst.add_argument("-E", "--exclude", default=None, help="exclude tests matching regex")
    tst.add_argument("--gui", action="store_true", help="include interactive GUI test engine scenarios")
    tst.add_argument("-B", "--dir", type=Path, help="test build directory (default: build/ci)")
    tst.add_argument("--type", choices=("Debug", "Release", "RelWithDebInfo"), help="CMake build type (default: Debug)")
    tst.add_argument("--junit", type=Path, default=None, help="write CTest results to JUnit XML file")
    test_build_mode = tst.add_mutually_exclusive_group()
    test_build_mode.add_argument("--skip-build", action="store_true", help="run CTest against an already built test directory")
    test_build_mode.add_argument("--target", type=_cmake_target, action="append", default=[],
                                 help="build a named target in the configured -B directory (repeatable, requires a test filter)")
    test_build_mode.add_argument("--suite", type=_cmake_target, action="append", default=[],
                                 help="build a test target and run its same-named or Target::... CTest entries (repeatable)")
    tst.add_argument("--module", choices=_MODULE_BUILDS,
                     help="configure and test an isolated module (combine with --suite to select test targets)")
    _add_compiler_cache_arguments(tst)

    # check command (CI Parity)
    chk = commands.add_parser("check", help="run full CI-parity build and comprehensive test pass")
    chk.add_argument("-R", "--regex", default=None, help="filter tests during check")
    chk.add_argument("--gui", action="store_true", help="include interactive GUI scenarios")
    chk.add_argument("-B", "--dir", type=Path, default=DEFAULT_CI_BUILD_DIRECTORY, help="check build directory")
    chk.add_argument("--junit", type=Path, default=None, help="write CTest results to JUnit XML file")
    _add_compiler_cache_arguments(chk)

    # format command
    fmt = commands.add_parser("format", help="format C++ source files using clang-format")
    fmt.add_argument("files", nargs="*", default=None, help="specific files to format")
    fmt.add_argument("--staged", action="store_true", help="format only git-staged C++ files and re-add them")
    fmt.add_argument("--check", action="store_true", help="check formatting without modifying files")

    # help command
    hlp = commands.add_parser("help", help="show general help or help for a specific command")
    hlp.add_argument("topic", nargs="?", default=None, help="subcommand name to show detailed help for")

    # sonar command
    snr = commands.add_parser(
        "sonar",
        help="run local SonarScanner and upload analysis to SonarCloud",
        description=(
            "Run the bundled SonarScanner CLI against the repository and upload the analysis report to SonarCloud.\n\n"
            "Token resolution order:\n"
            "  1. --token argument\n"
            f"  2. {_SONAR_TOKEN_ENV_KEY} environment variable\n"
            f"  3. {_SONAR_TOKEN_ENV_KEY} entry in {DEFAULT_ENV_FILE_NAME}\n"
            "  4. Interactive prompt (TTY only) with optional save to .env.local"
        ),
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    snr.add_argument(
        "--token",
        default=None,
        metavar="TOKEN",
        help=f"SonarCloud authentication token (overrides {_SONAR_TOKEN_ENV_KEY} env var / .env.local)",
    )
    snr.add_argument(
        "--pr",
        "--pullrequest",
        dest="pr_key",
        default=None,
        metavar="PR_NUMBER",
        help="pull request key to analyze (e.g. 47)",
    )
    snr.add_argument(
        "--compile-commands",
        type=Path,
        default=None,
        metavar="PATH",
        help=f"path to compile_commands.json (default: {_SONAR_DEFAULT_COMPILE_COMMANDS})",
    )

    return parser


def _handle_sonar(parsed: argparse.Namespace, extra_args: Sequence[str]) -> int:
    """Handle sonar subcommand."""
    return run_sonar(
        token=parsed.token,
        pr_key=parsed.pr_key,
        compile_commands=parsed.compile_commands,
        extra_sonar_args=list(extra_args) if extra_args else None,
    )


def _handle_run(parsed: argparse.Namespace, extra_args: Sequence[str] | None = None) -> int:
    """Handle run subcommand."""
    raw_args = list(parsed.target_or_args)
    if extra_args:
        raw_args.extend(extra_args)
    if raw_args and raw_args[0] == "editor":
        raw_args.pop(0)
    if raw_args and raw_args[0] == "--":
        raw_args.pop(0)
    try:
        return run_editor(raw_args, theme_file=parsed.theme_file, live_ui=parsed.live_ui)
    except KeyboardInterrupt:
        return 130


def _handle_doctor(parsed: argparse.Namespace) -> int:
    """Handle doctor subcommand."""
    report = run_doctor()
    if getattr(parsed, "json", False):
        print(json.dumps(report.to_dict(), indent=2))
    else:
        use_color = sys.stdout.isatty() and not getattr(parsed, "no_color", False)
        print(report.render(use_color=use_color))
    return 1 if report.has_errors else 0


def _handle_help(parser: argparse.ArgumentParser, topic: str | None) -> int:
    """Show top-level help or topic-specific subcommand help."""
    if not topic:
        parser.print_help()
        return 0

    # Note: accessing _actions is an internal argparse hook used to display specific subparser help
    subparser_action = next(
        (action for action in parser._actions if isinstance(action, argparse._SubParsersAction)),
        None,
    )
    if subparser_action and topic in subparser_action.choices:
        subparser_action.choices[topic].print_help()
        return 0

    print(f"error: unknown command {topic!r}. Run 'dev.py help' for available commands.", file=sys.stderr)
    return 2


def _configure_terminal_environment() -> None:
    """Enable ANSI/UTF-8 mode on Windows consoles and configure robust encoding fallbacks."""
    if sys.platform == "win32":
        try:
            os.system("")  # Enable VT100 ANSI processing on Windows 10+
        except OSError:
            pass
    if sys.version_info >= (3, 7):
        try:
            if hasattr(sys.stdout, "reconfigure"):
                sys.stdout.reconfigure(errors="replace")
            if hasattr(sys.stderr, "reconfigure"):
                sys.stderr.reconfigure(errors="replace")
        except (AttributeError, OSError, ValueError):
            pass


def _require_no_unparsed(parser: argparse.ArgumentParser, unparsed: Sequence[str]) -> None:
    """Ensure no extra positional or unknown option arguments were provided."""
    if unparsed:
        parser.error(f"unrecognized arguments: {' '.join(unparsed)}")


def _handle_cache(parsed: argparse.Namespace) -> int:
    """Prepare a checkpoint or report its current availability."""
    if parsed.cache_command == "prepare":
        return run_cache_prepare(parsed)
    try:
        print(json.dumps(status(REPOSITORY_ROOT), indent=2))
        return 0
    except CacheError as error:
        print(f"error: {error}", file=sys.stderr)
        return 2


def _dispatch_command(parsed: argparse.Namespace, unparsed: Sequence[str], parser: argparse.ArgumentParser) -> int:
    """Dispatch parsed subcommand to its respective handler."""
    if not parsed.command or parsed.command == "help":
        return _handle_help(parser, getattr(parsed, "topic", None))

    if parsed.command == "cache":
        _require_no_unparsed(parser, unparsed)
        return _handle_cache(parsed)

    if parsed.command == "doctor":
        return _handle_doctor(parsed)

    if parsed.command == "format":
        _require_no_unparsed(parser, unparsed)
        return run_format(files=parsed.files, staged=parsed.staged, check=parsed.check)

    if parsed.command == "sonar":
        return _handle_sonar(parsed, unparsed)

    if parsed.command == "graph":
        _require_no_unparsed(parser, unparsed)
        return run_build_graph(parsed.dir, parsed.target, dot=parsed.dot, timings=parsed.timings,
                               header_fanout=parsed.header_fanout, sources=parsed.source, direct=parsed.direct)

    if parsed.command == "impact":
        _require_no_unparsed(parser, unparsed)
        within_targets = tuple(dict.fromkeys(parsed.within_target))
        if parsed.dir is None and parsed.module is None:
            parser.error("impact requires -B or --module")
        if parsed.module == "auto":
            if not parsed.source and parsed.base is None and not parsed.dirty:
                parser.error("impact --module auto requires --dirty, --base or explicit --source files")
            if parsed.dir is None and any(path.suffix.lower() not in (_TRANSLATION_UNIT_SUFFIXES | _HEADER_SUFFIXES)
                                          for path in parsed.source):
                parser.error("impact --module auto requires C, C++, Objective-C or header --source inputs")
            if parsed.fallback_target:
                parser.error("impact --module auto cannot combine with --fallback-target")
        if parsed.fallback_target and not (parsed.build or parsed.test or parsed.compile_only):
            parser.error("impact --fallback-target requires --build, --test or --compile-only")
        if parsed.fallback_target and len(within_targets) > 1:
            parser.error("impact --fallback-target requires a single --within-target boundary")
        if parsed.fallback_target and within_targets and parsed.fallback_target != within_targets[0]:
            parser.error("impact --fallback-target must match --within-target when both are supplied")
        if parsed.fallback_label is not None and not (parsed.fallback_label and parsed.test and parsed.fallback_target):
            parser.error("impact --fallback-label requires a nonempty label, --test and --fallback-target")
        if parsed.test_preset is not None and not (parsed.test_preset.strip() and parsed.test):
            parser.error("impact --test-preset requires a nonempty preset name and --test")
        if parsed.require_all_test_executables and (not parsed.test or parsed.fallback_target):
            parser.error("impact --require-all-test-executables requires --test with a focused plan")
        if parsed.compare_target and (parsed.build or parsed.test or parsed.compile_only):
            parser.error("impact --compare-target is only available in report mode")
        return run_build_impact(parsed.dir, base=parsed.base, sources=parsed.source, dirty=parsed.dirty,
                                build=parsed.build, test=parsed.test,
                                fallback_target=parsed.fallback_target, fallback_label=parsed.fallback_label,
                                test_preset=parsed.test_preset,
                                require_all_executables=parsed.require_all_test_executables,
                                compare_target=parsed.compare_target, compile_only=parsed.compile_only,
                                compile_graph=parsed.compile_graph,
                                within_targets=within_targets, jobs=parsed.jobs, module=parsed.module)

    if parsed.command == "build":
        _require_no_unparsed(parser, unparsed)
        if parsed.within_target and not (parsed.source and parsed.compile_only):
            parser.error("build --within-target requires --source and --compile-only")
        if parsed.compile_only and not parsed.source:
            parser.error("build --compile-only requires --source")
        if parsed.configured_targets or parsed.source:
            selector = "--source" if parsed.source else "--target"
            if parsed.dir is None or parsed.target:
                parser.error(f"build {selector} requires an explicit -B directory and no positional target")
            if any((parsed.type, parsed.clean, parsed.no_testing, parsed.compiler_launcher,
                    parsed.msvc_debug_information_format, parsed.fetchcontent_base_dir, parsed.no_cache, parsed.cmake_arg)):
                parser.error(f"build {selector} uses the existing CMake configuration and does not accept configure options")
            status, _ = _build_configured_targets(parsed.dir, parsed.configured_targets, parsed.jobs,
                                                  sources=parsed.source, compile_only=parsed.compile_only,
                                                  within_target=parsed.within_target)
            return status
        build_directory = parsed.dir or DEFAULT_BUILD_DIRECTORY
        target, testing = parsed.target, not parsed.no_testing
        isolated_profile = None
        if parsed.module:
            if target:
                parser.error("build --module selects the target and takes no positional target")
            try:
                build_directory, cache = _module_build_directory(
                    parsed.module, parsed.dir, clean=parsed.clean,
                )
            except (OSError, ValueError) as error:
                parser.error(str(error))
            isolated_profile, target = _MODULE_BUILDS[parsed.module]
            testing = testing and _cmake_enabled(cache.get("BUILD_TESTING", ""))
        return run_build(
            target=target,
            build_directory=build_directory,
            build_type=parsed.type or "Debug",
            testing=testing,
            clean=parsed.clean,
            compiler_launcher=parsed.compiler_launcher,
            msvc_debug_information_format=parsed.msvc_debug_information_format,
            fetchcontent_base_dir=parsed.fetchcontent_base_dir,
            use_cache=not parsed.no_cache,
            jobs=parsed.jobs,
            extra_cmake_args=parsed.cmake_arg,
            isolated_profile=isolated_profile,
        )

    if parsed.command == "test":
        _require_no_unparsed(parser, unparsed)
        if parsed.module and (parsed.target or parsed.skip_build):
            parser.error("test --module only combines with --suite for focused builds")
        active_regex = parsed.regex_opt or parsed.regex
        build_targets = parsed.target
        suites = list(dict.fromkeys(parsed.suite))
        if suites:
            if parsed.regex is not None or parsed.regex_opt is not None:
                parser.error("test --suite supplies the test filter")
            if not parsed.module:
                build_targets = suites
            names = "|".join(map(re.escape, suites))
            active_regex = f"^({names})(::|$)" if len(suites) > 1 else f"^{names}(::|$)"
        if build_targets:
            selector = "--suite" if parsed.suite else "--target"
            if parsed.dir is None:
                parser.error(f"test {selector} requires an explicit -B directory")
            if not active_regex:
                parser.error("test --target requires a test filter")
            if any((parsed.type, parsed.compiler_launcher, parsed.msvc_debug_information_format,
                    parsed.fetchcontent_base_dir, parsed.no_cache, parsed.cmake_arg)):
                parser.error(f"test {selector} uses the existing CMake configuration and does not accept configure options")
        build_directory = parsed.dir or DEFAULT_CI_BUILD_DIRECTORY
        isolated_profile = None
        if parsed.module:
            if parsed.gui:
                parser.error("test --module runs headless tests")
            try:
                build_directory, _ = _module_build_directory(parsed.module, parsed.dir)
            except (OSError, ValueError) as error:
                parser.error(str(error))
            isolated_profile, _ = _MODULE_BUILDS[parsed.module]
        return run_tests(
            regex=active_regex,
            exclude=parsed.exclude,
            gui=parsed.gui,
            build_directory=build_directory,
            build_type=parsed.type or "Debug",
            junit=parsed.junit,
            compiler_launcher=parsed.compiler_launcher,
            msvc_debug_information_format=parsed.msvc_debug_information_format,
            fetchcontent_base_dir=parsed.fetchcontent_base_dir,
            skip_build=parsed.skip_build,
            cache_options=TestBuildCacheOptions(not parsed.no_cache, parsed.jobs),
            extra_cmake_args=parsed.cmake_arg,
            build_targets=build_targets,
            isolated_profile=isolated_profile,
            test_suites=suites,
        )

    if parsed.command == "check":
        _require_no_unparsed(parser, unparsed)
        return run_check(
            regex=parsed.regex,
            gui=parsed.gui,
            build_directory=parsed.dir,
            junit=parsed.junit,
            compiler_launcher=parsed.compiler_launcher,
            msvc_debug_information_format=parsed.msvc_debug_information_format,
            fetchcontent_base_dir=parsed.fetchcontent_base_dir,
            use_cache=not parsed.no_cache,
            jobs=parsed.jobs,
            extra_cmake_args=parsed.cmake_arg,
        )

    return _handle_run(parsed, unparsed)


def developer_main(arguments: Sequence[str] | None = None) -> int:
    """Run the developer command-line interface."""
    _configure_terminal_environment()
    parser = create_argument_parser()
    parsed, unparsed = parser.parse_known_args(arguments)
    return _dispatch_command(parsed, unparsed, parser)


def run_hook(name: str) -> int:
    """Run optional hook checks; never install or edit the operator's Git hooks."""
    if name == "pre-commit":
        return main(["format", "--staged"])
    if name == "pre-push":
        return main(["check"])
    raise ValueError("Unknown Git hook")


def setup_main(argv=None) -> int:
    """Configure and smoke-build with an existing native toolchain; never install globally."""
    parser = argparse.ArgumentParser(description="Initialize a build with the installed native toolchain")
    parser.add_argument("-B", "--dir", type=Path, default=DEFAULT_BUILD_DIRECTORY)
    parser.add_argument("--target", default="HoroFoundation")
    parser.add_argument("-j", "--jobs", type=_positive_jobs, default=2)
    parser.add_argument("--no-cache", action="store_true")
    args = parser.parse_args(argv)
    return run_build(target=args.target, build_directory=args.dir, jobs=args.jobs, use_cache=not args.no_cache)


def open_pr_main(argv=None) -> int:
    """Create a PR only on explicit invocation, preserving the former shell contract."""
    parser = argparse.ArgumentParser(description="Create a pull request from a reviewed body file")
    parser.add_argument("title")
    parser.add_argument("body_file", type=Path)
    parser.add_argument("base")
    parser.add_argument("head")
    parser.add_argument("milestone")
    parser.add_argument("project", nargs="?")
    args = parser.parse_args(argv)
    if not args.body_file.is_file():
        parser.error("body_file must be an existing reviewed file")
    command = ["gh", "pr", "create", "--title", args.title, "--body-file", str(args.body_file),
               "--base", args.base, "--head", args.head, "--assignee", "@me", "--milestone", args.milestone]
    if args.project:
        command.extend(["--project", args.project])
    return execute_subprocess(command)


def select_manifest(package_paths: list[str]) -> Path:
    """Require one installed lavapipe manifest, without a GPU fallback."""
    candidates = sorted({Path(path) for path in package_paths
                         if Path(path).name.startswith("lvp_icd") and Path(path).suffix == ".json"
                         and Path(path).is_file()})
    if len(candidates) != 1:
        raise ValueError(f"Expected exactly one installed lavapipe ICD manifest, found {len(candidates)}")
    selected = candidates[0].resolve(strict=True)
    manifest = json.loads(selected.read_text(encoding="utf-8"))
    if not isinstance(manifest.get("ICD", {}).get("library_path"), str) or not manifest["ICD"]["library_path"]:
        raise ValueError("Installed lavapipe ICD manifest has no library path")
    return selected


def select_lavapipe_main(argv=None) -> int:
    """Print the Mesa package's actual lavapipe path for native qualification."""
    parser = argparse.ArgumentParser(description=select_lavapipe_main.__doc__)
    parser.parse_args(argv)
    inventory = subprocess.run(["dpkg-query", "-L", "mesa-vulkan-drivers"], check=True,
                               capture_output=True, text=True)
    print(select_manifest(inventory.stdout.splitlines()))
    return 0


def _gui_live_symbols(path: Path):
    """Read ordinary and bigobj COFF external symbols without executing dumpbin."""
    data = path.read_bytes()
    if data[:4] == b'\x00\x00\xff\xff':
        start, count = struct.unpack_from('<II', data, 48)
        size, section_format, storage = 20, '<i', 18
    else:
        start, count = struct.unpack_from('<II', data, 8)
        size, section_format, storage = 18, '<h', 16
    strings = start + count * size
    index = 0
    while index < count:
        offset = start + index * size
        section = struct.unpack_from(section_format, data, offset + 12)[0]
        symbol_type = struct.unpack_from('<H', data, offset + storage - 2)[0]
        if data[offset + storage] == 2:
            raw = data[offset:offset + 8]
            if raw[:4] == b'\x00' * 4:
                at = strings + struct.unpack_from('<I', raw, 4)[0]
                name = data[at:data.index(0, at)].decode('utf-8')
            else:
                name = raw.split(b'\x00')[0].decode('utf-8')
            yield name, symbol_type, section == 0
        index += 1 + data[offset + storage + 1]


def _gui_live_build_file(path: Path, build_root: Path, suffix: str) -> Path:
    """Resolve an intermediate artifact within the selected CMake build tree."""
    resolved = path.resolve()
    if resolved == build_root or not resolved.is_relative_to(build_root) or resolved.suffix.lower() != suffix:
        raise ValueError(f"GUI bridge requires a {suffix} file within the selected build directory: {path}")
    return resolved


def _gui_live_exports(gui: list[dict], build_root: Path) -> set[str]:
    """Collect host imports from object files confined to the selected build."""
    exports = set()
    for entry in gui:
        match = re.search(r'(?:^|\s)/Fo(?:"([^"]+)"|(\S+))', entry['command'])
        if not match:
            raise ValueError(f"Missing MSVC object path for {entry['file']}")
        obj = _gui_live_build_file(Path(entry['directory']) / (match[1] or match[2]), build_root, '.obj')
        for name, kind, undefined in _gui_live_symbols(obj):
            shared_function = undefined and ('@Horo@@' in name or name.startswith('?Im') or any(owner in name for owner in ('ImGui', 'ImFont', 'ImDraw')))
            if kind == 0x20 and (shared_function or name.startswith('??$HostAddress@')):
                exports.add(name)
            elif undefined and kind == 0 and "@@3UErrorCodeDescriptor@" in name and name.endswith("@B"):
                exports.add(f"{name} DATA")
    # ImGui API imports use the very same owner-thread context as the executable.
    exports.add('?GImGui@@3PEAUImGuiContext@@EA DATA')
    if not exports or len(exports) >= 65535:
        raise ValueError(f'Invalid GUI bridge export count: {len(exports)}')
    return exports


def _write_gui_bridge_output(path: Path, text: str) -> None:
    """Keep unchanged bridge files current for incremental link builds."""
    content = text.replace("\n", os.linesep).encode("utf-8")
    if not path.exists() or path.read_bytes() != content:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(content)


def _gui_live_commands(entries: list[dict], target: str) -> list[dict]:
    commands = [entry for entry in entries
                if f"{target}.dir" in (entry.get("command") or " ".join(entry.get("arguments", [])))]
    if not commands:
        raise ValueError(f"No {target} compile commands in the selected build")
    return commands


def _generate_gui_live_bridge(database: Path, output: Path, image: str, target_platform: str = "win32",
                              *, support_targets: Sequence[str] = ()):
    database = database.resolve(strict=True)
    build_root = database.parent
    response_path = _gui_live_build_file(output if target_platform == "darwin" else output.with_suffix(".rsp"), build_root, ".rsp")
    if target_platform != "darwin":
        output = _gui_live_build_file(output, build_root, ".def")
    entries = json.loads(database.read_text(encoding='utf-8'))
    gui = _gui_live_commands(entries, "HoroGui")
    if target_platform == "darwin":
        _generate_gui_live_mac_flags(gui[0], response_path)
        return
    support = [entry for target in support_targets for entry in _gui_live_commands(entries, target)]
    exports = _gui_live_exports(gui + support, build_root)
    _write_gui_bridge_output(output, 'EXPORTS\n' + ''.join(f'    {name}\n' for name in sorted(exports)))
    definitions = re.findall(r'(?:^|\s)([-/]D(?:"[^"\n]+"|\S+))', gui[0]['command'])
    # RCC++ selects /EHa for its protected runtime calls; do not override it with /EHsc.
    flags = [ '/std:c++20', '/utf-8', '/D_DEBUG', '/DNOMINMAX', '/DHORO_GUI_RUNTIME_COMPILATION=1', '/DIMGUI_API=__declspec(dllimport)', *definitions]
    _write_gui_bridge_output(response_path, '\n'.join(flags) + '\n')
    print(f'Generated {len(exports)} private GUI host imports for {image}')


def _generate_gui_live_mac_flags(entry: dict, output: Path) -> None:
    """Preserve the host's definitions, SDK, target architecture and C++ ABI."""
    arguments = entry.get("arguments") or shlex.split(entry["command"])
    flags = []
    paired = {"-D", "-U", "-isysroot", "-arch", "-target", "--target", "-stdlib"}
    iterator = iter(arguments[1:])
    for argument in iterator:
        if argument in paired:
            try:
                flags.extend((argument, next(iterator)))
            except StopIteration as error:
                raise ValueError(f"Missing GUI compiler argument after {argument}") from error
        elif argument.startswith(("-D", "-U", "-std=", "-stdlib=", "-mmacosx-version-min=", "--sysroot=", "--target=")):
            flags.append(argument)
    flags.extend(("-std=c++20", "-DHORO_GUI_RUNTIME_COMPILATION=1"))
    # Clang response files use double-quoted arguments, not shell quoting.
    _write_gui_bridge_output(output, "".join('"' + flag.replace('\\', '\\\\').replace('"', '\\"') + '"\n' for flag in flags))


def gui_live_bridge_main(argv=None) -> int:
    """Generate the private native GUI import bridge for a configured development host."""
    parser = argparse.ArgumentParser(description=gui_live_bridge_main.__doc__)
    parser.add_argument("--compile-commands", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--image", required=True)
    parser.add_argument("--platform", choices=("win32", "darwin"), default="win32")
    parser.add_argument("--support-target", action="append", default=[])
    args = parser.parse_args(argv)
    _generate_gui_live_bridge(args.compile_commands, args.output, args.image, args.platform,
                              support_targets=args.support_target)
    return 0


def _run_release_notes_command(command, argv):
    """Load release tooling only for release commands."""
    if __package__:
        from .release_notes import COMMANDS
    else:
        from release_notes import COMMANDS
    return COMMANDS[command](argv)


TOOL_COMMANDS = {
    "gui-live-bridge": gui_live_bridge_main,
    "select-lavapipe-icd": select_lavapipe_main,
    "setup": setup_main,
    "open-pr": open_pr_main,
    "ci-cache-identity": ci_cache_main,
    "release-notes": partial(_run_release_notes_command, "release-notes"),
    "verify-release-archive": partial(_run_release_notes_command, "verify-release-archive"),
    "verify-release-notes": partial(_run_release_notes_command, "verify-release-notes"),
    "pr-annotations": pr_main,
    "qualify-xr-input": partial(xr_headless_main, "input", XR_INPUT_EVIDENCE),
    "qualify-xr-foundation": partial(xr_headless_main, "foundation", XR_FOUNDATION_EVIDENCE),
    "qualify-xr-mixed-reality": partial(xr_headless_main, "mixed-reality", XR_MIXED_REALITY_EVIDENCE),
    "qualify-xr-rendering": partial(xr_headless_main, "rendering", XR_RENDERING_EVIDENCE),
    "qualify-scene": scene_main,
    "qualify-character": character_main,
    "qualify-extension": extension_main,
    "qualify-save": save_main,
}


def main(argv=None) -> int:
    """Dispatch developer and delivery operations without spawning another script."""
    argv = list(sys.argv[1:] if argv is None else argv)
    if len(argv) == 2 and argv[0] == "help" and argv[1] in TOOL_COMMANDS:
        return TOOL_COMMANDS[argv[1]](["--help"]) or 0
    if argv and argv[0] in TOOL_COMMANDS:
        try:
            return TOOL_COMMANDS[argv[0]](argv[1:]) or 0
        except (ValueError, OSError) as error:
            print(str(error), file=sys.stderr)
            return 1
    if argv and argv[0] == "hook":
        parser = argparse.ArgumentParser(description="Run optional Git hook checks")
        parser.add_argument("name", choices=("pre-commit", "pre-push"))
        return run_hook(parser.parse_args(argv[1:]).name)
    return developer_main(argv)


if __name__ == "__main__":
    raise SystemExit(main())
