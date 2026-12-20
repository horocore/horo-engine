"""Synthetic matrix artifacts exercise aggregation and gate behavior."""
from __future__ import annotations

import hashlib
import io
import json
from pathlib import Path
import subprocess
import sys
import zipfile

import pytest


SCRIPTS = Path(__file__).resolve().parents[2] / "scripts"
sys.path.insert(0, str(SCRIPTS))
try:
    import qualify_xr_android
    from qualify_xr_device import ALL_CHECKS, IDENTITY_FIELDS
    from qualify_xr_release import INTERACTION_SCENARIOS, REVIEWS
finally:
    sys.path.pop(0)

REVISION = "a" * 40
COMPONENT = "1" * 64
ANDROID_BUILD = "c" * 64
STREAMING_CLIENT = {
    "application": "Synthetic XR Client", "version": "2.7.1",
    "operatingSystem": "Headset OS", "operatingSystemVersion": "4.3.2",
}


def store(root, content):
    digest = hashlib.sha256(content).hexdigest()
    (root / digest).write_bytes(content)
    return digest


def display_capture(record):
    return {"schemaVersion": 1, "tuple": record["tuple"], "provenance": record["provenance"],
            "refreshMilliHertz": record["display"]["refreshMilliHertz"], "viewExtents": record["display"]["viewExtents"]}


def store_display_capture(root, record, content=None):
    if content is None:
        content = json.dumps(display_capture(record)).encode()
    digest = store(root, content)
    record["display"]["evidenceSha256"] = digest
    record["checks"]["displayEnumeration"]["evidenceSha256"] = digest


def timing_capture(record):
    return {"schemaVersion": 1, "tuple": record["tuple"], "provenance": record["provenance"],
            "targetRefreshMilliHertz": 90000, "durationNs": 1_000_000_000, "frameCount": 90,
            "peakFrameIntervalNs": 12_000_000, "missedDeadlines": 0, "swapchainFailures": 0}


def store_timing_capture(root, record):
    record["checks"]["renderTiming"]["evidenceSha256"] = store(root, json.dumps(timing_capture(record)).encode())


def store_physical_check_captures(root, record):
    for name in ("setup", "input", "comfort", "haptics", "lifecycle", "recovery"):
        artifact = store(root, f"redacted {record['provenance']['runId']} {name} observation".encode())
        capture = {"schemaVersion": 1, "evidenceLevel": "PhysicalDeviceQualification", "tuple": record["tuple"],
                   "provenance": record["provenance"], "check": name, "artifactSha256": artifact}
        record["checks"][name]["evidenceSha256"] = store(root, json.dumps(capture).encode())


def make_claim(root, mode, category="Reference"):
    identity = dict.fromkeys(IDENTITY_FIELDS, "synthetic")
    identity.update(buildSha256=store(root, f"{mode} executable".encode()),
                    packageReceiptSha256=store(root, f"{mode} package receipt".encode()),
                    connectionMode=mode, admittedExtensions=["XR_EXT_fixture"])
    if mode != "Standalone":
        identity.update(hostPlatform="Linux", renderer="Vulkan", runtimeVersion="1.2.3")
    if mode == "WirelessStreaming":
        identity["streamingClient"] = STREAMING_CLIENT.copy()
    observation = store(root, f"{mode} observation".encode())
    plan = "xr-smoke-v1"
    record = {
        "schemaVersion": 1, "category": category, "evidenceLevel": "PhysicalDeviceQualification",
        "status": "PassedWithLimitations", "tuple": identity,
        "provenance": {"testPlan": plan, "runId": mode, "sourceRevision": REVISION},
        "checks": {name: {"status": "Passed", "evidenceSha256": observation, "issue": None}
                   for name in ALL_CHECKS},
        "display": {"evidenceSha256": observation, "refreshMilliHertz": [90000],
                    "viewExtents": [{"width": 1024, "height": 800}, {"width": 1032, "height": 808}]},
    }
    record["checks"]["optionalMR"].update(status="NotRun", evidenceSha256=None, issue="outside-test-plan")
    store_display_capture(root, record)
    store_timing_capture(root, record)
    store_physical_check_captures(root, record)
    row = {
        "id": mode, "category": category, "owner": "xr-platform", "releaseClaim": True,
        "declaration": {"tuple": identity, "testPlan": plan}, "requiredOptionalChecks": ["haptics"],
        "recordSha256": store(root, json.dumps(record).encode()),
        "renderTimingLimits": {"minimumDurationNs": 1_000_000_000, "minimumFrameCount": 90,
                               "maximumPeakFrameIntervalNs": 12_000_000, "maximumMissedDeadlines": 0,
                               "maximumSwapchainFailures": 0},
    }
    if mode != "Standalone":
        row["desktopPreflightSha256"] = store(root, desktop_receipt(row))
        row["desktopComponentSha256"] = COMPONENT
    return row


def store_interaction_report(matrix, evidence, report=None):
    review = matrix["reviews"]["interaction"]
    if report is None:
        report = {
            "schemaVersion": 1, "sourceRevision": review["sourceRevision"], "evidenceLevel": review["evidenceLevel"],
            "scenarios": {name: {"status": "Passed", "artifactSha256": store(evidence, f"fixture: {name}".encode())}
                          for name in sorted(INTERACTION_SCENARIOS)},
        }
    review["artifactSha256"] = store(evidence, json.dumps(report).encode())
    return report


@pytest.fixture
def release(tmp_path):
    evidence = tmp_path / "XR evidence"
    evidence.mkdir()
    matrix = {
        "schemaVersion": 1, "sourceRevision": REVISION,
        "reviews": {name: {"owner": f"xr-{name}", "status": "Passed", "sourceRevision": REVISION,
                           "evidenceLevel": "DeterministicFake", "artifactSha256": store(evidence, name.encode())}
                    for name in REVIEWS},
        "tuples": [make_claim(evidence, "Standalone"), make_claim(evidence, "Tethered")],
    }
    capture_android_smoke(matrix["tuples"][0], evidence)
    store_interaction_report(matrix, evidence)
    return matrix, evidence


def run_matrix(release):
    matrix, evidence = release
    plan = evidence.parent / "release-matrix.json"
    plan.write_text(json.dumps(matrix), encoding="utf-8")
    return subprocess.run(
        [sys.executable, str(SCRIPTS / "qualify_xr_release.py"), str(plan), "--evidence-dir", str(evidence)],
        capture_output=True, text=True, check=False,
    )


def test_reference_pair_and_optional_planning_owner(release):
    matrix, evidence = release
    planned = make_claim(evidence, "WirelessStreaming", "Compatibility")
    planned.update(category="Future", releaseClaim=False, declaration=None, recordSha256=None, desktopPreflightSha256=None)
    matrix["tuples"].append(planned)
    result = run_matrix(release)
    assert result.returncode == 0, result.stderr
    assert "WirelessStreaming (xr-platform): Future planning" in result.stdout
    assert "XR 1.0 matrix evidence passed" in result.stdout


def test_interaction_review_requires_executed_scenarios(release):
    matrix, evidence = release
    matrix["reviews"]["interaction"]["evidenceLevel"] = "StaticContract"
    store_interaction_report(matrix, evidence)

    result = run_matrix(release)
    assert result.returncode == 1
    assert "interaction (xr-interaction): Static contracts cannot prove interaction scenario execution" in result.stderr
    assert "XR 1.0 matrix evidence passed" not in result.stdout


@pytest.mark.parametrize(("change", "reason"), [
    ("missing-scenario", "Unexpected fields in interaction qualification scenarios"),
    ("blocked-scenario", "Interaction scenario trackingLoss has no passing evidence"),
    ("stale-revision", "Interaction report is from another source revision"),
    ("mislabeled-level", "Interaction report evidence level differs from its review"),
    ("missing-artifact", "Missing regular artifact"),
    ("product-artifact", "Interaction scenario ray must reference its own qualification evidence"),
])
def test_interaction_review_requires_complete_revision_bound_scenario_evidence(release, change, reason):
    matrix, evidence = release
    report = store_interaction_report(matrix, evidence)
    if change == "missing-scenario":
        del report["scenarios"]["captureCancellation"]
    elif change == "blocked-scenario":
        report["scenarios"]["trackingLoss"]["status"] = "NotRun"
    elif change == "stale-revision":
        report["sourceRevision"] = "b" * 40
    elif change == "mislabeled-level":
        report["evidenceLevel"] = "PhysicalDeviceQualification"
    elif change == "missing-artifact":
        report["scenarios"]["ray"]["artifactSha256"] = "f" * 64
    elif change == "product-artifact":
        report["scenarios"]["ray"]["artifactSha256"] = matrix["tuples"][0]["declaration"]["tuple"]["buildSha256"]
    store_interaction_report(matrix, evidence, report)
    result = run_matrix(release)
    assert result.returncode == 1
    assert f"interaction (xr-interaction): {reason}" in result.stderr


@pytest.mark.parametrize(("change", "reason"), [
    ("valid", None),
    ("blocked", None),
    ("category", "Evidence category does not match the matrix row"),
    ("tuple", "Evidence does not match the declared product tuple"),
    ("plan", "Evidence uses a different test plan"),
    ("missing", "Missing regular artifact"),
])
def test_planning_row_reports_and_checks_an_attached_smoke_record(release, change, reason):
    matrix, evidence = release
    planned = make_claim(evidence, "WirelessStreaming", "Compatibility")
    planned["releaseClaim"] = False
    record = json.loads((evidence / planned["recordSha256"]).read_bytes())
    record["evidenceLevel"] = "SimulatorReplay"
    if change == "blocked":
        record.update(evidenceLevel="PhysicalDeviceQualification", status="Blocked", display=None)
        record["provenance"]["runId"] = None
        for check in record["checks"].values():
            check.update(status="NotRun", evidenceSha256=None, issue="headset-unavailable")
    elif change == "category":
        record["category"] = "Enterprise"
    elif change == "tuple":
        record["tuple"]["runtimeVersion"] = "other"
    elif change == "plan":
        record["provenance"]["testPlan"] = "other"
    planned["recordSha256"] = store(evidence, json.dumps(record).encode())
    if change == "missing":
        (evidence / planned["recordSha256"]).unlink()
    matrix["tuples"].append(planned)

    result = run_matrix(release)
    if reason is None:
        assert result.returncode == 0, result.stderr
        outcome = f"{record['evidenceLevel']}, {record['status']}"
        assert f"WirelessStreaming (xr-platform): Compatibility planning ({outcome})" in result.stdout
    else:
        assert result.returncode == 1
        assert f"WirelessStreaming (xr-platform): {reason}" in result.stderr
        assert "XR 1.0 matrix evidence passed" not in result.stdout


@pytest.mark.parametrize("version", [True, 1.0])
def test_release_matrix_requires_an_integer_schema_version(release, version):
    matrix, _ = release
    matrix["schemaVersion"] = version
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Unsupported release matrix schema" in result.stderr


@pytest.mark.parametrize(("host", "renderer"), [("visionOS", "Metal"), ("Linux", "Vulkan"), ("Android", "OpenGL")])
def test_standalone_release_requires_the_packaged_android_vulkan_route(release, host, renderer):
    matrix, evidence = release
    candidate = make_claim(evidence, "Standalone")
    candidate["id"] = "unqualified-standalone"
    update_claim_identity(candidate, evidence, hostPlatform=host, renderer=renderer)
    matrix["tuples"].append(candidate)

    result = run_matrix(release)
    assert result.returncode == 1
    assert "unqualified-standalone (xr-platform): XR 1.0 standalone claims require the packaged Android Vulkan route" in result.stderr
    assert "XR 1.0 matrix evidence passed" not in result.stdout

    candidate.update(category="Future", releaseClaim=False, recordSha256=None)
    planned = run_matrix(release)
    assert planned.returncode == 0, planned.stderr
    assert "unqualified-standalone (xr-platform): Future planning" in planned.stdout


@pytest.mark.parametrize(("source_check", "target_check"), [
    ("input", "input"),
    ("input", "comfort"),
    ("displayEnumeration", "input"),
    ("renderTiming", "comfort"),
])
def test_physical_observation_cannot_be_rewrapped_for_another_connection(release, source_check, target_check):
    matrix, evidence = release
    first_row, second_row = matrix["tuples"]
    first = json.loads((evidence / first_row["recordSha256"]).read_bytes())
    second = json.loads((evidence / second_row["recordSha256"]).read_bytes())
    source_digest = first["checks"][source_check]["evidenceSha256"]
    original = json.loads((evidence / source_digest).read_bytes())
    replacement = json.loads((evidence / second["checks"][target_check]["evidenceSha256"]).read_bytes())
    replacement["artifactSha256"] = original.get("artifactSha256", source_digest)
    second["checks"][target_check]["evidenceSha256"] = store(evidence, json.dumps(replacement).encode())
    second_row["recordSha256"] = store(evidence, json.dumps(second).encode())

    result = run_matrix(release)
    assert result.returncode == 1
    expected = ("Physical observation artifact was reused across smoke runs" if source_check == "input"
                else "Physical observation capture is from a different product tuple or smoke run")
    assert f"Tethered (xr-platform): {expected}" in result.stderr


