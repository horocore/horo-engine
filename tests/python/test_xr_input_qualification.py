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
    names = [*required.values(), "HoroXRCoreTests::Additional case"]
    discovery = {"tests": [
        {"name": name, "command": ["test", name],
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
