"""Render production SPIR-V offscreen and compare against the OpenGL image baselines."""

import os
import struct
from contextlib import ExitStack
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
from vfx_vk_support import (
    BUFFER_BYTES,
    UNIFORM,
    create_buffers,
    host_buffer,
    make_device,
    timestamp_interval,
    vk,
)

FORMAT = vk.VK_FORMAT_R8G8B8A8_UNORM
COLOR = vk.VK_IMAGE_ASPECT_COLOR_BIT
REGION = vk.VkImageSubresourceRange(aspectMask=COLOR, levelCount=1, layerCount=1)
STAGES = vk.VK_SHADER_STAGE_VERTEX_BIT | vk.VK_SHADER_STAGE_FRAGMENT_BIT
READ = vk.VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
SRC = vk.VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL
DST = vk.VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL


class Raster:
    def __init__(self, cleanup, size=SIZE):
        self.size = size
        self.cleanup = cleanup
        self.gpu, self.device, self.family = make_device(cleanup, vk.VK_QUEUE_GRAPHICS_BIT)

    def create(self, constructor, destroy, info):
        handle = constructor(self.device, info, None)
        self.cleanup.callback(destroy, self.device, handle, None)
        return handle

    def image(self, size, usage):
        info = vk.VkImageCreateInfo(
            imageType=vk.VK_IMAGE_TYPE_2D,
            format=FORMAT,
            extent=vk.VkExtent3D(size, size, 1),
            mipLevels=1,
            arrayLayers=1,
            samples=1,
            tiling=vk.VK_IMAGE_TILING_OPTIMAL,
            usage=usage,
        )
        image = vk.vkCreateImage(self.device, info, None)
        req = vk.vkGetImageMemoryRequirements(self.device, image)
        memory = self.create(
            vk.vkAllocateMemory,
            vk.vkFreeMemory,
            vk.VkMemoryAllocateInfo(
                allocationSize=req.size,
                memoryTypeIndex=(req.memoryTypeBits & -req.memoryTypeBits).bit_length() - 1,
            ),
        )
        self.cleanup.callback(vk.vkDestroyImage, self.device, image, None)
        vk.vkBindImageMemory(self.device, image, memory, 0)
        view = self.create(
            vk.vkCreateImageView,
            vk.vkDestroyImageView,
            vk.VkImageViewCreateInfo(
                image=image,
                viewType=vk.VK_IMAGE_VIEW_TYPE_2D,
                format=FORMAT,
                subresourceRange=REGION,
            ),
        )
        return image, view

    def descriptors(self, bindings, uniforms, view):
        sampler = self.create(
            vk.vkCreateSampler,
            vk.vkDestroySampler,
            vk.VkSamplerCreateInfo(
                minFilter=vk.VK_FILTER_NEAREST,
                magFilter=vk.VK_FILTER_NEAREST,
            ),
        )
        extras = (vk.VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, vk.VK_DESCRIPTOR_TYPE_SAMPLER)
        for index, kind in enumerate(extras, 2):
            bindings.append(
                vk.VkDescriptorSetLayoutBinding(
                    binding=index,
                    descriptorType=kind,
                    descriptorCount=1,
                    stageFlags=vk.VK_SHADER_STAGE_FRAGMENT_BIT,
                )
            )
        layout = self.create(
            vk.vkCreateDescriptorSetLayout,
            vk.vkDestroyDescriptorSetLayout,
            vk.VkDescriptorSetLayoutCreateInfo(pBindings=bindings),
        )
        pipeline_layout = self.create(
            vk.vkCreatePipelineLayout,
            vk.vkDestroyPipelineLayout,
            vk.VkPipelineLayoutCreateInfo(pSetLayouts=[layout]),
        )
        return pipeline_layout, self.bind_material(layout, extras, uniforms, sampler, view)

    def bind_material(self, layout, extras, uniforms, sampler, view):
        pool = self.create(
            vk.vkCreateDescriptorPool,
            vk.vkDestroyDescriptorPool,
            vk.VkDescriptorPoolCreateInfo(
                maxSets=1,
                pPoolSizes=[vk.VkDescriptorPoolSize(type=t, descriptorCount=2) for t in (UNIFORM, *extras)],
            ),
        )
        ds = vk.vkAllocateDescriptorSets(
            self.device,
            vk.VkDescriptorSetAllocateInfo(
                descriptorPool=pool,
                pSetLayouts=[layout],
            ),
        )[0]
        writes = [
            vk.VkWriteDescriptorSet(
                dstSet=ds,
                dstBinding=i,
                descriptorType=UNIFORM,
                pBufferInfo=[vk.VkDescriptorBufferInfo(buffer=buffer, range=BUFFER_BYTES)],
            )
            for i, buffer in enumerate(uniforms)
        ]
        image = vk.VkDescriptorImageInfo(sampler=sampler, imageView=view, imageLayout=READ)
        writes.extend(
            vk.VkWriteDescriptorSet(dstSet=ds, dstBinding=i, descriptorType=t, pImageInfo=[image])
            for i, t in enumerate(extras, 2)
        )
        vk.vkUpdateDescriptorSets(self.device, len(writes), writes, 0, None)
        return ds

    def target(self, view):
        attachment = vk.VkAttachmentDescription(
            format=FORMAT,
            samples=1,
            loadOp=vk.VK_ATTACHMENT_LOAD_OP_CLEAR,
            storeOp=vk.VK_ATTACHMENT_STORE_OP_STORE,
            stencilLoadOp=vk.VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            stencilStoreOp=vk.VK_ATTACHMENT_STORE_OP_DONT_CARE,
            initialLayout=vk.VK_IMAGE_LAYOUT_UNDEFINED,
            finalLayout=SRC,
        )
        ref = vk.VkAttachmentReference(attachment=0, layout=vk.VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL)
        subpass = vk.VkSubpassDescription(
            pipelineBindPoint=vk.VK_PIPELINE_BIND_POINT_GRAPHICS,
            pColorAttachments=[ref],
        )
        dependency = vk.VkSubpassDependency(
            srcSubpass=0,
            dstSubpass=vk.VK_SUBPASS_EXTERNAL,
            srcStageMask=vk.VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            dstStageMask=vk.VK_PIPELINE_STAGE_TRANSFER_BIT,
            srcAccessMask=vk.VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
            dstAccessMask=vk.VK_ACCESS_TRANSFER_READ_BIT,
        )
        render_pass = self.create(
            vk.vkCreateRenderPass,
            vk.vkDestroyRenderPass,
            vk.VkRenderPassCreateInfo(
                pAttachments=[attachment],
                pSubpasses=[subpass],
                pDependencies=[dependency],
            ),
        )
        fb = self.create(
            vk.vkCreateFramebuffer,
            vk.vkDestroyFramebuffer,
            vk.VkFramebufferCreateInfo(
                renderPass=render_pass,
                pAttachments=[view],
                width=self.size,
                height=self.size,
                layers=1,
            ),
        )
        return render_pass, fb

    def stage(self, path, stage, entry):
        code = path.read_bytes()
        module = self.create(
            vk.vkCreateShaderModule,
            vk.vkDestroyShaderModule,
            vk.VkShaderModuleCreateInfo(codeSize=len(code), pCode=code),
        )
        return vk.VkPipelineShaderStageCreateInfo(stage=stage, module=module, pName=entry)

    def pipeline(self, layout, render_pass, stages, area):
        vertex = vk.VkPipelineVertexInputStateCreateInfo(
            pVertexBindingDescriptions=[vk.VkVertexInputBindingDescription(binding=0, stride=20)],
            pVertexAttributeDescriptions=[
                vk.VkVertexInputAttributeDescription(location=0, binding=0, format=vk.VK_FORMAT_R32G32B32_SFLOAT),
                vk.VkVertexInputAttributeDescription(
                    location=2, binding=0, format=vk.VK_FORMAT_R32G32_SFLOAT, offset=12
                ),
            ],
        )
        state = vk.VkGraphicsPipelineCreateInfo(
            layout=layout,
            renderPass=render_pass,
            pStages=stages,
            pVertexInputState=vertex,
            pInputAssemblyState=vk.VkPipelineInputAssemblyStateCreateInfo(
                topology=vk.VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP
            ),
            pViewportState=vk.VkPipelineViewportStateCreateInfo(
                pViewports=[vk.VkViewport(width=self.size, height=self.size, maxDepth=1)],
                pScissors=[area],
            ),
            pRasterizationState=vk.VkPipelineRasterizationStateCreateInfo(lineWidth=1),
            pMultisampleState=vk.VkPipelineMultisampleStateCreateInfo(rasterizationSamples=1),
            pColorBlendState=vk.VkPipelineColorBlendStateCreateInfo(
                pAttachments=[vk.VkPipelineColorBlendAttachmentState(colorWriteMask=15)],
            ),
        )
        pipeline = vk.vkCreateGraphicsPipelines(self.device, 0, 1, [state], None)[0]
        self.cleanup.callback(vk.vkDestroyPipeline, self.device, pipeline, None)
        return pipeline

    def commands(self):
        pool = self.create(
            vk.vkCreateCommandPool,
            vk.vkDestroyCommandPool,
            vk.VkCommandPoolCreateInfo(queueFamilyIndex=self.family),
        )
        command = vk.vkAllocateCommandBuffers(
            self.device,
            vk.VkCommandBufferAllocateInfo(
                commandPool=pool,
                commandBufferCount=1,
            ),
        )[0]
        vk.vkBeginCommandBuffer(command, vk.VkCommandBufferBeginInfo())
        return command

    def submit(self, command):
        vk.vkEndCommandBuffer(command)
        self.replay(command)

    def replay(self, command):
        queue = vk.vkGetDeviceQueue(self.device, self.family, 0)
        vk.vkQueueSubmit(queue, 1, [vk.VkSubmitInfo(pCommandBuffers=[command])], vk.VK_NULL_HANDLE)
        vk.vkQueueWaitIdle(queue)