@pytest.mark.parametrize("level", ["DeterministicFake", "SimulatorReplay"])
@pytest.mark.parametrize("planning_first", [False, True])
def test_planning_checks_cannot_supply_physical_observations(release, level, planning_first):
    matrix, evidence = release
    desktop = matrix["tuples"][1]
    planned = make_claim(evidence, "WirelessStreaming", category="Future")
    planned["releaseClaim"] = False
    simulation = json.loads((evidence / planned["recordSha256"]).read_bytes())
    simulation["evidenceLevel"] = level
    observation = store(evidence, b"redacted tracking-loss observations")
    simulation["checks"]["recovery"]["evidenceSha256"] = observation
    planned["recordSha256"] = store(evidence, json.dumps(simulation).encode())
    matrix["tuples"].insert(0 if planning_first else len(matrix["tuples"]), planned)

    physical = json.loads((evidence / desktop["recordSha256"]).read_bytes())
    check = physical["checks"]["input"]
    receipt = json.loads((evidence / check["evidenceSha256"]).read_bytes())
    receipt["artifactSha256"] = observation
    check["evidenceSha256"] = store(evidence, json.dumps(receipt).encode())
    desktop["recordSha256"] = store(evidence, json.dumps(physical).encode())

    result = run_matrix(release)
    assert result.returncode == 1
    assert "Tethered (xr-platform): Physical observation refers to nonphysical planning evidence" in result.stderr
    assert "Tethered (xr-platform): Passed" not in result.stdout
    assert f"WirelessStreaming (xr-platform): Future planning ({level}, PassedWithLimitations)" in result.stdout


@pytest.mark.parametrize("source", ["earlier-plan", "later-plan", "interaction"])
@pytest.mark.parametrize("level", ["SimulatorReplay", "RuntimeCompatibility", "PhysicalDeviceQualification"])
def test_planning_row_cannot_relabel_simulated_observations(release, source, level):
    matrix, evidence = release
    planned = make_claim(evidence, "WirelessStreaming", category="Future")
    planned["releaseClaim"] = False
    record = json.loads((evidence / planned["recordSha256"]).read_bytes())
    record["evidenceLevel"] = level
    matrix["tuples"].append(planned)
    if source == "interaction":
        matrix["reviews"]["interaction"]["evidenceLevel"] = "SimulatorReplay"
        report = store_interaction_report(matrix, evidence)
        record["checks"]["recovery"]["evidenceSha256"] = report["scenarios"]["trackingLoss"]["artifactSha256"]
    else:
        replay = dict(record, evidenceLevel="SimulatorReplay")
        simulation = dict(planned, id="replay", recordSha256=store(evidence, json.dumps(replay).encode()))
        matrix["tuples"].insert(0 if source == "earlier-plan" else len(matrix["tuples"]), simulation)
    planned["recordSha256"] = store(evidence, json.dumps(record).encode())

    result = run_matrix(release)
    label = "WirelessStreaming (xr-platform)"
    if level == "SimulatorReplay":
        assert result.returncode == 0, result.stderr
        assert f"{label}: Future planning (SimulatorReplay, PassedWithLimitations)" in result.stdout
    else:
        assert result.returncode == 1
        origin = "subsystem" if source == "interaction" else "planning"
        assert f"{label}: Planning row cannot upgrade {origin} evidence to {level}" in result.stderr
        assert f"{label}: Future planning" not in result.stdout


@pytest.mark.parametrize("review_name", ["input", "interaction"])
@pytest.mark.parametrize(("source", "level", "accepted"), [
    ("SimulatorReplay", "SimulatorReplay", True),
    ("SimulatorReplay", "RuntimeCompatibility", False),
    ("SimulatorReplay", "PhysicalDeviceQualification", False),
    ("RuntimeCompatibility", "RuntimeCompatibility", True),
    ("RuntimeCompatibility", "PhysicalDeviceQualification", False),
])
def test_review_cannot_upgrade_planning_evidence(release, review_name, source, level, accepted):
    matrix, evidence = release
    planned = make_claim(evidence, "WirelessStreaming", category="Future")
    planned["releaseClaim"] = False
    record = json.loads((evidence / planned["recordSha256"]).read_bytes())
    record["evidenceLevel"] = source
    observation = store(evidence, b"tracking recovery observation")
    record["checks"]["recovery"]["evidenceSha256"] = observation
    planned["recordSha256"] = store(evidence, json.dumps(record).encode())
    matrix["tuples"].append(planned)

    review = matrix["reviews"][review_name]
    review["evidenceLevel"] = level
    if review_name == "interaction":
        report = store_interaction_report(matrix, evidence)
        report["scenarios"]["trackingLoss"]["artifactSha256"] = observation
        store_interaction_report(matrix, evidence, report)
    else:
        review["artifactSha256"] = observation

    result = run_matrix(release)
    if accepted:
        assert result.returncode == 0, result.stderr
    else:
        assert result.returncode == 1
        assert f"{review_name} (xr-{review_name})" in result.stderr
        assert f"cannot upgrade planning evidence to {level}" in result.stderr
        assert "XR 1.0 matrix evidence passed" not in result.stdout


@pytest.mark.parametrize("level", ["DeterministicFake", "SimulatorReplay"])
def test_interaction_execution_cannot_reuse_static_review_output(release, level):
    matrix, evidence = release
    matrix["reviews"]["interaction"]["evidenceLevel"] = level
    report = store_interaction_report(matrix, evidence)
    matrix["reviews"]["input"].update(evidenceLevel="StaticContract",
                                      artifactSha256=report["scenarios"]["trackingLoss"]["artifactSha256"])

    result = run_matrix(release)
    assert result.returncode == 1
    assert f"interaction (xr-interaction): Review cannot upgrade subsystem evidence to {level}" in result.stderr


@pytest.mark.parametrize(("source", "target", "accepted"), [
    ("SimulatorReplay", "RuntimeCompatibility", False),
    ("DeterministicFake", "PhysicalDeviceQualification", False),
    ("RuntimeCompatibility", "PhysicalDeviceQualification", False),
    ("SimulatorReplay", "SimulatorReplay", True),
    ("RuntimeCompatibility", "RuntimeCompatibility", True),
])
@pytest.mark.parametrize("source_review", ["input", "interaction"])
def test_subsystem_reviews_cannot_upgrade_another_reviews_observation(release, source, target, accepted, source_review):
    matrix, evidence = release
    target_review = "interaction" if source_review == "input" else "input"
    matrix["reviews"][source_review]["evidenceLevel"] = source
    matrix["reviews"][target_review]["evidenceLevel"] = target
    report = store_interaction_report(matrix, evidence)
    matrix["reviews"]["input"]["artifactSha256"] = report["scenarios"]["trackingLoss"]["artifactSha256"]

    result = run_matrix(release)
    if accepted:
        assert result.returncode == 0, result.stderr
    else:
        assert result.returncode == 1
        assert f"{target_review} (xr-{target_review}): Review cannot upgrade subsystem evidence to {target}" in result.stderr
        assert "XR 1.0 matrix evidence passed" not in result.stdout


def test_android_host_scenario_cannot_reuse_simulator_planning_evidence(release):
    matrix, evidence = release
    android = matrix["tuples"][0]
    host = json.loads((evidence / android["androidHostQualificationSha256"]).read_bytes())
    planned = make_claim(evidence, "WirelessStreaming", category="Conditional")
    planned["releaseClaim"] = False
    simulation = json.loads((evidence / planned["recordSha256"]).read_bytes())
    simulation["evidenceLevel"] = "SimulatorReplay"
    simulation["checks"]["recovery"]["evidenceSha256"] = host["checks"]["pressureRecovery"]
    planned["recordSha256"] = store(evidence, json.dumps(simulation).encode())
    matrix["tuples"].append(planned)

    result = run_matrix(release)
    assert result.returncode == 1
    assert "Standalone (xr-platform): Physical observation refers to nonphysical planning evidence" in result.stderr
    assert "Standalone (xr-platform): Passed" not in result.stdout


def test_one_physical_observation_can_support_multiple_checks_in_the_same_run(release):
    matrix, evidence = release
    row = matrix["tuples"][0]
    record = json.loads((evidence / row["recordSha256"]).read_bytes())
    first = json.loads((evidence / record["checks"]["input"]["evidenceSha256"]).read_bytes())
    second = json.loads((evidence / record["checks"]["comfort"]["evidenceSha256"]).read_bytes())
    second["artifactSha256"] = first["artifactSha256"]
    record["checks"]["comfort"]["evidenceSha256"] = store(evidence, json.dumps(second).encode())
    row["recordSha256"] = store(evidence, json.dumps(record).encode())

    result = run_matrix(release)
    assert result.returncode == 0, result.stderr


@pytest.mark.parametrize("private", [
    {"XR.Camera_Frame": "private-device-capture"},
    {"eye_gaze": {"sample": "private-device-capture"}},
    {"XR.Gaze.Poses": ["private-device-capture"]},
    {"XR": {"eye_gaze": [{"direction": "private-device-capture"}]}},
])
def test_release_rejects_private_mixed_reality_data_without_echoing_it(release, private):
    matrix, evidence = release
    row = matrix["tuples"][0]
    record = json.loads((evidence / row["recordSha256"]).read_bytes())
    receipt = json.loads((evidence / record["checks"]["input"]["evidenceSha256"]).read_bytes())
    observation = {"input": {"observations": [private]}}
    receipt["artifactSha256"] = store(evidence, json.dumps(observation).encode())
    record["checks"]["input"]["evidenceSha256"] = store(evidence, json.dumps(receipt).encode())
    row["recordSha256"] = store(evidence, json.dumps(record).encode())

    result = run_matrix(release)
    assert result.returncode == 1
    assert "Physical observation contains a private XR field" in result.stderr
    assert "private-device-capture" not in result.stderr + result.stdout


@pytest.mark.parametrize("specialized", ["displayEnumeration", "renderTiming"])
@pytest.mark.parametrize("wrapper", ["unwrapped", "array", "object", "annotated"])
def test_specialized_capture_cannot_replace_input_observation_from_the_same_run(release, specialized, wrapper):
    matrix, evidence = release
    row = matrix["tuples"][0]
    record = json.loads((evidence / row["recordSha256"]).read_bytes())
    receipt = json.loads((evidence / record["checks"]["input"]["evidenceSha256"]).read_bytes())
    capture = json.loads((evidence / record["checks"][specialized]["evidenceSha256"]).read_bytes())
    if wrapper == "array":
        capture = [capture]
    elif wrapper == "object":
        capture = {"observations": [capture]}
    elif wrapper == "annotated":
        capture = {"observations": [dict(capture, note="redacted display and timing output")]}
    receipt["artifactSha256"] = store(evidence, json.dumps(capture, indent=2).encode())
    record["checks"]["input"]["evidenceSha256"] = store(evidence, json.dumps(receipt).encode())
    row["recordSha256"] = store(evidence, json.dumps(record).encode())

    result = run_matrix(release)
    assert result.returncode == 1
    assert "Physical observation refers to a specialized XR capture" in result.stderr


@pytest.mark.parametrize(("substitute", "reason"), [
    ("buildSha256", "Physical observation refers to a product build or package receipt"),
    ("packageReceiptSha256", "Physical observation refers to a product build or package receipt"),
    ("SimulatorReplay", "Physical observation must identify physical evidence"),
    ("smoke-summary", "Physical observation refers to a smoke summary"),
])
def test_input_evidence_requires_an_actual_physical_observation(release, substitute, reason):
    matrix, evidence = release
    row = matrix["tuples"][0]
    record = json.loads((evidence / row["recordSha256"]).read_bytes())
    receipt = json.loads((evidence / record["checks"]["input"]["evidenceSha256"]).read_bytes())
    if substitute in record["tuple"]:
        observation = record["tuple"][substitute]
    elif substitute == "smoke-summary":
        observation = row["recordSha256"]
    else:
        capture = {field: receipt[field] for field in ("schemaVersion", "tuple", "provenance")}
        capture["evidenceLevel"] = substitute
        observation = store(evidence, json.dumps(capture).encode())
    receipt["artifactSha256"] = observation
    record["checks"]["input"]["evidenceSha256"] = store(evidence, json.dumps(receipt).encode())
    row["recordSha256"] = store(evidence, json.dumps(record).encode())

    result = run_matrix(release)
    assert result.returncode == 1
    assert reason in result.stderr


@pytest.mark.parametrize("reverse", [False, True])
def test_receipt_bytes_cannot_be_rewrapped_as_observation_for_another_run(release, reverse):
    matrix, evidence = release
    source, target = matrix["tuples"]
    first = json.loads((evidence / source["recordSha256"]).read_bytes())
    second = json.loads((evidence / target["recordSha256"]).read_bytes())
    replacement = json.loads((evidence / second["checks"]["input"]["evidenceSha256"]).read_bytes())
    replacement["artifactSha256"] = first["checks"]["input"]["evidenceSha256"]
    second["checks"]["input"]["evidenceSha256"] = store(evidence, json.dumps(replacement).encode())
    target["recordSha256"] = store(evidence, json.dumps(second).encode())
    if reverse:
        matrix["tuples"].reverse()

    result = run_matrix(release)
    assert result.returncode == 1
    assert "observation refers to a physical check receipt" in result.stderr


@pytest.mark.parametrize("check", ["haptics", "displayEnumeration", "renderTiming"])
def test_unlisted_foreign_capture_cannot_supply_physical_observations(release, check):
    matrix, evidence = release
    source, target = matrix["tuples"]
    first = json.loads((evidence / source["recordSha256"]).read_bytes())
    second = json.loads((evidence / target["recordSha256"]).read_bytes())
    source["requiredOptionalChecks"] = []
    source_digest = first["checks"][check]["evidenceSha256"]
    capture = json.loads((evidence / source_digest).read_bytes())
    capture["provenance"]["runId"] = "unlisted-foreign-run"
    replacement = json.loads((evidence / second["checks"]["input"]["evidenceSha256"]).read_bytes())
    replacement["artifactSha256"] = store(evidence, json.dumps(capture).encode())
    second["checks"]["input"]["evidenceSha256"] = store(evidence, json.dumps(replacement).encode())
    target["recordSha256"] = store(evidence, json.dumps(second).encode())

    result = run_matrix(release)
    assert result.returncode == 1
    assert ("observation refers to a physical check receipt" if check == "haptics"
            else "Physical observation capture is from a different product tuple or smoke run") in result.stderr


