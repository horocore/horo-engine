"""Verify Navigation bake provenance uses the configured provider targets."""

from pathlib import Path
import shutil
import subprocess


ROOT = Path(__file__).resolve().parents[2]


def test_provider_identity_tracks_owned_inputs_without_unrelated_editor_headers(tmp_path):
    cmake = shutil.which("cmake")
    assert cmake is not None
    source = tmp_path / "source"
    build = tmp_path / "build"
    provider_header = source / "include/Horo/Navigation/Provider.h"
    private_header = source / "src/runtime/provider/Private.h"
    interface_header = source / "src/contracts/Validation.h"
    implementation_template = source / "src/runtime/provider/Implementation.tpp"
    ignored_candidate = source / "src/runtime/provider/README.html"
    editor_header = source / "include/Horo/Editor/Unrelated.h"
    for path in (provider_header, private_header, interface_header, implementation_template,
                 ignored_candidate, editor_header, private_header.with_name("Provider.cpp")):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text("// Original source\n", encoding="utf-8")
    modules = ROOT / "cmake"
    (source / "CMakeLists.txt").write_text(
        f'''cmake_minimum_required(VERSION 3.25)
project(BakeIdentity NONE)
include("{modules.as_posix()}/HoroDependencyDirection.cmake")
include("{modules.as_posix()}/HoroNavigationBakeIdentity.cmake")
add_library(HoroProvider INTERFACE src/runtime/provider/Provider.cpp)
add_library(HoroProviderAlias ALIAS HoroProvider)
set_property(TARGET HoroProvider PROPERTY HORO_PUBLIC_HEADERS Horo/Navigation/Provider.h)
add_library(HoroValidation INTERFACE)
target_include_directories(HoroValidation INTERFACE "$<BUILD_INTERFACE:${{CMAKE_SOURCE_DIR}}/src/contracts>")
target_include_directories(HoroProvider INTERFACE "$<TARGET_PROPERTY:HoroValidation,INTERFACE_INCLUDE_DIRECTORIES>")
add_library(HoroUnrelatedEditor INTERFACE)
set_property(TARGET HoroUnrelatedEditor PROPERTY HORO_PUBLIC_HEADERS Horo/Editor/Unrelated.h)
add_library(HoroBake INTERFACE)
target_link_libraries(HoroBake INTERFACE "$<LINK_ONLY:HoroProviderAlias>")
horo_collect_navigation_bake_inputs(inputs HoroBake)
list(JOIN inputs "\\n" inventory)
file(WRITE "${{CMAKE_BINARY_DIR}}/inputs.txt" "${{inventory}}")
file(WRITE "${{CMAKE_BINARY_DIR}}/toolchain.txt" "fixture")
''',
        encoding="utf-8",
    )
    subprocess.run([cmake, "-S", str(source), "-B", str(build)], check=True, capture_output=True, timeout=30)
    inventory = (build / "inputs.txt").read_text(encoding="utf-8").splitlines()
    assert set(map(Path, inventory)) == {
        provider_header, private_header, interface_header, implementation_template, private_header.with_name("Provider.cpp"),
    }

    header = build / "GeneratedNavigationBakeIdentity.h"

    def fingerprint():
        subprocess.run(
            [cmake, f"-DSOURCE_ROOT={source}", f"-DINPUTS_FILE={build / 'inputs.txt'}",
             f"-DMATERIAL_FILE={build / 'toolchain.txt'}", "-DCONFIGURATION=Debug",
             f"-DOUTPUT_HEADER={header}", "-P", str(modules / "GenerateNavigationBakeIdentity.cmake")],
            check=True, capture_output=True, timeout=30,
        )
        return header.read_text(encoding="utf-8")

    original = fingerprint()
    editor_header.write_text("// Edited Editor header\n", encoding="utf-8")
    assert fingerprint() == original
    private_header.write_text("// Changed provider implementation\n", encoding="utf-8")
    private_update = fingerprint()
    assert private_update != original
    provider_header.write_text("// Changed public provider contract\n", encoding="utf-8")
    assert fingerprint() != private_update
