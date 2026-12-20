"""Run the required local NET release checks and emit a path-free JSON result."""

import argparse
import hashlib
import json
from pathlib import Path
import platform
import re
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET


# Exact CTest names prevent a renamed, filtered or empty suite from passing.
CASES = {
    "admission": "HoroNetworkModeHostIntegrationTests::Two actual product hosts negotiate authenticate acknowledge and dispatch over the same production transport service",
    "policy": "HoroNetworkModeHostIntegrationTests::A pre-active gameplay frame is rejected immediately and never buffered across authentication",
    "deadline": "HoroNetworkModeHostIntegrationTests::The exact controller-issued lifecycle expires before packet dispatch and queued actual-world travel",
    "initial": "HoroNetworkModeHostIntegrationTests::Product late join publishes authored and cooked Prefab fields after reconstruction",
    "recovery": "HoroReplicationInboundApplyTests::Interrupted late join requires the complete authored and prefab inventory after packet loss",
    "spawn": "HoroReplicationInboundApplyTests::In-flight spawn copies cannot populate a replacement Scene that reuses the authored slot",
    "rpc": "HoroNetworkRuntimeTests::RPC policy and rate enforcement guard real Scene transactions on the admitted transport route",
    "prediction": "HoroNetworkPhysicsPredictionTests::An exact latest authenticated receipt admits a single complete world correction",
    "interest": "HoroNetworkRuntimeTests::An interest probe reports only complete decisions for its pinned object",
    "travel": "HoroNetworkRuntimeTests::World travel handoff requires the exact prior binding and distinguishes prepare from commit",
    "reconnect": "HoroNetworkRuntimeTests::Confirmed disconnect reserves only the verified principal and requires another initial receipt",
    "shutdown": "HoroNetworkModeHostIntegrationTests::Concrete host disconnect and shutdown fence queued client travel at the canonical safe point",
    "drain": "HoroNetworkModeHostIntegrationTests::A generation-scoped server drain excludes late arrivals and bounds established work",
    "limits": "HoroNetworkApiTests::Malformed traffic tick cancellation close and shutdown preserve bounded accounting",
    "disabled": "HoroNetworkApiTests::disabled transport instrumentation avoids extra statistics sampling",
    "compatibility": "HoroNetworkSchemaReleaseTests::Offline automation checks both verified trees in canonical role order",
    "scale": "HoroNetworkRuntimeTests::Replication scale preserves peer budgets across movement, sleep, losses and teleport",
    "worker_shutdown": "HoroNetworkTransportNullTests::Owner shutdown during a packet callback fences a blocked poll and reclaims every lease",
    "slot_reuse": "HoroNetworkTransportNullTests::Bounded completion churn preserves first terminals across recycled connection slots",
}
WORKLOADS = {(8, 128, 0), (2, 128, 0), (8, 67, 0), (8, 67, 1)}
DIMENSIONS = {"peers": 16, "objects": 4096, "ticks": 128, "tick_hz": 20,
              "latency_ticks": 1, "loss_per_10000": 200, "clock_samples": 128}
# NET-006.9 charges one work unit per fixed-size record.
RECORD_BYTES = 96
MAX_ELIGIBLE_TICKS = 32
COUNTERS = ("packets_per_tick", "world_work", "overlap", "total_bytes", "total_lost",
            "fixture_bytes", "min_jain_ppm", "max_age", *DIMENSIONS)


class GateFailure(ValueError):
    """Only fixed public diagnostic codes may be returned to automation."""


def require(condition, reason):
    if not condition:
        raise GateFailure(reason)


def percentiles(line, key, reason):
    """The scale fixture emits ordered p50/p95/p99 triples from the same 128 ticks."""
    samples = re.findall(rf"\b{key}=([0-9]{{1,12}})/([0-9]{{1,12}})/([0-9]{{1,12}})(?= |$)", line)
    require(len(samples) == 1, reason)
    middle, high, tail = map(int, samples[0])
    require(middle <= high <= tail and tail > 0, reason)
    return middle, high, tail


def measurement(line):
    """Copy a fixed set of numeric counters, never arbitrary test output."""
    fields = {}
    for key in COUNTERS:
        matches = re.findall(rf"\b{key}=([0-9]{{1,18}})(?= |$)", line)
        require(len(matches) == 1, "invalid_measurement")
        fields[key] = int(matches[0])
    middle, high, tail = percentiles(line, "cpu_us", "invalid_cpu_sample")
    fields["ledger_p99_bytes"] = percentiles(line, "active_ledger_bytes", "invalid_ledger_sample")[2]
    fields["scheduled_p99_bytes"] = percentiles(line, "scheduled_bytes", "invalid_traffic_sample")[2]
    require(fields["scheduled_p99_bytes"] <= fields["world_work"] * RECORD_BYTES, "traffic_budget")
    require(fields["max_age"] <= MAX_ELIGIBLE_TICKS, "starvation")
    fields.update(cpu_p50_us=middle, cpu_p95_us=high, cpu_p99_us=tail)
    require(all(fields[key] == expected for key, expected in DIMENSIONS.items()), "workload_changed")
    require(800000 <= fields["min_jain_ppm"] <= 1000000, "fairness")
    require(fields["fixture_bytes"] and fields["total_bytes"] and fields["total_lost"], "empty_workload")
    return fields


