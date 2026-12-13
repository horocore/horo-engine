#pragma once
/** @file OpenXRApplicationNativeTestSupport.h
 * @brief Scripted graphics-port facts for OpenXR binding and application lifecycle tests.
 */
#include "VulkanEditorGraphicsBridge.h"
#include "OpenXRNativeTestSupport.h"

namespace Horo::Tests::OpenXRApplication {
    namespace Native = Horo::XR::OpenXRInternal;
    namespace RenderNative = Horo::Render::Detail;

    /** @brief Supplies explicit prepared native facts only; unsupported recording methods fail rather than simulate completion. */
    class PreparedGraphicsPort : public RenderNative::IVulkanEditorGraphicsPort, public Render::IVulkanLoaderPort {
    public:
        std::array<std::string, 1> instanceExtensions{"VK_KHR_get_physical_device_properties2"};
        std::array<std::string, 1> deviceExtensions{"VK_KHR_external_memory"};
        bool available{true};
        bool presentationAvailable{true};
        std::uintptr_t deviceIdentity{3};
        std::uint64_t deviceIncarnation{1};

        Result<RenderNative::VulkanGraphicsDevice> QueryGraphicsDevice() const override {
            if (!available)
                return Result<RenderNative::VulkanGraphicsDevice>::Failure(MakeError(XR::XRErrors::OperationUnavailable));
            return Result<RenderNative::VulkanGraphicsDevice>::Success({.instance = OpenXR::NativeHandle<VkInstance>(2),
                                                                        .physical = OpenXR::NativeHandle<VkPhysicalDevice>(7),
                                                                        .device = OpenXR::NativeHandle<VkDevice>(deviceIdentity),
                                                                        .graphicsQueue = OpenXR::NativeHandle<VkQueue>(4),
                                                                        .incarnation = deviceIncarnation,
                                                                        .enabled = {{1, 3, 0}, instanceExtensions, deviceExtensions}});
        }

        Result<RenderNative::VulkanEditorDevice> QueryDevice() const override {
            using Outcome = Result<RenderNative::VulkanEditorDevice>;
            if (!presentationAvailable)
                return Outcome::Failure(MakeError(XR::XRErrors::OperationUnavailable));
            const auto graphics = QueryGraphicsDevice();
            if (graphics.HasError())
                return Outcome::Failure(graphics.ErrorValue());
            const auto &device = graphics.Value();
            return Outcome::Success({.instance = device.instance,
                                     .physical = device.physical,
                                     .device = device.device,
                                     .graphicsQueue = device.graphicsQueue,
                                     .graphicsFamily = device.graphicsFamily,
                                     .frames = 2,
                                     .outputFormat = VK_FORMAT_R8G8B8A8_UNORM,
                                     .enabled = device.enabled});
        }

        Result<RenderNative::VulkanGuiSampleBinding> BorrowSample(const Render::GuiSampledResourceInstance &) const override {
            return Result<RenderNative::VulkanGuiSampleBinding>::Failure(MakeError(XR::XRErrors::OperationUnavailable));
        }

        Result<RenderNative::VulkanFrameRetentionSlot> FrameSlot(Render::FrameToken) const override {
            return Result<RenderNative::VulkanFrameRetentionSlot>::Failure(MakeError(XR::XRErrors::OperationUnavailable));
        }

        Result<void> PreparePrimaryOutput(Render::FrameToken, Render::PrimaryOutputAttachment) override {
            return Unavailable();
        }

        Result<void> ExecuteGui(const Render::GuiCompositionRequest &, RenderNative::IVulkanGuiEncoder &) override {
            return Unavailable();
        }

        Result<void> WriteFrameBuffer(Render::FrameToken, std::uint64_t, std::span<const std::byte>) override {
            return Unavailable();
        }

        Result<bool> ObservePreparationBuffer(std::uint64_t) override {
            return Result<bool>::Failure(MakeError(XR::XRErrors::OperationUnavailable));
        }

        Result<void> WritePreparationUniform(std::uint64_t, std::span<const std::byte>) override {
            return Unavailable();
        }

        Result<bool> WasSubmissionAccepted(Render::RenderTimelinePoint, std::uint64_t) const override {
            return Result<bool>::Failure(MakeError(XR::XRErrors::OperationUnavailable));
        }

        Result<void> AttachDeviceChild(RenderNative::IVulkanEditorDeviceChild &) override {
            return Result<void>::Success();
        }

        void DetachDeviceChild(RenderNative::IVulkanEditorDeviceChild &) noexcept override {}

        Result<void> AcquireLoader() override {
            return Unavailable();
        }

        PFN_vkGetInstanceProcAddr GetInstanceProcAddr() noexcept override {
            return nullptr;
        }

        Result<std::vector<std::string>> RequiredPresentationExtensions() override {
            return Result<std::vector<std::string>>::Failure(MakeError(XR::XRErrors::OperationUnavailable));
        }

        Result<bool> SupportsPresentation(VkPhysicalDevice, std::uint32_t) override {
            return Result<bool>::Success(false);
        }

        Result<bool> IsDriverAllowed(const VkPhysicalDeviceProperties &) override {
            return Result<bool>::Success(false);
        }

        void ReleaseLoader() noexcept override {}

    private:
        static Result<void> Unavailable() {
            return Result<void>::Failure(MakeError(XR::XRErrors::OperationUnavailable));
        }
    };
}  // namespace Horo::Tests::OpenXRApplication
