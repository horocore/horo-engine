#pragma once

#include "VulkanGraphRuntime.h"
#include "VulkanMultiviewRuntime.h"
#include "VulkanReconstructionRuntime.h"
#include "VulkanRenderBackendErrors.h"
#include "VulkanStereoCoverageRuntime.h"
#include "VulkanVfxGpuRuntime.h"

#include <array>
#include <bit>
#include <thread>
#include <type_traits>

namespace Horo::Render::Detail {
    /** @brief One prevalidated whole-resource dependency; release/acquire masks differ but layouts match. */
    struct VulkanGraphBarrier {
        VkBufferMemoryBarrier2 buffer{.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2};
        VkImageMemoryBarrier2 image{.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
        bool texture{false};
    };

    /** @brief Exact native ownership role and discarded-access policy for a single barrier. */
    struct VulkanGraphBarrierOptions {
        std::uint32_t sourceFamily{VK_QUEUE_FAMILY_IGNORED};
        std::uint32_t destinationFamily{VK_QUEUE_FAMILY_IGNORED};
        bool release{false};
        bool acquire{false};
        bool discardPriorAccess{false};
        bool computeAvailable{false}; /**< Queried capability of every queue whose compute scope participates. */
        bool particleHandoff{false};  /**< Exact prepared particle inventory only; does not broaden generic external imports. */
    };

    /** @brief Creates one native dependency without native side effects. */
    [[nodiscard]] Result<VulkanGraphBarrier> TranslateVulkanGraphBarrier(const VulkanGraphResource &resource,
                                                                         const RenderGraphLogicalState &before,
                                                                         const RenderGraphLogicalState &after,
                                                                         const VulkanGraphBarrierOptions &options = {});

    struct VulkanGraphRuntime::Impl {
        /** @brief Reserves the fixed graph and canonical retention envelope before any frame admission. */
        [[nodiscard]] Result<void> ReserveStorage(std::span<const VulkanCommandQueue> queues, std::uint32_t frames);

        struct Pass {
            RenderGraphExecutionRange before;
            RenderGraphExecutionRange after;
            VulkanMaterialTarget vfxTarget;
            RenderGraphExecutionRange vfxDraws;
            VulkanPreparedReconstruction reconstruction;
            VulkanPreparedStereoCoverage coverageReduction;
            std::optional<std::size_t> materialRaster;
            VulkanPreparedUiPaint uiPaint;
        };

        struct Update {
            VulkanGraphResourceState *target{};
            VulkanGraphResourceState value;
        };

        struct Submission {
            VulkanCommandTicket ticket;
            VkSemaphore presentationSignal{};
            RenderQueueSubmission value;
            std::array<RenderTimelinePoint, RenderGraphSubmissionLimits::MaximumQueues> waits;
            RenderGraphExecutionRange passes;
            RenderGraphExecutionRange updates;
        };

