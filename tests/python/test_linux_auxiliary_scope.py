"""Verify exact-base selection and observed native variant inputs."""

import json
import shutil
import subprocess
import sys

import pytest

import linux_auxiliary_scope as auxiliary


PRESET = "ci-audio-release"
CANDIDATE = "tests/unit/EditorUiLayoutTests.cpp"
OTHER = "tests/unit/OtherTests.cpp"
BASE = "a" * 40


@pytest.mark.skipif(
    sys.platform != "linux" or not all(shutil.which(tool) for tool in ("cmake", "ctest", "ninja", "g++")),
    reason="Native Linux CMake, GCC and Ninja are required",
)
@pytest.mark.parametrize("case", [
    "unaffected", "included", "object-dependency", "test-argument", "wrapper", "missing-dependency-log",
])
def test_native_variant_evidence(tmp_path, monkeypatch, case):
    source = tmp_path / "source tree"
    monkeypatch.setattr(auxiliary.dev, "REPOSITORY_ROOT", source)
    (source / "tests/unit").mkdir(parents=True)
    (source / CANDIDATE).write_text("constexpr int value = 0;\n", encoding="utf-8")
    (source / OTHER).write_text("constexpr int other = 0;\n", encoding="utf-8")
    (source / "CMakeLists.txt").write_text(
        "cmake_minimum_required(VERSION 3.25)\n"
        "project(NativeProof LANGUAGES CXX)\n"
        "enable_testing()\n"
        "add_subdirectory(tests)\n",
        encoding="utf-8",
    )
    (source / "CMakePresets.json").write_text(json.dumps({
        "version": 6,
        "configurePresets": [{
            "name": PRESET, "generator": "Ninja", "binaryDir": "${sourceDir}/build/" + PRESET,
            "cacheVariables": {"CMAKE_BUILD_TYPE": "Release"},
        }],
        "buildPresets": [{"name": PRESET, "configurePreset": PRESET, "targets": ["Suite"]}],
        "testPresets": [{"name": PRESET, "configurePreset": PRESET}],
    }), encoding="utf-8")
    candidate_argument = '"${CMAKE_CURRENT_SOURCE_DIR}/unit/EditorUiLayoutTests.cpp"'
    test_command = {
        "test-argument": f"Suite {candidate_argument}",
        "wrapper": '"${CMAKE_COMMAND}" -E true',
    }.get(case, "Suite")
    dependencies = (
        f"set_property(SOURCE native.cpp APPEND PROPERTY OBJECT_DEPENDS {candidate_argument})\n"
        if case == "object-dependency" else ""
    )
    (source / "tests/CMakeLists.txt").write_text(
        f"add_executable(Suite native.cpp)\n{dependencies}add_test(NAME Suite::case COMMAND {test_command})\n",
        encoding="utf-8",
    )
    implementation = '#include "unit/EditorUiLayoutTests.cpp"\nint main() { return value; }\n'
    (source / "tests/native.cpp").write_text(
        implementation if case == "included" else "int main() { return 0; }\n",
        encoding="utf-8",
    )
    for command in (["cmake", "--preset", PRESET], ["cmake", "--build", "--preset", PRESET],
                    ["ctest", "--preset", PRESET]):
        subprocess.run(command, cwd=source, check=True, capture_output=True, timeout=30)

    if case == "wrapper":
        with pytest.raises(ValueError, match="outside the native build boundary"):
            auxiliary.unaffected_sources(source, PRESET, {CANDIDATE, OTHER})
    elif case == "missing-dependency-log":
        (source / "build" / PRESET / ".ninja_deps").unlink()
        with pytest.raises(ValueError):
            auxiliary.unaffected_sources(source, PRESET, {CANDIDATE, OTHER})
    else:
        expected = [CANDIDATE, OTHER] if case == "unaffected" else [OTHER]
        assert auxiliary.unaffected_sources(source, PRESET, {CANDIDATE, OTHER}) == expected


def test_only_independently_certified_variants_are_skipped():
    receipt = {
        "schema_version": auxiliary.SCHEMA_VERSION,
        "revision": BASE,
        "unaffected": {PRESET: [CANDIDATE, OTHER], "ci-xr-openxr": [CANDIDATE]},
    }
    assert auxiliary.skipped_variants([CANDIDATE], BASE, receipt) == [PRESET, "ci-xr-openxr"]
    assert auxiliary.skipped_variants([CANDIDATE, OTHER], BASE, receipt) == [PRESET]
    assert auxiliary.skipped_variants([CANDIDATE, "CMakePresets.json"], BASE, receipt) == []
    assert auxiliary.skipped_variants([CANDIDATE], "b" * 40, receipt) == []
    assert auxiliary.skipped_variants([CANDIDATE], BASE, dict(receipt, schema_version=0)) == []
    assert auxiliary.skipped_variants([CANDIDATE], BASE, dict(receipt, unaffected=[CANDIDATE])) == []


def test_capture_preserves_complete_variants_when_another_is_unavailable(tmp_path, monkeypatch):
    verified = []
    monkeypatch.setattr(auxiliary, "require_clean_revision", lambda path, revision: verified.append((path, revision)))

    def observe(checkout, preset, candidates):
        assert checkout == tmp_path
        assert candidates == {CANDIDATE}
        if preset == "ci-xr-openxr":
            raise ValueError("incomplete compiler evidence")
        return [CANDIDATE]

    monkeypatch.setattr(auxiliary, "unaffected_sources", observe)
    debug = {
        "revision": BASE,
        "schema_version": auxiliary.DEBUG_SCHEMA_VERSION,
        "isolated_debug": {"routes": {CANDIDATE: {}}},
    }
    receipt = auxiliary.capture(tmp_path, BASE, debug, ["ci-xr-openxr", PRESET])
    assert receipt["unaffected"] == {PRESET: [CANDIDATE]}
    assert verified == [(tmp_path, BASE), (tmp_path, BASE)]