@pytest.mark.parametrize(("status", "foreign", "error"), [
    ("Passed", False, None),
    ("Passed", True, "haptics capture is from a different product tuple"),
    ("PassedWithLimitations", True, "haptics capture is from a different product tuple"),
    ("NotRun", False, None),
])
def test_reported_haptics_are_bound_to_the_smoke_run_even_without_a_claim(release, status, foreign, error):
    matrix, evidence = release
    row, other = matrix["tuples"]
    row["requiredOptionalChecks"] = []
    record = json.loads((evidence / row["recordSha256"]).read_bytes())
    haptics = record["checks"]["haptics"]
    haptics["status"] = status
    if status != "Passed":
        record["status"] = "PassedWithLimitations"
        haptics["issue"] = "limited-haptics"
    if status == "NotRun":
        haptics["evidenceSha256"] = None
    if foreign:
        unrelated = json.loads((evidence / other["recordSha256"]).read_bytes())
        haptics["evidenceSha256"] = unrelated["checks"]["haptics"]["evidenceSha256"]
    row["recordSha256"] = store(evidence, json.dumps(record).encode())
    declaration = evidence / store(evidence, json.dumps(row["declaration"]).encode())

    release_result = run_matrix(release)
    device_result = subprocess.run(
        [sys.executable, str(SCRIPTS / "qualify_xr_device.py"), str(evidence / row["recordSha256"]),
         "--expect", str(declaration), "--physical-check-evidence-dir", str(evidence)],
        capture_output=True, text=True, check=False,
    )
    for result in (release_result, device_result):
        assert result.returncode == int(error is not None), result.stderr
        if error is not None:
            assert error in result.stderr


@pytest.mark.parametrize("view_count", [1, 4])
def test_xr_1_0_claim_requires_physical_stereo_capture(release, view_count):
    matrix, evidence = release
    row = matrix["tuples"][1]
    record = json.loads((evidence / row["recordSha256"]).read_bytes())
    record["display"]["viewExtents"] = [{"width": 1024, "height": 800}] * view_count
    store_display_capture(evidence, record)
    row["recordSha256"] = store(evidence, json.dumps(record).encode())
    result = run_matrix(release)
    assert result.returncode == 1
    assert "XR 1.0 requires a primary stereo display capture" in result.stderr


@pytest.mark.parametrize(("measurements", "error"), [
    ("0,2,1024,800,1032,808", None),
    ("0,4,1024,800,1032,808,640,480,648,488", "Desktop preflight must report primary stereo for XR 1.0"),
])
def test_xr_1_0_claim_requires_stereo_in_a_measured_desktop_probe(release, measurements, error):
    matrix, evidence = release
    row = matrix["tuples"][1]
    preflight = desktop_receipt(row).replace(b"qualification-v2", b"qualification-v3").removesuffix(b"\n")
    row["desktopPreflightSha256"] = store(evidence, preflight + f" display={measurements}\n".encode())
    result = run_matrix(release)
    if error is None:
        assert result.returncode == 0, result.stderr
    else:
        assert result.returncode == 1
        assert error in result.stderr


@pytest.mark.parametrize(("changes", "reason"), [
    ({"durationNs": 999_999_999}, "did not meet the required duration"),
    ({"frameCount": 89}, "did not meet the required duration"),
    ({"peakFrameIntervalNs": 12_000_001}, "exceeded the declared limits"),
    ({"missedDeadlines": 1}, "exceeded the declared limits"),
    ({"swapchainFailures": 1}, "exceeded the declared limits"),
    ({"durationNs": 1_080_000_001}, "Render timing interval totals are inconsistent"),
    ({"targetRefreshMilliHertz": 120000}, "target was not enumerated"),
    ({"frameCount": True}, "Invalid render timing measurements"),
    ({"provenance": {"runId": "foreign"}}, "from a different smoke run"),
    ({"tuple": {"connectionMode": "WirelessStreaming"}}, "from a different product tuple"),
    ({"privateData": "raw-frame-details"}, "Unexpected fields in render timing capture"),
])
def test_release_requires_timing_evidence_from_the_declared_run(release, changes, reason):
    matrix, evidence = release
    row = matrix["tuples"][1]
    record = json.loads((evidence / row["recordSha256"]).read_bytes())
    capture = timing_capture(record) | changes
    record["checks"]["renderTiming"]["evidenceSha256"] = store(evidence, json.dumps(capture).encode())
    row["recordSha256"] = store(evidence, json.dumps(record).encode())
    result = run_matrix(release)
    assert result.returncode == 1
    assert reason in result.stderr
    assert "raw-frame-details" not in result.stderr


def test_release_claim_requires_explicit_timing_limits(release):
    matrix, _ = release
    del matrix["tuples"][0]["renderTimingLimits"]
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Claimed tuple requires render timing limits" in result.stderr


@pytest.mark.parametrize(("changes", "error"), [
    ({}, None),
    ({"targetRefreshMilliHertz": 120000}, "target was not enumerated"),
    ({"durationNs": 1_080_000_001}, "Render timing interval totals are inconsistent"),
])
def test_single_device_timing_check_uses_the_release_contract(release, changes, error):
    matrix, evidence = release
    row = matrix["tuples"][0]
    record = json.loads((evidence / row["recordSha256"]).read_bytes())
    timing_digest = store(evidence, json.dumps(timing_capture(record) | changes).encode())
    record["checks"]["renderTiming"]["evidenceSha256"] = timing_digest
    record_path = evidence / store(evidence, json.dumps(record).encode())
    declaration = evidence / store(evidence, json.dumps(row["declaration"]).encode())
    limits = evidence / store(evidence, json.dumps(row["renderTimingLimits"]).encode())

    result = subprocess.run(
        [sys.executable, str(SCRIPTS / "qualify_xr_device.py"), str(record_path), "--expect", str(declaration),
         "--display-capture", str(evidence / record["display"]["evidenceSha256"]),
         "--render-timing-capture", str(evidence / timing_digest), "--render-timing-limits", str(limits)],
        capture_output=True, text=True, check=False,
    )

    if error is None:
        assert result.returncode == 0, result.stderr
        assert "Runtime timing capture meets the declared limits" in result.stdout
    else:
        assert result.returncode == 1
        assert error in result.stderr


@pytest.mark.parametrize("counter", ["missedDeadlines", "swapchainFailures"])
@pytest.mark.parametrize("count", [90, 91, -1, True])
def test_render_timing_counts_are_bounded_by_observed_frames_even_with_relaxed_limits(release, counter, count):
    matrix, evidence = release
    row = matrix["tuples"][1]
    record = json.loads((evidence / row["recordSha256"]).read_bytes())
    capture = timing_capture(record) | {counter: count}
    row["renderTimingLimits"].update(maximumMissedDeadlines=100, maximumSwapchainFailures=100)
    record["checks"]["renderTiming"]["evidenceSha256"] = store(evidence, json.dumps(capture).encode())
    row["recordSha256"] = store(evidence, json.dumps(record).encode())
    result = run_matrix(release)
    if count == capture["frameCount"]:
        assert result.returncode == 0, result.stderr
    else:
        assert result.returncode == 1
        assert "Invalid render timing measurements" in result.stderr


@pytest.mark.parametrize(("duration", "accepted"), [(100, False), (101, True), (200, True), (201, False)])
def test_timing_window_is_the_sum_of_its_measured_frame_intervals(release, duration, accepted):
    matrix, evidence = release
    row = matrix["tuples"][1]
    record = json.loads((evidence / row["recordSha256"]).read_bytes())
    capture = timing_capture(record) | {"durationNs": duration, "frameCount": 2, "peakFrameIntervalNs": 100}
    row["renderTimingLimits"].update(minimumDurationNs=1, minimumFrameCount=2, maximumPeakFrameIntervalNs=100)
    record["checks"]["renderTiming"]["evidenceSha256"] = store(evidence, json.dumps(capture).encode())
    row["recordSha256"] = store(evidence, json.dumps(record).encode())
    result = run_matrix(release)
    assert result.returncode == (0 if accepted else 1), result.stderr
    if not accepted:
        assert "Render timing interval totals are inconsistent" in result.stderr


def test_release_rejects_a_generic_artifact_with_a_valid_digest_for_timing(release):
    matrix, evidence = release
    row = matrix["tuples"][1]
    record = json.loads((evidence / row["recordSha256"]).read_bytes())
    record["checks"]["renderTiming"]["evidenceSha256"] = store(evidence, b"{}")
    row["recordSha256"] = store(evidence, json.dumps(record).encode())
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Unexpected fields in render timing capture" in result.stderr


def test_a_failed_unclaimed_capability_cannot_be_reported_as_limited(release):
    matrix, evidence = release
    row = matrix["tuples"][0]
    record = json.loads((evidence / row["recordSha256"]).read_bytes())
    record["status"] = "PassedWithLimitations"
    record["checks"]["optionalMR"].update(status="Failed", evidenceSha256=store(evidence, b"MR failure"), issue="XR-123")
    row["recordSha256"] = store(evidence, json.dumps(record).encode())
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Standalone (xr-platform): A failed check requires a Failed record" in result.stderr


@pytest.fixture
def mr_claim(release):
    matrix, evidence = release
    row = matrix["tuples"][0]
    record = json.loads((evidence / row["recordSha256"]).read_bytes())
    record["status"] = "Passed"
    record["checks"]["optionalMR"].update(status="Passed", evidenceSha256=store(evidence, b"Legacy MR note"), issue=None)
    row["requiredOptionalChecks"].append("optionalMR")
    row["declaration"]["mixedRealityCapabilities"] = ["passthrough", "spatialAnchorPersistence"]
    extensions = ["XR_FB_passthrough", "XR_MSFT_spatial_anchor", "XR_MSFT_spatial_anchor_persistence"]
    row["declaration"]["tuple"]["admittedExtensions"] = extensions.copy()
    record["tuple"]["admittedExtensions"] = extensions.copy()
    store_display_capture(evidence, record)
    store_timing_capture(evidence, record)
    store_physical_check_captures(evidence, record)
    row["recordSha256"] = store(evidence, json.dumps(record).encode())
    checks = dict.fromkeys(("operation", "consentDenial", "revocation", "fallback", "shutdown"), True)
    capture = {"schemaVersion": 1, "evidenceLevel": "PhysicalDeviceQualification",
               "tuple": record["tuple"].copy(), "provenance": record["provenance"].copy(),
               "capabilities": {"passthrough": checks.copy(),
                                "spatialAnchorPersistence": dict(checks, restore=True, staleLocalization=True)}}
    return row, record, capture


@pytest.mark.parametrize(("capability", "scenario"), [
    ("scenePlanes", "consentDenial"),
    ("environmentHitTesting", "revocation"),
    ("spatialAnchors", "relocalization"),
    ("lightEstimation", "shutdown"),
])
def test_mixed_reality_requires_every_scenario_on_each_admitted_route(release, mr_claim, capability, scenario):
    _, evidence = release
    row, record, capture = mr_claim
    cases = capture["capabilities"]
    common = cases["passthrough"]
    cases.update(scenePlanes=common.copy(), environmentHitTesting=common.copy(),
                 spatialAnchors=dict(common, relocalization=True), lightEstimation=common.copy())
    row["declaration"]["mixedRealityCapabilities"] = list(cases)
    extensions = sorted(record["tuple"]["admittedExtensions"] + [
        "XR_EXT_future", "XR_EXT_spatial_entity", "XR_EXT_spatial_plane_tracking", "XR_ANDROID_light_estimation",
    ])
    for identity in (record["tuple"], capture["tuple"], row["declaration"]["tuple"]):
        identity["admittedExtensions"] = extensions.copy()
    store_display_capture(evidence, record)
    store_timing_capture(evidence, record)
    store_physical_check_captures(evidence, record)
    for passed in (True, False):
        cases[capability][scenario] = passed
        record["checks"]["optionalMR"]["evidenceSha256"] = store(evidence, json.dumps(capture).encode())
        row["recordSha256"] = store(evidence, json.dumps(record).encode())
        result = run_matrix(release)
        if passed:
            assert result.returncode == 0, result.stderr
        else:
            assert result.returncode == 1
            assert f"Required {capability} scenario did not pass" in result.stderr


def test_release_rejects_a_mixed_reality_claim_without_its_required_extensions(release, mr_claim):
    _, evidence = release
    row, record, capture = mr_claim
    for identity in (row["declaration"]["tuple"], record["tuple"]):
        identity["admittedExtensions"].remove("XR_MSFT_spatial_anchor")
    store_display_capture(evidence, record)
    store_timing_capture(evidence, record)
    record["checks"]["optionalMR"]["evidenceSha256"] = store(evidence, json.dumps(capture).encode())
    row["recordSha256"] = store(evidence, json.dumps(record).encode())
    result = run_matrix(release)
    assert result.returncode == 1
    assert "spatialAnchorPersistence capability is missing admitted OpenXR extensions XR_MSFT_spatial_anchor" in result.stderr


def test_claimed_mixed_reality_requires_named_capabilities_and_typed_evidence(release, mr_claim):
    row, _, _ = mr_claim
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Standalone (xr-platform): Invalid mixed reality capture JSON" in result.stderr
    del row["declaration"]["mixedRealityCapabilities"]
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Unexpected fields in release declaration" in result.stderr