        struct Dispatch {
            /** @brief Emits only an already admitted finite copy through this device's native dispatch.
             * @param command Current recorder. @param operation Validated copy. @param resident Exact admitted resource bindings.
             * @pre Every resource index and native descriptor was validated by the owning graph transaction.
             */
            void EncodeCopy(VkCommandBuffer command, const RenderGraphBufferCopy &operation,
                            std::span<const VulkanGraphResource> resident) const noexcept;
            /** @brief Emits a previously admitted whole-array color attachment without journal or retention mutation.
             * @param command Current recorder. @param operation Validated color work. @param resident Exact admitted bindings.
             */
            void EncodeColor(VkCommandBuffer command, const RenderGraphColorAttachment &operation,
                             std::span<const VulkanGraphResource> resident) const noexcept;
            /** @brief Emits a previously admitted normalized depth clear without journal or retention mutation.
             * @param command Current recorder. @param depth Validated depth work. @param resident Exact admitted bindings.
             */
            void EncodeDepthAttachment(VkCommandBuffer command, const RenderGraphDepthAttachment &depth,
                                       std::span<const VulkanGraphResource> resident) const noexcept;
            /** @brief Emits an admitted tightly packed whole RGBA8 upload through the existing native transfer command.
             * @param command Existing recording command. @param upload Validated closed upload.
             * @param resident Exact retained native resource bindings.
             */
            void EncodeTextureUpload(VkCommandBuffer command, const RenderGraphTextureUpload &upload,
                                     std::span<const VulkanGraphResource> resident) const noexcept;
            /** @brief Copies exact eye tiles and makes the completed coherent storage visible to the host. */
            void EncodeStereoCoverageCopy(VkCommandBuffer command, const RenderGraphStereoCoverageCopy &copy,
                                          std::span<const VulkanGraphResource> resident) const noexcept;
            /** @brief Copies a validated render color rectangle into tightly packed coherent staging. */
            void EncodeColorReadback(VkCommandBuffer command, const RenderGraphColorReadback &readback,
                                     std::span<const VulkanGraphResource> resident) const noexcept;
            /** @brief Records one color image transfer and its exact host visibility barrier. */
            void EncodeImageReadback(VkCommandBuffer command, VkImage image, VkBuffer buffer, std::span<const VkBufferImageCopy2> regions,
                                     VkDeviceSize bytes) const noexcept;
            PFN_vkCmdPipelineBarrier2 barrier{};
            PFN_vkCmdCopyBuffer2 copy{};
            PFN_vkCmdCopyBufferToImage2 copyImage{};
            PFN_vkCmdCopyImageToBuffer2 copyImageToBuffer{};
            PFN_vkCmdBeginRendering beginRendering{};
            PFN_vkCmdEndRendering endRendering{};
            PFN_vkCmdBindPipeline bindPipeline{};
            PFN_vkCmdBindDescriptorSets bindSets{};
            PFN_vkCmdBindVertexBuffers bindVertices{};
            PFN_vkCmdBindIndexBuffer bindIndex{};
            PFN_vkCmdSetViewport viewport{};
            PFN_vkCmdSetScissor scissor{};
            PFN_vkCmdDrawIndexed drawIndexed{};
        };

        Dispatch native;

        struct MaterialDraw {
            VulkanMaterialMesh mesh;
            const VulkanPreparedMaterialBinding *material{};
            std::uint32_t instances{1};
        };

        struct MaterialPass {
            VulkanMaterialTarget target;
            RenderMaterialExecutionRequest request;
            RenderGraphExecutionRange draws;
            RenderGraphExecutionRange barriers;
        };

        std::array<MaterialDraw, RenderGraphMaterialRaster::MaximumRetainedDraws> materialDraws;
        std::array<MaterialPass, RenderGraphMaterialRaster::MaximumRetainedPasses> materialPasses;
        std::size_t materialPassCount{};
        std::size_t materialDrawCount{};
        std::array<VulkanGraphResourceState *, RenderGraphLimits::HardMaxResources> materialPassStates;
        std::size_t materialPassStateCount{};
        VulkanMaterialTarget materialTarget;
        std::vector<MaterialDraw> vfxDraws; /**< Cold-reserved against the canonical whole-scene draw ceiling. */
        std::uint64_t deviceIncarnation{};
        VulkanCommandRuntime commands;
        VulkanVfxGpuRuntime vfxGpu;
        std::array<VulkanMultiviewRecorder, RenderGraphMultiview::MaximumPassesPerFrame> multiview;
        VulkanReconstructionRuntime reconstruction;
        VulkanStereoCoverageRuntime coverageReduction;
        std::size_t reconstructionPassCount{};
        static constexpr std::size_t MaximumUiPaintKernels = 8;
        std::array<std::weak_ptr<VulkanUiPaintCommands>, MaximumUiPaintKernels> uiPaintKernels;
        std::array<const VulkanUiPaintCommands *, MaximumUiPaintKernels> retainedUiPaintKernels{};
        std::size_t uiPaintDrawCount{};
        RenderGraphResourceId uiPaintNeutral;
        VulkanResourceRuntime *resources{};
        std::thread::id owner;
        bool shaderFree{false};
        std::vector<VulkanCommandQueue> queues;
        std::vector<VulkanGraphResource> bindings;
        std::vector<VulkanGraphResourceState> states;
        std::vector<const VulkanGraphResourceState *> identities;
        std::vector<bool> used;
        std::vector<bool> discarded;
        std::vector<Pass> passes;
        std::vector<VulkanGraphBarrier> barriers;
        std::vector<Update> updates;
        std::vector<Submission> submissions;
        std::vector<VulkanCommandRetention> retention;