def region(size):
    return vk.VkBufferImageCopy(
        imageSubresource=vk.VkImageSubresourceLayers(aspectMask=COLOR, layerCount=1),
        imageExtent=vk.VkExtent3D(size, size, 1),
    )


def upload(command, texture, staging):
    def transition(old, new, source, destination, before, after):
        barrier = vk.VkImageMemoryBarrier(
            srcAccessMask=before,
            dstAccessMask=after,
            oldLayout=old,
            newLayout=new,
            image=texture,
            srcQueueFamilyIndex=vk.VK_QUEUE_FAMILY_IGNORED,
            dstQueueFamilyIndex=vk.VK_QUEUE_FAMILY_IGNORED,
            subresourceRange=REGION,
        )
        vk.vkCmdPipelineBarrier(command, source, destination, 0, 0, None, 0, None, 1, [barrier])

    transfer = vk.VK_PIPELINE_STAGE_TRANSFER_BIT
    transition(
        vk.VK_IMAGE_LAYOUT_UNDEFINED,
        DST,
        vk.VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
        transfer,
        0,
        vk.VK_ACCESS_TRANSFER_WRITE_BIT,
    )
    vk.vkCmdCopyBufferToImage(command, staging, texture, DST, 1, [region(2)])
    transition(
        DST,
        READ,
        transfer,
        vk.VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        vk.VK_ACCESS_TRANSFER_WRITE_BIT,
        vk.VK_ACCESS_SHADER_READ_BIT,
    )


