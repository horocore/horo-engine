"""Qualify FetchContent build isolation without fetching vendor sources."""

from pathlib import Path
import re
import shutil
# This compiler-free contract executes only the installed CMake tool.
import subprocess  # nosec B404
import time

import pytest


ROOT = Path(__file__).resolve().parents[2]
DECLARATION = re.compile(r"(?ms)^[ \t]*FetchContent_Declare\(\s*(\w+).*?^(?![ \t]*#)[^\n]*\)[ \t]*$")


def test_every_engine_dependency_uses_a_build_owned_binary_directory():
    for module in (ROOT / "cmake").glob("*.cmake"):
        source = module.read_text(encoding="utf-8")
        declarations = list(DECLARATION.finditer(source))
        assert len(declarations) == source.count("FetchContent_Declare("), module.name
        for declaration in declarations:
            name = declaration[1]
            assert re.search(r'BINARY_DIR "\$\{CMAKE_BINARY_DIR\}/[^"]+"', declaration[0]), name


@pytest.mark.parametrize(("module", "name", "source_subdir"), (
    ("HoroPhysicsDependency.cmake", "horo_jolt", "Build"),
    ("Dependencies.cmake", "CURL", "."),
    ("Dependencies.cmake", "SDL3", "."),
    ("HoroHarfBuzzDependency.cmake", "harfbuzz", "."),
))
def test_shared_sources_keep_each_profile_artifacts_separate(tmp_path, module, name, source_subdir):
    cmake = shutil.which("cmake")
    assert cmake is not None
    dependency = (ROOT / "cmake" / module).read_text(encoding="utf-8")
    declaration = next(match[0] for match in DECLARATION.finditer(dependency) if match[1] == name)

    # Exercise the production declaration with a local, compiler-free stand-in.
    # A configuration marker models the archive overwritten by the second preset.
    upstream = tmp_path / "upstream"
    (upstream / source_subdir).mkdir(parents=True)
    (upstream / source_subdir / "CMakeLists.txt").write_text(
        'file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/archive-config.txt" "${CMAKE_BUILD_TYPE}")\n'
    )
    source = tmp_path / "source"
    source.mkdir()
    (source / "CMakeLists.txt").write_text(
        "cmake_minimum_required(VERSION 3.25)\n"
        "project(DependencyBuildIsolation LANGUAGES NONE)\n"
        "include(FetchContent)\n"
        + declaration
        + f"\nFetchContent_MakeAvailable({name})\n"
        + 'file(WRITE "${CMAKE_BINARY_DIR}/dependency-build.txt" "${' + name.lower() + '_BINARY_DIR}")\n'
    )
    builds = {}
    for configuration in ("Debug", "Release"):
        build = tmp_path / configuration
        # shutil.which verified the installed executable; argv uses fixed settings
        # and test-owned paths with shell=False and a bounded timeout.
        # nosemgrep: python.lang.security.audit.dangerous-subprocess-use-audit.dangerous-subprocess-use-audit
        subprocess.run(  # nosec B603
            [cmake, "-S", str(source), "-B", str(build),
             f"-DCMAKE_BUILD_TYPE={configuration}",
             f"-DFETCHCONTENT_BASE_DIR={tmp_path / 'shared-fetchcontent'}",
             f"-DFETCHCONTENT_SOURCE_DIR_{name.upper()}={upstream}"],
            check=True, capture_output=True, text=True, timeout=30, shell=False,
        )
        builds[configuration] = Path((build / "dependency-build.txt").read_text())

    assert builds["Debug"] != builds["Release"]
    for configuration, build in builds.items():
        assert (build / "archive-config.txt").read_text() == configuration


def test_fetchcontent_cache_lock_is_per_directory_and_released_on_exit(tmp_path):
    cmake = shutil.which("cmake")
    assert cmake is not None
    holder = tmp_path / "holder.cmake"
    holder.write_text(
        f'include("{(ROOT / "cmake/HoroFetchContentCache.cmake").as_posix()}")\n'
        "horo_lock_fetchcontent_cache()\n"
        'file(WRITE "${marker}" "")\n'
        "foreach(attempt RANGE 100)\n"
        '    if(EXISTS "${release}")\n'
        "        return()\n"
        "    endif()\n"
        '    execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 0.1)\n'
        "endforeach()\n"
        'message(FATAL_ERROR "Timed out waiting for the test release marker")\n',
        encoding="utf-8",
    )
    probe = tmp_path / "probe.cmake"
    probe.write_text(
        'file(LOCK "${cache}/.horo-configure.lock" TIMEOUT 0 RESULT_VARIABLE result)\n'
        'if(NOT result STREQUAL expected)\n'
        '    message(FATAL_ERROR "Expected lock result ${expected}, got ${result}")\n'
        "endif()\n",
        encoding="utf-8",
    )
    shared = tmp_path / "shared cache"
    private = tmp_path / "private cache"
    private.mkdir()
    marker = tmp_path / "ready"
    release = tmp_path / "release"

    def check_lock(cache, expected):
        subprocess.run(  # nosec B603
            [cmake, f"-Dcache={cache}", f"-Dexpected={expected}", "-P", str(probe)],
            check=True, capture_output=True, timeout=5, shell=False,
        )

    with subprocess.Popen(  # nosec B603
        [cmake, f"-DFETCHCONTENT_BASE_DIR={private / '..' / shared.name}",
         f"-Dmarker={marker}", f"-Drelease={release}", "-P", str(holder)],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, shell=False,
    ) as process:
        try:
            deadline = time.monotonic() + 5
            while not marker.exists() and process.poll() is None and time.monotonic() < deadline:
                time.sleep(0.01)
            assert marker.exists(), "CMake did not acquire the cache lock"
            check_lock(shared, "Timeout reached")
            check_lock(private, "0")
        finally:
            release.touch()
        output, _ = process.communicate(timeout=5)
        assert process.returncode == 0, output
    check_lock(shared, "0")