@pytest.mark.parametrize(("variation", "error"), [
    ("valid", None),
    ("simulator", "Mixed reality capture requires physical headset evidence"),
    ("tuple", "Mixed reality capture is from a different product tuple"),
    ("run", "Mixed reality capture is from a different smoke run"),
    ("omitted", "Unexpected fields in mixed reality capabilities"),
    ("revocation", "Required passthrough scenario did not pass"),
    ("persistence", "Required spatialAnchorPersistence scenario did not pass"),
    ("private", "Unexpected fields in passthrough evidence"),
    ("digest", "Mixed reality capture digest does not match"),
])
def test_release_binds_mixed_reality_capabilities_to_physical_run(release, mr_claim, variation, error):
    _, evidence = release
    row, record, capture = mr_claim
    if variation == "simulator":
        capture["evidenceLevel"] = "SimulatorReplay"
    elif variation == "tuple":
        capture["tuple"]["connectionMode"] = "Tethered"
    elif variation == "run":
        capture["provenance"]["runId"] = "different-run"
    elif variation == "omitted":
        del capture["capabilities"]["spatialAnchorPersistence"]
    elif variation == "revocation":
        capture["capabilities"]["passthrough"]["revocation"] = False
    elif variation == "persistence":
        capture["capabilities"]["spatialAnchorPersistence"]["staleLocalization"] = 1
    elif variation == "private":
        capture["capabilities"]["passthrough"]["cameraPayload"] = "private-camera-payload"
    digest = store(evidence, json.dumps(capture).encode())
    if variation == "digest":
        (evidence / digest).write_bytes(b"different bytes")
    record["checks"]["optionalMR"]["evidenceSha256"] = digest
    row["recordSha256"] = store(evidence, json.dumps(record).encode())

    result = run_matrix(release)
    if error is None:
        assert result.returncode == 0, result.stderr
    else:
        assert result.returncode == 1
        assert f"Standalone (xr-platform): {error}" in result.stderr
        assert "private-camera-payload" not in result.stderr


def test_unrun_mixed_reality_blocks_an_explicit_claim(release, mr_claim):
    _, evidence = release
    row, record, _ = mr_claim
    record["status"] = "PassedWithLimitations"
    record["checks"]["optionalMR"].update(status="NotRun", evidenceSha256=None, issue="missing-test-device")
    row["recordSha256"] = store(evidence, json.dumps(record).encode())

    result = run_matrix(release)
    assert result.returncode == 1
    assert "Standalone (xr-platform): Required physical check optionalMR did not pass" in result.stderr


@pytest.mark.parametrize(("variation", "error"), [
    ("passed", None),
    ("limited", None),
    ("undeclared", "Reported mixed reality requires declared capabilities"),
    ("different-run", "Mixed reality capture is from a different smoke run"),
    ("bare", "Invalid mixed reality capture JSON"),
    ("private", "Unexpected fields in passthrough evidence"),
])
def test_reported_mixed_reality_requires_typed_evidence_even_outside_the_release_claim(release, mr_claim, variation, error):
    _, evidence = release
    row, record, capture = mr_claim
    row["requiredOptionalChecks"].remove("optionalMR")
    if variation == "limited":
        record["status"] = "PassedWithLimitations"
        record["checks"]["optionalMR"].update(status="PassedWithLimitations", issue="passthrough-quality")
    elif variation == "undeclared":
        del row["declaration"]["mixedRealityCapabilities"]
    elif variation == "different-run":
        capture["provenance"]["runId"] = "unrelated-run"
    elif variation == "private":
        capture["capabilities"]["passthrough"]["cameraPayload"] = "private-camera-payload"
    content = b"Unclassified result" if variation == "bare" else json.dumps(capture).encode()
    digest = store(evidence, content)
    record["checks"]["optionalMR"]["evidenceSha256"] = digest
    row["recordSha256"] = store(evidence, json.dumps(record).encode())
    declaration = evidence / store(evidence, json.dumps(row["declaration"]).encode())
    device = subprocess.run(
        [sys.executable, str(SCRIPTS / "qualify_xr_device.py"), str(evidence / row["recordSha256"]),
         "--expect", str(declaration), "--mr-capture", str(evidence / digest)],
        capture_output=True, text=True, check=False,
    )
    for result in (device, run_matrix(release)):
        assert result.returncode == int(error is not None), result.stderr
        if error is not None:
            assert error in result.stderr
            assert "private-camera-payload" not in result.stderr


def test_a_nonreference_pcvr_claim_cannot_fill_the_reference_requirement(release):
    matrix, evidence = release
    matrix["tuples"][1] = make_claim(evidence, "WirelessStreaming", "Compatibility")
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Missing declared PCVR reference tuple" in result.stderr


def test_no_extra_declared_device_can_disappear_from_the_gate(release):
    matrix, evidence = release
    claimed = make_claim(evidence, "WirelessStreaming", "Compatibility")
    claimed["recordSha256"] = None
    matrix["tuples"].append(claimed)
    result = run_matrix(release)
    assert result.returncode == 1
    assert "WirelessStreaming (xr-platform): Missing or invalid artifact digest" in result.stderr


def test_stale_review_and_corrupt_receipt_are_both_reported(release):
    matrix, evidence = release
    matrix["reviews"]["renderer"]["sourceRevision"] = "b" * 40
    receipt = matrix["tuples"][0]["declaration"]["tuple"]["packageReceiptSha256"]
    (evidence / receipt).write_bytes(b"modified")
    result = run_matrix(release)
    assert result.returncode == 1
    assert "renderer (xr-renderer): Subsystem review is from another source revision" in result.stderr
    assert "Standalone (xr-platform): Artifact content does not match" in result.stderr


def test_another_connection_cannot_supply_the_required_input_capture(release):
    matrix, evidence = release
    standalone, pcvr = matrix["tuples"]
    first = json.loads((evidence / standalone["recordSha256"]).read_bytes())
    second = json.loads((evidence / pcvr["recordSha256"]).read_bytes())
    second["checks"]["input"]["evidenceSha256"] = first["checks"]["input"]["evidenceSha256"]
    pcvr["recordSha256"] = store(evidence, json.dumps(second).encode())
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Tethered (xr-platform): input capture is from a different product tuple" in result.stderr


@pytest.mark.parametrize(("change", "reason"), [
    ({"check": "recovery"}, "input capture is for a different check"),
    ({"provenance": {"runId": "old-run"}}, "input capture is from a different smoke run"),
    ({"evidenceLevel": "DeterministicFake"}, "input capture must identify physical evidence"),
    ({"artifactSha256": "b" * 64}, "Missing regular artifact"),
    ({"artifactSha256": []}, "Missing or invalid artifact digest"),
])
def test_required_capture_identifies_its_physical_check_and_artifact(release, change, reason):
    matrix, evidence = release
    row = matrix["tuples"][0]
    record = json.loads((evidence / row["recordSha256"]).read_bytes())
    check = record["checks"]["input"]
    capture = json.loads((evidence / check["evidenceSha256"]).read_bytes())
    capture.update(change)
    check["evidenceSha256"] = store(evidence, json.dumps(capture).encode())
    row["recordSha256"] = store(evidence, json.dumps(record).encode())
    result = run_matrix(release)
    assert result.returncode == 1
    assert f"Standalone (xr-platform): {reason}" in result.stderr


def test_a_bare_log_cannot_supply_the_required_input_capture(release):
    matrix, evidence = release
    row = matrix["tuples"][0]
    record = json.loads((evidence / row["recordSha256"]).read_bytes())
    record["checks"]["input"]["evidenceSha256"] = store(evidence, b"{}")
    row["recordSha256"] = store(evidence, json.dumps(record).encode())
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Standalone (xr-platform): Unexpected fields in input capture" in result.stderr


def test_hashed_simulator_smoke_record_never_fulfills_physical_claim(release):
    matrix, evidence = release
    row = matrix["tuples"][0]
    record = json.loads((evidence / row["recordSha256"]).read_bytes())
    record["evidenceLevel"] = "SimulatorReplay"
    row["recordSha256"] = store(evidence, json.dumps(record).encode())
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Standalone (xr-platform): Physical headset evidence is required" in result.stderr


@pytest.mark.parametrize(("revision", "reason"), [
    (None, "Device evidence does not record a source revision"),
    ("b" * 40, "Device evidence is from another source revision"),
    ("main", "Invalid device evidence source revision"),
])
def test_pcvr_smoke_record_must_identify_the_release_source(release, revision, reason):
    matrix, evidence = release
    row = matrix["tuples"][1]
    record = json.loads((evidence / row["recordSha256"]).read_bytes())
    del record["provenance"]["sourceRevision"]
    if revision is not None:
        record["provenance"]["sourceRevision"] = revision
    row["recordSha256"] = store(evidence, json.dumps(record).encode())

    result = run_matrix(release)
    assert result.returncode == 1
    assert f"Tethered (xr-platform): {reason}" in result.stderr


def update_claim_identity(row, evidence, **changes):
    identity = row["declaration"]["tuple"]
    identity.update(changes)
    record = json.loads((evidence / row["recordSha256"]).read_bytes())
    record["tuple"] = identity
    store_display_capture(evidence, record)
    store_timing_capture(evidence, record)
    store_physical_check_captures(evidence, record)
    row["recordSha256"] = store(evidence, json.dumps(record).encode())


def android_host_deployment(build, abi, api):
    name = "qualification-vulkan-development"
    _, profile = qualify_xr_android.android_profile(name)
    return {
        "schema": 1, "status": "complete", "stage": "diagnostics",
        "qualification": {"host": {"requested": None, "observed": "linux-x64"},
                          "connection": {"requested": "usb", "observed": "usb"},
                          "runtime": {"requested": "none", "status": "not_requested"},
                          "physicalXrQualification": "not_run"},
        "artifact": {"profile": name, "applicationId": profile["applicationId"], "declaredRenderer": "vulkan-android",
                     "apkSha256": "d" * 64, "expectedApkSha256": "d" * 64, "provenanceSha256": "e" * 64,
                     "sourceRevision": REVISION, "abis": [abi]},
        "device": {"buildSha256": build, "expectedBuildSha256": build, "abi": abi, "androidApi": api},
        "observed": {"crashObserved": False,
                     "lifecycle": {"lifecycleRevision": 3, "activity": 1, "state": 2, "process": 1, "window": 5,
                                   "presentation": 8, "factsRevision": 5, "width": 1280, "height": 720, "nativeAvailable": 1,
                                   "ready": 1, "hasWindow": 1, "hasPresentation": 1, "attempts": 2, "presentAccepted": 1},
                     "renderer": {"stage": "present", "outcome": "accepted", "presentAccepted": 1, "attempts": 2,
                                  "beginPending": 0, "executePending": 0, "presentPending": 0}},
    }


def capture_android_smoke(row, evidence, *, runtime_version="1.2.3", build=ANDROID_BUILD, abi="arm64-v8a", api=34):
    update_claim_identity(row, evidence, hostPlatform="Android", runtimeVersion=runtime_version, renderer="Vulkan")
    record = json.loads((evidence / row["recordSha256"]).read_bytes())
    android_facts = {"androidDeviceBuildSha256": build, "androidAbi": abi, "androidApi": api}
    if build is None:
        row.pop("androidHostQualificationSha256", None)
        for key in android_facts:
            record["provenance"].pop(key, None)
    else:
        record["provenance"].update(android_facts)
    store_display_capture(evidence, record)
    store_timing_capture(evidence, record)
    store_physical_check_captures(evidence, record)
    row["recordSha256"] = store(evidence, json.dumps(record).encode())
    if build is None:
        return
    identity = record["tuple"]
    host = {"schemaVersion": 1, "evidenceLevel": "PhysicalDeviceQualification", "status": "Passed",
            "sourceRevision": REVISION, "deviceBuildSha256": build, "abi": abi, "androidApi": api,
            "headsetModel": identity["headsetModel"], "hostVersion": identity["hostVersion"], "renderer": identity["renderer"],
            "deploymentSha256": store(evidence, json.dumps(android_host_deployment(build, abi, api)).encode()),
            "checks": {check: store(evidence, f"Android host observation {check}".encode())
                       for check in ("lifecyclePresentation", "inputPermissionStorage", "pressureRecovery", "deploymentInterruption")}}
    row["androidHostQualificationSha256"] = store(evidence, json.dumps(host).encode())


@pytest.mark.parametrize(("field", "value", "reason"), [
    ("refreshMilliHertz", [120000], "Display report does not match the captured runtime values"),
    ("viewExtents", [{"width": 1032, "height": 808}, {"width": 1024, "height": 800}],
     "Display report does not match the captured runtime values"),
    ("provenance", {"testPlan": "xr-smoke-v1", "runId": "previous-run", "sourceRevision": REVISION},
     "Display capture is from a different smoke run"),
    ("rawRoomGeometry", "private fixture data", "Unexpected fields in display capture"),
])
def test_display_capture_must_match_runtime_values_and_smoke_run(release, field, value, reason):
    matrix, evidence = release
    row = matrix["tuples"][0]
    record = json.loads((evidence / row["recordSha256"]).read_bytes())
    capture = display_capture(record)
    capture[field] = value
    store_display_capture(evidence, record, json.dumps(capture).encode())
    row["recordSha256"] = store(evidence, json.dumps(record).encode())
    result = run_matrix(release)
    assert result.returncode == 1
    assert f"Standalone (xr-platform): {reason}" in result.stderr
    assert "private fixture data" not in result.stderr


def test_display_capture_cannot_be_reused_for_a_different_connection(release):
    matrix, evidence = release
    row = matrix["tuples"][0]
    record = json.loads((evidence / row["recordSha256"]).read_bytes())
    tethered = json.loads((evidence / matrix["tuples"][1]["recordSha256"]).read_bytes())
    store_display_capture(evidence, record, (evidence / tethered["display"]["evidenceSha256"]).read_bytes())
    row["recordSha256"] = store(evidence, json.dumps(record).encode())
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Standalone (xr-platform): Display capture is from a different product tuple" in result.stderr


