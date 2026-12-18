"""Optional Vulkan probe for the production billboard vertex function.

Run via RunVfxShaderProbes.cmake with pytest and the Python vulkan package.
A compute wrapper captures vertex colors without a swapchain or rasterizer.
"""

import os
import struct
from contextlib import ExitStack
from pathlib import Path

import pytest
from vfx_vk_support import (
    BUFFER_BYTES,
    STORAGE,
    UNIFORM,
    create_buffers,
    make_device,
    timestamp_interval,
    vk,
)


def read_probe(name):
    directory = os.environ.get("HORO_VFX_PROBE_DIR")
    if not directory:
        pytest.skip("Compile the vertex probes with RunVfxShaderProbes.cmake")
    return (Path(directory) / (name + ".spv")).read_bytes()


def create_pipeline(cleanup, device, bindings, code, entry="Check"):
    layout = vk.vkCreateDescriptorSetLayout(device, vk.VkDescriptorSetLayoutCreateInfo(pBindings=bindings), None)
    cleanup.callback(vk.vkDestroyDescriptorSetLayout, device, layout, None)
    pl = vk.vkCreatePipelineLayout(device, vk.VkPipelineLayoutCreateInfo(pSetLayouts=[layout]), None)
    cleanup.callback(vk.vkDestroyPipelineLayout, device, pl, None)
    module = vk.vkCreateShaderModule(device, vk.VkShaderModuleCreateInfo(codeSize=len(code), pCode=code), None)
    cleanup.callback(vk.vkDestroyShaderModule, device, module, None)
    stage = vk.VkPipelineShaderStageCreateInfo(stage=vk.VK_SHADER_STAGE_COMPUTE_BIT, module=module, pName=entry)
    pipeline = vk.vkCreateComputePipelines(
        device, 0, 1, [vk.VkComputePipelineCreateInfo(stage=stage, layout=pl)], None
    )[0]
    cleanup.callback(vk.vkDestroyPipeline, device, pipeline, None)
    return layout, pl, pipeline


def bind_buffers(cleanup, device, layout, buffers, kinds, storage_bytes=BUFFER_BYTES):
    pool = vk.vkCreateDescriptorPool(
        device,
        vk.VkDescriptorPoolCreateInfo(
            maxSets=1,
            pPoolSizes=[
                vk.VkDescriptorPoolSize(type=STORAGE, descriptorCount=kinds.count(STORAGE)),
                vk.VkDescriptorPoolSize(type=UNIFORM, descriptorCount=kinds.count(UNIFORM)),
            ],
        ),
        None,
    )
    cleanup.callback(vk.vkDestroyDescriptorPool, device, pool, None)
    ds = vk.vkAllocateDescriptorSets(
        device,
        vk.VkDescriptorSetAllocateInfo(descriptorPool=pool, pSetLayouts=[layout]),
    )[0]
    for index, buffer in enumerate(buffers):
        info = vk.VkDescriptorBufferInfo(
            buffer=buffer,
            offset=0,
            range=storage_bytes if kinds[index] == STORAGE else BUFFER_BYTES,
        )
        write = vk.VkWriteDescriptorSet(dstSet=ds, dstBinding=index, descriptorType=kinds[index], pBufferInfo=[info])
        vk.vkUpdateDescriptorSets(device, 1, [write], 0, None)
    return ds


def record_dispatch(cleanup, device, family, pl, pipeline, ds, timestamps=None, gather=None):
    cp = vk.vkCreateCommandPool(device, vk.VkCommandPoolCreateInfo(queueFamilyIndex=family), None)
    cleanup.callback(vk.vkDestroyCommandPool, device, cp, None)
    cb = vk.vkAllocateCommandBuffers(device, vk.VkCommandBufferAllocateInfo(commandPool=cp, commandBufferCount=1))[0]
    vk.vkBeginCommandBuffer(cb, vk.VkCommandBufferBeginInfo())
    vk.vkCmdBindPipeline(cb, vk.VK_PIPELINE_BIND_POINT_COMPUTE, pipeline)
    vk.vkCmdBindDescriptorSets(cb, vk.VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, [ds], 0, None)
    if timestamps is not None:
        vk.vkCmdResetQueryPool(cb, timestamps, 0, 2)
        vk.vkCmdWriteTimestamp(cb, vk.VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, timestamps, 0)
    vk.vkCmdDispatch(cb, 1, 1, 1)
    if timestamps is not None:
        vk.vkCmdWriteTimestamp(cb, vk.VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, timestamps, 1)
    if gather is not None:
        record_gather(cb, *gather)
    vk.vkEndCommandBuffer(cb)
    return cb


