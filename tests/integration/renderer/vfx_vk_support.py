"""Scoped Vulkan device and host-coherent buffer allocation for offscreen probes."""

import pytest

vk = pytest.importorskip("vulkan")
STORAGE = vk.VK_DESCRIPTOR_TYPE_STORAGE_BUFFER
UNIFORM = vk.VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER
BUFFER_BYTES = 10240


def make_device(cleanup, required=vk.VK_QUEUE_COMPUTE_BIT, *, api_version=vk.VK_API_VERSION_1_0):
    try:
        app = vk.VkApplicationInfo(apiVersion=api_version)
        instance = vk.vkCreateInstance(vk.VkInstanceCreateInfo(pApplicationInfo=app), None)
    except vk.VkErrorIncompatibleDriver:
        pytest.skip("Vulkan driver unavailable")
    cleanup.callback(vk.vkDestroyInstance, instance, None)
    for gpu in vk.vkEnumeratePhysicalDevices(instance):
        if vk.vkGetPhysicalDeviceProperties(gpu).apiVersion < api_version:
            continue
        for family, props in enumerate(vk.vkGetPhysicalDeviceQueueFamilyProperties(gpu)):
            if props.queueFlags & required == required:
                print(vk.vkGetPhysicalDeviceProperties(gpu).deviceName)
                queue_info = vk.VkDeviceQueueCreateInfo(queueFamilyIndex=family, queueCount=1, pQueuePriorities=[1.0])
                device = vk.vkCreateDevice(gpu, vk.VkDeviceCreateInfo(pQueueCreateInfos=[queue_info]), None)
                cleanup.callback(vk.vkDestroyDevice, device, None)
                return gpu, device, family
    pytest.skip("Required Vulkan queue unavailable")


def create_buffers(
    cleanup,
    gpu,
    device,
    kinds,
    stages=vk.VK_SHADER_STAGE_COMPUTE_BIT,
    *,
    storage_bytes=BUFFER_BYTES,
):
    bindings = []
    buffers = []
    memory = []
    for index, kind in enumerate(kinds):
        bindings.append(
            vk.VkDescriptorSetLayoutBinding(binding=index, descriptorType=kind, descriptorCount=1, stageFlags=stages)
        )
        usage = vk.VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT if kind == UNIFORM else vk.VK_BUFFER_USAGE_STORAGE_BUFFER_BIT
        buffer, mapped = host_buffer(
            cleanup,
            gpu,
            device,
            usage,
            storage_bytes if kind == STORAGE else BUFFER_BYTES,
        )
        buffers.append(buffer)
        memory.append(mapped)
    return bindings, buffers, memory


def host_buffer(cleanup, gpu, device, usage, size=BUFFER_BYTES):
    types = vk.vkGetPhysicalDeviceMemoryProperties(gpu)
    buffer = vk.vkCreateBuffer(device, vk.VkBufferCreateInfo(size=size, usage=usage), None)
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
    mapped = vk.vkMapMemory(device, mem, 0, size, 0)
    cleanup.callback(vk.vkUnmapMemory, device, mem)
    return buffer, mapped


def timestamp_interval(cleanup, gpu, device, family):
    """Use only the queue's valid timestamp bits. Missing timing is not a zero duration."""
    bits = vk.vkGetPhysicalDeviceQueueFamilyProperties(gpu)[family].timestampValidBits
    if not bits:
        return None, None
    period = vk.vkGetPhysicalDeviceProperties(gpu).limits.timestampPeriod
    info = vk.VkQueryPoolCreateInfo(queryType=vk.VK_QUERY_TYPE_TIMESTAMP, queryCount=2)
    pool = vk.vkCreateQueryPool(device, info, None)
    cleanup.callback(vk.vkDestroyQueryPool, device, pool, None)
    values = vk.ffi.new("uint64_t[2]")

    def elapsed():
        vk.vkGetQueryPoolResults(
            device,
            pool,
            0,
            2,
            16,
            values,
            8,
            vk.VK_QUERY_RESULT_64_BIT | vk.VK_QUERY_RESULT_WAIT_BIT,
        )
        return round(((values[1] - values[0]) & ((1 << bits) - 1)) * period)

    return pool, elapsed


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
    descriptors = [
        (buffer, 0, storage_bytes if kind == STORAGE else BUFFER_BYTES)
        for buffer, kind in zip(buffers, kinds, strict=True)
    ]
    return bind_ranges(cleanup, device, layout, descriptors, kinds)


def bind_ranges(cleanup, device, layout, descriptors, kinds):
    pool = vk.vkCreateDescriptorPool(
        device,
        vk.VkDescriptorPoolCreateInfo(
            maxSets=1,
            pPoolSizes=[
                vk.VkDescriptorPoolSize(type=kind, descriptorCount=kinds.count(kind))
                for kind in sorted(set(kinds))
            ],
        ),
        None,
    )
    cleanup.callback(vk.vkDestroyDescriptorPool, device, pool, None)
    ds = vk.vkAllocateDescriptorSets(
        device,
        vk.VkDescriptorSetAllocateInfo(descriptorPool=pool, pSetLayouts=[layout]),
    )[0]
    for index, (buffer, offset, size) in enumerate(descriptors):
        info = vk.VkDescriptorBufferInfo(buffer=buffer, offset=offset, range=size)
        write = vk.VkWriteDescriptorSet(dstSet=ds, dstBinding=index, descriptorType=kinds[index], pBufferInfo=[info])
        vk.vkUpdateDescriptorSets(device, 1, [write], 0, None)
    return ds