        /** @brief Active-frame admission and terminal submission/shutdown state, owned together by the command runtime. */
        struct Lifecycle {
            FrameToken frame;
            RenderTimelinePoint timedSignal; /**< Single attempt-local measurement; no GUI tail or foreign graph can consume it. */
            VulkanCommandRetention *pins{};  /**< Same canonical retained owner shared by viewport and later GUI tail. */
            bool recorded{false};
            bool closing{false};
            bool failedSubmission{false};
            bool uploading{false}; /**< Owner-thread native map borrow; closing revokes admission before retirement. */
        };

        Lifecycle lifecycle;
        std::array<VulkanGuiSample, GuiCompositionPreparation::MaximumResources> guiSamples;
        std::array<VulkanGuiBuffer, GuiCompositionPreparation::MaximumResources> guiBuffers;

        struct GuiSamplePlan {
            RenderGraphExecutionRange before;
            RenderGraphExecutionRange after;
            bool upload{};
        };

        std::array<GuiSamplePlan, GuiCompositionPreparation::MaximumResources> guiPlans;
        RenderGraphExecutionRange guiBufferBarriers;
        RenderGraphExecutionRange guiExternalFinalBarriers;
        std::optional<RenderQueueSubmission> guiSubmission;
        std::array<RenderTimelinePoint, RenderGraphSubmissionLimits::MaximumQueues> guiWaits;
        std::array<GuiSampledResourceInstance, GuiCompositionPreparation::MaximumResources> guiIdentities;
        std::array<std::uint64_t, GuiCompositionPreparation::MaximumResources> guiBufferIdentities;
        std::size_t guiSampleCount{};
        std::size_t guiBufferCount{};
        std::array<VulkanGuiSampleBinding, GuiCompositionPreparation::MaximumResources> guiSampleBindings;
        std::array<VulkanGuiBufferBinding, GuiCompositionPreparation::MaximumResources> guiNativeBuffers;
        bool guiPrepared{};
        bool guiRecorded{};

        /** @brief Adds a GUI state transition using earlier recorded producers without publishing unsent state. */
        [[nodiscard]] Result<void> GuiState(const VulkanGraphResource &resource, RenderGraphLogicalState next,
                                            const RenderQueueSubmission &submission, bool requireContents);
        /** @brief Reads the most recent pending state, falling back to the canonical accepted state. */
        [[nodiscard]] const VulkanGraphResourceState &PendingState(const VulkanGraphResource &resource) const;
        /** @brief Encodes prepared uploads and whole-output GUI rendering into a borrowed canonical command. */
        [[nodiscard]] Result<void> EncodeGui(VkCommandBuffer command, const GuiCompositionRequest &request, const VulkanGuiOutput &output,
                                             IVulkanGuiEncoder &encoder);
        /** @brief Prepares bounded native GUI resources, with exact upload-before-sample ordering. */
        /** @brief Pins exact input buffers and synthesizes their current canonical tail barriers. */
        [[nodiscard]] Result<void> PrepareGuiBuffers(const GuiCompositionRequest &request);
        [[nodiscard]] Result<void> PrepareGuiResources(const GuiCompositionRequest &request);
        /** @brief Validates the exact admitted GUI identity before touching pre-ticket scratch or native commands. */
        [[nodiscard]] Result<void> ValidateGuiSubmission(const GuiCompositionRequest &request, const VulkanGuiOutput &output) const;
        /** @brief Plans acquired-image restoration after all GUI samples in the same tail transaction. */
        [[nodiscard]] Result<void> PrepareGuiFinalStates(const GuiCompositionRequest &request);