def android_receipt(row, evidence, *, profile="qualification-openxr-quest-development", abi="arm64-v8a",
                    edit_provenance=None):
    _, package_profile = qualify_xr_android.android_profile(profile)
    host_name = f"lib{package_profile['nativeLibrary']}.so"
    host = b"synthetic diagnostic host"
    loader = b"synthetic loader"
    host_digest = hashlib.sha256(host).hexdigest()
    loader_digest = hashlib.sha256(loader).hexdigest()
    provenance = {"schema": 1, "sourceRevision": REVISION, "profile": package_profile,
                  "abis": {abi: [{"name": host_name, "sha256": host_digest},
                                 {"name": "libopenxr_loader.so", "sha256": loader_digest}]}}
    if edit_provenance is not None:
        edit_provenance(provenance)
    provenance_bytes = json.dumps(provenance).encode()
    package = io.BytesIO()
    with zipfile.ZipFile(package, "w") as archive:
        archive.writestr("assets/horo-package-provenance.json", provenance_bytes)
        archive.writestr(f"lib/{abi}/{host_name}", host)
        archive.writestr(f"lib/{abi}/libopenxr_loader.so", loader)
    expected = {"apkSha256": store(evidence, package.getvalue()),
                "deviceBuildSha256": ANDROID_BUILD, "profile": profile, "adbConnection": "usb"}
    row["androidPreflight"] = expected
    return {
        "schema": 1, "status": "diagnostic_complete", "stage": "diagnostics",
        "artifact": {"apkSha256": expected["apkSha256"], "sourceRevision": REVISION, "profile": profile,
                     "applicationId": package_profile["applicationId"],
                     "declaredRenderer": "none", "abis": [abi],
                     "provenanceSha256": hashlib.sha256(provenance_bytes).hexdigest(),
                     "openxr": {"schema": 1, "runtime": "openxr", "loaderSource": "bundled", "activityRoute": "cold-discovery"},
                     "openxrImages": {"abi": abi, "diagnosticHostSha256": host_digest, "loaderSha256": loader_digest}},
        "qualification": {"host": {"requested": "linux-x64", "observed": "linux-x64"},
                          "connection": {"requested": "usb", "observed": "usb"}, "profile": profile,
                          "runtime": {"requested": "openxr", "selection": "system-default", "status": "cold_system_discovered"},
                          "physicalXrQualification": "not_run"},
        "device": {"abi": abi, "androidApi": 34, "buildSha256": expected["deviceBuildSha256"]},
        "observed": {"crashObserved": False, "openxr": {"abi": abi, "stage": "discovered", "result": 0,
                                                       "runtimeVersion": {"major": 1, "minor": 2, "patch": 3}}},
        "cleanup": {"status": "stopped"},
    }


@pytest.mark.parametrize("pin_version", [False, True])
def test_android_discovery_can_accompany_physical_evidence_with_its_own_apk(release, pin_version):
    matrix, evidence = release
    row = matrix["tuples"][0]
    capture_android_smoke(row, evidence)
    receipt = android_receipt(row, evidence)
    if pin_version:
        receipt["qualification"]["runtime"]["expectedVersion"] = {"major": 1, "minor": 2, "patch": 3}
    row["androidPreflight"]["receiptSha256"] = store(evidence, json.dumps(receipt).encode())
    result = run_matrix(release)
    assert result.returncode == 0, result.stderr
    assert "Standalone (xr-platform): Passed" in result.stdout

    row["recordSha256"] = None
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Standalone (xr-platform): Missing or invalid artifact digest" in result.stderr


def make_planning_row(evidence):
    row = make_claim(evidence, "WirelessStreaming", category="Future")
    row.update(releaseClaim=False, recordSha256=None)
    return row


@pytest.mark.parametrize("source_claimed", [True, False])
@pytest.mark.parametrize(("source", "reason"), [
    ("buildSha256", "Physical observation refers to a product build or package receipt"),
    ("packageReceiptSha256", "Physical observation refers to a product build or package receipt"),
    ("apkSha256", "Physical observation refers to an XR preflight artifact"),
])
def test_physical_observation_cannot_reuse_other_tuple_product_or_diagnostic_bytes(
        release, source, reason, source_claimed):
    matrix, evidence = release
    standalone, desktop = matrix["tuples"]
    source_row = standalone
    if not source_claimed:
        source_row = make_planning_row(evidence)
        matrix["tuples"].append(source_row)
    if source == "apkSha256":
        capture_android_smoke(standalone, evidence)
        receipt = android_receipt(standalone, evidence)
        standalone["androidPreflight"]["receiptSha256"] = store(evidence, json.dumps(receipt).encode())
        if not source_claimed:
            source_row["androidPreflight"] = standalone.pop("androidPreflight")
        artifact = source_row["androidPreflight"][source]
    else:
        artifact = source_row["declaration"]["tuple"][source]
    record = json.loads((evidence / desktop["recordSha256"]).read_bytes())
    observation = json.loads((evidence / record["checks"]["input"]["evidenceSha256"]).read_bytes())
    observation["artifactSha256"] = artifact
    record["checks"]["input"]["evidenceSha256"] = store(evidence, json.dumps(observation).encode())
    desktop["recordSha256"] = store(evidence, json.dumps(record).encode())
    matrix["tuples"].reverse()

    result = run_matrix(release)
    assert result.returncode == 1
    assert f"Tethered (xr-platform): {reason}" in result.stderr


@pytest.mark.parametrize("source", ["summary", "setup", "displayEnumeration", "renderTiming"])
@pytest.mark.parametrize("identity_field", ["buildSha256", "packageReceiptSha256"])
def test_physical_receipts_cannot_double_as_another_tuples_product(release, source, identity_field):
    matrix, evidence = release
    desktop = matrix["tuples"][1]
    record = json.loads((evidence / desktop["recordSha256"]).read_bytes())
    digest = desktop["recordSha256"] if source == "summary" else record["checks"][source]["evidenceSha256"]
    planning = make_planning_row(evidence)
    planning["declaration"]["tuple"][identity_field] = digest
    matrix["tuples"].append(planning)

    result = run_matrix(release)
    assert result.returncode == 1
    assert "Tethered (xr-platform): Physical observation refers to a product build or package receipt" in result.stderr
    assert "Standalone (xr-platform): Passed" in result.stdout


@pytest.mark.parametrize("source_claimed", [True, False])
@pytest.mark.parametrize("source", ["apkSha256", "receiptSha256"])
@pytest.mark.parametrize("target", ["buildSha256", "packageReceiptSha256"])
def test_product_identity_cannot_reuse_another_tuples_android_preflight(release, source, target, source_claimed):
    matrix, evidence = release
    standalone, desktop = matrix["tuples"]
    capture_android_smoke(standalone, evidence)
    receipt = android_receipt(standalone, evidence)
    preflight = standalone["androidPreflight"]
    preflight["receiptSha256"] = store(evidence, json.dumps(receipt).encode())
    if not source_claimed:
        planning = make_planning_row(evidence)
        planning["androidPreflight"] = standalone.pop("androidPreflight")
        matrix["tuples"].append(planning)

    update_claim_identity(desktop, evidence, **{target: preflight[source]})
    desktop["desktopPreflightSha256"] = store(evidence, desktop_receipt(desktop))
    matrix["tuples"].reverse()

    result = run_matrix(release)
    assert result.returncode == 1
    assert "Tethered (xr-platform): Android preflight artifacts cannot identify the qualified product" in result.stderr
    assert "Standalone (xr-platform): Passed" in result.stdout


@pytest.mark.parametrize("target", ["buildSha256", "packageReceiptSha256"])
@pytest.mark.parametrize("kind", ["apk-host", "apk-provenance", "provenance", "deployment"])
def test_standalone_product_rejects_undeclared_qualification_artifacts(release, target, kind):
    matrix, evidence = release
    standalone = matrix["tuples"][0]
    assert "androidPreflight" not in standalone
    profile_name = "qualification-openxr-quest-projection-development"
    _, profile = qualify_xr_android.android_profile(profile_name)
    provenance = {"schema": 1, "sourceRevision": REVISION, "profile": profile}
    if kind == "provenance":
        payload = json.dumps(provenance).encode()
    elif kind == "deployment":
        payload = json.dumps({"schema": 1, "artifact": {"profile": profile_name, "applicationId": profile["applicationId"]}}).encode()
    else:
        package = io.BytesIO()
        with zipfile.ZipFile(package, "w") as archive:
            archive.writestr("AndroidManifest.xml", b"fixture manifest")
            if kind == "apk-host":
                archive.writestr("lib/arm64-v8a/libhoro-package-qualification.so", b"fixture qualification host")
            else:
                archive.writestr("assets/horo-package-provenance.json", json.dumps(provenance))
        payload = package.getvalue()
    update_claim_identity(standalone, evidence, **{target: store(evidence, payload)})

    result = run_matrix(release)
    assert result.returncode == 1
    assert "Standalone (xr-platform): Android qualification artifacts cannot identify the qualified product" in result.stderr
    assert "Tethered (xr-platform): Passed" in result.stdout


def test_standalone_product_accepts_an_archive_and_receipt_with_ordinary_identity(release):
    matrix, evidence = release
    standalone = matrix["tuples"][0]
    provenance = {"schema": 1, "profile": {"applicationId": "org.example.game", "nativeLibrary": "game"}}
    package = io.BytesIO()
    with zipfile.ZipFile(package, "w") as archive:
        archive.writestr("AndroidManifest.xml", b"fixture manifest")
        archive.writestr("assets/horo-package-provenance.json", json.dumps(provenance))
        archive.writestr("lib/arm64-v8a/libgame.so", b"fixture game host")
    update_claim_identity(standalone, evidence, buildSha256=store(evidence, package.getvalue()),
                          packageReceiptSha256=store(evidence, json.dumps(provenance).encode()))

    result = run_matrix(release)
    assert result.returncode == 0, result.stderr
    assert "Standalone (xr-platform): Passed" in result.stdout


@pytest.mark.parametrize(("change", "reason"), [
    (None, None),
    ("apk", "Android diagnostic APK does not match the approved digest"),
    ("loader", "Android preflight loader digest does not match the APK"),
    ("build", "Android preflight and physical smoke use different system builds"),
    ("revision", "Android preflight is from another source revision"),
    ("runtime", "Android preflight uses a different runtime version"),
    ("transport", "Android preflight uses a different ADB connection"),
    ("diagnostic-apk-as-product", "Android preflight artifacts cannot identify the qualified product"),
    ("diagnostic-receipt-as-product-receipt", "Android preflight artifacts cannot identify the qualified product"),
])
def test_single_device_checker_verifies_android_deployment(release, change, reason):
    matrix, evidence = release
    row = matrix["tuples"][0]
    capture_android_smoke(row, evidence, build="9" * 64 if change == "build" else ANDROID_BUILD)
    receipt = android_receipt(row, evidence)
    if change == "revision":
        receipt["artifact"]["sourceRevision"] = "8" * 40
    if change == "loader":
        receipt["artifact"]["openxrImages"]["loaderSha256"] = "8" * 64
    if change == "runtime":
        receipt["observed"]["openxr"]["runtimeVersion"]["patch"] = 4
    if change == "transport":
        receipt["qualification"]["connection"]["observed"] = "tcpip"

    expected = row["androidPreflight"]
    expected["receiptSha256"] = store(evidence, json.dumps(receipt).encode())
    if change == "diagnostic-apk-as-product":
        update_claim_identity(row, evidence, buildSha256=expected["apkSha256"])
    if change == "diagnostic-receipt-as-product-receipt":
        update_claim_identity(row, evidence, packageReceiptSha256=expected["receiptSha256"])
    declaration = evidence.parent / "physical declaration.json"
    declaration.write_text(json.dumps(row["declaration"]), encoding="utf-8")
    preflight = evidence.parent / "Android preflight declaration.json"
    preflight.write_text(json.dumps(expected), encoding="utf-8")
    apk = evidence.parent / "diagnostic app.apk"
    apk.write_bytes(b"foreign diagnostic APK" if change == "apk" else (evidence / expected["apkSha256"]).read_bytes())

    result = subprocess.run(
        [sys.executable, str(SCRIPTS / "qualify_xr_device.py"), str(evidence / row["recordSha256"]),
         "--expect", str(declaration), "--android-preflight", str(evidence / expected["receiptSha256"]),
         "--android-preflight-declaration", str(preflight), "--android-apk", str(apk)],
        capture_output=True, text=True, check=False,
    )
    if reason is None:
        assert result.returncode == 0, result.stderr
        assert "Android OpenXR preflight matches the physical smoke run" in result.stdout
    else:
        assert result.returncode == 1
        assert reason in result.stderr
        assert not result.stdout
    if change in {"diagnostic-apk-as-product", "diagnostic-receipt-as-product-receipt"}:
        matrix_result = run_matrix(release)
        assert matrix_result.returncode == 1
        assert reason in matrix_result.stderr


@pytest.mark.parametrize(("build", "reason"), [
    (None, "Physical smoke record does not identify its Android system build"),
    ("9" * 64, "Android preflight and physical smoke use different system builds"),
])
def test_android_preflight_requires_the_system_build_observed_in_physical_smoke(release, build, reason):
    matrix, evidence = release
    row = matrix["tuples"][0]
    capture_android_smoke(row, evidence, build=build)
    receipt = android_receipt(row, evidence)
    row["androidPreflight"]["receiptSha256"] = store(evidence, json.dumps(receipt).encode())

    result = run_matrix(release)
    assert result.returncode == 1
    assert f"Standalone (xr-platform): {reason}" in result.stderr


@pytest.mark.parametrize("build", [None, ANDROID_BUILD])
def test_android_release_requires_a_matching_physical_host_qualification(release, build):
    matrix, evidence = release
    row = matrix["tuples"][0]
    capture_android_smoke(row, evidence, build=build)
    row.pop("androidHostQualificationSha256", None)

    result = run_matrix(release)
    assert result.returncode == 1
    assert "Missing Android host qualification for standalone claim" in result.stderr