def shader_stages(raster, root, index, masked):
    return [
        raster.stage(
            root / ("atlas.spv" if uses_atlas(index) else "mesh.spv"),
            vk.VK_SHADER_STAGE_VERTEX_BIT,
            "VSMain",
        ),
        raster.stage(
            root / ("mask.spv" if masked else "color.spv"),
            vk.VK_SHADER_STAGE_FRAGMENT_BIT,
            "PSMain",
        ),
    ]


def prepare(raster, root, index, masked, grid):
    args = raster.cleanup, raster.gpu, raster.device
    bindings, uniforms, data = create_buffers(*args, (UNIFORM, UNIFORM), STAGES)
    data[0][:] = bytes(instance_block(root, index, grid))
    data[1][:32] = struct.pack("8f", 1, 1, 1, 1, 0.75, 0, 0, 0)
    vertices, mapped = host_buffer(*args, vk.VK_BUFFER_USAGE_VERTEX_BUFFER_BIT)
    mapped[:80] = struct.pack("20f", *QUAD)
    staging, pixels = host_buffer(*args, vk.VK_BUFFER_USAGE_TRANSFER_SRC_BIT)
    pixels[:16] = ATLAS if uses_atlas(index) else WHITE
    readback, result = host_buffer(*args, vk.VK_BUFFER_USAGE_TRANSFER_DST_BIT, raster.size**2 * 4)
    texture, view = raster.image(2, vk.VK_IMAGE_USAGE_TRANSFER_DST_BIT | vk.VK_IMAGE_USAGE_SAMPLED_BIT)
    image, target = raster.image(
        raster.size,
        vk.VK_IMAGE_USAGE_TRANSFER_SRC_BIT | vk.VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
    )
    layout, ds = raster.descriptors(bindings, uniforms, view)
    render_pass, fb = raster.target(target)
    area = vk.VkRect2D(extent=vk.VkExtent2D(raster.size, raster.size))
    stages = shader_stages(raster, root, index, masked)
    pipeline = raster.pipeline(layout, render_pass, stages, area)
    command = raster.commands()
    upload(command, texture, staging)
    begin = vk.VkRenderPassBeginInfo(
        renderPass=render_pass,
        framebuffer=fb,
        renderArea=area,
        pClearValues=[vk.VkClearValue(color=vk.VkClearColorValue(float32=[0, 0, 0, 0]))],
    )
    raster.submit(command)
    return begin, pipeline, vertices, layout, ds, image, readback, result