def measurements(output):
    rows = [measurement(line) for line in output.splitlines() if line.startswith("NET-006.9 ")]
    workload = {(row["packets_per_tick"], row["world_work"], row["overlap"]) for row in rows}
    require(len(rows) == len(WORKLOADS) and workload == WORKLOADS, "incomplete_workloads")
    return rows


def checked_results(root):
    """Require one success per contract, including all native-physics-dependent checks."""
    cases = root.findall("testcase")
    require(root.tag == "testsuite" and len(cases) == len(CASES), "incomplete_suite")
    require(root.get("tests", str(len(cases))) == str(len(cases)), "inconsistent_summary")
    for key in ("errors", "failures", "skipped", "disabled"):
        require(root.get(key, "0") == "0", "inconsistent_summary")
    records = {case.get("name"): case for case in cases}
    require(records.keys() == set(CASES.values()), "incomplete_suite")
    for case in cases:
        require(case.get("status") == "run" and not any(
            case.find(key) is not None for key in ("failure", "error", "skipped")
        ), "unsuccessful_case")
    return measurements(records[CASES["scale"]].findtext("system-out") or "")


def run_ctest(build, *options):
    """Use only the fixed local selection. Suppress logs and command lines in automation output."""
    pattern = "^(" + "|".join(CASES.values()) + ")$"
    result = subprocess.run(
        ["ctest", "--test-dir", str(build), "-R", pattern, "--no-tests=error", *options],
        stdin=subprocess.DEVNULL, stdout=subprocess.PIPE if "--show-only=json-v1" in options else subprocess.DEVNULL,
        stderr=subprocess.DEVNULL, timeout=300, check=False,
    )
    require(result.returncode == 0, "ctest_failed")
    return result.stdout


def executable_paths(build, tests):
    require(len(tests) == len(CASES) and {case["name"] for case in tests} == set(CASES.values()), "missing_test")
    binaries = {}
    for case in tests:
        target, _, name = case["name"].partition("::")
        require(case["command"][1:] == [name.replace(",", r"\,")], "unexpected_filter")
        path = Path(case["command"][0]).resolve(strict=True)
        require(path.is_relative_to(build) and path.stem == target, "unexpected_test_binary")
        require(binaries.setdefault(target, path) == path, "inconsistent_test_binary")
    return binaries


def fingerprints(binaries):
    result = {}
    for target, path in binaries.items():
        digest = hashlib.sha256()
        with path.open("rb") as binary:
            for block in iter(lambda: binary.read(1024 * 1024), b""):
                digest.update(block)
        result[target] = digest.hexdigest()
    return result


def qualify(build, ceiling, ledger_limit=None):
    require(ledger_limit is None or ledger_limit > 0, "invalid_ledger_budget")
    require(0 < ceiling <= 1000000 // DIMENSIONS["tick_hz"], "invalid_cpu_budget")
    build = build.resolve(strict=True)
    metadata = json.loads(run_ctest(build, "--show-only=json-v1"))
    paths = executable_paths(build, metadata["tests"])
    before = fingerprints(paths)
    with tempfile.TemporaryDirectory(prefix="network qualification ") as staging:
        report = Path(staging) / "results.xml"
        run_ctest(build, "--timeout", "60", "--test-output-size-passed", "8192", "--output-junit", str(report))
        rows = checked_results(ET.parse(report).getroot())
    require(before == fingerprints(paths), "build_changed")
    cpu_ok = max(row["cpu_p99_us"] for row in rows) <= ceiling
    ledger_ok = ledger_limit is None or max(row["ledger_p99_bytes"] for row in rows) <= ledger_limit
    return {
        "format": "horo-network-local-v1", "passed": cpu_ok and ledger_ok, "checks": list(CASES),
        "host_os": platform.system(), "host_arch": platform.machine(), "test_binary_sha256": before,
        "workload": "NET-006.9", "backend": "deterministic", "cpu_p99_limit_us": ceiling,
        "ledger_p99_limit_bytes": ledger_limit, "max_eligible_ticks": MAX_ELIGIBLE_TICKS,
        "measurements": rows,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", required=True, type=Path)
    parser.add_argument("--max-cpu-p99-us", required=True, type=int)
    parser.add_argument("--max-ledger-p99-bytes", type=int, help="Limit p99 active replication ledger bytes in every workload")
    args = parser.parse_args()
    try:
        result = qualify(args.build, args.max_cpu_p99_us, args.max_ledger_p99_bytes)
    except GateFailure as failure:
        result = {"passed": False, "reason": str(failure)}
    except (OSError, ValueError, KeyError, TypeError, IndexError, ET.ParseError, subprocess.SubprocessError):
        result = {"passed": False, "reason": "qualification_unavailable"}
    print(json.dumps(result, sort_keys=True))
    return 0 if result["passed"] else 1


if __name__ == "__main__":
    sys.exit(main())
