"""Compare the complete RGBA8 framebuffer with analytical VFX image baselines."""

import os
import struct
import time
from pathlib import Path

import pytest

gl = pytest.importorskip("moderngl")
SIZE = 32
QUAD = (-0.5, -0.5, 0, 0, 0, 0.5, -0.5, 0, 1, 0, -0.5, 0.5, 0, 0, 1, 0.5, 0.5, 0, 1, 1)
WHITE = bytes([255] * 16)
ATLAS = bytes.fromhex("ff0000ff 00ff00ff 0000ffff ffffffff")


@pytest.fixture
def raster():
    directory = os.environ.get("HORO_RASTER_DIR")
    if not directory:
        pytest.skip("Run via RunVfxRasterProbes.cmake")
    ctx = gl.create_standalone_context(require=450, backend="egl")
    try:
        print(ctx.info["GL_RENDERER"])
        yield ctx, Path(directory)
    finally:
        ctx.release()


def prepare(raster, index, masked, grid=False):
    ctx, root = raster
    row = (root / "inputs.txt").read_text().splitlines()[index]
    values = tuple(map(float, row.split()))
    assert len(values) == 20
    instances = bytearray(10240)
    for slot in range(128 if grid else 1):
        matrix = list(values[:16])
        if grid:
            for field in (0, 1, 4, 5):
                matrix[field] /= 16
            matrix[12] = (slot % 16 + 0.5) / 8 - 1
            matrix[13] = (slot // 16 + 0.5) / 4 - 1
        struct.pack_into("16f", instances, 64 * slot, *matrix)
        struct.pack_into("4f", instances, 8192 + 16 * slot, *values[16:])
    ctx.buffer(instances).bind_to_uniform_block(0)
    ctx.buffer(struct.pack("8f", 1, 1, 1, 1, 0.75, 0, 0, 0)).bind_to_uniform_block(1)
    vertex = "atlas.glsl" if index == 1 else "mesh.glsl"
    fragment = "mask.glsl" if masked else "color.glsl"
    program = ctx.program(vertex_shader=(root / vertex).read_text(), fragment_shader=(root / fragment).read_text())
    vertices = ctx.buffer(struct.pack("20f", *QUAD))
    array = ctx.vertex_array(program, [(vertices, "3f 2f", "input_position", "input_uv")])
    texture = ctx.texture((2, 2), 4, ATLAS if index == 1 else WHITE)
    texture.filter = (gl.NEAREST, gl.NEAREST)
    side = 128 if grid else SIZE
    target = ctx.simple_framebuffer((side, side), components=4)
    target.use()
    return array, target, texture


@pytest.mark.parametrize(
    "index,masked,width,height,rgba",
    [
        pytest.param(0, False, 16, 16, (128, 64, 32, 255), id="mesh-color"),
        pytest.param(1, False, 16, 16, (0, 0, 32, 128), id="billboard-flipbook-depth"),
        pytest.param(1, True, 0, 0, (0, 0, 0, 0), id="alpha-cutoff"),
        pytest.param(2, False, 24, 4, (128, 64, 32, 255), id="horizontal-ribbon"),
    ],
)
def test_raster(raster, index, masked, width, height, rgba):
    array, target, texture = prepare(raster, index, masked)
    texture.use()
    target.clear(0, 0, 0, 0)
    array.render(gl.TRIANGLE_STRIP)
    pixels = target.read(components=4)
    assert len(pixels) == SIZE * SIZE * 4
    left, bottom = (SIZE - width) // 2, (SIZE - height) // 2
    for y in range(SIZE):
        for x in range(SIZE):
            inside = left <= x < left + width and bottom <= y < bottom + height
            expected = rgba if inside else (0, 0, 0, 0)
            actual = struct.unpack_from("4B", pixels, 4 * (y * SIZE + x))
            assert actual == pytest.approx(expected, abs=1), (x, y, actual, expected)


@pytest.mark.parametrize("index,mode", [(0, "mesh"), (1, "flipbook_depth"), (2, "ribbon")])
def test_draw_time(raster, index, mode):
    # A blocking finish bounds each sample independently. Never gate on shared-host timing.
    ctx, _ = raster
    array, target, texture = prepare(raster, index, False, grid=True)
    texture.use()
    for count in (128, 1024, 8192):
        durations = []
        for frame in range(70):
            start = time.perf_counter_ns()
            target.clear(0, 0, 0, 0)
            for _batch in range(count // 128):
                array.render(gl.TRIANGLE_STRIP, instances=128)
            ctx.finish()
            if frame >= 10:
                durations.append((time.perf_counter_ns() - start) / 1000)
        durations.sort()
        assert any(target.read(components=4))
        print(f"{mode},{count},{durations[29]:.2f},{durations[56]:.2f}")
