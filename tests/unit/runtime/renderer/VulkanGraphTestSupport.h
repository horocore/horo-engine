#pragma once
#include "../../../support/renderer/RenderGraphSubmissionFixture.h"
#include "VulkanCommandTestSupport.h"
#include "VulkanResourceTestSupport.h"
#include "runtime/renderer/modules/vulkan/VulkanExecutionDispatch.h"
#include "runtime/renderer/modules/vulkan/VulkanGraphRuntime.h"

#include <vector>

namespace Horo::Render::VulkanGraphTest {
    using namespace Horo::Render::VulkanResourceTest;

    struct EncodedCopy {
        VkBuffer source{};
        VkBuffer destination{};
        VkBufferCopy2 region{};
    };

    struct EncodedGraph {
        std::vector<EncodedCopy> copies;
        std::vector<VkBufferImageCopy2> coverageCopies;
        std::vector<VkBufferMemoryBarrier2> barriers;
        std::vector<VkImageMemoryBarrier2> imageBarriers;
        std::vector<std::string> operations;
        std::uint32_t layers{};
        bool depthAttachment{};

        struct DrawCall {
            std::uint32_t indices{}, instances{}, firstView{};
        };

        struct RenderingCall {
            std::uint32_t colors{};
            bool depth{};
            VkAttachmentLoadOp load{};
            VkExtent2D extent{};
            VkImageView colorView{};
            VkAttachmentLoadOp colorLoad{};
            VkAttachmentStoreOp colorStore{};
            VkClearValue colorClear{};
            VkImageView depthView{};
        };

        std::vector<RenderingCall> renderingCalls;
        std::vector<VkViewport> viewports;
        std::vector<VkRect2D> scissors;
        std::vector<DrawCall> drawCalls;
        std::uint32_t expectedIndexCount{3};
        std::uint32_t alternateIndexCount{};
        int renderingBegins{};
        int renderingEnds{};
        int pipelineBinds{}, descriptorBinds{}, vertexBinds{}, indexBinds{}, draws{};
    };

    inline EncodedGraph *encodedGraph{};

    inline VKAPI_ATTR void VKAPI_CALL CaptureBarrier(VkCommandBuffer, const VkDependencyInfo *info) {
        encodedGraph->operations.emplace_back("barrier");
        if (info->bufferMemoryBarrierCount != 0)
            encodedGraph->barriers.insert(encodedGraph->barriers.end(), info->pBufferMemoryBarriers,
                                          info->pBufferMemoryBarriers + info->bufferMemoryBarrierCount);
        if (info->imageMemoryBarrierCount != 0)
            encodedGraph->imageBarriers.insert(encodedGraph->imageBarriers.end(), info->pImageMemoryBarriers,
                                               info->pImageMemoryBarriers + info->imageMemoryBarrierCount);
    }

    inline VKAPI_ATTR void VKAPI_CALL CaptureCopy(VkCommandBuffer, const VkCopyBufferInfo2 *info) {
        for (std::uint32_t index = 0; index < info->regionCount; ++index)
            encodedGraph->copies.push_back({info->srcBuffer, info->dstBuffer, info->pRegions[index]});
    }

