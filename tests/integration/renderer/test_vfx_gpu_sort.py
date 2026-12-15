"""Optional Vulkan probe for the production billboard vertex function.

Run this module with pytest, glslangValidator and the Python vulkan package.
A compute wrapper captures vertex colors without a swapchain or rasterizer.
"""

from contextlib import ExitStack
from pathlib import Path
import shutil
import struct
import subprocess

import pytest

vk = pytest.importorskip("vulkan")
STORAGE = vk.VK_DESCRIPTOR_TYPE_STORAGE_BUFFER
UNIFORM = vk.VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER
BUFFER_BYTES = 10240


SORT_PROBE = r"""
RWStructuredBuffer<uint> Output : register(u2, space0);
[numthreads(16, 1, 1)]
void Check(uint3 id : SV_DispatchThreadID) {
    if (id.x < ParticleLayout.x) {
        VertexOutput value = VfxGpuVSMain(0, id.x);
        Output[id.x] = uint(round(value.color.r * 255));
    }
}
"""

ATLAS_PROBE = r"""
RWStructuredBuffer<float4> Output : register(u2, space0);
[numthreads(8, 1, 1)]
void Check(uint3 id : SV_DispatchThreadID) {
    VertexInput v = (VertexInput)0;
    v.position = float3(0.5, 0.5, 0);
    v.uv = float2(0.5, 0.5);
    VertexOutput value = VSMain(v, id.x);
    Output[3 * id.x] = float4(value.uv, 0, 0);
    Output[3 * id.x + 1] = value.position;
    Output[3 * id.x + 2] = value.color;
}
"""


def compile_probe(tmp_path, source_name, probe):
    compiler = shutil.which("glslangValidator")
    if not compiler:
        pytest.skip("glslangValidator unavailable")
    source = Path(__file__).resolve().parents[3] / "assets/shaders/runtime" / source_name
    shader = "#define HORO_VFX_PLANAR_ATLAS 1\n" + source.read_text(encoding="utf-8") + probe
    wrapper = tmp_path / "probe.hlsl"
    binary = tmp_path / "probe.spv"
    wrapper.write_text(shader, encoding="utf-8")
    subprocess.run([compiler, "-D", "-V", "-S", "comp", "-e", "Check", str(wrapper), "-o", str(binary)], check=True)
    return binary.read_bytes()


def make_device(cleanup):
    try:
        instance = vk.vkCreateInstance(vk.VkInstanceCreateInfo(), None)
    except vk.VkErrorIncompatibleDriver:
        pytest.skip("Vulkan driver unavailable")
    cleanup.callback(vk.vkDestroyInstance, instance, None)
    for gpu in vk.vkEnumeratePhysicalDevices(instance):
        for family, props in enumerate(vk.vkGetPhysicalDeviceQueueFamilyProperties(gpu)):
            if props.queueFlags & vk.VK_QUEUE_COMPUTE_BIT:
                print(vk.vkGetPhysicalDeviceProperties(gpu).deviceName)
                queue_info = vk.VkDeviceQueueCreateInfo(queueFamilyIndex=family, queueCount=1, pQueuePriorities=[1.0])
                device = vk.vkCreateDevice(gpu, vk.VkDeviceCreateInfo(pQueueCreateInfos=[queue_info]), None)
                cleanup.callback(vk.vkDestroyDevice, device, None)
                return gpu, device, family
    pytest.skip("No Vulkan compute queue available")


def create_buffers(cleanup, gpu, device, kinds):
    types = vk.vkGetPhysicalDeviceMemoryProperties(gpu)
    bindings = []
    buffers = []
    memory = []
    for index, kind in enumerate(kinds):
        bindings.append(
            vk.VkDescriptorSetLayoutBinding(
                binding=index, descriptorType=kind, descriptorCount=1, stageFlags=vk.VK_SHADER_STAGE_COMPUTE_BIT
            )
        )
        usage = vk.VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT if kind == UNIFORM else vk.VK_BUFFER_USAGE_STORAGE_BUFFER_BIT
        buffer = vk.vkCreateBuffer(device, vk.VkBufferCreateInfo(size=BUFFER_BYTES, usage=usage), None)
        r = vk.vkGetBufferMemoryRequirements(device, buffer)
        flags = vk.VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | vk.VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
        mt = next(
            i
            for i in range(types.memoryTypeCount)
            if (r.memoryTypeBits & (1 << i)) and (types.memoryTypes[i].propertyFlags & flags) == flags
        )
        mem = vk.vkAllocateMemory(device, vk.VkMemoryAllocateInfo(allocationSize=r.size, memoryTypeIndex=mt), None)
        cleanup.callback(vk.vkFreeMemory, device, mem, None)
        cleanup.callback(vk.vkDestroyBuffer, device, buffer, None)
        vk.vkBindBufferMemory(device, buffer, mem, 0)
        buffers.append(buffer)
        memory.append(vk.vkMapMemory(device, mem, 0, BUFFER_BYTES, 0))
        cleanup.callback(vk.vkUnmapMemory, device, mem)
    return bindings, buffers, memory


