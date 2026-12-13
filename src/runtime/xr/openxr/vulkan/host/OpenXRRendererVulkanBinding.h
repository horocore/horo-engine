#pragma once

/** @file OpenXRRendererVulkanBinding.h @brief Surface-independent binding to the canonical runtime-selected Vulkan renderer. */

#include "OpenXRNativeSession.h"
#include "OpenXRVulkanEnable2Dispatch.h"
#include "VulkanEditorGraphicsBridge.h"

#include <optional>

namespace Horo::XR::OpenXRInternal {
    /** @brief Mediates creation through OpenXR while the Vulkan backend owns all resulting Vulkan objects.
     * @details Retain this port and its graphics bridge through renderer shutdown. Retire the native session before the
     * Vulkan backend, then close the OpenXR discovery owner. All calls use the same render-capable control lane.
     */
    class OpenXRRendererVulkanBinding final : public IOpenXRGraphicsBinding, public Render::IVulkanLoaderPort {
    public:
        /** @brief Retains the selected loader and canonical backend attachment point without native allocation.
         * @param loader Exact native loader entry points.
         * @param graphics Canonical backend attachment point, retained until renderer shutdown.
         * @param policy Host-selected API policy. Only the shader-free qualification composition opts into Vulkan 1.2.
         */
        OpenXRRendererVulkanBinding(OpenXRVulkanLoader loader, Render::Detail::VulkanEditorGraphicsBridge &graphics,
                                    Render::VulkanHostApiPolicy policy = Render::VulkanHostApiPolicy::Core13) noexcept;

        /** @brief Captures the live discovery system and its verified immutable Vulkan API interval before backend initialization. */
        [[nodiscard]] Result<void> SelectRuntime(const NativeDiscoveryBorrow &owner);

        /** @brief Borrows the exact stable Vulkan binding from the current unpublished session.
         * @return Renderer-generation-fenced binding valid only through the session's explicit retirement.
         */
        [[nodiscard]] Result<const XrGraphicsBindingVulkan2KHR *> BorrowPreparedBinding() const;
        /** @brief Reads the application's Vulkan API on the exact prepared renderer device.
         * @return Verified API version, or a stale error after the matching session or device has retired.
         */
        [[nodiscard]] Result<Render::VulkanApiVersion> PreparedGraphicsApi() const;

        [[nodiscard]] const char *RequiredExtension() const noexcept override;
        [[nodiscard]] Result<void> ValidatePreparation() const override;
        [[nodiscard]] Result<void> Validate(const XRSessionId &candidate) const override;
        [[nodiscard]] Result<const XrBaseInStructure *> Prepare(XrInstance instance, XrSystemId system,
                                                                NativeOpenXRDispatch dispatch) override;
        void Release() noexcept override;

        [[nodiscard]] Result<void> AcquireLoader() override;
        [[nodiscard]] PFN_vkGetInstanceProcAddr GetInstanceProcAddr() noexcept override;
        [[nodiscard]] Result<std::vector<std::string>> RequiredPresentationExtensions() override;
        [[nodiscard]] Result<Render::VulkanHostGraphicsRequirements> RequiredGraphicsRequirements() override;
        [[nodiscard]] Result<VkInstance> CreateGraphicsInstance(PFN_vkCreateInstance direct, const VkInstanceCreateInfo &info) override;
        [[nodiscard]] Result<bool> AcceptPhysicalDevice(VkInstance instance, VkPhysicalDevice physical) override;
        [[nodiscard]] Result<VkDevice> CreateGraphicsDevice(PFN_vkCreateDevice direct, VkPhysicalDevice physical,
                                                            const VkDeviceCreateInfo &info) override;
        [[nodiscard]] Result<bool> SupportsPresentation(VkPhysicalDevice device, std::uint32_t family) override;
        [[nodiscard]] Result<bool> IsDriverAllowed(const VkPhysicalDeviceProperties &properties) override;
        void ReleaseLoader() noexcept override;

    private:
        /** @brief Immutable facts borrowed before the Vulkan device bootstrap. */
        struct RuntimeSelection final {
            OpenXRVulkanEnable2Dispatch dispatch;
            Render::VulkanHostGraphicsRequirements requirements;
        };

        /** @brief Canonical Vulkan graphics authority retained only while the matching XR session owns the binding. */
        struct BoundGraphics final {
            const Render::Detail::IVulkanEditorGraphicsPort *port{};
            VkQueue queue{};
            std::uint64_t incarnation{};
        };

        /** @brief Checks the caller lane before consulting the borrowed loader lease. */
        [[nodiscard]] bool HasLoader() const noexcept;
        /** @brief Observes only the canonical renderer owner and any already-bound device generation. */
        [[nodiscard]] Result<Render::Detail::VulkanGraphicsDevice> ObserveGraphics() const;

        const OpenXRVulkanLoader loader_;
        Render::Detail::VulkanEditorGraphicsBridge &graphics_;
        const Render::VulkanHostApiPolicy policy_;
        const std::thread::id lane_{std::this_thread::get_id()};
        std::optional<RuntimeSelection> runtime_;
        VkInstance vulkanInstance_{};
        VkPhysicalDevice physical_{};
        VkDevice device_{};
        std::optional<BoundGraphics> bound_;
        XrGraphicsBindingVulkan2KHR binding_{XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR};
        bool acquired_{};
    };
}  // namespace Horo::XR::OpenXRInternal
