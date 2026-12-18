"""Scoped Vulkan device and host-coherent buffer allocation for offscreen probes."""

import pytest

vk = pytest.importorskip("vulkan")
STORAGE = vk.VK_DESCRIPTOR_TYPE_STORAGE_BUFFER
UNIFORM = vk.VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER
BUFFER_BYTES = 10240


def make_device(cleanup, required=vk.VK_QUEUE_COMPUTE_BIT):
    try:
        instance = vk.vkCreateInstance(vk.VkInstanceCreateInfo(), None)
    except vk.VkErrorIncompatibleDriver:
        pytest.skip("Vulkan driver unavailable")
    cleanup.callback(vk.vkDestroyInstance, instance, None)
    for gpu in vk.vkEnumeratePhysicalDevices(instance):
        for family, props in enumerate(vk.vkGetPhysicalDeviceQueueFamilyProperties(gpu)):
            if props.queueFlags & required:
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