def create_pipeline(cleanup, device, bindings, code):
    layout = vk.vkCreateDescriptorSetLayout(device, vk.VkDescriptorSetLayoutCreateInfo(pBindings=bindings), None)
    cleanup.callback(vk.vkDestroyDescriptorSetLayout, device, layout, None)
    pl = vk.vkCreatePipelineLayout(device, vk.VkPipelineLayoutCreateInfo(pSetLayouts=[layout]), None)
    cleanup.callback(vk.vkDestroyPipelineLayout, device, pl, None)
    module = vk.vkCreateShaderModule(device, vk.VkShaderModuleCreateInfo(codeSize=len(code), pCode=code), None)
    cleanup.callback(vk.vkDestroyShaderModule, device, module, None)
    stage = vk.VkPipelineShaderStageCreateInfo(stage=vk.VK_SHADER_STAGE_COMPUTE_BIT, module=module, pName="Check")
    pipeline = vk.vkCreateComputePipelines(
        device, 0, 1, [vk.VkComputePipelineCreateInfo(stage=stage, layout=pl)], None
    )[0]
    cleanup.callback(vk.vkDestroyPipeline, device, pipeline, None)
    return layout, pl, pipeline


def bind_buffers(cleanup, device, layout, buffers, kinds):
    pool = vk.vkCreateDescriptorPool(
        device,
        vk.VkDescriptorPoolCreateInfo(
            maxSets=1,
            pPoolSizes=[
                vk.VkDescriptorPoolSize(type=STORAGE, descriptorCount=2),
                vk.VkDescriptorPoolSize(type=UNIFORM, descriptorCount=2),
            ],
        ),
        None,
    )
    cleanup.callback(vk.vkDestroyDescriptorPool, device, pool, None)
    ds = vk.vkAllocateDescriptorSets(device, vk.VkDescriptorSetAllocateInfo(descriptorPool=pool, pSetLayouts=[layout]))[
        0
    ]
    for index, buffer in enumerate(buffers):
        info = vk.VkDescriptorBufferInfo(buffer=buffer, offset=0, range=BUFFER_BYTES)
        write = vk.VkWriteDescriptorSet(dstSet=ds, dstBinding=index, descriptorType=kinds[index], pBufferInfo=[info])
        vk.vkUpdateDescriptorSets(device, 1, [write], 0, None)
    return ds


def record_dispatch(cleanup, device, family, pl, pipeline, ds):
    cp = vk.vkCreateCommandPool(device, vk.VkCommandPoolCreateInfo(queueFamilyIndex=family), None)
    cleanup.callback(vk.vkDestroyCommandPool, device, cp, None)
    cb = vk.vkAllocateCommandBuffers(device, vk.VkCommandBufferAllocateInfo(commandPool=cp, commandBufferCount=1))[0]
    vk.vkBeginCommandBuffer(cb, vk.VkCommandBufferBeginInfo())
    vk.vkCmdBindPipeline(cb, vk.VK_PIPELINE_BIND_POINT_COMPUTE, pipeline)
    vk.vkCmdBindDescriptorSets(cb, vk.VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, [ds], 0, None)
    vk.vkCmdDispatch(cb, 1, 1, 1)
    vk.vkEndCommandBuffer(cb)
    return cb


def run_probe(code, kinds, verify):
    with ExitStack() as cleanup:
        gpu, device, family = make_device(cleanup)
        queue = vk.vkGetDeviceQueue(device, family, 0)
        bindings, buffers, memory = create_buffers(cleanup, gpu, device, kinds)
        layout, pl, pipeline = create_pipeline(cleanup, device, bindings, code)
        ds = bind_buffers(cleanup, device, layout, buffers, kinds)
        cb = record_dispatch(cleanup, device, family, pl, pipeline, ds)
        verify(queue, cb, memory)


def test_view_local_sort(tmp_path):
    code = compile_probe(tmp_path, "vfx_gpu_draw.hlsl", SORT_PROBE)
    run_probe(code, (STORAGE, UNIFORM, STORAGE), compare_orders)


def test_flipbook_and_color(tmp_path):
    code = compile_probe(tmp_path, "vfx_instanced.hlsl", ATLAS_PROBE)
    run_probe(code, (UNIFORM, UNIFORM, STORAGE), compare_atlas)


def compare_atlas(queue, cb, memory):
    struct.pack_into("4f", memory[1], 0, 1, 0.5, 0.25, 0.5)
    for i in range(8):
        struct.pack_into(
            "16f", memory[0], 64 * i, 2, 0, 0, 0, 0, 4, 0, 0, 0.25, 0.5, (i % 4) / 4, (i // 4) / 2, 3, 4, 5, 1
        )
        struct.pack_into("4f", memory[0], 8192 + 16 * i, 0.5, 1, 1, i / 8)
    vk.vkQueueSubmit(queue, 1, [vk.VkSubmitInfo(pCommandBuffers=[cb])], 0)
    vk.vkQueueWaitIdle(queue)
    for i in range(8):
        values = struct.unpack_from("12f", memory[2], 48 * i)
        assert values[:2] == ((i % 4 + 0.5) / 4, (i // 4 + 0.5) / 2)
        assert values[4:8] == (4, 6, 5, 1)
        assert values[8:] == (0.5, 0.5, 0.25, i / 16)


def compare_orders(queue, cb, memory):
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
                "12f4I", memory[1], 64, sign or 1, 0, 0, 32, 0, 1, 0, 32, 0, 0, 0, int(sign != 0), count, 16, 17, 1
            )
            vk.vkQueueSubmit(queue, 1, [vk.VkSubmitInfo(pCommandBuffers=[cb])], 0)
            vk.vkQueueWaitIdle(queue)
            result = list(struct.unpack_from(f"{count}I", memory[2]))
            order = sorted(range(count), key=lambda i: (i == 3, sign * depths[i])) if sign else range(count)
            expected = [0 if i == 3 else i + 1 for i in order]
            assert result == expected, (count, sign, result, expected)
