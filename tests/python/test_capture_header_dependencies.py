"""Exercise the dependency evidence capture with an actual compiled Ninja graph."""

from __future__ import annotations

import json
import os
from pathlib import Path
import shutil
import subprocess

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
horo_register_preparable_header("${CMAKE_CURRENT_BINARY_DIR}/stable.hpp" stable)
horo_register_preparable_header("${CMAKE_CURRENT_BINARY_DIR}/revision.hpp" git-revision)
add_executable(Selected selected.cpp revision.cpp stable.hpp revision.hpp)
target_compile_features(Selected PRIVATE cxx_std_20)
target_include_directories(Selected PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_precompile_headers(Selected PRIVATE pch.hpp)
add_executable(Other other.cpp)
add_custom_command(OUTPUT bad.hpp COMMAND "${CMAKE_COMMAND}" -E touch bad.hpp DEPENDS Other VERBATIM)
add_custom_target(BadHeader DEPENDS bad.hpp)
horo_register_preparable_header("${CMAKE_CURRENT_BINARY_DIR}/bad.hpp" stable)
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
    assert result["prepared_headers"] == ["revision.hpp", "stable.hpp"]
    assert result["observed_compile_candidates"] == [revision_object, selected]
    assert not (build / selected).exists()
    assert not (build / revision_object).exists()

    revision_header = build / "revision.hpp"
    current_revision = revision_header.read_bytes()
    revision_header.write_text('#pragma once\n#define HORO_SOURCE_REVISION "000000000000"\n', encoding="utf-8")
    assert capture.main(verify) == 2
    assert "generated revision header does not name the expected commit" in capsys.readouterr().err
    revision_header.write_bytes(current_revision)

    ninja, _, _, graph_evidence = capture.configured_graph(build, ["Other"])
    declarations = capture.preparable_headers(build, graph_evidence)
    with pytest.raises(ValueError, match="reaches a compiler, linker, or unsupported rule"):
        capture.prepare_required_headers(build, ninja, ["bad.hpp"], declarations, graph_evidence)
    assert not (build / "bad.hpp").exists()
    assert not (build / f"CMakeFiles/Other.dir/other.cpp{object_suffix}").exists()

    origin_registry = build / "target-includes/header-provenance.tsv"
    original_registry = origin_registry.read_bytes()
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
