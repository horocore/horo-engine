#pragma once
/** @file OpenXRApplicationVulkanTestSupport.h
 * @brief Composes existing scripted dispatch with the real Vulkan resource, shader, and graph owners.
 */
#include "../renderer/VulkanShaderDispatchFixture.h"
#include "VulkanExternalGraphBackendTestSupport.h"
#include "support/OpenXRApplicationNativeScriptTestSupport.h"
#include "support/OpenXRApplicationNativeTestSupport.h"
#include "support/ShaderReflectionCookTestSupport.h"

#include <cstring>
#include <functional>
#include <utility>

namespace Horo::Tests::OpenXRApplication {
    /** @brief Keeps native shader callbacks alive until the real resource owner has retired all programs. */
    struct ShaderDriverScope final {
        Driver state;

        ShaderDriverScope() {
            REQUIRE(driver == nullptr);
            driver = &state;
            state.specializationCount = 0;
            state.admittedAttributeCounts = {1, 3};
            state.admittedUniformRanges = {1744, 64, 2640, 4096, 32};
        }

        ShaderDriverScope(const ShaderDriverScope &) = delete;
        ShaderDriverScope &operator=(const ShaderDriverScope &) = delete;

        ~ShaderDriverScope() {
            driver = nullptr;
        }
    };

    /** @brief Forwards frame-slot and uniform writes to the same graph/resource owner; WSI remains unavailable. */
    class GraphGraphicsPort final : public PreparedGraphicsPort {
    public:
        std::size_t multiviewUniformWrites{};
        std::size_t motionUniformWrites{};
        std::vector<std::array<float, 4>> multiviewTints;
        std::vector<std::array<float, 8>> comfortUniformWrites;
        std::function<Result<std::shared_ptr<Render::IResidentStereoCoverageReducer>>(
            const RenderNative::VulkanStereoCoveragePreparation &)>
            prepareColdReduction;

        explicit GraphGraphicsPort(Render::VulkanGraphTest::NativeGraphFixture &native) : native_(native) {}

        Result<RenderNative::VulkanGraphicsDevice> QueryGraphicsDevice() const override {
            auto device = PreparedGraphicsPort::QueryGraphicsDevice();
            if (device.HasError())
                return device;
            auto value = std::move(device).Value();
            value.device = OpenXR::NativeHandle<VkDevice>(1);
            value.graphicsQueue = native_.commandState.queues[0].native;
            value.graphicsFamily = native_.commandState.queues[0].family;
            return Result<RenderNative::VulkanGraphicsDevice>::Success(value);
        }

        Result<RenderNative::VulkanEditorDevice> QueryDevice() const override {
            auto device = PreparedGraphicsPort::QueryDevice();
            if (device.HasError())
                return device;
            auto value = std::move(device).Value();
            value.deviceResolver = &Render::VulkanGraphTest::GraphResolver;
            value.graphicsIdentity = native_.commandState.queues[0].identity;
            return Result<RenderNative::VulkanEditorDevice>::Success(std::move(value));
        }

        Result<RenderNative::VulkanFrameRetentionSlot> FrameSlot(const Render::FrameToken frame) const override {
            return native_.graph.FrameSlot(frame);
        }

        Result<bool> WasSubmissionAccepted(const Render::RenderTimelinePoint signal, const std::uint64_t deviceIncarnation) const override {
            return native_.graph.WasSubmissionAccepted(signal, deviceIncarnation);
        }

        Result<bool> SupportsGraphGpuDuration(Render::RenderQueueId queue) const override {
            return native_.graph.SupportsGraphGpuDuration(queue);
        }

        Result<bool> ArmGraphGpuDuration(Render::FrameToken frame, Render::RenderTimelinePoint signal) override {
            return native_.graph.ArmGraphGpuDuration(frame, signal);
        }

        void DisarmGraphGpuDuration(Render::FrameToken frame, Render::RenderTimelinePoint signal) noexcept override {
            native_.graph.DisarmGraphGpuDuration(frame, signal);
        }

        Result<RenderNative::VulkanGraphGpuDuration> ObserveGraphGpuDuration(Render::RenderTimelinePoint signal,
                                                                             std::uint64_t incarnation) override {
            return native_.graph.ObserveGraphGpuDuration(signal, incarnation);
        }

        bool SupportsStereoCoverageReadback() const noexcept override {
            return native_.graph.SupportsStereoCoverageReadback();
        }

        Result<bool> ReadCompletedStereoCoverage(const std::uint64_t instance, const Render::RenderTimelinePoint completion,
                                                 const std::span<std::byte> bytes) override {
            return native_.graph.ReadCompletedStereoCoverage(instance, completion, bytes);
        }

