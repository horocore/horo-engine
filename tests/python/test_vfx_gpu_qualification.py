"""Verify the GPU evidence targets without requiring a graphics device."""
from __future__ import annotations

import hashlib
from pathlib import Path
import shutil
import subprocess
import sys
import zipfile

import pytest

MODULE = Path(__file__).resolve().parents[1] / "cmake" / "HoroVfxGpuQualification.cmake"


@pytest.mark.parametrize("backend", ["Vulkan", "Metal"])
def test_failed_gpu_run_preserves_both_logs(tmp_path: Path, backend: str) -> None:
    cmake = shutil.which("cmake")
    if not cmake:
        pytest.skip("CMake unavailable")
    # An interpreter cannot run the Catch filters. Both invocations must fail and produce diagnostics.
    smoke = Path(sys.executable).resolve()
    build = tmp_path / "build with spaces"
    (tmp_path / "CMakeLists.txt").write_text(
        'cmake_minimum_required(VERSION 3.25)\n'
        'project(ReportTest NONE)\n'
        f'include("{MODULE.as_posix()}")\n'
        'add_executable(InvalidSmoke IMPORTED)\n'
        f'set_property(TARGET InvalidSmoke PROPERTY IMPORTED_LOCATION "{smoke.as_posix()}")\n'
        f'horo_add_vfx_gpu_qualification({backend} InvalidSmoke)\n',
        encoding="utf-8",
    )
    subprocess.run([cmake, "-S", str(tmp_path), "-B", str(build), "-DCMAKE_BUILD_TYPE=Release"], check=True)
    target = f"Horo{backend}VfxGpuQualification"
    result = subprocess.run([cmake, "--build", str(build), "--config", "Release", "--target", target], check=False)
    assert result.returncode != 0
    archive, = build.glob("vfx-gpu-*.zip")
    with zipfile.ZipFile(archive) as report:
        host = report.read(f"{archive.stem}/host.txt").decode()
        assert f"backend={backend}" in host
        assert "configuration=Release" in host
        assert f"executableSHA256={hashlib.sha256(smoke.read_bytes()).hexdigest()}" in host
        for case in ("parity", "budget"):
            assert report.read(f"{archive.stem}/{case}.log").strip()
