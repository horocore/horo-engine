"""Exercise the dependency evidence capture with an actual compiled Ninja graph."""

from __future__ import annotations

import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

import pytest


COMPILER = "cl" if os.name == "nt" else "c++"


@pytest.mark.skipif(not all(shutil.which(name) for name in ("git", "cmake", "ninja", COMPILER)),
                    reason="requires Git, CMake, Ninja, and a native C++ compiler")
def test_capture_records_scope_precompiled_consumers_and_generated_headers(tmp_path, monkeypatch, capsys, repository_root):
    import capture_header_dependencies as capture

    boundary = (repository_root / "cmake/HoroTargetBoundaries.cmake").as_posix()
    preparation = (repository_root / "cmake/HoroHeaderPreparation.cmake").as_posix()
    files = {
        ".gitignore": "build/\nprevious/\nbaseline.json\n",
        "CMakeLists.txt": """
cmake_minimum_required(VERSION 3.25)
project(CompilerEvidence LANGUAGES CXX)
include([=[@HEADER_BOUNDARY@]=])
include([=[@HEADER_PREPARATION@]=])
configure_file(source_for_copy.hpp copied.hpp COPYONLY)
horo_record_build_header_provenance("${CMAKE_CURRENT_SOURCE_DIR}/source_for_copy.hpp" "${CMAKE_CURRENT_BINARY_DIR}/copied.hpp" copy)
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/direct.hpp" "${CMAKE_CURRENT_BINARY_DIR}/forwarded.hpp")
horo_write_forwarded_header_inventory()
add_custom_command(OUTPUT stable.hpp revision.hpp
    COMMAND "${CMAKE_COMMAND}" "-DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/write.cmake"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/write.cmake" VERBATIM)
horo_register_preparable_compile_product("${CMAKE_CURRENT_BINARY_DIR}/stable.hpp" stable)
horo_register_preparable_compile_product("${CMAKE_CURRENT_BINARY_DIR}/revision.hpp" git-revision)
add_executable(Selected selected.cpp revision.cpp stable.hpp revision.hpp)
target_compile_features(Selected PRIVATE cxx_std_20)
target_include_directories(Selected PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_precompile_headers(Selected PRIVATE pch.hpp)
add_executable(Other other.cpp)
add_custom_command(OUTPUT bad.hpp COMMAND "${CMAKE_COMMAND}" -E touch bad.hpp DEPENDS Other VERBATIM)
add_custom_target(BadHeader DEPENDS bad.hpp)
horo_register_preparable_compile_product("${CMAKE_CURRENT_BINARY_DIR}/bad.hpp" stable)
""".replace("@HEADER_BOUNDARY@", boundary).replace("@HEADER_PREPARATION@", preparation),
        "write.cmake": """
execute_process(COMMAND git rev-parse --short=12 HEAD WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}"
    OUTPUT_VARIABLE revision OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
file(WRITE "${OUTPUT_DIR}/stable.hpp" "#pragma once\\ninline constexpr int StableInput = 1;\\n")
file(WRITE "${OUTPUT_DIR}/revision.hpp" "#pragma once\\n#define HORO_SOURCE_REVISION \\"${revision}\\"\\n")
""",
        "pch.hpp": "#pragma once\n#include \"pch_input.hpp\"\n",
        "pch_input.hpp": "#pragma once\ninline constexpr int PchInput = 1;\n",
        "direct.hpp": "#pragma once\ninline constexpr int DirectInput = 1;\n",
        "source_for_copy.hpp": "#pragma once\ninline constexpr int CopiedInput = 1;\n",
        "selected.cpp": '#include "forwarded.hpp"\n#include "copied.hpp"\n#include "stable.hpp"\n'
                        'int main() { return PchInput + DirectInput + CopiedInput + StableInput - 4; }\n',
        "revision.cpp": '#include "revision.hpp"\nconst char* BuildRevision() { return HORO_SOURCE_REVISION; }\n',
        "other.cpp": "int main() { return 0; }\n",
    }
    for path, content in files.items():
        (tmp_path / path).write_text(content, encoding="utf-8")

    def run(*command: str) -> str:
        result = subprocess.run(command, cwd=tmp_path, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, check=False)
        assert result.returncode == 0, result.stdout
        return result.stdout

    run("git", "init", "--quiet")
    run("git", "add", ".")
    run("git", "-c", "user.name=Fixture", "-c", "user.email=fixture@example.invalid", "commit", "-qm", "compiler evidence")
    revision = run("git", "rev-parse", "HEAD").strip()
    monkeypatch.setattr(capture.dev, "REPOSITORY_ROOT", tmp_path)
    run("cmake", "-S", ".", "-B", "build", "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Debug")
    build = tmp_path / "build"

    args = ["-B", str(build), "--revision", revision, "--within-target"]
    assert capture.main([*args, "Selected"]) == 2
    absent = capsys.readouterr()
    assert not absent.out and "missing" in absent.err
    run("cmake", "--build", "build", "--target", "Selected")
    assert capture.main([*args, "all"]) == 2
    assert "compiler dependency records are missing" in capsys.readouterr().err

    assert capture.main([*args, "Selected"]) == 0
    raw = capsys.readouterr().out
    evidence = json.loads(raw)
    object_suffix = ".obj" if os.name == "nt" else ".o"
    selected = f"CMakeFiles/Selected.dir/selected.cpp{object_suffix}"
    revision_object = f"CMakeFiles/Selected.dir/revision.cpp{object_suffix}"
    assert evidence["revision"] == revision
    assert evidence["configuration"] == "Debug"
    assert evidence["targets"] == ["Selected"]
    assert str(tmp_path) not in raw
    assert evidence["tracked_headers"]["direct.hpp"] == [selected]
    assert selected in evidence["tracked_headers"]["pch_input.hpp"]
    assert all("/Selected.dir/" in output for output in evidence["compiler_outputs"])
    assert evidence["tracked_headers"]["source_for_copy.hpp"] == []
    assert evidence["build_headers"]["copied.hpp"] == [selected]
    assert evidence["build_headers"]["revision.hpp"] == [revision_object]
    assert evidence["staged_header_origins"] == {
        "copied.hpp": ["source_for_copy.hpp", "copy"],
        "forwarded.hpp": ["direct.hpp", "forward"],
    }
    assert len(evidence["compiler_profile"]) == 64
    assert evidence["compiler_dependencies"].keys() == set(evidence["compiler_outputs"])

    direct = tmp_path / "direct.hpp"
    previous = direct.stat()
    os.utime(direct, ns=(previous.st_atime_ns, (build / selected).stat().st_mtime_ns + 2_000_000_000))
    assert capture.main([*args, "Selected"]) == 2
    assert "compiler record predates" in capsys.readouterr().err
    os.utime(direct, ns=(previous.st_atime_ns, previous.st_mtime_ns))

    direct.write_text("#pragma once\ninline constexpr int DirectInput = 2;\n", encoding="utf-8")
    assert capture.main([*args, "Selected"]) == 2
    assert "requires a clean checkout" in capsys.readouterr().err
    direct.write_text(files["direct.hpp"], encoding="utf-8")
    (tmp_path / "source_for_copy.hpp").write_text("#pragma once\ninline constexpr int CopiedInput = 2;\n", encoding="utf-8")
    run("git", "-c", "user.name=Fixture", "-c", "user.email=fixture@example.invalid", "commit", "-qam", "change copied header")
    assert capture.main([*args, "Selected"]) == 2
    assert "must be the current checkout's HEAD" in capsys.readouterr().err

    baseline = tmp_path / "baseline.json"
    baseline.write_text(raw, encoding="utf-8")
    build.rename(tmp_path / "previous")
    configure = ["cmake", "-S", ".", "-B", "build", "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Debug"]
    run(*configure)
    verify = ["-B", str(build), "--revision", "HEAD", "--within-target", "Selected",
              "--check-profile", str(baseline), "--base", revision]
    assert not (build / ".ninja_deps").exists()
    assert capture.main(verify) == 2
    assert "recorded build header is missing" in capsys.readouterr().err
    assert capture.main([*verify, "--prepare-generated"]) == 0
    result = json.loads(capsys.readouterr().out)
    assert result["modified_headers"] == ["source_for_copy.hpp"]
    assert result["prepared_products"] == ["revision.hpp", "stable.hpp"]
    assert result["observed_compile_candidates"] == [revision_object, selected]
    assert result["revision_only_compile_outputs"] == [revision_object]
    assert not (build / selected).exists()
    assert not (build / revision_object).exists()
    assert capture.main([*verify, "--verify-head-dependencies"]) == 2
    assert "requires a profile without PCH" in capsys.readouterr().err

    revision_header = build / "revision.hpp"
    current_revision = revision_header.read_bytes()
    revision_header.write_text('#pragma once\n#define HORO_SOURCE_REVISION "000000000000"\n', encoding="utf-8")
    assert capture.main(verify) == 2
    assert "generated revision header does not name the expected commit" in capsys.readouterr().err
    revision_header.write_bytes(current_revision)

    ninja, _, _, graph_evidence = capture.configured_graph(build, ["Other"])
    declarations = capture.preparable_products(build, graph_evidence)
    with pytest.raises(ValueError, match="reaches a compiler, linker, or unsupported rule"):
        capture.prepare_compile_products(build, ninja, ["bad.hpp"], declarations, graph_evidence)
    assert not (build / "bad.hpp").exists()
    assert not (build / f"CMakeFiles/Other.dir/other.cpp{object_suffix}").exists()

    origin_registry = build / "target-includes/header-provenance.tsv"
    original_registry = origin_registry.read_bytes()
    (build / "untracked-source.hpp").write_text("#pragma once\n", encoding="utf-8")
    (build / "undeclared-copy.hpp").write_text("#pragma once\n", encoding="utf-8")
    invalid_rows = b"undeclared-copy.hpp\tbuild/untracked-source.hpp\tcopy\n"
    if os.name != "nt":
        (build / "alias").symlink_to(build, target_is_directory=True)
        invalid_rows += b"alias/copied.hpp\tsource_for_copy.hpp\tcopy\n"
    origin_registry.write_bytes(original_registry + invalid_rows)
    assert capture.main(verify) == 0
    capsys.readouterr()

    origin_registry.write_bytes(b"")
    assert capture.main(verify) == 2
    assert "staged header origins changed" in capsys.readouterr().err
    origin_registry.write_bytes(original_registry)

    pch_wrapper = build / next(path for path in evidence["build_headers"] if path.endswith("/cmake_pch.hxx"))
    original_wrapper = pch_wrapper.read_bytes()
    pch_wrapper.write_bytes(b"#pragma once\n")
    assert capture.main(verify) == 2
    assert "an observed build header changed" in capsys.readouterr().err
    pch_wrapper.write_bytes(original_wrapper)
    if os.name != "nt":
        pch_wrapper.unlink()
        pch_wrapper.symlink_to(direct)
        assert capture.main(verify) == 2
        assert "no longer a regular build-tree file" in capsys.readouterr().err
        pch_wrapper.unlink()
        pch_wrapper.write_bytes(original_wrapper)

    original_copy = build / "copied.hpp"
    if os.name != "nt":
        copied_bytes = original_copy.read_bytes()
        original_copy.unlink()
        original_copy.symlink_to(tmp_path / "source_for_copy.hpp")
        assert capture.main(verify) == 2
        assert "staged header origins changed" in capsys.readouterr().err
        original_copy.unlink()
        original_copy.write_bytes(copied_bytes)

    original_copy.write_text("#pragma once\n", encoding="utf-8")
    assert capture.main(verify) == 2
    assert "staged header copy differs" in capsys.readouterr().err

    run(*configure, "-DCMAKE_CXX_FLAGS=-DPROBE=1")
    assert capture.main(verify) == 2
    assert "does not match the configured compiler profile" in capsys.readouterr().err

    (tmp_path / "other.cpp").write_text("int main() { return 1; }\n", encoding="utf-8")
    run("git", "-c", "user.name=Fixture", "-c", "user.email=fixture@example.invalid", "commit", "-qam", "change implementation")
    assert capture.main(verify) == 2
    assert "not limited to existing regular header modifications" in capsys.readouterr().err


