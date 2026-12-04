"""Verify the MSVC link policy through CMake's generated Ninja edges."""

import os
from pathlib import Path
import re
import shutil
import subprocess

import pytest


MODULE = Path(__file__).resolve().parents[2] / "cmake/HoroNinjaLinkPool.cmake"
POOL = "horo_msvc_link"
MANAGED = ("AppTool", "CoreShared", "CoreModule", "TestTool", "ExampleTool")


@pytest.fixture
def pool_project(tmp_path):
    if not shutil.which("cmake") or not shutil.which("ninja"):
        pytest.skip("CMake and Ninja are required")

    source = tmp_path / "source tree"
    source.mkdir()
    (source / "sample.c").write_text("int main(void) { return 0; }\n", encoding="utf-8")
    # These fixtures inspect build rules without invoking the compiler.
    (source / "CMakeLists.txt").write_text(
        "cmake_minimum_required(VERSION 3.25)\n"
        'set(CMAKE_C_COMPILER "${CMAKE_COMMAND}")\n'
        "set(CMAKE_C_COMPILER_ID GNU)\n"
        "set(CMAKE_C_COMPILER_ID_RUN TRUE)\n"
        "set(CMAKE_C_COMPILER_WORKS TRUE)\n"
        "set(CMAKE_C_COMPILER_FORCED TRUE)\n"
        "project(NinjaLinkPool LANGUAGES C)\n"
        'set(FIXTURE_MSVC ON CACHE BOOL "Fixture MSVC policy input")\n'
        'set(FIXTURE_WIN32 ON CACHE BOOL "Fixture Windows policy input")\n'
        'set(MSVC "${FIXTURE_MSVC}")\n'
        'set(WIN32 "${FIXTURE_WIN32}")\n'
        'set(CMAKE_JOB_POOLS "target_lane=3;existing_lane=6" CACHE STRING "Fixture pools")\n'
        "if(DEFINED FIXTURE_JOB_POOLS)\n"
        '    set_property(GLOBAL PROPERTY JOB_POOLS "${FIXTURE_JOB_POOLS}")\n'
        "endif()\n"
        f'include("{MODULE.as_posix()}")\n'
        "add_executable(RootTool sample.c)\n"
        "add_subdirectory(src)\n"
        "add_subdirectory(apps)\n"
        "add_subdirectory(tests)\n"
        "add_subdirectory(examples)\n"
        "add_subdirectory(src-vendor)\n"
        'file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/object-link-pool.txt"\n'
        '    CONTENT "$<TARGET_PROPERTY:CoreObject,JOB_POOL_LINK>\n")\n',
        encoding="utf-8",
    )
    declarations = {
        "src": (
            "add_library(CoreShared SHARED ../sample.c)\n"
            "add_library(CoreStatic STATIC ../sample.c)\n"
            "add_library(CoreObject OBJECT ../sample.c)\n"
            "add_subdirectory(nested)\n"
        ),
        "src/nested": "add_library(CoreModule MODULE ../../sample.c)\n",
        "apps": (
            "add_executable(AppTool ../sample.c)\n"
            "add_executable(OverrideTool ../sample.c)\n"
            "set_property(TARGET OverrideTool PROPERTY JOB_POOL_LINK target_lane)\n"
            "add_executable(UncappedTool ../sample.c)\n"
            'set_property(TARGET UncappedTool PROPERTY JOB_POOL_LINK "")\n'
            'add_subdirectory("${CMAKE_SOURCE_DIR}/vendor-source" "${CMAKE_CURRENT_BINARY_DIR}/vendor-build")\n'
        ),
        "tests": "add_executable(TestTool ../sample.c)\n",
        "examples": "add_executable(ExampleTool ../sample.c)\n",
        "src-vendor": "add_executable(VendorTool ../sample.c)\n",
        "vendor-source": "add_executable(ExternalTool ../sample.c)\n",
    }
    for subdirectory, body in declarations.items():
        directory = source / subdirectory
        directory.mkdir()
        (directory / "CMakeLists.txt").write_text(body, encoding="utf-8")
    return source, tmp_path / "build tree"


def _configure(project, *options, generator="Ninja", check=True):
    source, build = project
    result = subprocess.run(
        ["cmake", "-S", str(source), "-B", str(build), "-G", generator, *options],
        capture_output=True,
        text=True,
        timeout=30,
        check=False,
    )
    if check:
        assert result.returncode == 0, result.stdout + result.stderr
    return result


def _pool_depths(build):
    rules = (build / "CMakeFiles/rules.ninja").read_text(encoding="utf-8")
    return {name: int(depth) for name, depth in re.findall(r"^pool (\S+)\n  depth = (\d+)$", rules, re.M)}


