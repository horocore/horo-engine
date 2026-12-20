"""Regression coverage for the local multiplayer qualification command."""

import json
import subprocess
import sys
import xml.etree.ElementTree as ET

import pytest

import qualify_network_release as gate


def sample(rate=8, work=128, overlap=0):
    scheduled = work * 96
    return (
        f"NET-006.9 packets_per_tick={rate} world_work={work} peers=16 overlap={overlap} objects=4096 "
        "ticks=128 tick_hz=20 latency_ticks=1 loss_per_10000=200 clock_samples=128 fixture_bytes=1207424 "
        "cohort_bytes=2952 total_bytes=1572864 total_lost=351 min_jain_ppm=990117 max_age=4 "
        "p50/p95/p99 cpu_us=508/687/807 active_ledger_bytes=93312/96768/96768 "
        f"scheduled_bytes={scheduled}/{scheduled}/{scheduled}"
    )


def suite():
    root = ET.Element("testsuite")
    for key, name in gate.CASES.items():
        case = ET.SubElement(root, "testcase", name=name, status="run")
        output = ET.SubElement(case, "system-out")
        output.text = "private child output\n"
        if key == "scale":
            output.text += "\n".join(sample(*work) for work in sorted(gate.WORKLOADS))
    return root


@pytest.mark.parametrize("reason", ["missing", "duplicate", "skipped", "failure", "error", "disabled"])
def test_any_unverified_contract_stops_qualification(reason):
    root = suite()
    if reason == "missing":
        root.remove(root[0])
    elif reason == "duplicate":
        root[0].set("name", root[1].get("name"))
    elif reason == "disabled":
        root[0].set("status", "disabled")
    else:
        ET.SubElement(root[0], reason)
    with pytest.raises(gate.GateFailure):
        gate.checked_results(root)


@pytest.mark.parametrize("before,after", [
    ("tick_hz=20", "tick_hz=0"),
    ("latency_ticks=1", "latency_ticks=2"),
    ("loss_per_10000=200", "loss_per_10000=0"),
    ("clock_samples=128", "clock_samples=127"),
    ("peers=16", "peers=16 peers=16"),
    ("min_jain_ppm=990117", "min_jain_ppm=799999"),
    ("total_lost=351", "total_lost=0"),
    ("max_age=4", "max_age=33"),
    ("93312/96768/96768", "0/0/0"),
    ("93312/96768/96768", "93312/92200/96768"),
    ("active_ledger_bytes=", "unknown="),
    ("scheduled_bytes=", "unknown="),
    ("12288/12288/12288", "12288/12288/12289"),
    ("508/687/807", "0/0/0"),
    ("508/687/807", "508/450/807"),
])
def test_unavailable_or_inconsistent_measurements_block_the_gate(before, after):
    with pytest.raises(gate.GateFailure):
        gate.measurement(sample().replace(before, after))


def test_a_repeated_workload_cannot_replace_the_overlapping_case():
    with pytest.raises(gate.GateFailure):
        gate.measurements("\n".join([sample()] * 4))


def install_runner(monkeypatch, build, *, replace=False):
    """Supply trusted test commands under a non-ASCII build path and alternate the executable on request."""
    build.mkdir()
    tests = []
    for name in gate.CASES.values():
        binary = build / name.split("::")[0]
        binary.write_bytes(b"fixture")
        tests.append({"name": name, "command": [str(binary), name.partition("::")[2].replace(",", r"\,")]})

    def run(directory, *options):
        assert directory == build
        if "--show-only=json-v1" in options:
            return json.dumps({"tests": tests})
        ET.ElementTree(suite()).write(options[-1])
        if replace:
            binary.write_bytes(b"new build")

    monkeypatch.setattr(gate, "run_ctest", run)
    return tests