        bool SupportsStereoCoverageReduction(const Render::RenderQueueId queue) const noexcept override {
            return prepareColdReduction && queue == native_.commandState.queues[0].identity;
        }

        Result<std::shared_ptr<Render::IResidentStereoCoverageReducer>> PrepareStereoCoverageReduction(
            const RenderNative::VulkanStereoCoveragePreparation &request) override {
            return prepareColdReduction ? prepareColdReduction(request) : PreparedGraphicsPort::PrepareStereoCoverageReduction(request);
        }

        Result<void> WriteFrameBuffer(const Render::FrameToken frame, const std::uint64_t instance,
                                      const std::span<const std::byte> bytes) override {
            if (!native_.graph.CanWriteFrameInputs(frame))
                return Result<void>::Failure(MakeError(XR::XRErrors::OperationIncompatible));
            REQUIRE((bytes.size() == 1744 || bytes.size() == 64 || bytes.size() == 2640 || bytes.size() == 4096 || bytes.size() == 32));
            if (bytes.size() == 32) {
                auto &words = comfortUniformWrites.emplace_back();
                std::memcpy(words.data(), bytes.data(), bytes.size());
            }
            if (bytes.size() == 4096)
                ++motionUniformWrites;
            if (bytes.size() == 2640) {
                CHECK(std::ranges::all_of(bytes.subspan(2612, 12), [](const std::byte value) {
                    return value == std::byte{};
                }));
                auto &tint = multiviewTints.emplace_back();
                std::memcpy(tint.data(), bytes.data() + 2624, sizeof(tint));
                ++multiviewUniformWrites;
            }
            return native_.resources.WriteHostFrameBuffer(instance, bytes);
        }

        Result<void> PreparePrimaryOutput(const Render::FrameToken frame, const Render::PrimaryOutputAttachment output) override {
            if (!output.IsValid() || native_.graph.FrameSlot(frame).HasError())
                return Result<void>::Failure(MakeError(XR::XRErrors::OperationIncompatible));
            outputFrame_ = frame;
            output_.clearColor = output.clearColor;
            return Result<void>::Success();
        }

        Result<void> ExecuteGui(const Render::GuiCompositionRequest &request, RenderNative::IVulkanGuiEncoder &encoder) override {
            if (request.frame != outputFrame_)
                return Result<void>::Failure(MakeError(XR::XRErrors::IdentityStale));
            return native_.graph.ExecuteGui(request, output_, encoder);
        }

        Result<void> AttachDeviceChild(RenderNative::IVulkanEditorDeviceChild &child) override {
            if (child_)
                return Result<void>::Failure(MakeError(XR::XRErrors::OperationIncompatible));
            child_ = &child;
            return Result<void>::Success();
        }

        void DetachDeviceChild(RenderNative::IVulkanEditorDeviceChild &child) noexcept override {
            if (child_ == &child)
                child_ = nullptr;
        }

        void ReleaseDrainedChild() {
            if (child_)
                child_->ReleaseNative();
            child_ = nullptr;
        }

    private:
        Render::VulkanGraphTest::NativeGraphFixture &native_;
        RenderNative::IVulkanEditorDeviceChild *child_{};
        Render::FrameToken outputFrame_;
        // Same explicit scripted WSI tuple as VulkanGuiCommandTests, never physical presentation evidence.
        RenderNative::VulkanGuiOutput output_{OpenXR::NativeHandle<VkImage>(800),
                                              OpenXR::NativeHandle<VkImageView>(801),
                                              OpenXR::NativeHandle<VkSemaphore>(802),
                                              {8, 8},
                                              {},
                                              true};
    };

    struct ApplicationVulkanFixture final {
        ShaderDriverScope shader;
        Render::VulkanGraphTest::NativeGraphFixture native;
        GraphGraphicsPort port{native};

        explicit ApplicationVulkanFixture(bool timestamps = false) : native(true, timestamps) {
            native.resourceState.state.sizedAllocations = true;
            native.encoded.expectedIndexCount = 36;  // Canonical authored box from MakeHierarchyScene.
            VkPhysicalDeviceProperties properties{};
            auto &limits = properties.limits;
            limits.minUniformBufferOffsetAlignment = 16;
            limits.maxUniformBufferRange = 65536;
            limits.maxDescriptorSetUniformBuffers = 128;
            limits.maxDescriptorSetSampledImages = 128;
            limits.maxDescriptorSetSamplers = 128;
            limits.maxPerStageDescriptorUniformBuffers = 128;
            limits.maxPerStageDescriptorSampledImages = 128;
            limits.maxPerStageDescriptorSamplers = 128;
            limits.maxPerStageResources = 128;
            limits.maxBoundDescriptorSets = 4;
            limits.maxSamplerAllocationCount = 4096;
            REQUIRE(native.resources.InitializeShaders(properties, Render::RenderAdapterId{"vulkan:test"}, ::Resolve, 11, true).HasValue());
        }

