"""Require real headless CTest registrations and exact non-skipped headless XR results."""

import json
from pathlib import Path
from xml.etree import ElementTree

import dev
import pytest


@pytest.fixture(autouse=True)
def workspace(tmp_path, monkeypatch):
    monkeypatch.chdir(tmp_path)


def reports(required):
    suite_name = next(name.split("::")[0] for name in required.values() if "::" in name)
    names = [*required.values(), f"{suite_name}::Additional case"]
    discovery = {"tests": [
        {"name": name, "command": name.replace(",", r"\,").split("::", 1),
         "properties": [{"name": "LABELS", "value": ["headless", "xr"]}]}
        for name in names
    ]}
    suite = ElementTree.Element("testsuite", tests=str(len(names)))
    for name in reversed(names):
        ElementTree.SubElement(suite, "testcase", name=name, status="run")
    return discovery, suite


@pytest.fixture
def evidence():
    return reports(dev.XR_INPUT_EVIDENCE)


def verify(discovery, suite, command="qualify-xr-input"):
    Path("cases.json").write_text(json.dumps(discovery), encoding="utf-8")
    ElementTree.ElementTree(suite).write("results.xml", encoding="utf-8")
    return dev.main([command, "--discovery", "cases.json", "--output-junit", "results.xml"])


def test_matching_cases_accept_reordering_and_report_only_headless_evidence(evidence, capsys):
    assert verify(*evidence) == 0
    assert "Physical device evidence not evaluated" in capsys.readouterr().out


@pytest.mark.parametrize("area", dev.XR_INPUT_EVIDENCE)
def test_missing_scenario_rejected_even_when_discovery_and_results_agree(evidence, area, capsys):
    discovery, suite = evidence
    missing = dev.XR_INPUT_EVIDENCE[area]
    discovery["tests"] = [test for test in discovery["tests"] if test["name"] != missing]
    suite.remove(next(case for case in suite if case.get("name") == missing))
    suite.set("tests", str(len(suite)))
    assert verify(discovery, suite) == 1
    assert area in capsys.readouterr().err


@pytest.mark.parametrize("required", [
    "HoroXRActionBindingTests::An out-of-plan XR action cannot publish an earlier valid action in the same cutoff",
    "HoroXRActionBindingTests::Assigned XR actions remain with the exact host player and context through replacement",
    "HoroXRActionBindingTests::XR cancelled preparation releases exactly one registration after a real neutral commit",
    "HoroXRActionBindingTests::XR duplicate overrides and shared controls within one context are conflicts",
    "HoroXRActionBindingTests::XR loss withdraws only unavailable presses in a shared projection",
    "HoroXRRuntimeTests::Fake tracking focus loss cutoff errors and session loss revoke stale hand evidence",
    "HoroEditorXrSetupModalTests::XR Setup queues and cancels only its exact session test",
    "HoroEditorXrSetupModalTests::XR Setup retains the consent scope on retry and follows current eye tracking after rejection",
])
def test_input_matrix_cannot_omit_a_whole_failure_mode(required):
    remaining = {area: name for area, name in dev.XR_INPUT_EVIDENCE.items() if name != required}
    assert verify(*reports(remaining)) == 1


@pytest.mark.parametrize("invalid", [
    {"name": "HoroUnexpected::Other"}, {"command": []}, {"properties": None},
    {"properties": [{"name": "DISABLED", "value": True}, {"name": "LABELS", "value": ["headless", "xr"]}]},
    {"properties": [{"name": "LABELS", "value": ["xr"]}]},
])
def test_unrunnable_registration(evidence, invalid):
    discovery, suite = evidence
    discovery["tests"][-1].update(invalid)
    assert verify(discovery, suite) == 1


def test_duplicate_registration(evidence):
    discovery, suite = evidence
    discovery["tests"].append(discovery["tests"][0])
    assert verify(discovery, suite) == 1


@pytest.mark.parametrize("tag", ["skipped", "failure", "error", "testcase"])
def test_failed_additional_case_even_with_clean_suite_counts(evidence, tag):
    discovery, suite = evidence
    ElementTree.SubElement(suite[0], tag)
    assert verify(discovery, suite) == 1


@pytest.mark.parametrize("attribute,value", [
    ("status", "disabled"), ("status", "notrun"), ("status", "failed"),
    ("name", "HoroXRCoreTests::Wrong case"),
])
def test_unexecuted_or_substituted_case(evidence, attribute, value):
    discovery, suite = evidence
    suite[0].set(attribute, value)
    assert verify(discovery, suite) == 1


def test_duplicate_result_cannot_replace_another_case(evidence):
    discovery, suite = evidence
    suite[0].set("name", suite[1].get("name"))
    assert verify(discovery, suite) == 1


@pytest.mark.parametrize("field", ["tests", "failures", "errors", "disabled", "skipped"])
def test_contradictory_totals(evidence, field):
    discovery, suite = evidence
    suite.set(field, "1")
    assert verify(discovery, suite) == 1


def test_foundation_includes_standalone_shutdown_without_simulator_or_editor(capsys):
    discovery, suite = reports(dev.XR_FOUNDATION_EVIDENCE)
    assert any(test["name"] == "HoroXRFakeRuntimePublicHeaderConsumer" for test in discovery["tests"])
    assert verify(discovery, suite, "qualify-xr-foundation") == 0
    assert "Physical device evidence not evaluated" in capsys.readouterr().out
    assert verify(discovery, suite, "qualify-xr-input") == 1


