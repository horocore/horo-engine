#pragma once

/** @file OpenXRVulkanEnable2Binding.h
 * @brief Private runtime-selected Vulkan graphics binding for a standalone OpenXR owner.
 */

#include "OpenXRHostBindings.h"

#include <thread>
#include <vulkan/vulkan.h>

// The OpenXR platform header consumes the Vulkan declarations above.
#include <openxr/openxr_platform.h>

namespace Horo::XR::OpenXRInternal {
    /** @brief Exact Vulkan loader functions supplied by the selected host, retained across binding retirement. */
    struct OpenXRVulkanLoader final {
        PFN_vkGetInstanceProcAddr resolve{};
        PFN_vkDestroyInstance destroyInstance{};
        PFN_vkDestroyDevice destroyDevice{};
    };

    /** @brief Bounded result of testing the renderer's Vulkan 1.3 baseline on the selected XR system. */
    enum class OpenXRVulkan13Outcome {
        Unavailable,
        RuntimeApiUnsupported,
        PhysicalDeviceUnsupported,
        RendererFeaturesUnsupported,
        ProbeFailed,
        DeviceCreated
    };

    /** @brief OpenXR-reported Vulkan version interval and outcome, without native handles. */
    struct OpenXRVulkan13Observation final {
        XrVersion minimum{};
        XrVersion maximum{};
        OpenXRVulkan13Outcome outcome{OpenXRVulkan13Outcome::Unavailable};
    };

    /** @brief Owns an instance and graphics queue created through XR_KHR_vulkan_enable2 without a window surface. */
    class OpenXRVulkanEnable2Binding final : public IOpenXRGraphicsBinding {
    public:
        /** @brief Captures one Vulkan loader on the control lane without creating native resources.
         * @param loader Exact borrowed loader dispatch, valid until the binding is retired.
         */
        explicit OpenXRVulkanEnable2Binding(OpenXRVulkanLoader loader) noexcept;
        /** @brief Requires native session retirement before releasing the binding. */
        ~OpenXRVulkanEnable2Binding() override;
        OpenXRVulkanEnable2Binding(const OpenXRVulkanEnable2Binding &) = delete;
        OpenXRVulkanEnable2Binding &operator=(const OpenXRVulkanEnable2Binding &) = delete;

        /** @brief Tests explicit dynamic rendering, synchronization2 and timeline-semaphore enablement through this runtime.
         * @param instance Selected live OpenXR instance.
         * @param system The exact discovered system on that instance.
         * @param dispatch Borrowed resolver from the verified loader.
         * @return Observed Vulkan interval and the terminal admission outcome. All Vulkan objects are retired before returning.
         * @pre Owner lane, before session graphics binding. This probe cannot publish a session or frame.
         */
        [[nodiscard]] OpenXRVulkan13Observation ProbeVulkan13(XrInstance instance, XrSystemId system, NativeOpenXRDispatch dispatch) const;

        /** @copydoc IOpenXRGraphicsBinding::RequiredExtension */
        [[nodiscard]] const char *RequiredExtension() const noexcept override;
        /** @copydoc IOpenXRGraphicsBinding::ValidatePreparation */
        [[nodiscard]] Result<void> ValidatePreparation() const override;
        /** @copydoc IOpenXRGraphicsBinding::Validate */
        [[nodiscard]] Result<void> Validate(const XRSessionId &candidate) const override;
        /** @copydoc IOpenXRGraphicsBinding::Prepare */
        [[nodiscard]] Result<const XrBaseInStructure *> Prepare(XrInstance instance, XrSystemId system,
                                                                NativeOpenXRDispatch dispatch) override;
        /** @copydoc IOpenXRGraphicsBinding::Release */
        void Release() noexcept override;

    private:
        const OpenXRVulkanLoader loader_;
        const std::thread::id lane_{std::this_thread::get_id()};
        XrGraphicsBindingVulkan2KHR binding_{XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR};
    };
}  // namespace Horo::XR::OpenXRInternal