        /** @brief Structurally admitted App multipass stages with no Layer output, never GPU execution evidence. */
        static std::vector<std::uint8_t> Code(const Render::ShaderStage stage) {
            const std::vector<std::uint32_t> words{0x07230203,
                                                   0x00010600,
                                                   0,
                                                   2,
                                                   0,
                                                   (5U << 16) | 15U,
                                                   stage == Render::ShaderStage::Vertex ? 0U : 4U,
                                                   1,
                                                   stage == Render::ShaderStage::Vertex ? 0x614d5356U : 0x614d5350U,
                                                   0x00006e69};
            const auto bytes = std::as_bytes(std::span{words});
            std::vector<std::uint8_t> result(bytes.size());
            std::ranges::transform(bytes, result.begin(), [](const std::byte value) {
                return std::to_integer<std::uint8_t>(value);
            });
            return result;
        }

        static ShaderCook::CookFixture Cook(const bool multiview) {
            const std::array stages{Render::ShaderArtifactStage{Render::ShaderStage::Vertex, "VSMain", Code(Render::ShaderStage::Vertex)},
                                    Render::ShaderArtifactStage{Render::ShaderStage::Fragment, "PSMain",
                                                                Code(Render::ShaderStage::Fragment)}};
            return ShaderCook::CookFixture{multiview ? ShaderCook::MultiviewEvidence() : ShaderCook::Evidence(), stages, multiview};
        }

        static ShaderCook::CookFixture CookComfort() {
            using enum Render::ShaderStage;
            const std::array stages{Render::ShaderArtifactStage{Vertex, "VSMain", Code(Vertex)},
                                    Render::ShaderArtifactStage{Fragment, "PSMain", Code(Fragment)}};
            return {ShaderCook::CookFixtureRole::XrComfort, ShaderCook::XrComfortEvidence(), stages};
        }

        static ShaderCook::CookFixture CookMotion() {
            const std::array stages{Render::ShaderArtifactStage{Render::ShaderStage::Vertex, "VSMain", Code(Render::ShaderStage::Vertex)},
                                    Render::ShaderArtifactStage{Render::ShaderStage::Fragment, "PSMain",
                                                                Code(Render::ShaderStage::Fragment)}};
            return ShaderCook::CookFixture{ShaderCook::CookFixtureRole::MultiviewMotion, ShaderCook::MultiviewMotionEvidence(), stages};
        }

        /** @brief Entry records for the injected shader dispatch, with no native shader execution claim. */
        static ShaderCook::CookFixture CookCoverage() {
            using namespace Render;
            const auto stage = [](ShaderStage type, std::string_view entry) {
                const std::uint32_t nameWords = static_cast<std::uint32_t>((entry.size() + 4) / 4);
                const std::array
                    words{0x07230203U, 0x00010600U, 0U, 2U, 0U, ((3 + nameWords) << 16) | 15U, type == ShaderStage::Vertex ? 0U : 4U, 1U};
                auto source = std::as_bytes(std::span{words});
                std::vector<std::uint8_t> bytes((words.size() + nameWords) * 4);
                std::ranges::transform(source, bytes.begin(), [](const std::byte value) {
                    return std::to_integer<std::uint8_t>(value);
                });
                std::ranges::copy(entry, bytes.begin() + source.size());
                return ShaderArtifactStage{type, std::string{entry}, std::move(bytes)};
            };
            const std::array stages{stage(ShaderStage::Vertex, "VSCoverage"), stage(ShaderStage::Fragment, "PSCoverage")};
            return {ShaderCook::CookFixtureRole::MultiviewCoverage, ShaderCook::MultiviewCoverageEvidence(), stages};
        }

        /** @brief Uses the shared canonical shadow role and unchanged scripted evidence; this is never native shader execution proof. */
        static ShaderCook::CookFixture CookShadow() {
            const std::array stages{Render::ShaderArtifactStage{Render::ShaderStage::Vertex, "VSMain", Code(Render::ShaderStage::Vertex)},
                                    Render::ShaderArtifactStage{Render::ShaderStage::Fragment, "PSMain",
                                                                Code(Render::ShaderStage::Fragment)}};
            return ShaderCook::CookFixture{ShaderCook::CookFixtureRole::Shadow, ShaderCook::ShadowEvidence(), stages};
        }
    };
}  // namespace Horo::Tests::OpenXRApplication