def draw(raster, root, index, masked, instances=1):
    grid = instances > 1
    begin, pipeline, vertices, layout, ds, image, readback, result = prepare(raster, root, index, masked, grid)
    command = raster.commands()
    if grid:
        pool, elapsed = timestamp_interval(raster.cleanup, raster.gpu, raster.device, raster.family)
        if pool is None:
            pytest.skip("Graphics queue timestamps unavailable")
        vk.vkCmdResetQueryPool(command, pool, 0, 2)
        vk.vkCmdWriteTimestamp(command, vk.VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, pool, 0)
    vk.vkCmdBeginRenderPass(command, begin, vk.VK_SUBPASS_CONTENTS_INLINE)
    bind = vk.VK_PIPELINE_BIND_POINT_GRAPHICS
    vk.vkCmdBindPipeline(command, bind, pipeline)
    vk.vkCmdBindVertexBuffers(command, 0, 1, [vertices], [0])
    vk.vkCmdBindDescriptorSets(command, bind, layout, 0, 1, [ds], 0, None)
    batch = 128 if grid else 1
    for _ in range(instances // batch):
        vk.vkCmdDraw(command, 4, batch, 0, 0)
    vk.vkCmdEndRenderPass(command)
    if grid:
        vk.vkCmdWriteTimestamp(command, vk.VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool, 1)
    raster.submit(command)
    if grid:
        measure_draws(raster, command, elapsed, index, instances)
    copy = raster.commands()
    vk.vkCmdCopyImageToBuffer(copy, image, SRC, readback, 1, [region(raster.size)])
    raster.submit(copy)
    return result[: raster.size**2 * 4]


def measure_draws(raster, command, elapsed, index, instances):
    durations = []
    # The initial submission already warmed the pipeline once.
    for frame in range(1, 70):
        raster.replay(command)
        if frame >= 10:
            durations.append(elapsed() / 1000)
    durations.sort()
    mode = ("mesh", "flipbook_depth", "ribbon")[index]
    print(f"vulkan,{mode},{instances},{durations[29]:.2f},{durations[56]:.2f}")


@cases
def test_vulkan_raster(index, masked, width, height, rgba):
    directory = os.environ.get("HORO_RASTER_DIR")
    if not directory:
        pytest.skip("Run via RunVfxRasterProbes.cmake")
    with ExitStack() as cleanup:
        pixels = draw(Raster(cleanup), Path(directory), index, masked)
        assert_frame(pixels, width, height, rgba)


@pytest.mark.parametrize("index", [0, 1, 2])
@pytest.mark.parametrize("instances", [128, 1024, 8192])
def test_vulkan_draw_time(index, instances):
    directory = os.environ.get("HORO_RASTER_DIR")
    if not directory:
        pytest.skip("Run via RunVfxRasterProbes.cmake")
    with ExitStack() as cleanup:
        pixels = draw(Raster(cleanup, 128), Path(directory), index, False, instances)
        assert any(pixels)