@pytest.mark.parametrize(("field", "value", "error"), [
    ("sourceRevision", "b" * 40, "different sourceRevision"),
    ("deviceBuildSha256", "b" * 64, "different deviceBuildSha256"),
    ("headsetModel", "another headset", "different headsetModel"),
    ("hostVersion", "another OS version", "different hostVersion"),
    ("renderer", "OpenGL", "different renderer"),
    ("abi", "x86_64", "different abi"),
    ("androidApi", 33, "different androidApi"),
    ("evidenceLevel", "SimulatorReplay", "requires a passing physical run"),
    ("status", "Failed", "requires a passing physical run"),
    ("checks", {}, "Unexpected fields in Android host qualification checks"),
])
def test_standalone_android_release_rejects_invalid_host_evidence(release, field, value, error):
    matrix, evidence = release
    row = matrix["tuples"][0]
    capture_android_smoke(row, evidence)
    host = json.loads((evidence / row["androidHostQualificationSha256"]).read_bytes())
    host[field] = value
    row["androidHostQualificationSha256"] = store(evidence, json.dumps(host).encode())
    result = run_matrix(release)
    assert result.returncode == 1
    assert error in result.stderr


def test_standalone_android_host_qualification_requires_observation_bytes(release):
    matrix, evidence = release
    row = matrix["tuples"][0]
    capture_android_smoke(row, evidence)
    accepted = run_matrix(release)
    assert accepted.returncode == 0, accepted.stderr
    host = json.loads((evidence / row["androidHostQualificationSha256"]).read_bytes())
    (evidence / host["checks"]["pressureRecovery"]).unlink()
    rejected = run_matrix(release)
    assert rejected.returncode == 1
    assert "Missing regular artifact" in rejected.stderr


def test_standalone_android_host_requires_a_deployment_receipt(release):
    matrix, evidence = release
    row = matrix["tuples"][0]
    capture_android_smoke(row, evidence)
    host = json.loads((evidence / row["androidHostQualificationSha256"]).read_bytes())
    host.pop("deploymentSha256", None)
    row["androidHostQualificationSha256"] = store(evidence, json.dumps(host).encode())
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Unexpected fields in Android host qualification" in result.stderr


@pytest.mark.parametrize(("path", "value", "reason"), [
    (("status",), "partial", "Expected a completed Android host deployment"),
    (("status",), "diagnostic_complete", "Expected a completed Android host deployment"),
    (("device", "buildSha256"), "f" * 64, "different device build, ABI or API"),
    (("device", "abi"), "x86_64", "different device build, ABI or API"),
    (("device", "androidApi"), 35, "different device build, ABI or API"),
    (("artifact", "expectedApkSha256"), "f" * 64, "requires pinned APK provenance"),
    (("artifact", "sourceRevision"), "b" * 40, "is from another source revision"),
    (("qualification", "connection"), {"requested": "emulator", "observed": "emulator"}, "confirmed physical ADB connection"),
    (("observed", "lifecycle", "hasPresentation"), 0, "did not observe active native presentation"),
    (("observed", "lifecycle", "presentAccepted"), 3, "Invalid Android host deployment lifecycle observation"),
    (("observed", "renderer", "presentAccepted"), 0, "requires a crash-free accepted frame"),
    (("observed", "renderer", "presentation"), 8, "requires a crash-free accepted frame for the live presentation"),
    (("observed", "crashObserved"), True, "requires a crash-free accepted frame"),
    (("observed", "observationWindow"), {"durationSeconds": 2, "complete": True, "truncated": True, "transitions": []},
     "deployment observation is incomplete"),
    (("observed", "thermal"), {"revision": 1, "state": "unsupported", "raw": "private-host-data"},
     "Unexpected fields in Android host thermal observation"),
    (("observed", "battery"), {"revision": 1, "state": "discharging", "percent": 101},
     "Invalid Android host battery observation"),
    (("observed", "refresh"), {"revision": 1, "state": "unavailable", "milliHz": 90000},
     "Invalid Android host refresh observation"),
    (("observed", "pacing"), {"revision": 1, "state": "baseline", "intervalMs": 16},
     "Invalid Android host pacing observation"),
    (("observed", "observationWindow"), {"durationSeconds": True, "complete": True, "truncated": False, "transitions": []},
     "Invalid Android host deployment observation window duration"),
    (("observed", "observationWindow"), {"durationSeconds": 2, "complete": True, "truncated": False, "transitions": {}},
     "Invalid Android host deployment transition inventory"),
    (("observed", "observationWindow"), {"durationSeconds": 2, "complete": True, "truncated": False, "transitions": [
        {"category": "thermal", "elapsedNs": 2, "revision": 1, "state": "none"},
        {"category": "thermal", "elapsedNs": 1, "revision": 2, "state": "light"},
    ]}, "Invalid Android host deployment transition timestamp"),
    (("observed", "observationWindow"), {"durationSeconds": 2, "complete": True, "truncated": False, "transitions": [
        {"category": "thermal", "elapsedNs": 1, "revision": 1, "state": "none"},
        {"category": "thermal", "elapsedNs": 2, "revision": 1, "state": "light"},
    ]}, "Duplicate Android host deployment transition"),
    (("observed", "observationWindow"), {"durationSeconds": 2, "complete": True, "truncated": False, "transitions": [
        {"category": "memory", "elapsedNs": 1, "revision": 1, "state": "low", "raw": "private-host-data"},
    ]}, "Unexpected fields in Android host memory observation"),
])
def test_standalone_android_host_rejects_invalid_deployment(release, path, value, reason):
    matrix, evidence = release
    row = matrix["tuples"][0]
    capture_android_smoke(row, evidence)
    host = json.loads((evidence / row["androidHostQualificationSha256"]).read_bytes())
    report = json.loads((evidence / host["deploymentSha256"]).read_bytes())
    target = report
    for name in path[:-1]:
        target = target[name]
    target[path[-1]] = value
    host["deploymentSha256"] = store(evidence, json.dumps(report).encode())
    row["androidHostQualificationSha256"] = store(evidence, json.dumps(host).encode())
    result = run_matrix(release)
    assert result.returncode == 1
    assert reason in result.stderr
    assert "private-host-data" not in result.stderr + result.stdout


@pytest.mark.parametrize(("summary", "memory_samples", "passes"), [
    (None, None, True),
    ({"revision": 4, "state": "normal"}, [], True),
    ({"revision": 4, "state": "normal"}, [(4, "normal"), (3, "critical")], True),
    ({"revision": 4, "state": "normal"}, [(4, "critical")], False),
    ({"revision": 4, "state": "normal"}, [(4, "normal"), (5, "low")], False),
    ({"revision": 4, "state": "normal"}, [(3, "critical")], False),
    (None, [(4, "critical")], False),
], ids=["legacy", "unrepresented-category", "highest-revision", "same-revision-conflict", "stale-summary",
        "unrecorded-summary", "missing-summary"])
def test_standalone_android_host_summary_matches_completed_observation_window(release, summary, memory_samples, passes):
    matrix, evidence = release
    row = matrix["tuples"][0]
    capture_android_smoke(row, evidence)
    host = json.loads((evidence / row["androidHostQualificationSha256"]).read_bytes())
    report = json.loads((evidence / host["deploymentSha256"]).read_bytes())
    observed = report["observed"]
    if summary is not None:
        observed["memory"] = summary
    if memory_samples is not None:
        observed["observationWindow"] = {
            "durationSeconds": 2, "complete": True, "truncated": False,
            "transitions": [
                {"category": "memory", "elapsedNs": index, "revision": revision, "state": state}
                for index, (revision, state) in enumerate(memory_samples, start=1)
            ],
        }
    host["deploymentSha256"] = store(evidence, json.dumps(report).encode())
    row["androidHostQualificationSha256"] = store(evidence, json.dumps(host).encode())
    result = run_matrix(release)
    assert result.returncode == (0 if passes else 1), result.stderr
    if not passes:
        assert "Android host memory summary does not match the observation window" in result.stderr


@pytest.mark.parametrize("role", ["deployment", "diagnostic-apk", "package-provenance"])
def test_android_host_scenario_requires_a_separate_observation(release, role):
    matrix, evidence = release
    row = matrix["tuples"][0]
    host = json.loads((evidence / row["androidHostQualificationSha256"]).read_bytes())
    report = json.loads((evidence / host["deploymentSha256"]).read_bytes())
    host["checks"]["deploymentInterruption"] = {
        "deployment": host["deploymentSha256"],
        "diagnostic-apk": report["artifact"]["apkSha256"],
        "package-provenance": report["artifact"]["provenanceSha256"],
    }[role]
    row["androidHostQualificationSha256"] = store(evidence, json.dumps(host).encode())
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Android host scenario observations cannot reuse the host receipt, deployment or diagnostic package" in result.stderr


@pytest.mark.parametrize(("generation", "accepted", "passes"), [(8, 1, True), (7, 1, False), (8, 0, False), (8, 2, False)])
def test_standalone_android_requires_accepted_frame_on_current_presentation(release, generation, accepted, passes):
    matrix, evidence = release
    row = matrix["tuples"][0]
    host = json.loads((evidence / row["androidHostQualificationSha256"]).read_bytes())
    report = json.loads((evidence / host["deploymentSha256"]).read_bytes())
    report["observed"]["renderer"].update(presentation=generation, presentationAccepted=accepted)
    host["deploymentSha256"] = store(evidence, json.dumps(report).encode())
    row["androidHostQualificationSha256"] = store(evidence, json.dumps(host).encode())
    result = run_matrix(release)
    assert result.returncode == (0 if passes else 1), result.stderr
    if not passes:
        assert "requires a crash-free accepted frame for the live presentation" in result.stderr


def test_standalone_android_host_deployment_requires_exact_receipt_bytes(release):
    matrix, evidence = release
    row = matrix["tuples"][0]
    capture_android_smoke(row, evidence)
    host = json.loads((evidence / row["androidHostQualificationSha256"]).read_bytes())
    path = evidence / host["deploymentSha256"]
    path.write_bytes(path.read_bytes() + b"\n")
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Android host deployment digest does not match" in result.stderr


@pytest.mark.parametrize("artifact", ["deployment", "scenario", "apk", "provenance"])
@pytest.mark.parametrize("other_tuple", [False, True])
def test_android_host_artifacts_cannot_identify_the_xr_product(release, artifact, other_tuple):
    matrix, evidence = release
    row = matrix["tuples"][0]
    capture_android_smoke(row, evidence)
    host = json.loads((evidence / row["androidHostQualificationSha256"]).read_bytes())
    if artifact == "deployment":
        digest = host["deploymentSha256"]
    elif artifact == "scenario":
        digest = host["checks"]["pressureRecovery"]
    else:
        report = json.loads((evidence / host["deploymentSha256"]).read_bytes())
        digest = store(evidence, f"synthetic host {artifact}".encode())
        if artifact == "apk":
            report["artifact"].update(apkSha256=digest, expectedApkSha256=digest)
        else:
            report["artifact"]["provenanceSha256"] = digest
        host["deploymentSha256"] = store(evidence, json.dumps(report).encode())
        row["androidHostQualificationSha256"] = store(evidence, json.dumps(host).encode())
    product = matrix["tuples"][1] if other_tuple else row
    update_claim_identity(product, evidence, packageReceiptSha256=digest)
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Android host qualification artifacts cannot identify the qualified product" in result.stderr


@pytest.mark.parametrize(("artifact", "reason"), [
    ("deployment", "Physical observation refers to an XR preflight artifact"),
    ("scenario", "Physical observation refers to Android host qualification evidence"),
])
@pytest.mark.parametrize("reverse", [False, True])
def test_android_host_evidence_cannot_supply_another_tuples_smoke_check(release, artifact, reason, reverse):
    matrix, evidence = release
    android, pcvr = matrix["tuples"]
    capture_android_smoke(android, evidence)
    host = json.loads((evidence / android["androidHostQualificationSha256"]).read_bytes())
    digest = host["deploymentSha256"] if artifact == "deployment" else host["checks"]["pressureRecovery"]
    record = json.loads((evidence / pcvr["recordSha256"]).read_bytes())
    receipt = json.loads((evidence / record["checks"]["input"]["evidenceSha256"]).read_bytes())
    receipt["artifactSha256"] = digest
    record["checks"]["input"]["evidenceSha256"] = store(evidence, json.dumps(receipt).encode())
    pcvr["recordSha256"] = store(evidence, json.dumps(record).encode())
    if reverse:
        matrix["tuples"].reverse()
    result = run_matrix(release)
    assert result.returncode == 1
    assert reason in result.stderr


def test_android_host_qualification_cannot_be_used_as_the_product_receipt(release):
    matrix, evidence = release
    row = matrix["tuples"][0]
    capture_android_smoke(row, evidence)
    update_claim_identity(row, evidence, packageReceiptSha256=row["androidHostQualificationSha256"])
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Android host qualification cannot identify a qualified product" in result.stderr


def test_android_preflight_and_host_must_match_the_physical_smoke_api(release):
    matrix, evidence = release
    row = matrix["tuples"][0]
    capture_android_smoke(row, evidence)
    receipt = android_receipt(row, evidence)
    receipt["device"]["androidApi"] -= 1
    row["androidPreflight"]["receiptSha256"] = store(evidence, json.dumps(receipt).encode())
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Android preflight and physical smoke use different ABI or API levels" in result.stderr


def test_android_discovery_accepts_the_redacted_fields_emitted_by_deployment(release):
    matrix, evidence = release
    row = matrix["tuples"][0]
    capture_android_smoke(row, evidence)
    receipt = android_receipt(row, evidence)
    receipt["artifact"].update(applicationId="org.horocore.packagequalification.openxr.quest",
                               declaredRenderer="none", abis=["arm64-v8a"],
                               expectedApkSha256=receipt["artifact"]["apkSha256"])
    receipt["device"].update(androidApi=34, expectedBuildSha256=receipt["device"]["buildSha256"])
    receipt["qualification"]["runtime"]["expectedVersion"] = dict(receipt["observed"]["openxr"]["runtimeVersion"])
    row["androidPreflight"]["receiptSha256"] = store(evidence, json.dumps(receipt).encode())
    result = run_matrix(release)
    assert result.returncode == 0, result.stderr


