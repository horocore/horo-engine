"""Compare the complete RGBA8 framebuffer with analytical VFX image baselines."""

import os
import struct
import time
from pathlib import Path

import pytest
from vfx_raster_cases import (
    ATLAS,
    QUAD,
    SIZE,
    WHITE,
    assert_frame,
    cases,
    instance_block,
    uses_atlas,
)

gl = pytest.importorskip("moderngl")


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
    instances = instance_block(root, index, grid)
    ctx.buffer(instances).bind_to_uniform_block(0)
    ctx.buffer(struct.pack("8f", 1, 1, 1, 1, 0.75, 0, 0, 0)).bind_to_uniform_block(1)
    vertex = "atlas.glsl" if uses_atlas(index) else "mesh.glsl"
    fragment = "mask.glsl" if masked else "color.glsl"
    program = ctx.program(
        vertex_shader=(root / vertex).read_text(),
        fragment_shader=(root / fragment).read_text(),
    )
    vertices = ctx.buffer(struct.pack("20f", *QUAD))
    array = ctx.vertex_array(program, [(vertices, "3f 2f", "input_position", "input_uv")])
    texture = ctx.texture((2, 2), 4, ATLAS if uses_atlas(index) else WHITE)
    texture.filter = (gl.NEAREST, gl.NEAREST)
    side = 128 if grid else SIZE
    target = ctx.simple_framebuffer((side, side), components=4)
    target.use()
    return array, target, texture


@cases
def test_raster(raster, index, masked, width, height, rgba):
    array, target, texture = prepare(raster, index, masked)
    texture.use()
    target.clear(0, 0, 0, 0)
    array.render(gl.TRIANGLE_STRIP)
    pixels = target.read(components=4)
    assert_frame(pixels, width, height, rgba)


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
