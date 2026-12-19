"""Protect the scheduled editor journeys from stale presets and renamed targets."""

import json
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]
WORKFLOW = (ROOT / ".github/workflows/ci-ui.yml").read_text(encoding="utf-8")


def test_ui_matrix_uses_native_debug_presets_for_each_host():
    catalog = json.loads((ROOT / "CMakePresets.json").read_text(encoding="utf-8"))
    presets = {item["name"]: item for item in catalog["configurePresets"]}
    matrix = re.findall(r"^ +os: (\S+)\s+preset: (\S+)", WORKFLOW, re.MULTILINE)
    assert len(matrix) == 3
    assert {os.split("-")[0] for os, _ in matrix} == {"ubuntu", "macos", "windows"}
    hosts = {"ubuntu": "Linux", "macos": "Darwin", "windows": "Windows"}
    for runner, name in matrix:
        preset = presets[name]
        assert not preset.get("hidden")
        assert preset["condition"]["rhs"] == hosts[runner.split("-")[0]]
        inherited = presets[preset["inherits"]]
        assert preset.get("binaryDir", inherited.get("binaryDir")) == "${sourceDir}/build/ci"

    assert './.github/actions/setup-build-tools' in WORKFLOW
    assert 'cmake --preset "${{ matrix.preset }}"' in WORKFLOW
    for option in ("HORO_BUILD_EDITOR_GUI", "HORO_BUILD_RENDER_OPENGL", "HORO_ENABLE_IMGUI_UI_TESTS"):
        assert f"-D{option}=ON" in WORKFLOW


def test_ui_workflow_runs_every_registered_editor_case_in_the_build_tree():
    registry = (ROOT / "tests/CMakeLists.txt").read_text(encoding="utf-8")
    target = "HoroEditorUiAutomationTests"
    assert f"add_executable({target}" in registry
    assert f"horo_register_catch_test({target}" in registry
    assert f"cmake --build build/ci --target {target}" in WORKFLOW
    assert f"ctest --test-dir build/ci -R '^{target}::'" in WORKFLOW
    assert "--no-tests=error" in WORKFLOW
    assert "--output-junit ui-results.xml" in WORKFLOW
    assert "build/ci/ui-results.xml" in WORKFLOW