@pytest.mark.parametrize("path", [(), ("artifact",), ("device",), ("qualification", "runtime")])
def test_android_discovery_rejects_unclassified_nested_evidence_without_echoing_it(release, path):
    matrix, evidence = release
    row = matrix["tuples"][0]
    capture_android_smoke(row, evidence)
    receipt = android_receipt(row, evidence)
    nested = receipt
    for field in path:
        nested = nested[field]
    nested["privateCapture"] = {"room": "private-room-observation"}
    row["androidPreflight"]["receiptSha256"] = store(evidence, json.dumps(receipt).encode())
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Unexpected fields in Android preflight" in result.stderr
    assert "privateCapture" not in result.stderr
    assert "private-room-observation" not in result.stderr + result.stdout


@pytest.mark.parametrize(("section", "key"), [
    ("device", "androidApi"),
    ("artifact", "applicationId"),
    ("artifact", "declaredRenderer"),
    ("artifact", "abis"),
])
def test_android_matrix_requires_the_emitted_launch_facts(release, section, key):
    matrix, evidence = release
    row = matrix["tuples"][0]
    capture_android_smoke(row, evidence)
    receipt = android_receipt(row, evidence)
    del receipt[section][key]
    row["androidPreflight"]["receiptSha256"] = store(evidence, json.dumps(receipt).encode())
    result = run_matrix(release)
    assert result.returncode == 1
    assert f"Unexpected fields in Android preflight {section}" in result.stderr


@pytest.mark.parametrize(("section", "key", "value", "message"), [
    ("artifact", "sourceRevision", "b" * 40, "another source revision"),
    ("artifact", "apkSha256", "a" * 64, "different diagnostic APK"),
    ("device", "buildSha256", "a" * 64, "different system build"),
    ("device", "abi", "x86_64", "ABI is not supported by the diagnostic profile"),
    ("device", "androidApi", 28, "API level is below the diagnostic profile minimum"),
    ("artifact", "abis", ["arm64-v8a", "x86_64"], "Invalid Android preflight packaged ABI list"),
    ("device", "androidApi", {"room": "private-room-observation"}, "Invalid Android preflight API level"),
    ("artifact", "applicationId", {"serial": "private-device"}, "Invalid Android preflight application"),
    ("qualification", "connection", {"requested": "usb", "observed": "tcpip"}, "different ADB connection"),
    ("qualification", "physicalXrQualification", "passed", "Expected cold discovery evidence"),
    ("observed", "crashObserved", True, "recorded a crash"),
    ("cleanup", "status", "unconfirmed", "process retirement is unconfirmed"),
])
def test_android_matrix_rejects_wrong_or_partial_discovery(release, section, key, value, message):
    matrix, evidence = release
    row = matrix["tuples"][0]
    capture_android_smoke(row, evidence)
    receipt = android_receipt(row, evidence)
    receipt[section][key] = value
    row["androidPreflight"]["receiptSha256"] = store(evidence, json.dumps(receipt).encode())
    result = run_matrix(release)
    assert result.returncode == 1
    assert message in result.stderr


@pytest.mark.parametrize("profile, accepted", [
    ("qualification-openxr-development", True),
    ("qualification-openxr-quest-development", False),
])
def test_android_preflight_requires_a_profile_that_supports_the_observed_abi(release, profile, accepted):
    matrix, evidence = release
    row = matrix["tuples"][0]
    capture_android_smoke(row, evidence, abi="x86_64", api=29)
    receipt = android_receipt(row, evidence, profile=profile, abi="x86_64")
    receipt["device"]["androidApi"] = 29
    row["androidPreflight"]["receiptSha256"] = store(evidence, json.dumps(receipt).encode())

    result = run_matrix(release)

    assert result.returncode == (0 if accepted else 1), result.stderr
    if not accepted:
        assert "ABI is not supported by the diagnostic profile" in result.stderr


@pytest.mark.parametrize(("field", "label"), [
    ("provenanceSha256", "provenance"),
    ("diagnosticHostSha256", "diagnostic host"),
    ("loaderSha256", "loader"),
])
def test_android_matrix_checks_receipt_digests_against_actual_apk_members(release, field, label):
    matrix, evidence = release
    row = matrix["tuples"][0]
    capture_android_smoke(row, evidence)
    receipt = android_receipt(row, evidence)
    artifact = receipt["artifact"]
    digests = artifact if field == "provenanceSha256" else artifact["openxrImages"]
    digests[field] = "8" * 64
    row["androidPreflight"]["receiptSha256"] = store(evidence, json.dumps(receipt).encode())

    result = run_matrix(release)

    assert result.returncode == 1
    assert f"Android preflight {label} digest does not match the APK" in result.stderr


def test_android_apk_is_rechecked_after_member_inspection(release, monkeypatch):
    matrix, evidence = release
    row = matrix["tuples"][0]
    capture_android_smoke(row, evidence)
    receipt = android_receipt(row, evidence)
    apk = evidence / row["androidPreflight"]["apkSha256"]
    expected = row["androidPreflight"]
    raw = json.dumps(receipt).encode()
    expected["receiptSha256"] = hashlib.sha256(raw).hexdigest()
    inspect = qualify_xr_android.check_android_apk_members

    def inspect_then_append(source, *args):
        inspect(source, *args)
        with apk.open("ab") as changed:
            changed.write(b"trailing bytes")

    monkeypatch.setattr(qualify_xr_android, "check_android_apk_members", inspect_then_append)
    with pytest.raises(ValueError, match="Android diagnostic APK changed during verification"):
        qualify_xr_android.check_android_preflight(raw, expected, REVISION, "1.2.3", apk=apk)


@pytest.mark.parametrize(("field", "error"), [
    ("sourceRevision", "different source revision"),
    ("profile", "different diagnostic profile"),
    ("profile-api-type", "different diagnostic profile"),
    ("abis", "different packaged ABI inventory"),
    ("loader", "different loader digest"),
])
def test_android_apk_provenance_must_match_the_receipt(release, field, error):
    matrix, evidence = release
    row = matrix["tuples"][0]
    capture_android_smoke(row, evidence)

    def edit(provenance):
        if field == "loader":
            provenance["abis"]["arm64-v8a"][1]["sha256"] = "9" * 64
        elif field == "profile-api-type":
            profile = provenance["profile"]
            profile["minimumApi"] = float(profile["minimumApi"])
        else:
            provenance[field] = {"sourceRevision": "9" * 40, "profile": {}, "abis": {}}[field]

    receipt = android_receipt(row, evidence, edit_provenance=edit)
    row["androidPreflight"]["receiptSha256"] = store(evidence, json.dumps(receipt).encode())
    result = run_matrix(release)
    assert result.returncode == 1
    assert f"Android APK provenance uses a {error}" in result.stderr


def test_android_discovery_is_checked_against_the_runtime_version_in_the_smoke_tuple(release):
    matrix, evidence = release
    row = matrix["tuples"][0]
    capture_android_smoke(row, evidence, runtime_version="1.2.4")
    receipt = android_receipt(row, evidence)
    row["androidPreflight"]["receiptSha256"] = store(evidence, json.dumps(receipt).encode())
    result = run_matrix(release)
    assert result.returncode == 1
    assert "different runtime version" in result.stderr


@pytest.mark.parametrize(("expected", "message"), [
    ({"major": 1, "minor": 2, "patch": 4}, "expected a different runtime version"),
    ({"major": True, "minor": 2, "patch": 3}, "Invalid Android OpenXR runtime version"),
    ({"major": 1, "minor": 2, "patch": 2**32}, "Invalid Android OpenXR runtime version"),
    ("1.2.3", "Unexpected fields in Android OpenXR runtime version"),
])
def test_android_discovery_rejects_an_invalid_runtime_pin(release, expected, message):
    matrix, evidence = release
    row = matrix["tuples"][0]
    capture_android_smoke(row, evidence)
    receipt = android_receipt(row, evidence)
    receipt["qualification"]["runtime"]["expectedVersion"] = expected
    row["androidPreflight"]["receiptSha256"] = store(evidence, json.dumps(receipt).encode())
    result = run_matrix(release)
    assert result.returncode == 1
    assert message in result.stderr


@pytest.mark.parametrize(("extents", "message"), [
    ([{"width": 1024, "height": 768}], "Invalid Android stereo view count"),
    ([{"width": 1024, "height": 768}, {"width": True, "height": 800}], "Invalid Android stereo view extent"),
])
def test_android_discovery_rejects_invalid_cold_recommendations(release, extents, message):
    matrix, evidence = release
    row = matrix["tuples"][0]
    capture_android_smoke(row, evidence)
    receipt = android_receipt(row, evidence)
    receipt["observed"]["openxr"]["primaryStereoRecommendedViewExtents"] = extents
    row["androidPreflight"]["receiptSha256"] = store(evidence, json.dumps(receipt).encode())
    result = run_matrix(release)
    assert result.returncode == 1
    assert message in result.stderr


def test_android_preflight_does_not_apply_to_pcvr(release):
    matrix, evidence = release
    row = matrix["tuples"][1]
    receipt = android_receipt(row, evidence)
    row["androidPreflight"]["receiptSha256"] = store(evidence, json.dumps(receipt).encode())
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Android preflight requires a standalone Android tuple" in result.stderr


def test_android_preflight_rejects_received_bytes_with_the_wrong_digest(release):
    matrix, evidence = release
    row = matrix["tuples"][0]
    capture_android_smoke(row, evidence)
    receipt = android_receipt(row, evidence)
    digest = store(evidence, json.dumps(receipt).encode())
    row["androidPreflight"]["receiptSha256"] = digest
    (evidence / digest).write_bytes(b"corrupt receipt")
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Android preflight receipt digest does not match" in result.stderr


def desktop_receipt(row, *, host=None):
    identity = row["declaration"]["tuple"]
    system = f"{identity['runtime']}\0{identity['headsetModel']}".encode()
    target = hashlib.sha256(b"Horo Desktop OpenXR probe v1\0" + system).hexdigest()
    host = host or identity["hostPlatform"].lower()
    connection = {"Tethered": "tethered", "WirelessStreaming": "wireless-streaming"}[identity["connectionMode"]]
    return (f"horo-xr-desktop-qualification-v2 sha256:{COMPONENT} sha256:{identity['buildSha256']} "
            f"{host} system-default vulkan sha256:{target} {connection} preflight 1 2 3 1 3 0 2 2 3\n").encode()


@pytest.mark.parametrize("source", ["android-receipt", "android-apk", "desktop-receipt", "desktop-component",
                                     "desktop-probe", "desktop-display-probe",
                                     "desktop-failed-probe", "desktop-padded-probe", "desktop-prefixed-probe",
                                     "desktop-split-probe", "desktop-final-probe"])
def test_preflight_artifact_cannot_supply_a_physical_check(release, source):
    matrix, evidence = release
    extra_args = []
    if source.startswith("android"):
        row = matrix["tuples"][0]
        capture_android_smoke(row, evidence)
        preflight = store(evidence, json.dumps(android_receipt(row, evidence)).encode())
        expected = row["androidPreflight"]
        expected["receiptSha256"] = preflight
        preflight_declaration = evidence.parent / "android-preflight.json"
        preflight_declaration.write_text(json.dumps(expected), encoding="utf-8")
        extra_args = ["--android-preflight", str(evidence / preflight),
                      "--android-preflight-declaration", str(preflight_declaration),
                      "--android-apk", str(evidence / expected["apkSha256"])]
        if source == "android-apk":
            preflight = expected["apkSha256"]
    else:
        row = matrix["tuples"][1]
        preflight = row["desktopPreflightSha256"]
        if source == "desktop-component":
            component = store(evidence, b"verified desktop component metadata")
            receipt = desktop_receipt(row).replace(f"sha256:{COMPONENT}".encode(), f"sha256:{component}".encode(), 1)
            row["desktopPreflightSha256"] = store(evidence, receipt)
            row["desktopComponentSha256"] = component
            extra_args = ["--desktop-preflight", str(evidence / row["desktopPreflightSha256"]),
                          "--desktop-preflight-sha256", row["desktopPreflightSha256"],
                          "--desktop-component-sha256", component]
            preflight = component
        probe = {
            "desktop-probe": b"horo-xr-package-probe-v1 runtime-preflight\n",
            "desktop-display-probe": b"\xef\xbb\xbf  horo-xr-package-probe-v2\tdisplay-preflight\n",
            "desktop-failed-probe": b"horo-xr-package-probe-failure-v1\n",
            "desktop-padded-probe": b" " * (1024 * 1024 - 4) + b"horo-xr-package-probe-v2 runtime-preflight\n",
            "desktop-prefixed-probe": b"[runtime launch]\nhoro-xr-package-probe-v2 runtime-preflight\n",
            "desktop-split-probe": b"[runtime launch] " + b" " * (1024 * 1024 - 21) + b"horo-xr-package-probe-v2 output\n",
            "desktop-final-probe": b"[runtime launch] horo-xr-package-probe-failure-v1",
        }.get(source)
        if probe is not None:
            preflight = store(evidence, probe)

    record = json.loads((evidence / row["recordSha256"]).read_bytes())
    receipt = json.loads((evidence / record["checks"]["input"]["evidenceSha256"]).read_bytes())
    receipt["artifactSha256"] = preflight
    record["checks"]["input"]["evidenceSha256"] = store(evidence, json.dumps(receipt).encode())
    row["recordSha256"] = store(evidence, json.dumps(record).encode())
    declaration = evidence.parent / "declaration.json"
    declaration.write_text(json.dumps(row["declaration"]), encoding="utf-8")
    device = subprocess.run(
        [sys.executable, str(SCRIPTS / "qualify_xr_device.py"), str(evidence / row["recordSha256"]),
         "--expect", str(declaration), "--physical-check-evidence-dir", str(evidence), *extra_args],
        capture_output=True, text=True, check=False,
    )
    for result in (device, run_matrix(release)):
        assert result.returncode == 1
        assert "Physical observation refers to an XR preflight" in result.stderr