    inline VKAPI_ATTR void VKAPI_CALL CaptureImageCopy(VkCommandBuffer, const VkCopyBufferToImageInfo2 *info) {
        REQUIRE(info->regionCount == 1);
        CHECK(info->dstImageLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        encodedGraph->operations.emplace_back("upload-image");
    }

    inline VKAPI_ATTR void VKAPI_CALL CaptureCoverageCopy(VkCommandBuffer, const VkCopyImageToBufferInfo2 *info) {
        CHECK(info->srcImageLayout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        encodedGraph->coverageCopies.insert(encodedGraph->coverageCopies.end(), info->pRegions, info->pRegions + info->regionCount);
    }

    inline VKAPI_ATTR void VKAPI_CALL CaptureBeginRendering(VkCommandBuffer, const VkRenderingInfo *info) {
        encodedGraph->operations.emplace_back("begin-rendering");
        encodedGraph->layers = info->layerCount;
        encodedGraph->depthAttachment = info->pDepthAttachment != nullptr;
        auto &call = encodedGraph->renderingCalls.emplace_back(info->colorAttachmentCount, info->pDepthAttachment != nullptr,
                                                               info->pDepthAttachment ? info->pDepthAttachment->loadOp
                                                                                      : VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                                               info->renderArea.extent);
        if (info->colorAttachmentCount != 0) {
            const auto &color = info->pColorAttachments[0];
            call.colorView = color.imageView;
            call.colorLoad = color.loadOp;
            call.colorStore = color.storeOp;
            call.colorClear = color.clearValue;
        }
        if (info->pDepthAttachment)
            call.depthView = info->pDepthAttachment->imageView;
        ++encodedGraph->renderingBegins;
    }

    inline VKAPI_ATTR void VKAPI_CALL CaptureEndRendering(VkCommandBuffer) {
        encodedGraph->operations.emplace_back("end-rendering");
        ++encodedGraph->renderingEnds;
    }

    inline VKAPI_ATTR void VKAPI_CALL CapturePipeline(VkCommandBuffer, VkPipelineBindPoint, VkPipeline) {
        ++encodedGraph->pipelineBinds;
    }

    inline VKAPI_ATTR void VKAPI_CALL CaptureSets(VkCommandBuffer, VkPipelineBindPoint, VkPipelineLayout, std::uint32_t, std::uint32_t,
                                                  const VkDescriptorSet *, std::uint32_t, const std::uint32_t *) {
        ++encodedGraph->descriptorBinds;
    }

    inline VKAPI_ATTR void VKAPI_CALL CaptureVertices(VkCommandBuffer, std::uint32_t, std::uint32_t, const VkBuffer *,
                                                      const VkDeviceSize *) {
        ++encodedGraph->vertexBinds;
    }

    inline VKAPI_ATTR void VKAPI_CALL CaptureIndex(VkCommandBuffer, VkBuffer, VkDeviceSize, VkIndexType) {
        ++encodedGraph->indexBinds;
    }

    inline VKAPI_ATTR void VKAPI_CALL CaptureViewport(VkCommandBuffer, std::uint32_t, std::uint32_t, const VkViewport *viewport) {
        encodedGraph->viewports.push_back(*viewport);
    }

    inline VKAPI_ATTR void VKAPI_CALL CaptureScissor(VkCommandBuffer, std::uint32_t, std::uint32_t, const VkRect2D *scissor) {
        encodedGraph->scissors.push_back(*scissor);
    }

    inline VKAPI_ATTR void VKAPI_CALL CaptureDraw(VkCommandBuffer, std::uint32_t count, std::uint32_t instances, std::uint32_t,
                                                  std::int32_t, std::uint32_t firstView) {
        CHECK((count == encodedGraph->expectedIndexCount || (count != 0 && count == encodedGraph->alternateIndexCount)));
        CHECK(instances > 0);
        CHECK(instances <= MultiviewExtractionLimits::HardMaximumViews);
        encodedGraph->drawCalls.push_back({count, instances, firstView});
        ++encodedGraph->draws;
    }

    [[nodiscard]] inline PFN_vkVoidFunction GraphResolver(const VkDevice device, const char *name) {
        if (const auto resource = FakeResourceResolver(device, name))
            return resource;
        if (const auto command = VulkanTest::Resolver(device, name))
            return command;
        const std::string_view symbol{name};
        if (symbol == "vkCmdPipelineBarrier2")
            return EraseFunction(PFN_vkCmdPipelineBarrier2{CaptureBarrier});
        if (symbol == "vkCmdCopyBuffer2")
            return EraseFunction(PFN_vkCmdCopyBuffer2{CaptureCopy});
        if (symbol == "vkCmdCopyBufferToImage2")
            return EraseFunction(PFN_vkCmdCopyBufferToImage2{CaptureImageCopy});
        if (symbol == "vkCmdCopyImageToBuffer2")
            return EraseFunction(PFN_vkCmdCopyImageToBuffer2{CaptureCoverageCopy});
        if (symbol == "vkCmdBeginRendering")
            return EraseFunction(PFN_vkCmdBeginRendering{CaptureBeginRendering});
        if (symbol == "vkCmdEndRendering")
            return EraseFunction(PFN_vkCmdEndRendering{CaptureEndRendering});

        struct Entry {
            std::string_view name;
            PFN_vkVoidFunction function;
        };

        const std::array entries{Entry{"vkCmdBindPipeline", EraseFunction(PFN_vkCmdBindPipeline{CapturePipeline})},
                                 Entry{"vkCmdBindDescriptorSets", EraseFunction(PFN_vkCmdBindDescriptorSets{CaptureSets})},
                                 Entry{"vkCmdBindVertexBuffers", EraseFunction(PFN_vkCmdBindVertexBuffers{CaptureVertices})},
                                 Entry{"vkCmdBindIndexBuffer", EraseFunction(PFN_vkCmdBindIndexBuffer{CaptureIndex})},
                                 Entry{"vkCmdSetViewport", EraseFunction(PFN_vkCmdSetViewport{CaptureViewport})},
                                 Entry{"vkCmdSetScissor", EraseFunction(PFN_vkCmdSetScissor{CaptureScissor})},
                                 Entry{"vkCmdDrawIndexed", EraseFunction(PFN_vkCmdDrawIndexed{CaptureDraw})}};
        const auto found = std::ranges::find(entries, symbol, &Entry::name);
        return found == entries.end() ? nullptr : found->function;
    }

    /** @brief The fake ICD exposes the promoted commands only as enabled KHR names. */
    inline VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL KhrOnlyGraphResolver(VkDevice device, const char *name) {
        std::string_view symbol{name};
        if (symbol.ends_with("KHR")) {
            std::string simulatedCore{symbol.substr(0, symbol.size() - 3)};
            return GraphResolver(device, simulatedCore.c_str());
        }
        constexpr std::array<std::string_view, 8> khrOnly{"vkCmdBeginRendering",     "vkCmdEndRendering",      "vkCmdPipelineBarrier2",
                                                          "vkQueueSubmit2",          "vkCmdWriteTimestamp2",   "vkCmdCopyBuffer2",
                                                          "vkCmdCopyBufferToImage2", "vkCmdCopyImageToBuffer2"};
        return std::ranges::find(khrOnly, symbol) == khrOnly.end() ? GraphResolver(device, name) : nullptr;
    }

    /** @brief Real resource and graph owners share native dispatch and survive assertion unwind until terminal release. */
    struct NativeGraphFixture {
        NativeResourceScope resourceState;
        VulkanTest::CommandFixture commandState;
        Detail::VulkanResourceRuntime resources;
        VulkanTest::Lease lease;
        EncodedGraph encoded;
        Detail::VulkanGraphRuntime graph;

        explicit NativeGraphFixture(const bool vertexLayers = false, const bool timestamp = false, const bool shaderFree = false) {
            encodedGraph = &encoded;
            InitializeNativeResourceRuntime(resources);
            auto queues = commandState.queues;
            if (timestamp) {
                queues.front().timestampValidBits = 64;
                queues.front().timestampPeriodNs = 1.0F;
            }
            const std::function<PFN_vkVoidFunction(VkDevice, const char *)> resolver = shaderFree ? +[](VkDevice device, const char *name) {
                return Detail::ResolveVulkanExecutionCommand(KhrOnlyGraphResolver, device, VulkanExecutionRoute::ShaderFree12Khr, name);
            } : GraphResolver;
            REQUIRE(graph
                        .Initialize({.device = NativeHandle<VkDevice>(1),
                                     .queues = queues,
                                     .frames = 2,
                                     .timelineDifference = 1024,
                                     .deviceIncarnation = 11,
                                     .resources = resources,
                                     .resolver = resolver,
                                     .vertexLayerEnabled = vertexLayers,
                                     .shaderFree = shaderFree})
                        .HasValue());
        }

        ~NativeGraphFixture() {
            commandState.state.Complete();
            commandState.state.counterResult = VK_SUCCESS;
            (void)graph.BeginShutdown();
            (void)graph.PollDrain();
            encodedGraph = nullptr;
        }

        [[nodiscard]] std::array<std::uint64_t, 3> CreateBuffers(const bool initializeSource = true) {
            std::array<std::uint64_t, 3> result{};
            std::array<std::byte, 16> data{};
            for (std::size_t index = 0; index < result.size(); ++index) {
                const RenderBufferDescriptor descriptor{.byteSize = 16,
                                                        .usage = RenderBufferUsage::CopySource | RenderBufferUsage::CopyDestination,
                                                        .access = RenderBufferAccess::HostVisible};
                const auto plan = resources.QueryBufferMemoryCost(descriptor);
                REQUIRE(plan.HasValue());
                const auto created =
                    resources.CreateBuffer(descriptor,
                                           index == 0 && initializeSource ? std::span<const std::byte>{data} : std::span<const std::byte>{},
                                           TestSupport::PlacementFor(plan.Value(), index + 1));
                REQUIRE(created.HasValue());
                result[index] = created.Value();
            }
            return result;
        }

        void Bind(SubmissionTest::BufferGraph &packet, const std::array<std::uint64_t, 3> instances) {
            for (std::size_t index = 0; index < instances.size(); ++index)
                packet.instances[index].instance = instances[index];
        }
    };

}  // namespace Horo::Render::VulkanGraphTest
