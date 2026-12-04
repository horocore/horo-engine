"""Exercise the generated include view and its ownership checks with Ninja."""

import json
import os
from pathlib import Path
import shutil
import subprocess

import pytest


@pytest.mark.skipif(not shutil.which("cmake") or not shutil.which("ninja"), reason="CMake and Ninja are required")
@pytest.mark.parametrize("isolated_module", ("OFF", "Qualification"), ids=("product", "direct-qualification"))
def test_public_header_ownership_and_migration(tmp_path, isolated_module):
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
        f'set(HORO_ISOLATED_BUILD_MODULE {isolated_module})\n'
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


def _configure_inventory(source, build, generator, *, check=True):
    return subprocess.run(
        ["cmake", "-S", str(source), "-B", str(build), "-G", generator],
        check=check,
        capture_output=True,
        text=True,
        timeout=30,
    )


@pytest.mark.skipif(
    not all(shutil.which(tool) for tool in ("cmake", "ninja", "cl" if os.name == "nt" else "c++")),
    reason="CMake, Ninja, and a native C++ compiler are required",
)
def test_target_can_use_scoped_private_includes_without_the_legacy_source_root(tmp_path):
    module = Path(__file__).resolve().parents[2] / "cmake/HoroTargetBoundaries.cmake"
    source, build = tmp_path / "source", tmp_path / "build"
    private = source / "src/feature"
    public = source / "include/Horo"
    private.mkdir(parents=True)
    public.mkdir(parents=True)
    (private / "PrivateValue.h").write_text("#define PRIVATE_VALUE 2\n", encoding="utf-8")
    (public / "Narrow.h").write_text("#define PUBLIC_VALUE 1\n", encoding="utf-8")
    (source / "src/Narrow.cpp").write_text(
        '#include "Horo/Narrow.h"\n#include "PrivateValue.h"\nstatic_assert(PUBLIC_VALUE + PRIVATE_VALUE == 3);\n',
        encoding="utf-8",
    )
    (source / "CMakeLists.txt").write_text(f"""
cmake_minimum_required(VERSION 3.25)
project(PrivateIncludeViews LANGUAGES CXX)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
include("{module.as_posix()}")
add_library(Narrow STATIC src/Narrow.cpp)
target_include_directories(Narrow PRIVATE "${{PROJECT_SOURCE_DIR}}/src" "${{PROJECT_SOURCE_DIR}}/src/feature")
horo_configure_target_header_boundary(Narrow NO_PRIVATE_SOURCE_ROOT PUBLIC_HEADERS Horo/Narrow.h)
""", encoding="utf-8")
    _configure_inventory(source, build, "Ninja")
    _build_inventory(build, "Narrow")
    command, = json.loads((build / "compile_commands.json").read_text(encoding="utf-8"))
    assert f"{source.as_posix()}/src " not in command["command"].replace("\\", "/").replace('"', "")
    assert (build / "target-includes/Narrow/public/Horo/Narrow.h").is_file()