        /** @brief Stack-only suffix transaction; successful ticket admission transfers debt to the canonical abort owner. */
        struct GuiPreparationRollback final {
            GuiPreparationRollback(Impl &owner, VulkanCommandRetention &retention, std::size_t updates, std::size_t barriers,
                                   std::size_t resources, RenderGraphExecutionRange buffers, RenderGraphExecutionRange external)
                : graph(owner), pins(retention), updateCount(updates), barrierCount(barriers), resourceCount(resources),
                  bufferBarriers(buffers), externalBarriers(external) {}

            GuiPreparationRollback(const GuiPreparationRollback &) = delete;
            GuiPreparationRollback &operator=(const GuiPreparationRollback &) = delete;

            Impl &graph;
            VulkanCommandRetention &pins;
            const std::size_t updateCount;
            const std::size_t barrierCount;
            const std::size_t resourceCount;
            const RenderGraphExecutionRange bufferBarriers;
            const RenderGraphExecutionRange externalBarriers;
            bool committed{};
            /** @brief Restores only this unsent attempt's suffix and ranges, preserving prior scene state and pins. */
            ~GuiPreparationRollback() noexcept;
        };

        /** @brief Borrows the synchronous resolver to load optional material dispatch without copying or allocation. */
        template <typename Resolver> void LoadMaterialDispatch(VkDevice device, const Resolver &resolver) {
            if constexpr (std::is_null_pointer_v<Resolver>) {
                return;
            } else {
                if constexpr (std::is_pointer_v<Resolver>) {
                    if (resolver == nullptr)
                        return;
                }
                native.bindPipeline = std::bit_cast<PFN_vkCmdBindPipeline>(resolver(device, "vkCmdBindPipeline"));
                native.bindSets = std::bit_cast<PFN_vkCmdBindDescriptorSets>(resolver(device, "vkCmdBindDescriptorSets"));
                native.bindVertices = std::bit_cast<PFN_vkCmdBindVertexBuffers>(resolver(device, "vkCmdBindVertexBuffers"));
                native.bindIndex = std::bit_cast<PFN_vkCmdBindIndexBuffer>(resolver(device, "vkCmdBindIndexBuffer"));
                native.viewport = std::bit_cast<PFN_vkCmdSetViewport>(resolver(device, "vkCmdSetViewport"));
                native.scissor = std::bit_cast<PFN_vkCmdSetScissor>(resolver(device, "vkCmdSetScissor"));
                native.drawIndexed = std::bit_cast<PFN_vkCmdDrawIndexed>(resolver(device, "vkCmdDrawIndexed"));
            }
        }