def record_gather(cb, layout, pipeline, descriptors):
    stage = vk.VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT
    barrier = vk.VkMemoryBarrier(srcAccessMask=vk.VK_ACCESS_SHADER_WRITE_BIT, dstAccessMask=vk.VK_ACCESS_SHADER_READ_BIT)
    vk.vkCmdPipelineBarrier(cb, stage, stage, 0, 1, [barrier], 0, None, 0, None)
    vk.vkCmdBindPipeline(cb, vk.VK_PIPELINE_BIND_POINT_COMPUTE, pipeline)
    vk.vkCmdBindDescriptorSets(cb, vk.VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, [descriptors], 0, None)
    vk.vkCmdDispatch(cb, SORT_CAPACITY // 128, 1, 1)


def run_probe(code, kinds, verify, *, entry="Check", storage_bytes=BUFFER_BYTES, timed=False, gather=False):
    with ExitStack() as cleanup:
        gpu, device, family = make_device(cleanup)
        queue = vk.vkGetDeviceQueue(device, family, 0)
        bindings, buffers, memory = create_buffers(cleanup, gpu, device, kinds, storage_bytes=storage_bytes)
        layout, pl, pipeline = create_pipeline(cleanup, device, bindings, code, entry)
        ds = bind_buffers(cleanup, device, layout, buffers, kinds, storage_bytes)
        pool, elapsed = timestamp_interval(cleanup, gpu, device, family) if timed else (None, None)
        consumer = None
        if gather:
            layout, draw_layout, draw = create_pipeline(cleanup, device, bindings, read_probe("vfx_gpu_ordered_draw"))
            consumer = draw_layout, draw, bind_buffers(cleanup, device, layout, buffers, kinds, storage_bytes)
        cb = record_dispatch(cleanup, device, family, pl, pipeline, ds, pool, consumer)
        verify(queue, cb, memory, elapsed)


def test_view_local_sort():
    code = read_probe("vfx_gpu_draw")
    run_probe(code, (STORAGE, UNIFORM, STORAGE), compare_orders)


def test_flipbook_and_color():
    code = read_probe("vfx_instanced")
    run_probe(code, (UNIFORM, UNIFORM, STORAGE), compare_atlas)


def compare_atlas(queue, cb, memory, _elapsed):
    struct.pack_into("4f", memory[1], 0, 1, 0.5, 0.25, 0.5)
    for i in range(8):
        struct.pack_into(
            "16f",
            memory[0],
            64 * i,
            2,
            0,
            0,
            0,
            0,
            4,
            0,
            0,
            0.25,
            0.5,
            (i % 4) / 4,
            (i // 4) / 2,
            3,
            4,
            5,
            1,
        )
        struct.pack_into("4f", memory[0], 8192 + 16 * i, 0.5, 1, 1, i / 8)
    vk.vkQueueSubmit(queue, 1, [vk.VkSubmitInfo(pCommandBuffers=[cb])], 0)
    vk.vkQueueWaitIdle(queue)
    for i in range(8):
        values = struct.unpack_from("12f", memory[2], 48 * i)
        assert values[:2] == ((i % 4 + 0.5) / 4, (i // 4 + 0.5) / 2)
        assert values[4:8] == (4, 6, 5, 1)
        assert values[8:] == (0.5, 0.5, 0.25, i / 16)


def compare_orders(queue, cb, memory, _elapsed):
    # Slot 3 is retired. Duplicate depths must retain the seed identity order.
    for mapped in memory:
        mapped[:] = bytes(BUFFER_BYTES)
    depths = [3, 9, -3, 3, 7, 5, 8, 2, 2, 9, 6, 5, 5, 4, 0, 3]
    for i, z in enumerate(depths):
        struct.pack_into("f", memory[0], 4 * (2 * 16 + i), z)
        struct.pack_into("I", memory[0], 4 * (12 * 16 + i), (i + 1) << 24)
        struct.pack_into("I", memory[0], 4 * (16 * 16 + i), int(i != 3))
    for count in range(1, 17):
        for sign in [-1, 1, 0]:
            struct.pack_into(
                "12f4I",
                memory[1],
                64,
                sign or 1,
                0,
                0,
                32,
                0,
                1,
                0,
                32,
                0,
                0,
                0,
                int(sign != 0),
                count,
                16,
                17,
                1,
            )
            vk.vkQueueSubmit(queue, 1, [vk.VkSubmitInfo(pCommandBuffers=[cb])], 0)
            vk.vkQueueWaitIdle(queue)
            result = list(struct.unpack_from(f"{count}I", memory[2]))
            order = sorted(range(count), key=lambda i: (i == 3, sign * depths[i])) if sign else range(count)
            expected = [0 if i == 3 else i + 1 for i in order]
            assert result == expected, (count, sign, result, expected)


SORT_CAPACITY = 2048


def test_compute_slot_order():
    run_probe(
        read_probe("vfx_gpu_sort"),
        (STORAGE, UNIFORM, STORAGE, STORAGE),
        compare_compute_slots,
        entry="VfxGpuSortMain",
        storage_bytes=17 * SORT_CAPACITY * 4,
        timed=True,
        gather=True,
    )


def compare_compute_slots(queue, cb, memory, elapsed):
    capacity = SORT_CAPACITY
    source, view, output, colors = memory
    source[:] = bytes(len(source))
    depths = [(i * 43) % 97 - 48 for i in range(capacity)]
    depths[:4] = [-0.0, 0.0, -3.4e38, 3.4e38]
    active = [i % 7 != 4 for i in range(capacity)]
    struct.pack_into(f"{capacity}f", source, 8 * capacity, *depths)
    struct.pack_into(f"{capacity}I", source, 64 * capacity, *active)
    identities = [(i + 1) << 16 for i in range(capacity)]
    struct.pack_into(f"{capacity}I", source, 48 * capacity, *identities)
    original = bytes(source)
    guard = bytes([0xA5]) * len(output)
    submit = vk.VkSubmitInfo(pCommandBuffers=[cb])
    counts = (0, 1, 3, 16, 17, 127, 128, 129, 511, 1025, 2047, capacity, capacity + 1)
    for count in counts:
        for sign in (-1, 1):
            camera = (sign, 0, 0, 32, 0, 1, 0, 32, 0, 0, 0, 1)
            struct.pack_into("12f4I", view, 64, *camera, count, capacity, 17, 1)
            output[:] = guard
            colors[:] = guard
            vk.vkQueueSubmit(queue, 1, [submit], 0)
            vk.vkQueueWaitIdle(queue)
            assert bytes(source) == original
            if count > capacity:
                assert bytes(output) == guard
                assert bytes(colors[:4 * capacity]) == bytes(4 * capacity)
                continue
            live = (i for i in range(count) if active[i])
            expected = sorted(live, key=lambda i: sign * depths[i])
            visible = [slot + 1 for slot in expected] + [0] * (count - len(expected))
            assert list(struct.unpack_from(f"{count}I", colors)) == visible
            assert bytes(colors[4 * count :]) == guard[4 * count :]
            expected.extend([0xFFFFFFFF] * (count - len(expected)))
            assert list(struct.unpack_from(f"{count}I", output)) == expected
            assert bytes(output[4 * count :]) == guard[4 * count :]
    measure_sort(queue, submit, view, capacity, elapsed)


def measure_sort(queue, submit, view, capacity, elapsed):
    if elapsed is None:
        print("GPU sort timestamps unavailable")
        return
    struct.pack_into("I", view, 112, capacity)
    samples = []
    for _ in range(72):
        vk.vkQueueSubmit(queue, 1, [submit], 0)
        vk.vkQueueWaitIdle(queue)
        samples.append(elapsed())
    timings = sorted(samples[8:])
    print(f"bitonic slots={capacity} samples=64 p50Ns={timings[31]} p95Ns={timings[60]} maxNs={timings[-1]}")