@pytest.mark.skipif(
    any(not shutil.which(tool) for tool in ("cmake", "git", "ninja")), reason="CMake, Git and Ninja are required"
)
def test_staged_header_provenance_preserves_exact_source_paths(tmp_path):
    module = Path(__file__).resolve().parents[2] / "cmake/HoroTargetBoundaries.cmake"
    source, build = tmp_path / "source tree", tmp_path / "build tree"
    first, second = "src/first/Same.h", "src/second component/Same.h"
    late = "app/Same.h"
    untracked = "src/Untracked.h"
    for path in (source / first, source / second, source / late, source / untracked, tmp_path / "External.h"):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text("#pragma once\n", encoding="utf-8")
    subprocess.run(["git", "init", "-q"], cwd=source, check=True, capture_output=True, timeout=30)
    subprocess.run(["git", "add", "--", first, second, late], cwd=source, check=True, capture_output=True, timeout=30)
    (source / "app/CMakeLists.txt").write_text(
        f'horo_forward_build_header("${{PROJECT_SOURCE_DIR}}/{late}" "${{CMAKE_BINARY_DIR}}/stage/c/Same.h")\n',
        encoding="utf-8",
    )
    (source / "CMakeLists.txt").write_text(
        "cmake_minimum_required(VERSION 3.25)\n"
        "project(HeaderProvenance NONE)\n"
        "set(CMAKE_INSTALL_LIBDIR lib)\n"
        f'include("{module.as_posix()}")\n'
        f'horo_forward_build_header("${{PROJECT_SOURCE_DIR}}/{second}" "stage/b/Same.h")\n'
        f'horo_forward_build_header("${{PROJECT_SOURCE_DIR}}/{first}" "stage/a/Same.h")\n'
        f'horo_forward_build_header("${{PROJECT_SOURCE_DIR}}/{first}" "stage/a/Same.h")\n'
        f'horo_forward_build_header("${{PROJECT_SOURCE_DIR}}/{untracked}" "stage/Untracked.h")\n'
        'horo_forward_build_header("${PROJECT_SOURCE_DIR}/../External.h" "stage/External.h")\n'
        f'horo_forward_build_header("${{PROJECT_SOURCE_DIR}}/{first}" "stage/Ambiguous.h")\n'
        f'horo_forward_build_header("${{PROJECT_SOURCE_DIR}}/{untracked}" "stage/Ambiguous.h")\n'
        "horo_write_forwarded_header_inventory()\n"
        "add_subdirectory(app)\n",
        encoding="utf-8",
    )
    _configure_inventory(source, build, "Ninja")

    inventory = build / "target-includes"
    provenance = inventory / "header-provenance.tsv"
    assert provenance.read_bytes().decode("utf-8") == (
        f"stage/a/Same.h\t{first}\tforward\n"
        f"stage/b/Same.h\t{second}\tforward\n"
        f"stage/c/Same.h\t{late}\tforward\n"
    )
    assert (inventory / "forwarded-headers.txt").read_text(encoding="utf-8").splitlines() == sorted(
        (first, second, untracked)
    )
    for output, origin in (("a/Same.h", first), ("b/Same.h", second), ("Untracked.h", untracked)):
        assert (build / "stage" / output).read_text(encoding="utf-8") == (
            f'#pragma once\n#include "{(source / origin).as_posix()}"\n'
        )
    assert (build / "stage/External.h").is_file()
    assert (build / "stage/Ambiguous.h").is_file()
    published_at = provenance.stat().st_mtime_ns
    _configure_inventory(source, build, "Ninja")
    assert provenance.stat().st_mtime_ns == published_at


def _build_inventory(build, *targets, check=True):
    return subprocess.run(
        ["ninja", "-C", str(build), "-j1", *targets],
        check=check,
        capture_output=True,
        text=True,
        timeout=30,
    )


@pytest.fixture(params=("Ninja", "Ninja Multi-Config"))
def isolated_inventory(tmp_path, request):
    if not shutil.which("cmake") or not shutil.which("ninja"):
        pytest.skip("CMake and Ninja are required")

    module = Path(__file__).resolve().parents[2] / "cmake/HoroTargetBoundaries.cmake"
    source = tmp_path / "source tree"
    build = tmp_path / "build tree"
    headers = source / "include/Horo/Feature"
    headers.mkdir(parents=True)
    for name in ("Active.h", "Inactive.hh"):
        (headers / name).write_text("#pragma once\n", encoding="utf-8")
    (source / "active-headers.txt").write_text("Horo/Feature/Active.h\n", encoding="utf-8")
    (source / "inactive-headers.txt").write_text("Horo/Feature/Inactive.hh\n", encoding="utf-8")
    (source / "owners.cmake").write_text(
        'horo_configure_target_header_boundary_from_manifest(Active "${CMAKE_CURRENT_LIST_DIR}/active-headers.txt")\n'
        'horo_configure_target_header_boundary_from_manifest(Inactive "${CMAKE_CURRENT_LIST_DIR}/inactive-headers.txt")\n'
        "horo_verify_public_header_inventory()\n",
        encoding="utf-8",
    )
    (source / "CMakeLists.txt").write_text(
        "cmake_minimum_required(VERSION 3.25)\n"
        "project(IsolatedHeaderOwnership NONE)\n"
        "set(CMAKE_INSTALL_LIBDIR lib)\n"
        "set(HORO_ISOLATED_BUILD_MODULE TestProfile)\n"
        f'include("{module.as_posix()}")\n'
        'file(APPEND "${CMAKE_CURRENT_BINARY_DIR}/configure-count.txt" "configured\\n")\n'
        'set(product "${CMAKE_CURRENT_BINARY_DIR}/product.txt")\n'
        'add_custom_command(OUTPUT "${product}" COMMAND "${CMAKE_COMMAND}" -E touch "${product}" VERBATIM)\n'
        'add_library(Active INTERFACE "${product}")\n'
        'set(registry "${CMAKE_CURRENT_SOURCE_DIR}/owners.cmake")\n'
        'horo_add_public_header_inventory_check("${registry}")\n'
        'include("${registry}")\n',
        encoding="utf-8",
    )
    _configure_inventory(source, build, request.param)
    _build_inventory(build, "Active")
    return source, build, request.param


