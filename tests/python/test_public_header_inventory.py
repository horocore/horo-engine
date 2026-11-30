"""Exercise the generated include view and its ownership checks with Ninja."""

from pathlib import Path
import shutil
import subprocess

import pytest


@pytest.mark.skipif(not shutil.which("cmake") or not shutil.which("ninja"), reason="CMake and Ninja are required")
def test_public_header_ownership_and_migration(tmp_path):
    cmake = shutil.which("cmake")
    module = Path(__file__).resolve().parents[2] / "cmake/HoroTargetBoundaries.cmake"
    source = tmp_path / "source"
    build = tmp_path / "build"
    headers = source / "include/Horo/Feature"
    headers.mkdir(parents=True)
    relative = "Horo/Feature/Owned.ipp"
    (headers / "Owned.ipp").write_text("// A published implementation header.\n", encoding="utf-8")
    (headers / "Readme.html").write_text("This candidate is not a supported header.\n", encoding="utf-8")
    (source / "CMakeLists.txt").write_text(
        'cmake_minimum_required(VERSION 3.25)\n'
        'project(HeaderOwnership NONE)\n'
        'set(CMAKE_INSTALL_LIBDIR lib)\n'
        f'include("{module.as_posix()}")\n'
        'add_library(Original INTERFACE)\n'
        'add_library(Replacement INTERFACE)\n'
        'target_include_directories(Original INTERFACE "$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/private-contract>")\n'
        'if(MOVE_OWNER)\n'
        '    horo_configure_target_header_boundary(Original)\n'
        f'    horo_configure_target_header_boundary(Replacement PUBLIC_HEADERS {relative})\n'
        'else()\n'
        f'    horo_configure_target_header_boundary(Original PUBLIC_HEADERS {relative})\n'
        'endif()\n'
        'horo_verify_public_header_inventory()\n'
        'get_target_property(original_includes Original INTERFACE_INCLUDE_DIRECTORIES)\n'
        'get_target_property(replacement_includes Replacement INTERFACE_INCLUDE_DIRECTORIES)\n'
        'file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/include-interfaces.txt" "${original_includes}\\n${replacement_includes}\\n")\n',
        encoding="utf-8",
    )
    configure = [cmake, "-S", str(source), "-B", str(build), "-G", "Ninja"]
    subprocess.run(configure, check=True, capture_output=True, timeout=30)
    stage = build / "target-includes"
    original_view = stage / "Original/public"
    replacement_view = stage / "Replacement/public"
    original = original_view / relative
    replacement = replacement_view / relative
    interfaces = build / "include-interfaces.txt"
    assert original.is_file()
    assert f"$<BUILD_INTERFACE:{original_view.as_posix()}>" in interfaces.read_text(encoding="utf-8")
    original_mtime = original.stat().st_mtime_ns
    unrelated = original.with_name("Readme.html")
    unrelated.write_text("An unrelated build artifact.\n", encoding="utf-8")
    subprocess.run(configure, check=True, capture_output=True, timeout=30)
    assert original.stat().st_mtime_ns == original_mtime

    subprocess.run([*configure, "-DMOVE_OWNER=ON"], check=True, capture_output=True, timeout=30)
    assert replacement.is_file()
    assert not original.exists()
    assert unrelated.exists()
    original_includes, replacement_includes = interfaces.read_text(encoding="utf-8").splitlines()
    install_include = "$<INSTALL_INTERFACE:include>"
    assert original_includes.split(";") == [
        f"$<BUILD_INTERFACE:{(build / 'private-contract').as_posix()}>",
        install_include,
    ]
    assert replacement_includes.split(";") == [
        f"$<BUILD_INTERFACE:{replacement_view.as_posix()}>",
        install_include,
    ]

    (headers / "Unowned.hxx").write_text("// Unregistered public header.\n", encoding="utf-8")
    verification = subprocess.run(
        [cmake, "--build", str(build)], capture_output=True, text=True, timeout=30, check=False
    )
    assert verification.returncode != 0
    assert "Horo/Feature/Unowned.hxx" in verification.stdout + verification.stderr


@pytest.mark.skipif(not shutil.which("cmake") or not shutil.which("ninja"), reason="CMake and Ninja are required")
def test_prefab_private_header_edits_do_not_regenerate_cmake(tmp_path):
    modules = Path(__file__).resolve().parents[2] / "cmake"
    source = tmp_path / "source"
    build = tmp_path / "build"
    header = source / "src/PrefabPrivate.h"
    header.parent.mkdir(parents=True)
    header.write_text("#pragma once\n", encoding="utf-8")
    (source / "CMakeLists.txt").write_text(
        "cmake_minimum_required(VERSION 3.25)\n"
        "project(PrefabHeaderForwarding NONE)\n"
        "set(CMAKE_INSTALL_LIBDIR lib)\n"
        f'include("{(modules / "HoroTargetBoundaries.cmake").as_posix()}")\n'
        f'include("{(modules / "HoroPrefabPersistence.cmake").as_posix()}")\n'
        "horo_stage_prefab_internal(PrefabPrivate src/PrefabPrivate.h)\n",
        encoding="utf-8",
    )
    subprocess.run(["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja"],
                   check=True, capture_output=True, timeout=30)
    staged = build / "PrefabPrivate-headers/PrefabPrivate.h"
    assert f'#include "{header.as_posix()}"' in staged.read_text(encoding="utf-8")
    header.write_text("#pragma once\nstruct Revised;\n", encoding="utf-8")
    planned = subprocess.run(["ninja", "-C", str(build), "-n", "build.ninja"],
                             check=True, capture_output=True, text=True, timeout=30)
    assert "Re-running CMake" not in planned.stdout