def test_relabelled_filter_is_rejected(tmp_path, monkeypatch):
    build = tmp_path / "substitution"
    tests = install_runner(monkeypatch, build)
    tests[0]["command"][1] = tests[1]["command"][1]
    with pytest.raises(gate.GateFailure, match="unexpected_filter"):
        gate.qualify(build, 1000)


@pytest.mark.parametrize("key", ["tests", "errors", "failures", "skipped", "disabled"])
def test_contradictory_summary_blocks_results(key):
    root = suite()
    root.set(key, "1")
    with pytest.raises(gate.GateFailure, match="inconsistent_summary"):
        gate.checked_results(root)


@pytest.mark.parametrize("ceiling,passed", [(807, True), (806, False)])
def test_budget_decision_only_emits_whitelisted_measurements(tmp_path, monkeypatch, capsys, ceiling, passed):
    build = tmp_path / "Yerel ağ"
    install_runner(monkeypatch, build)
    monkeypatch.setattr(sys, "argv", ["gate", "--build", str(build), "--max-cpu-p99-us", str(ceiling)])
    assert gate.main() == (0 if passed else 1)
    output = capsys.readouterr().out
    assert "private child" not in output and str(tmp_path) not in output
    report = json.loads(output)
    assert report["passed"] is passed
    assert len(report["measurements"]) == 4
    assert len(report["test_binary_sha256"]) == len({x.split("::")[0] for x in gate.CASES.values()})


def test_build_replacement_during_qualification_blocks_results(tmp_path, monkeypatch):
    build = tmp_path / "rebuild"
    install_runner(monkeypatch, build, replace=True)
    with pytest.raises(gate.GateFailure, match="build_changed"):
        gate.qualify(build, 1000)


@pytest.mark.parametrize("ceiling", [0, -1, 50001])
def test_invalid_cpu_limit_is_rejected_before_start(tmp_path, ceiling):
    with pytest.raises(gate.GateFailure, match="invalid_cpu_budget"):
        gate.qualify(tmp_path, ceiling)


def test_runner_failure_returns_sanitized_nonzero_without_shell(tmp_path, capsys, monkeypatch):
    def fail(command, **kwargs):
        assert command[0] == "ctest"
        assert not kwargs.get("shell")
        assert str(tmp_path) in command
        raise subprocess.TimeoutExpired(command, 1, stderr=b"private detail")

    monkeypatch.setattr(subprocess, "run", fail)
    monkeypatch.setattr(sys, "argv", ["gate", "--build", str(tmp_path), "--max-cpu-p99-us", "900"])
    assert gate.main() == 1
    assert json.loads(capsys.readouterr().out) == {"passed": False, "reason": "qualification_unavailable"}


@pytest.mark.parametrize("limit,passed", [(96768, True), (96767, False)])
def test_ledger_limit_compares_the_worst_tail_and_preserves_evidence(tmp_path, monkeypatch, capsys, limit, passed):
    build = tmp_path / "profile"
    install_runner(monkeypatch, build)
    original = sample

    def varied(rate, work, overlap):
        row = original(rate, work, overlap)
        return row if overlap else row.replace("96768", "94464")

    monkeypatch.setattr(sys.modules[__name__], "sample", varied)
    monkeypatch.setattr(sys, "argv", ["gate", "--build", str(build), "--max-cpu-p99-us", "900",
                                      "--max-ledger-p99-bytes", str(limit)])
    assert gate.main() == (0 if passed else 1)
    report = json.loads(capsys.readouterr().out)
    assert report["passed"] is passed
    assert report["ledger_p99_limit_bytes"] == limit
    assert max(row["ledger_p99_bytes"] for row in report["measurements"]) == 96768
    assert {row["scheduled_p99_bytes"] for row in report["measurements"]} == {6432, 12288}


@pytest.mark.parametrize("limit", [0, -1])
def test_invalid_ledger_limit_is_rejected_before_start(tmp_path, limit):
    with pytest.raises(gate.GateFailure, match="invalid_ledger_budget"):
        gate.qualify(tmp_path, 1000, limit)