def test_isolated_profile_regenerates_only_for_active_header_membership(isolated_inventory):
    source, build, _ = isolated_inventory
    header_dir = source / "include/Horo/Feature"
    configure_count = build / "configure-count.txt"
    staged = build / "target-includes/Active/public"
    membership = staged.parent / "public-headers.txt"
    original = staged / "Horo/Feature/Active.h"
    product = build / "product.txt"
    active_manifest = source / "active-headers.txt"
    inactive_manifest = source / "inactive-headers.txt"
    original_mtime = original.stat().st_mtime_ns
    membership_mtime = membership.stat().st_mtime_ns
    product_mtime = product.stat().st_mtime_ns

    (header_dir / "Unrelated.inl").write_text("#pragma once\n", encoding="utf-8")
    (header_dir / "Reference.html").write_text("Non-header file.\n", encoding="utf-8")
    inactive_manifest.write_text("Horo/Feature/Inactive.hh\nHoro/Feature/Unrelated.inl\n", encoding="utf-8")
    for _ in range(2):
        subprocess.run(["cmake", "--build", str(build), "--parallel", "1"],
                       check=True, capture_output=True, timeout=30)
        _build_inventory(build, "build.ninja")
    assert configure_count.read_text(encoding="utf-8").splitlines() == ["configured"]
    assert original.stat().st_mtime_ns == original_mtime
    assert membership.stat().st_mtime_ns == membership_mtime
    assert product.stat().st_mtime_ns == product_mtime
    assert not (build / "target-includes/Inactive/public").exists()

    active_header = "Horo/Feature/Additional.tpp"
    additional = header_dir / "Additional.tpp"
    additional.write_text("#pragma once\n", encoding="utf-8")
    active_manifest.write_text(f"Horo/Feature/Active.h\n{active_header}\n", encoding="utf-8")
    _build_inventory(build, "Active")
    assert configure_count.read_text(encoding="utf-8").splitlines() == ["configured"] * 2
    assert (staged / active_header).is_file()
    assert membership.read_text(encoding="utf-8").splitlines() == ["Horo/Feature/Active.h", active_header]
    assert original.stat().st_mtime_ns == original_mtime

    active_manifest.write_text("Horo/Feature/Active.h\n", encoding="utf-8")
    additional.unlink()
    _build_inventory(build, "build.ninja")
    assert configure_count.read_text(encoding="utf-8").splitlines() == ["configured"] * 3
    assert not (staged / active_header).exists()
    assert membership.read_text(encoding="utf-8").splitlines() == ["Horo/Feature/Active.h"]
    assert original.stat().st_mtime_ns == original_mtime


@pytest.mark.parametrize(
    ("header", "register", "present", "diagnostic"),
    [
        ("Horo/NewDirectory/Unowned.hxx", False, True, "Unowned headers"),
        ("Horo/Feature/Inactive.hh", False, False, "does not exist"),
        ("Horo/Feature/Active.h", True, True, "owned by both"),
        ("Horo/Feature/Reference.html", True, True, "supported header extension"),
    ],
    ids=("unowned", "missing", "duplicate", "unsupported"),
)
def test_isolated_profile_rejects_invalid_inventory_until_repaired(
    isolated_inventory, header, register, present, diagnostic
):
    source, build, generator = isolated_inventory
    path = source / "include" / header
    old_contents = path.read_text(encoding="utf-8") if path.is_file() else None
    inactive_manifest = source / "inactive-headers.txt"
    original_manifest = inactive_manifest.read_text(encoding="utf-8")
    if present and old_contents is None:
        path.parent.mkdir(exist_ok=True)
        path.write_text("#pragma once\n", encoding="utf-8")
    if not present:
        path.unlink()
    if register:
        inactive_manifest.write_text(f"{original_manifest}{header}\n", encoding="utf-8")

    product = build / "product.txt"
    product.unlink()
    for result in (
        _build_inventory(build, "Active", check=False),
        _build_inventory(build, "build.ninja", check=False),
        _configure_inventory(source, build.with_name("fresh build"), generator, check=False),
    ):
        output = " ".join((result.stdout + result.stderr).split())
        assert result.returncode != 0, output
        assert header in output
        assert diagnostic in output
    assert not product.exists()
    configure_count = build / "configure-count.txt"
    assert configure_count.read_text(encoding="utf-8").splitlines() == ["configured"]

    if not present:
        path.write_text(old_contents, encoding="utf-8")
    if present and old_contents is None:
        path.unlink()
    if register:
        inactive_manifest.write_text(original_manifest, encoding="utf-8")
    _build_inventory(build, "Active")
    assert product.is_file()
    assert configure_count.read_text(encoding="utf-8").splitlines() == ["configured"]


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
