"""Verify that early Linux Debug qualification preserves the product test scope."""

import json
from pathlib import Path
import shutil
import subprocess
import sys

import pytest

import capture_header_dependencies as header_evidence
import linux_isolated_debug as lane


@pytest.mark.skipif(sys.platform != "linux" or not all(shutil.which(tool) for tool in ("git", "cmake", "ninja", "g++")),
                    reason="canonical evidence requires Linux GCC, CMake, Ninja, and Git")
@pytest.mark.parametrize("variant", ["match", "extra-consumer", "recipe-drift"])
def test_isolated_scope_requires_product_dependency_and_recipe_evidence(tmp_path, monkeypatch, variant):
    source = tmp_path / "source tree"
    edited = "tests/unit/Example.cpp"
    fixture = source / edited
    fixture.parent.mkdir(parents=True)
    fixture.write_text("int main() { return 0; }\n", encoding="utf-8")
    (source / ".gitignore").write_text("build/\n", encoding="utf-8")
    preset = {"version": 6, "configurePresets": [{"name": "ci-linux-debug", "generator": "Ninja",
              "binaryDir": "${sourceDir}/build/ci", "cacheVariables": {"CMAKE_BUILD_TYPE": "Debug"}}]}
    (source / "CMakePresets.json").write_text(json.dumps(preset), encoding="utf-8")
    (source / "CMakeLists.txt").write_text("""
cmake_minimum_required(VERSION 3.25)
project(FocusedFixture LANGUAGES CXX)
enable_testing()
add_subdirectory(tests)
add_custom_target(HoroEditorUiPaintShaderCook)
add_custom_target(HoroEditorClusteredLightingShaderCook)
file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/linux-focused-tests.tsv" CONTENT "tests/unit/Example.cpp\tFixture\n")
file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/linux-isolated-tests.tsv" CONTENT "Fixture\thost-protocols\n")
""", encoding="utf-8")
    additions = {
        "match": "",
        "extra-consumer": (
            'file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/other.cpp" "#include \\"${CMAKE_CURRENT_SOURCE_DIR}/unit/Example.cpp\\"\\n")\n'
            'add_executable(Other "${CMAKE_CURRENT_BINARY_DIR}/other.cpp")\n'
        ),
        "recipe-drift": (
            "if(HORO_HOST_PROTOCOLS_ONLY)\n"
            "    target_compile_definitions(Fixture PRIVATE ISOLATED_ONLY=1)\n"
            "endif()\n"
        ),
    }
    (source / "tests/CMakeLists.txt").write_text(
        "add_executable(Fixture unit/Example.cpp)\n"
        "add_test(NAME Fixture::case COMMAND Fixture)\n"
        + additions[variant],
        encoding="utf-8",
    )

    def command(*args):
        return subprocess.check_output(args, cwd=source, stderr=subprocess.STDOUT, text=True)

    def commit(message):
        command("git", "add", ".")
        command("git", "-c", "user.name=Fixture", "-c", "user.email=fixture@example.invalid", "commit", "-qm", message)
        return command("git", "rev-parse", "HEAD").strip()

    command("git", "init", "-q")
    base = commit("canonical base")
    command("cmake", "--preset", "ci-linux-debug")
    command("cmake", "--build", "build/ci")
    monkeypatch.setattr(lane.dev, "REPOSITORY_ROOT", source)
    directory = source / "build/ci"
    evidence = header_evidence.capture(directory, base, lane.LINUX_DEBUG_BOUNDARY)
    lane.capture(source, directory, evidence, base)

    fixture.write_text("// edited case\nint main() { return 0; }\n", encoding="utf-8")
    revision = commit("edit approved test")
    paths = lane.changed_files(source, base, revision)
    assert paths == [edited]
    assert lane.change_kind(paths) == "isolated"
    assert lane.admitted_groups(paths, evidence, "f" * 40) == {}
    groups = lane.admitted_groups(paths, evidence, base)
    if variant == "extra-consumer":
        assert len(evidence["test_source_consumers"][edited]) == 2
        assert groups == {}
        return

    assert groups == {"host-protocols": {"Fixture"}}
    if variant == "recipe-drift":
        with pytest.raises(ValueError, match="test recipes differ"):
            lane.prepare(source, groups, evidence, tmp_path / "dependencies")
        return

    receipt = tmp_path / "evidence.json"
    receipt.write_text(json.dumps(evidence), encoding="utf-8")
    outputs = tmp_path / "step-output"
    monkeypatch.setenv("GITHUB_OUTPUT", str(outputs))
    plan = source / "build" / "isolated-plan.json"
    monkeypatch.setattr(sys, "argv", ["linux_isolated_debug.py", "prepare", "--base", base, "--revision", revision,
                                     "--evidence", str(receipt), "--plan", str(plan),
                                     "--dependency-cache", str(tmp_path / "dependencies")])
    assert lane.main() == 0
    assert outputs.read_text(encoding="utf-8") == "selected=true\n"
    assert json.loads(plan.read_text(encoding="utf-8")) == {
        "revision": revision, "profiles": {"host-protocols": ["Fixture"]},
    }

    monkeypatch.setattr(sys, "argv", ["linux_isolated_debug.py", "run", "--plan", str(plan)])
    assert lane.main() == 0
    xml = source / "build/ci-isolated-host-protocols/ctest.xml"
    assert "Fixture::case" in xml.read_text(encoding="utf-8")

    fixture.write_text("// changed after preparation\nint main() { return 1; }\n", encoding="utf-8")
    assert lane.main() == 2
