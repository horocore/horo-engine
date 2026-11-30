"""Check content-based module binding identities without compiling the engine."""

from hashlib import sha256
from pathlib import Path
import re
import shutil
import subprocess

import tempfile
import unittest


PROJECT_ROOT = Path(__file__).resolve().parents[2]


def _run(*command: str) -> None:
    completed = subprocess.run(command, capture_output=True, text=True, timeout=45, check=False)
    assert completed.returncode == 0, completed.stdout + completed.stderr


def _fixture(source: Path, module: Path) -> None:
    names = set(re.findall(r"(?:src|include)/(?:[A-Za-z0-9_.-]+/)*[A-Za-z0-9_.-]+\.(?:cpp|h)", module.read_text()))
    names.update({"src/extensions/script/IdentityFixture.cpp", "include/Horo/Extensions/IdentityFixture.h"})
    for name in names:
        path = source / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text("// Configure-only identity fixture.\n")
    (source / "probe.cpp").write_text("int identity_probe;\n")
    (source / "CMakeLists.txt").write_text(
        "cmake_minimum_required(VERSION 3.25)\n"
        "project(ModuleIdentityRegression LANGUAGES CXX)\n"
        f'include("{module.as_posix()}")\n'
        "add_library(IdentityProbe STATIC EXCLUDE_FROM_ALL probe.cpp)\n"
        f"horo_configure_script_module_identity(IdentityProbe FIXTURE_ARCHIVE_SHA256 {'a' * 64})\n"
        'file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/identity.txt" '
        'CONTENT "$<TARGET_PROPERTY:IdentityProbe,COMPILE_DEFINITIONS>")\n'
    )


@unittest.skipUnless(shutil.which("cmake") and shutil.which("ninja"), "CMake and Ninja are required")
class ScriptModuleIdentityTests(unittest.TestCase):
    def test_content_membership_and_configuration(self) -> None:
        temporary = tempfile.TemporaryDirectory(prefix="horo-module-identity-")
        self.addCleanup(temporary.cleanup)
        tmp_path = Path(temporary.name)
        source, build = tmp_path / "source", tmp_path / "build"
        source.mkdir()
        _fixture(source, PROJECT_ROOT / "cmake/HoroScriptModuleIdentity.cmake")
        _run("cmake", "-S", str(source), "-B", str(build), "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Debug")
        # Compiler identification may emit objects during configure; target builds must not.
        configured_objects = {path.relative_to(build) for pattern in ("*.o", "*.obj") for path in build.rglob(pattern)}
        for path in configured_objects:
            assert (path == Path("CMakeFiles/ShowIncludes/main.obj") or
                    (len(path.parts) == 4 and path.parts[0] == "CMakeFiles" and
                     path.parts[-2:] == ("CompilerIdCXX", "CMakeCXXCompilerId.obj"))), path
        generated = build / "generated/script-module-identity"
        binding = generated / "ScriptModuleBindingIdentity.h"
        profile = build / "identity.txt"
        _run("cmake", "--build", str(build), "--parallel", "1")
        assert not binding.exists()
        build_rule = ("cmake", "--build", str(build), "--target", "HoroScriptModuleBindingIdentity")
        _run(*build_rule)
        initial = binding.read_text()
        initial_profile = profile.read_text()
        inputs = (generated / "binding-inputs.txt").read_text().splitlines()
        expected = "horo.module-binding-source.v1\n" + "".join(
            f"{name}:{sha256((source / name).read_bytes()).hexdigest()}\n" for name in inputs
        )
        assert sha256(expected.encode()).hexdigest() in initial

        changed = source / "src/extensions/host/ModuleScriptNativePort.cpp"
        ninja_file = build / "build.ninja"
        before_edit = ninja_file.stat().st_mtime_ns
        changed.write_text(changed.read_text() + "// Tracked binding changed.\n")
        _run("cmake", "--build", str(build), "--parallel", "1")
        assert binding.read_text() == initial
        _run(*build_rule)
        edited = binding.read_text()
        assert edited != initial
        assert ninja_file.stat().st_mtime_ns == before_edit
        assert profile.read_text() == initial_profile

        added_input = source / "src/extensions/script/NewBindingFixture.cpp"
        added_input.write_text("int new_binding;\n")
        _run(*build_rule)
        added = binding.read_text()
        assert added != edited

        added_input.unlink()
        _run(*build_rule)
        assert binding.read_text() == edited
        (source / "unrelated.txt").write_text("Unrelated metadata.\n")
        _run(*build_rule)
        assert binding.read_text() == edited
        _run("cmake", "-S", str(source), "-B", str(build), "-DCMAKE_BUILD_TYPE=Release")
        assert binding.read_text() == edited
        assert profile.read_text() != initial_profile
        assert ":Release" in profile.read_text()
        assert {path.relative_to(build) for pattern in ("*.o", "*.obj") for path in build.rglob(pattern)} == configured_objects
        assert not (build / "IdentityProbe.lib").exists()
        assert not (build / "libIdentityProbe.a").exists()


if __name__ == "__main__":
    unittest.main()
