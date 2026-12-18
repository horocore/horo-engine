"""Shared GPU inputs and complete RGBA8 expectations for the two offscreen paths."""

import struct

import pytest

SIZE = 32
QUAD = (-0.5, -0.5, 0, 0, 0, 0.5, -0.5, 0, 1, 0, -0.5, 0.5, 0, 0, 1, 0.5, 0.5, 0, 1, 1)
WHITE = bytes([255] * 16)
ATLAS = bytes.fromhex("ff0000ff 00ff00ff 0000ffff ffffffff")


def uses_atlas(index):
    return index in (1, 3, 4, 5, 6, 7, 8)


cases = pytest.mark.parametrize(
    "index,masked,width,height,rgba",
    [
        pytest.param(0, False, 16, 16, (128, 64, 32, 255), id="mesh-color"),
        pytest.param(1, False, 16, 16, (0, 0, 32, 128), id="billboard-flipbook-depth"),
        pytest.param(1, True, 0, 0, (0, 0, 0, 0), id="alpha-cutoff"),
        pytest.param(3, False, 16, 16, (0, 0, 32, 255), id="compact-billboard-preserves-alpha"),
        pytest.param(4, False, 16, 16, (128, 0, 0, 255), id="first-cell-full-depth"),
        pytest.param(5, True, 16, 16, (0, 64, 0, 191), id="second-cell-exact-cutoff"),
        pytest.param(6, False, 16, 16, (128, 64, 32, 255), id="final-cell-at-end-of-life"),
        pytest.param(7, False, 16, 16, (0, 0, 32, 128), id="reverse-depth-third-cell"),
        pytest.param(8, False, 16, 16, (128, 0, 0, 0), id="coincident-depth-zero-opacity"),
        pytest.param(2, False, 24, 4, (128, 64, 32, 255), id="horizontal-ribbon"),
    ],
)


def assert_frame(pixels, width, height, rgba):
    assert len(pixels) == SIZE * SIZE * 4
    left, bottom = (SIZE - width) // 2, (SIZE - height) // 2
    for y in range(SIZE):
        for x in range(SIZE):
            inside = left <= x < left + width and bottom <= y < bottom + height
            expected = rgba if inside else (0, 0, 0, 0)
            actual = struct.unpack_from("4B", pixels, 4 * (y * SIZE + x))
            assert actual == pytest.approx(expected, abs=1), (x, y, actual, expected)


def instance_block(root, index, grid=False):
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
    return instances