def _link_pools(build, configuration=None):
    manifest = f"CMakeFiles/impl-{configuration}.ninja" if configuration else "build.ninja"
    selection = ["-f", f"build-{configuration}.ninja"] if configuration else []
    loaded = subprocess.run(
        ["ninja", "-C", str(build), *selection, "-t", "targets"],
        capture_output=True,
        text=True,
        timeout=30,
        check=False,
    )
    assert loaded.returncode == 0, loaded.stdout + loaded.stderr
    rules = (build / manifest).read_text(encoding="utf-8")
    links = re.findall(r"^build .*: C_\w+_LINKER__(\w+?)_[^ \n]*(?: [^\n]*)?\n((?:  [^\n]*\n)*)", rules, re.M)
    pools = {}
    for target, attributes in links:
        pool = re.search(r"^  pool = (\S+)$", attributes, re.M)
        pools[target] = pool[1] if pool else None
    return pools


@pytest.mark.parametrize(
    ("generator", "configurations"),
    (("Ninja", (None,)), ("Ninja Multi-Config", ("Debug", "Release"))),
)
def test_default_link_pool_is_limited_to_first_party_link_edges(pool_project, generator, configurations):
    _configure(pool_project, generator=generator)
    _, build = pool_project
    cache = (build / "CMakeCache.txt").read_text(encoding="utf-8")
    assert "HORO_NINJA_LINK_JOBS:STRING=1\n" in cache
    assert _pool_depths(build) == {"target_lane": 3, "existing_lane": 6, POOL: 1}
    for configuration in configurations:
        assert _link_pools(build, configuration) == {
            **dict.fromkeys(MANAGED, POOL),
            **dict.fromkeys(("RootTool", "VendorTool", "ExternalTool", "CoreStatic", "UncappedTool")),
            "OverrideTool": "target_lane",
        }
    assert not (build / "object-link-pool.txt").read_text(encoding="utf-8").strip()


@pytest.mark.parametrize(("jobs", "depth", "expected_pool"), ((0, None, None), (5, 5, POOL)))
def test_link_pool_accepts_configured_depth_and_opt_out(pool_project, jobs, depth, expected_pool):
    _configure(pool_project, f"-DHORO_NINJA_LINK_JOBS={jobs}")
    _, build = pool_project
    assert _pool_depths(build).get(POOL) == depth
    assert _link_pools(build)["AppTool"] == expected_pool


@pytest.mark.parametrize("configured_pool", ("global_lane", ""))
def test_explicit_global_and_target_link_pools_take_precedence(pool_project, configured_pool):
    _configure(
        pool_project,
        f"-DCMAKE_JOB_POOL_LINK={configured_pool}",
        "-DCMAKE_JOB_POOLS=global_lane=4;target_lane=3",
    )
    _, build = pool_project
    pools = _link_pools(build)
    assert _pool_depths(build) == {"global_lane": 4, "target_lane": 3}
    assert {target: pools[target] for target in MANAGED} == dict.fromkeys(MANAGED, configured_pool or None)
    assert pools["OverrideTool"] == "target_lane"
    assert pools["UncappedTool"] is None


def test_job_pools_property_takes_precedence_over_cache_variable(pool_project):
    _configure(pool_project, "-DFIXTURE_JOB_POOLS=target_lane=7;property_lane=4")
    _, build = pool_project
    assert _pool_depths(build) == {"target_lane": 7, "property_lane": 4, POOL: 1}
    assert _link_pools(build)["OverrideTool"] == "target_lane"


@pytest.mark.parametrize("setting", ("CMAKE_JOB_POOLS", "FIXTURE_JOB_POOLS"))
def test_predeclared_horo_pool_is_reused(pool_project, setting):
    _configure(pool_project, f"-D{setting}={POOL}=4;target_lane=7")
    _, build = pool_project
    assert _pool_depths(build) == {POOL: 4, "target_lane": 7}
    assert _link_pools(build)["AppTool"] == POOL


@pytest.mark.parametrize("jobs", ("", "-1", "2.5", "2;3", "two"))
def test_malformed_job_limit_fails_configuration(pool_project, jobs):
    result = _configure(pool_project, f"-DHORO_NINJA_LINK_JOBS={jobs}", check=False)
    assert result.returncode != 0
    assert "HORO_NINJA_LINK_JOBS" in result.stderr


@pytest.mark.parametrize("gate", ("MSVC", "WIN32"))
def test_ninja_ignores_limit_outside_windows_msvc(pool_project, gate):
    _configure(pool_project, f"-DFIXTURE_{gate}=OFF", "-DHORO_NINJA_LINK_JOBS=invalid")
    _, build = pool_project
    assert POOL not in _pool_depths(build)
    assert _link_pools(build)["AppTool"] is None


def test_makefile_generator_ignores_link_limit(pool_project):
    make, generator = ("mingw32-make", "MinGW Makefiles") if os.name == "nt" else ("make", "Unix Makefiles")
    if not shutil.which(make):
        pytest.skip(f"{make} is required")
    _configure(pool_project, "-DHORO_NINJA_LINK_JOBS=invalid", generator=generator)