@pytest.mark.skipif(sys.platform != "linux" or not all(shutil.which(tool) for tool in ("git", "cmake", "ninja", "g++")),
                    reason="head verification requires Linux GCC, CMake, Ninja, and Git")
def test_head_preprocessor_checks_generated_visibility_and_include_winners(tmp_path, monkeypatch, capsys, repository_root):
    import capture_header_dependencies as capture

    tmp_path = tmp_path / "checkout ü with spaces"
    tmp_path.mkdir()
    preparation = (repository_root / "cmake/HoroHeaderPreparation.cmake").as_posix()
    files = {
        ".gitignore": "build/\nbase-build/\nbaseline.json\n",
        "CMakeLists.txt": """
cmake_minimum_required(VERSION 3.25)
project(CompilerEvidence LANGUAGES CXX)
include([=[@HEADER_PREPARATION@]=])
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/shadow")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/shadow/value.inc" "#define OTHER_VALUE 1\n")
add_custom_command(OUTPUT gate.stamp BYPRODUCTS "shadow/late tokens" shadow/sibling.hpp
    COMMAND "${CMAKE_COMMAND}" -E touch gate.stamp "shadow/late tokens" shadow/sibling.hpp
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/other.cpp" VERBATIM)
add_custom_target(OtherInputs DEPENDS gate.stamp)
horo_register_preparable_compile_product("${CMAKE_CURRENT_BINARY_DIR}/shadow/late tokens" stable)
add_library(Selected OBJECT selected.cpp)
add_executable(SelectedTest selected_test.cpp)
target_link_libraries(SelectedTest PRIVATE Selected)
add_library(Other OBJECT other.cpp)
add_dependencies(Other OtherInputs)
target_include_directories(Other PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/shadow" "${CMAKE_CURRENT_SOURCE_DIR}/fallback")
""".replace("@HEADER_PREPARATION@", preparation),
        "selected.cpp": '#include "selected.hpp"\nint Selected() { return SelectedValue; }\n',
        "selected.hpp": "inline constexpr int SelectedValue = 1;\n",
        "selected_test.cpp": "int Selected();\nint main() { return Selected() < 1; }\n",
        "other.cpp": '#include <other.hpp>\n#include <sibling.hpp>\n'
                     '#if __has_include("late tokens") && !__has_include("optional marker")\n#define GENERATED_VISIBLE 1\n'
                     '#else\n#define GENERATED_VISIBLE 0\n#endif\nint Other() { return OtherValue + GENERATED_VISIBLE; }\n',
        "fallback/other.hpp": "#include <value.inc>\ninline constexpr int OtherValue = OTHER_VALUE;\n",
    }
    (tmp_path / "fallback").mkdir()
    for path, content in files.items():
        (tmp_path / path).write_text(content, encoding="utf-8")

    def run(*command: str) -> str:
        return subprocess.check_output(command, cwd=tmp_path, stderr=subprocess.STDOUT, text=True)

    run("git", "init", "--quiet")
    run("git", "add", ".")
    commit = ("git", "-c", "user.name=Fixture", "-c", "user.email=fixture@example.invalid", "commit")
    run(*commit, "-qm", "base dependency evidence")
    base = run("git", "rev-parse", "HEAD").strip()
    configure = ("cmake", "-S", ".", "-B", "build", "-G", "Ninja", "-DCMAKE_CXX_COMPILER=g++")
    monkeypatch.setattr(capture.dev, "REPOSITORY_ROOT", tmp_path)
    run(*configure)
    run("cmake", "--build", "build")
    build = tmp_path / "build"
    args = ["-B", str(build), "--revision", "HEAD", "--within-target", "all"]
    assert capture.main([*args, "--preprocessor-proof"]) == 0, capsys.readouterr().err
    baseline = tmp_path / "baseline.json"
    baseline.write_text(capsys.readouterr().out, encoding="utf-8")
    base_report = json.loads(baseline.read_text(encoding="utf-8"))
    assert base_report["compiler_preprocessed_outputs"].keys() == base_report["compiler_dependencies"].keys()
    assert base_report["generated_compile_products"] == ["gate.stamp", "shadow/late tokens", "shadow/sibling.hpp"]
    assert "shadow/late tokens" not in base_report["build_header_hashes"]
    assert "shadow/sibling.hpp" in base_report["build_header_hashes"]

    (tmp_path / "selected.hpp").write_text("inline constexpr int SelectedValue = 2;\n", encoding="utf-8")
    run(*commit, "-qam", "edit only the selected header")
    build.rename(tmp_path / "base-build")
    run(*configure)
    check = [*args, "--check-profile", str(baseline), "--base", base, "--verify-head-dependencies"]
    baseline.write_text(json.dumps({**base_report, "generated_compile_products": ["gate.stamp"]}), encoding="utf-8")
    assert capture.main(check) == 2
    assert "declared compiler prerequisite products changed" in capsys.readouterr().err
    baseline.write_text(json.dumps(base_report), encoding="utf-8")

    assert capture.main(check) == 2
    assert "recorded build header is missing" in capsys.readouterr().err
    assert capture.main([*check, "--prepare-generated"]) == 0
    report = json.loads(capsys.readouterr().out)
    assert report["verified_excluded_outputs"] == 2
    assert report["verified_generated_products"] == 3
    assert report["prepared_products"] == ["shadow/late tokens"]
    assert (build / "shadow/late tokens").is_file()
    assert report["observed_compile_candidates"] == ["CMakeFiles/Selected.dir/selected.cpp.o"]
    assert report["verified_header_reach"] == {
        "sources": {"selected.cpp": ["CMakeFiles/Selected.dir/selected.cpp.o"]},
        "owners": {"selected.cpp": ["Selected"]},
        "unmapped_compile_outputs": [],
        "executable_consumers": ["SelectedTest"],
        "loadable_library_consumers": [],
        "executable_artifacts": ["SelectedTest"],
    }
    assert not list(build.rglob("*.cpp.o"))
    assert not (build / ".ninja_deps").exists()

    proof = [*check, "--preprocessor-proof"]
    baseline.write_text(json.dumps({key: value for key, value in base_report.items()
                                    if key != "compiler_preprocessed_outputs"}), encoding="utf-8")
    assert capture.main(proof) == 2
    assert "requires captured base fingerprints" in capsys.readouterr().err
    baseline.write_text(json.dumps(base_report), encoding="utf-8")
    assert capture.main(proof) == 0, capsys.readouterr().err
    assert json.loads(capsys.readouterr().out)["verified_preprocessor_outputs"] == 2
    assert capture.main([*proof, "--focused-target", "Other"]) == 2
    assert "focused targets omit 1 compiler candidates" in capsys.readouterr().err
    assert capture.main([*proof, "--focused-target", "all"]) == 2
    assert "focused targets must build a strict subset" in capsys.readouterr().err
    narrow_proof = [*proof, "--focused-target", "SelectedTest"]
    assert capture.main(narrow_proof) == 0, capsys.readouterr().err
    narrow = json.loads(capsys.readouterr().out)
    assert narrow["verified_preprocessor_outputs"] == 1
    assert narrow["focused_build_comparison"] == {
        "targets": ["SelectedTest"], "compile_outputs": 2, "reference_compile_outputs": 3,
    }

    marker = build / "shadow/optional marker"
    marker.touch()
    assert capture.main(check) == 0, capsys.readouterr().err
    assert "verified_preprocessor_outputs" not in json.loads(capsys.readouterr().out)
    assert capture.main(narrow_proof) == 2
    failure = capsys.readouterr()
    assert not failure.out
    assert "head preprocessed output differs from the base record for CMakeFiles/Other.dir/other.cpp.o" in failure.err
    assert not list(build.rglob("*.cpp.o"))
    assert not (build / ".ninja_deps").exists()
    marker.unlink()

    (build / "shadow/late tokens").unlink()
    assert capture.main(check) == 2
    assert "compiler prerequisite product is missing" in capsys.readouterr().err
    assert capture.main([*check, "--prepare-generated"]) == 0
    capsys.readouterr()

    generator_input = tmp_path / "other.cpp"
    previous = generator_input.stat()
    gate = build / "gate.stamp"
    os.utime(generator_input, ns=(previous.st_atime_ns, gate.stat().st_mtime_ns + 2_000_000_000))
    assert capture.main(check) == 2
    assert "would still regenerate compiler prerequisite products" in capsys.readouterr().err
    os.utime(generator_input, ns=(previous.st_atime_ns, previous.st_mtime_ns))

    value = build / "shadow/value.inc"
    original_value = value.read_bytes()
    value.write_text("#define OTHER_VALUE 2\n", encoding="utf-8")
    assert capture.main(check) == 2
    assert "head compiler dependencies differ from the base record for CMakeFiles/Other.dir/other.cpp.o" in capsys.readouterr().err
    value.write_bytes(original_value)

    (build / "shadow/other.hpp").write_text("inline constexpr int OtherValue = 1;\n", encoding="utf-8")
    assert capture.main(check) == 2
    failure = capsys.readouterr()
    assert not failure.out
    assert "head compiler dependencies differ from the base record for CMakeFiles/Other.dir/other.cpp.o" in failure.err
    assert not list(build.rglob("*.cpp.o"))
    assert not (build / ".ninja_deps").exists()