@pytest.mark.parametrize("area", dev.XR_FOUNDATION_EVIDENCE)
def test_missing_foundation_scenario_rejected_even_when_reports_agree(area, capsys):
    remaining = dev.XR_FOUNDATION_EVIDENCE.copy()
    del remaining[area]
    assert verify(*reports(remaining), "qualify-xr-foundation") == 1
    assert area in capsys.readouterr().err


@pytest.mark.parametrize("required", [
    "HoroXRRuntimeTests::XR session rejects off-thread activation, event, admission and retirement",
    "HoroXRRuntimeTests::XR frame gate rejects skipped and duplicate operations without advancing state",
    "HoroXRRuntimeTests::XR loss and shutdown invalidate admission and retire exact resources once",
    "HoroXRActionBindingTests::XR hot profile replacement unsupported profile and shutdown commit neutral boundaries",
])
def test_foundation_requires_lifecycle_failures_even_when_both_reports_omit_them(required):
    remaining = {area: name for area, name in dev.XR_FOUNDATION_EVIDENCE.items() if name != required}
    assert verify(*reports(remaining), "qualify-xr-foundation") == 1


@pytest.mark.parametrize("labels", ["device;xr", "headless", "headless;xr-native", "", None])
def test_foundation_rejects_junit_labels_that_contradict_discovery(labels):
    discovery, suite = reports(dev.XR_FOUNDATION_EVIDENCE)
    properties = ElementTree.SubElement(suite[0], "properties")
    label = ElementTree.SubElement(properties, "property", name="cmake_labels")
    if labels is not None:
        label.set("value", labels)
    assert verify(discovery, suite, "qualify-xr-foundation") == 1
    label.set("value", "unit;xr;headless")
    assert verify(discovery, suite, "qualify-xr-foundation") == 0


@pytest.mark.parametrize("name", [
    "HoroXRCoreTests", "HoroXRFakeRuntimePublicHeaderConsumer::Other", "HoroOtherConsumer",
    "HoroXRSimulatorTests::Other", "HoroEditorXrSetupModalTests::Other",
])
def test_foundation_rejects_unexpected_registrations_even_when_executed(name):
    cases = {**dev.XR_FOUNDATION_EVIDENCE, "extra": name}
    assert verify(*reports(cases), "qualify-xr-foundation") == 1


def test_foundation_rejects_unexecuted_public_consumer():
    discovery, suite = reports(dev.XR_FOUNDATION_EVIDENCE)
    consumer = next(case for case in suite if case.get("name") == "HoroXRFakeRuntimePublicHeaderConsumer")
    consumer.set("status", "notrun")
    assert verify(discovery, suite, "qualify-xr-foundation") == 1


@pytest.mark.parametrize("command", [
    ["HoroXRCoreTests", "Other case"],
    ["HoroXRRuntimeTests", "Additional case"],
    ["HoroXRCoreTests"],
    ["HoroXRCoreTests", "Additional case", "--list-tests"],
    ["HoroXRCoreTests", None],
])
def test_registration_cannot_substitute_a_different_command_or_filter(evidence, command):
    discovery, suite = evidence
    discovery["tests"][-1]["command"] = command
    assert verify(discovery, suite) == 1


@pytest.mark.parametrize("executable", ["/build/tests/HoroXRCoreTests", r"C:\build\Debug\HoroXRCoreTests.exe"])
def test_accept_native_catch_filters_with_escaped_delimiters(evidence, executable):
    discovery, suite = evidence
    name = r"HoroXRCoreTests::Left, right [hand]; path\step"
    discovery["tests"][-1].update(name=name, command=[executable, r"Left\, right \[hand\]\; path\\step"])
    suite[0].set("name", name)
    assert verify(discovery, suite) == 0


@pytest.mark.parametrize("command", [
    ["HoroXRCoreTests"], ["HoroXRFakeRuntimePublicHeaderConsumer", "--help"],
])
def test_public_shutdown_requires_the_actual_standalone_command(command):
    discovery, suite = reports(dev.XR_FOUNDATION_EVIDENCE)
    public = next(test for test in discovery["tests"] if test["name"] == dev.XR_FOUNDATION_EVIDENCE["public shutdown"])
    public["command"] = command
    assert verify(discovery, suite, "qualify-xr-foundation") == 1


@pytest.mark.parametrize("prop", [
    {"name": "WILL_FAIL", "value": True},
    {"name": "PASS_REGULAR_EXPRESSION", "value": ["started"]},
])
def test_headless_evidence_requires_a_successful_process_exit(evidence, prop):
    discovery, suite = evidence
    discovery["tests"][0]["properties"].append(prop)
    assert verify(discovery, suite) == 1


@pytest.mark.parametrize("command,required", [
    ("qualify-xr-mixed-reality", dev.XR_MIXED_REALITY_EVIDENCE),
    ("qualify-xr-rendering", dev.XR_RENDERING_EVIDENCE),
])
def test_specialized_matrix_requires_every_scenario_and_successful_execution(command, required, capsys):
    assert verify(*reports(required), command) == 0
    assert "Physical device evidence not evaluated" in capsys.readouterr().out
    for area in required:
        remaining = required.copy()
        del remaining[area]
        assert verify(*reports(remaining), command) == 1
        assert area in capsys.readouterr().err
    discovery, suite = reports(required)
    suite[0].set("status", "notrun")
    assert verify(discovery, suite, command) == 1