        [[nodiscard]] Result<void> InitializeNativeDispatch(const VulkanGraphInitialization &);
        [[nodiscard]] Result<void> InitializeCommandOwners(const VulkanGraphInitialization &);
        [[nodiscard]] Result<RenderBackendDrainProgress> DrainOwners();
        void FinishDrained() noexcept;
        [[nodiscard]] Result<void> InitializeImportedState(const RenderGraphExecutionRequest &, std::size_t);
        [[nodiscard]] Result<void> PreserveImportedState(const RenderGraphExecutionRequest &, std::size_t);
        [[nodiscard]] Result<VulkanGraphBarrierOptions> TransitionOptions(const RenderGraphTransition &, bool, bool) const;
        [[nodiscard]] Result<void> ValidatePassUses(const RenderGraphExecutionRequest &, std::size_t) const;
        [[nodiscard]] Result<void> PrepareClassicWork(const RenderGraphExecutionRequest &, std::size_t, VulkanCommandRetention &);
        [[nodiscard]] Result<void> PrepareParticleWork(const RenderGraphExecutionRequest &, std::size_t);
        [[nodiscard]] Result<void> PrepareReconstruction(const RenderGraphExecutionRequest &, std::size_t pass,
                                                         const RenderGraphNativeReconstruction &, VulkanCommandRetention &);
        [[nodiscard]] Result<void> FinishPass(const RenderGraphExecutionRequest &, std::size_t);
        [[nodiscard]] Result<void> ValidateColor(const RenderGraphColorAttachment &, RenderQueueId);
        [[nodiscard]] Result<void> GpuAccess(bool cold) const;
        /** @brief Polls the selected queue timeline for this exact buffer's last native use. Caller admits owner and phase. */
        [[nodiscard]] Result<bool> ObserveBufferRetirement(std::uint64_t instance);
        /** @brief Returns typed busy when a prior reader/writer still retains this native buffer. */
        [[nodiscard]] Result<void> RequireBufferRetirement(std::uint64_t instance);
        [[nodiscard]] Result<void> ValidateGraphAdmission(const RenderGraphExecutionRequest &) const;
        [[nodiscard]] Result<void> ExecuteGraphCommands(const RenderGraphExecutionRequest &, RenderTimelinePoint timedSignal);
        [[nodiscard]] Result<void> RecordPass(VkCommandBuffer, VulkanCommandTicket, const RenderQueueSubmission &,
                                              const RenderGraphExecutionRequest &, std::size_t pass);
        [[nodiscard]] Result<void> Access(bool admission = true) const;
        [[nodiscard]] const VulkanCommandQueue *Queue(RenderQueueId id) const noexcept;
        [[nodiscard]] Result<void> Prepare(const RenderGraphExecutionRequest &request, VulkanCommandRetention &pins);
        [[nodiscard]] Result<void> InitialStates(const RenderGraphExecutionRequest &request);
        [[nodiscard]] Result<void> PreparePass(const RenderGraphExecutionRequest &request, std::size_t index, VulkanCommandRetention &pins);
        /** @brief Appends one exact transition and commits only its scratch logical state. */
        [[nodiscard]] Result<void> AppendTransition(const RenderGraphTransition &transition, bool release, bool acquire);
        [[nodiscard]] Result<void> PrepareTransitions(const RenderGraphExecutionRequest &request, const RenderGraphExecutionPass &pass,
                                                      bool releases);
        [[nodiscard]] Result<void> FinishParticleStates(const RenderGraphExecutionRequest &, std::size_t pass);
        /** @brief Validates exact foreign acquisition/final-state obligations before generic state initialization. */
        [[nodiscard]] Result<void> ValidateExternalAcquisition(const RenderGraphExecutionRequest &request, std::size_t index) const;
        /** @brief Prepares native post-producer release barriers from exact external acquisition evidence. */
        [[nodiscard]] Result<void> PrepareExternalReleases(const RenderGraphExecutionRequest &request,
                                                           const RenderGraphExecutionPass &pass);
        /** @brief Validates the whole-array native depth attachment before recording. */
        [[nodiscard]] Result<void> ValidateDepthAttachment(const RenderGraphDepthAttachment &depth, RenderQueueId queue);
        /** @brief Validates native copy roles, checked ranges and defined contents before recording. */
        [[nodiscard]] Result<void> ValidateBufferCopy(const RenderGraphBufferCopy &copy);
        /** @brief Validates native owned coverage texture and exact coherent staging bytes before encoding. */
        [[nodiscard]] Result<void> ValidateStereoCoverageCopy(const RenderGraphStereoCoverageCopy &copy);
        /** @brief Proves an exact resident image and staging buffer before publishing a color receipt. */
        [[nodiscard]] Result<void> ValidateColorReadback(const RenderGraphColorReadback &readback);
        /** @brief Checks exact native upload descriptors and defined source contents before recording.
         * @param upload Closed whole-base-level operation. @return Success or typed failure without persistent state mutation.
         */
        [[nodiscard]] Result<void> ValidateTextureUpload(const RenderGraphTextureUpload &upload);
        [[nodiscard]] Result<void> ValidateWorkload(const RenderGraphWorkload &workload, RenderQueueId queue);
        [[nodiscard]] Result<void> Record(const RenderGraphExecutionRequest &request, VulkanCommandRetention &pins,
                                          RenderTimelinePoint timedSignal);
        void Encode(VkCommandBuffer command, const RenderGraphWorkload &workload) const noexcept;
        void Barriers(VkCommandBuffer command, RenderGraphExecutionRange range) const noexcept;
        [[nodiscard]] Result<void> ValidateMaterialAdmission(const RenderMaterialExecutionRequest &request) const;
        [[nodiscard]] Result<void> RecordMaterial(const RenderMaterialExecutionRequest &request, VulkanCommandRetention &pins);
        [[nodiscard]] Result<void> PrepareMaterialTarget(const RenderMaterialExecutionRequest &request, VulkanCommandRetention &pins);
        /** @brief Captures existing same-device material and mesh identities without graph state mutation. */
        [[nodiscard]] Result<void> CaptureMaterialDraw(const RenderMaterialDrawInstance &, MaterialDraw &, const VulkanMaterialTarget &,
                                                       bool depthOnly, VulkanCommandRetention &);
        /** @brief Prepares a material raster pass using compiled graph barriers and resident resource provenance. */
        [[nodiscard]] Result<void> PrepareGraphMaterial(const RenderGraphExecutionRequest &, std::size_t pass,
                                                        const RenderGraphMaterialRaster &, VulkanCommandRetention &);
        /** @brief Prepares one exact native UI pass using its real graph-owned white sample and captured release lease. */
        [[nodiscard]] Result<void> PrepareUiPaint(const RenderGraphExecutionRequest &, std::size_t pass, const RenderGraphUiPaint &,
                                                  VulkanCommandRetention &);
        [[nodiscard]] Result<void> PrepareMaterialDraw(const RenderMaterialDrawInstance &source, MaterialDraw &draw,
                                                       const RenderQueueSubmission &submission, bool depthOnly,
                                                       VulkanCommandRetention &pins);
        [[nodiscard]] Result<void> PrepareMaterialResources(const VulkanPreparedMaterialBinding &material,
                                                            const RenderQueueSubmission &submission);
        [[nodiscard]] Result<void> PrepareMaterial(const RenderMaterialExecutionRequest &request, VulkanCommandRetention &pins);
        [[nodiscard]] Result<void> MaterialState(const VulkanGraphResource &resource, RenderGraphLogicalState next,
                                                 const RenderQueueSubmission &submission, bool requireContents);
        [[nodiscard]] Result<void> PrepareMaterialEntry(const RenderMaterialExecutionRequest &request, VulkanCommandRetention &pins);
        void EncodeMaterialPass(VkCommandBuffer command, const MaterialPass &pass) const noexcept;
        void EncodeMaterial(VkCommandBuffer command, const RenderMaterialExecutionRequest &request) const noexcept;
        /** @brief Captures exact published VFX draws into bounded per-pass native encoding scratch. */
        [[nodiscard]] Result<void> PrepareVfx(const RenderGraphExecutionRequest &request, std::size_t pass, VulkanCommandRetention &pins);
        /** @brief Admits exact instance/sample roles and prepares immutable constant state through the canonical graph owner. */
        [[nodiscard]] Result<void> PrepareVfxMaterialBindings(const MaterialBindingDescriptor &descriptor,
                                                              const VulkanPreparedMaterialBinding &material, const VfxPreparedDraw &source,
                                                              const VulkanMaterialTarget &target);
        /** @brief Validates one native material/mesh/instance generation before any command ticket is recorded. */
        [[nodiscard]] Result<MaterialDraw> PrepareVfxDraw(const RenderGraphExecutionRequest &request, const RenderGraphVfx &workload,
                                                          const VfxPreparedDraw &source, const VulkanMaterialTarget &target,
                                                          VulkanCommandRetention &pins);
        /** @brief Encodes one fully captured forward VFX pass through the existing pipeline and descriptor owner. */
        void EncodeVfx(VkCommandBuffer command, std::size_t pass) const noexcept;
        void Abort() noexcept;

        [[nodiscard]] static Error Invalid(const char *reason) {
            return MakeError(VulkanBackendErrors::ResourceRequestInvalid, reason);
        }

        [[nodiscard]] static Error Unsupported(const char *reason) {
            return MakeError(VulkanBackendErrors::UnsupportedOperation, reason);
        }
    };
}  // namespace Horo::Render::Detail