@pytest.mark.parametrize(("host", "mode"), [("Windows", "Tethered"), ("Linux", "WirelessStreaming")])
def test_desktop_claim_requires_and_consumes_packaged_preflight(release, host, mode):
    matrix, evidence = release
    row = matrix["tuples"][1]
    if mode == "WirelessStreaming":
        row["declaration"]["tuple"]["streamingClient"] = STREAMING_CLIENT.copy()
    update_claim_identity(row, evidence, hostPlatform=host, renderer="Vulkan", runtimeVersion="1.2.3", connectionMode=mode)
    row["desktopPreflightSha256"] = None
    missing = run_matrix(release)
    assert missing.returncode == 1
    assert "Tethered (xr-platform): Required Desktop preflight was not run" in missing.stderr

    row["desktopPreflightSha256"] = store(evidence, desktop_receipt(row))
    passed = run_matrix(release)
    assert passed.returncode == 0, passed.stderr


@pytest.mark.parametrize(("route", "client", "error"), [
    ("WirelessStreaming", None, "Wireless streaming requires a client identity"),
    ("WirelessStreaming", {}, "Unexpected fields in streaming client"),
    ("WirelessStreaming", STREAMING_CLIENT | {"deviceSerial": "serial"}, "Unexpected fields in streaming client"),
    ("WirelessStreaming", STREAMING_CLIENT | {"version": 2}, "Invalid identity in streaming client version"),
    ("Tethered", STREAMING_CLIENT, "Streaming client requires a wireless streaming tuple"),
])
def test_streaming_client_identity_is_required_and_bounded_in_both_gates(release, route, client, error):
    matrix, evidence = release
    row = make_claim(evidence, route)
    matrix["tuples"][1] = row
    identity = row["declaration"]["tuple"]
    if client is None:
        del identity["streamingClient"]
    else:
        identity["streamingClient"] = client
    update_claim_identity(row, evidence)
    declaration = evidence / store(evidence, json.dumps(row["declaration"]).encode())
    device = subprocess.run(
        [sys.executable, str(SCRIPTS / "qualify_xr_device.py"), str(evidence / row["recordSha256"]), "--expect", str(declaration)],
        capture_output=True, text=True, check=False,
    )

    for result in (device, run_matrix(release)):
        assert result.returncode == 1
        assert error in result.stderr
        assert "deviceSerial" not in result.stderr


def test_wireless_display_capture_cannot_be_reused_after_a_client_upgrade(release):
    matrix, evidence = release
    row = make_claim(evidence, "WirelessStreaming")
    matrix["tuples"][1] = row
    original = json.loads((evidence / row["recordSha256"]).read_bytes())
    update_claim_identity(row, evidence, streamingClient=STREAMING_CLIENT | {"version": "2.8.0"})
    record = json.loads((evidence / row["recordSha256"]).read_bytes())
    store_display_capture(evidence, record, json.dumps(display_capture(original)).encode())
    row["recordSha256"] = store(evidence, json.dumps(record).encode())

    result = run_matrix(release)
    assert result.returncode == 1
    assert "Display capture is from a different product tuple" in result.stderr


def test_legacy_desktop_claim_uses_the_package_receipt_when_it_is_the_preflight(release):
    matrix, evidence = release
    row = matrix["tuples"][1]
    del row["desktopPreflightSha256"]
    del row["desktopComponentSha256"]
    failed = run_matrix(release)
    assert failed.returncode == 1
    assert "Invalid Desktop preflight" in failed.stderr

    receipt = store(evidence, desktop_receipt(row))
    update_claim_identity(row, evidence, packageReceiptSha256=receipt)
    passed = run_matrix(release)
    assert passed.returncode == 0, passed.stderr


@pytest.mark.parametrize("field", ["buildSha256", "packageReceiptSha256"])
@pytest.mark.parametrize("route", ["separate", "legacy", "planning"])
def test_desktop_preflight_cannot_identify_a_standalone_product(release, field, route):
    matrix, evidence = release
    standalone, desktop = matrix["tuples"]
    if route == "planning":
        desktop = make_claim(evidence, "WirelessStreaming", category="Future")
        desktop.update(releaseClaim=False, recordSha256=None)
        matrix["tuples"].append(desktop)
    diagnostic = desktop["desktopPreflightSha256"]
    if route == "legacy":
        del desktop["desktopPreflightSha256"]
        del desktop["desktopComponentSha256"]
        update_claim_identity(desktop, evidence, packageReceiptSha256=diagnostic)
    update_claim_identity(standalone, evidence, **{field: diagnostic})
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Standalone (xr-platform): Desktop preflight receipt cannot identify the qualified product" in result.stderr


@pytest.mark.parametrize("field", ["buildSha256", "packageReceiptSha256"])
@pytest.mark.parametrize("planning", [False, True])
def test_desktop_component_cannot_identify_a_product_across_rows(release, field, planning):
    matrix, evidence = release
    standalone, desktop = matrix["tuples"]
    if planning:
        desktop = make_claim(evidence, "WirelessStreaming", category="Future")
        desktop.update(releaseClaim=False, recordSha256=None)
        matrix["tuples"].append(desktop)
    component = standalone["declaration"]["tuple"][field]
    desktop["desktopComponentSha256"] = component
    receipt = desktop_receipt(desktop).replace(f"sha256:{COMPONENT}".encode(), f"sha256:{component}".encode(), 1)
    desktop["desktopPreflightSha256"] = store(evidence, receipt)
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Standalone (xr-platform): Desktop component identity cannot identify the qualified product" in result.stderr


def test_desktop_component_cannot_identify_another_setup_artifact(release):
    matrix, _ = release
    _, desktop = matrix["tuples"]
    desktop["desktopComponentSha256"] = desktop["desktopPreflightSha256"]
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Desktop component identity cannot identify an XR setup artifact" in result.stderr


@pytest.mark.parametrize("role", ["buildSha256", "desktopPreflightSha256"])
def test_subsystem_review_requires_its_own_report(release, role):
    matrix, _ = release
    _, desktop = matrix["tuples"]
    artifact = desktop["declaration"]["tuple"][role] if role == "buildSha256" else desktop[role]
    matrix["reviews"]["backend"]["artifactSha256"] = artifact
    result = run_matrix(release)
    assert result.returncode == 1
    assert "backend (xr-backend): Subsystem review cannot use a product artifact or XR preflight evidence" in result.stderr


@pytest.mark.parametrize("role", ["smoke", "planning-smoke", "display", "check-receipt", "observation",
                                  "android-host-deployment", "android-host-observation"])
def test_physical_qualification_artifact_cannot_double_as_subsystem_review(release, role):
    matrix, evidence = release
    android, desktop = matrix["tuples"]
    record = json.loads((evidence / desktop["recordSha256"]).read_bytes())
    check_receipt = record["checks"]["input"]["evidenceSha256"]
    observation = json.loads((evidence / check_receipt).read_bytes())["artifactSha256"]
    host = json.loads((evidence / android["androidHostQualificationSha256"]).read_bytes())
    planning_digest = store(evidence, b"unclaimed device smoke record")
    planning = make_planning_row(evidence)
    planning["recordSha256"] = planning_digest
    matrix["tuples"].append(planning)
    matrix["reviews"]["input"]["artifactSha256"] = {
        "smoke": desktop["recordSha256"],
        "planning-smoke": planning_digest,
        "display": record["display"]["evidenceSha256"],
        "check-receipt": check_receipt,
        "observation": observation,
        "android-host-deployment": host["deploymentSha256"],
        "android-host-observation": host["checks"]["pressureRecovery"],
    }[role]
    result = run_matrix(release)
    assert result.returncode == 1
    assert "input (xr-input): Subsystem review cannot use physical qualification evidence as its report" in result.stderr


@pytest.mark.parametrize(("component", "reason"), [
    (None, "Separate Desktop preflight requires the package component digest"),
    ("2" * 64, "Desktop preflight uses a different installed component"),
])
def test_separate_preflight_must_match_the_declared_package_component(release, component, reason):
    matrix, _ = release
    matrix["tuples"][1]["desktopComponentSha256"] = component
    result = run_matrix(release)
    assert result.returncode == 1
    assert f"Tethered (xr-platform): {reason}" in result.stderr


def test_every_claim_requires_its_own_runtime_evidence(release):
    matrix, evidence = release
    windows = matrix["tuples"][1]
    linux = make_claim(evidence, "WirelessStreaming", "Compatibility")
    matrix["tuples"].append(linux)
    for row, host in ((windows, "Windows"), (linux, "Linux")):
        update_claim_identity(row, evidence, hostPlatform=host, renderer="Vulkan", runtimeVersion="1.2.3")
    windows["desktopPreflightSha256"] = store(evidence, desktop_receipt(windows))
    linux["desktopPreflightSha256"] = store(evidence, desktop_receipt(linux, host="windows"))
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Tethered (xr-platform): Passed" in result.stdout
    assert "WirelessStreaming (xr-platform): Desktop preflight uses a different host" in result.stderr


@pytest.mark.parametrize(("headset", "profile"), [
    ("HTC Vive", "/interaction_profiles/htc/vive_controller"),
    ("HTC Vive Pro 2", "/interaction_profiles/htc/vive_controller"),
])
def test_steamvr_headsets_need_separate_preflight_receipts(release, headset, profile):
    matrix, evidence = release
    row = matrix["tuples"][1]
    update_claim_identity(row, evidence, runtime="SteamVR", headsetModel="Valve Index",
                          interactionProfile="/interaction_profiles/valve/index_controller")
    index_receipt = store(evidence, desktop_receipt(row))
    update_claim_identity(row, evidence, headsetModel=headset, interactionProfile=profile)
    row["desktopPreflightSha256"] = index_receipt
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Desktop preflight uses a different runtime or system" in result.stderr

    row["desktopPreflightSha256"] = store(evidence, desktop_receipt(row))
    result = run_matrix(release)
    assert result.returncode == 0, result.stderr


@pytest.mark.parametrize("profile", ["/user/hand/left", "/interaction_profiles/htc//vive_controller",
                                     "/interaction_profiles/htc/" + "a" * 256])
def test_release_rejects_invalid_native_interaction_profiles(release, profile):
    matrix, evidence = release
    update_claim_identity(matrix["tuples"][1], evidence, interactionProfile=profile)
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Invalid OpenXR interaction profile path" in result.stderr


def test_digest_matching_desktop_receipt_cannot_cover_a_standalone_claim(release):
    matrix, evidence = release
    desktop = matrix["tuples"][1]
    update_claim_identity(desktop, evidence, hostPlatform="Windows", renderer="Vulkan", runtimeVersion="1.2.3")
    receipt = store(evidence, desktop_receipt(desktop))
    desktop["desktopPreflightSha256"] = receipt
    matrix["tuples"][0]["desktopPreflightSha256"] = receipt
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Standalone (xr-platform): Desktop preflight is unavailable for this tuple" in result.stderr


@pytest.mark.parametrize(("host", "renderer"), [("macOS", "Vulkan"), ("Windows", "D3D12"), ("Windows 11", "Vulkan")])
def test_unsupported_pcvr_route_cannot_pass_without_desktop_evidence(release, host, renderer):
    matrix, evidence = release
    row = matrix["tuples"][1]
    update_claim_identity(row, evidence, hostPlatform=host, renderer=renderer)
    del row["desktopPreflightSha256"]
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Tethered (xr-platform): Unsupported PCVR host or renderer" in result.stderr


@pytest.mark.parametrize(("capture", "error"), [
    ({"eyeGaze": {"samples": ["private-scenario-value"]}}, "private XR field"),
    ([{"tracking": {"xr.hand_joints": "private-scenario-value"}}], "private XR field"),
    ({"sourceRevision": "b" * 40}, "another source revision"),
    ({"evidenceLevel": "StaticContract"}, "evidence level"),
    ({"eyeGaze": {"sampleCount": 4}}, None),
])
def test_interaction_scenario_checks_embedded_evidence(release, capture, error):
    matrix, evidence = release
    report = store_interaction_report(matrix, evidence)
    artifact = store(evidence, b"\xef\xbb\xbf  " + json.dumps(capture).encode())
    report["scenarios"]["trackingLoss"]["artifactSha256"] = artifact
    store_interaction_report(matrix, evidence, report)
    result = run_matrix(release)
    assert "private-scenario-value" not in result.stderr + result.stdout
    if error is None:
        assert result.returncode == 0, result.stderr
    else:
        assert result.returncode == 1
        assert error in result.stderr


@pytest.mark.parametrize("data", [b" \r\n\t", b"\xef\xbb\xbf", b" " * 65537],
                         ids=["whitespace", "bom-only", "oversize-whitespace"])
def test_interaction_scenario_requires_nonblank_output(release, data):
    matrix, evidence = release
    report = store_interaction_report(matrix, evidence)
    report["scenarios"]["worldSpaceUi"]["artifactSha256"] = store(evidence, data)
    store_interaction_report(matrix, evidence, report)
    result = run_matrix(release)
    assert result.returncode == 1
    assert "Observation has no content" in result.stderr


@pytest.mark.parametrize("data", [b" \r\n\t", b"\xef\xbb\xbf", b" " * (1024 * 1024 + 1), b" " * (1024 * 1024) + b"renderer checked"],
                         ids=["blank", "bom-only", "blank-over-boundary", "late-content"])
def test_subsystem_review_needs_report_content_across_read_boundaries(release, data):
    matrix, evidence = release
    matrix["reviews"]["renderer"]["artifactSha256"] = store(evidence, data)
    result = run_matrix(release)
    if data.endswith(b"renderer checked"):
        assert result.returncode == 0, result.stderr
    else:
        assert result.returncode == 1
        assert "Subsystem review report has no content" in result.stderr
