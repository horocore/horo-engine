#pragma once

/** @file OpenXRVulkanEnable2Dispatch.h @brief Official Vulkan-enable2 dispatch bound to one discovered OpenXR system. */

#include "OpenXRVulkanEnable2Binding.h"

namespace Horo::XR::OpenXRInternal {
    /** @brief Synchronous creation bridge for a caller-owned Vulkan instance and device. */
    class OpenXRVulkanEnable2Dispatch final {
    public:
        /** @brief Resolves the selected runtime's instance-scoped enable2 functions and exact API interval.
         * @pre The caller owns and retains this live OpenXR instance and the verified resolver on its control lane.
         */
        [[nodiscard]] static Result<OpenXRVulkanEnable2Dispatch> Resolve(XrInstance instance, XrSystemId system,
                                                                         NativeOpenXRDispatch dispatch);

        /** @brief Returns the queried API interval from this exact instance and system. */
        [[nodiscard]] const XrGraphicsRequirementsVulkan2KHR &Requirements() const noexcept {
            return requirements_;
        }

        /** @brief Checks whether session creation is still using the same discovered owner. */
        [[nodiscard]] bool Matches(XrInstance instance, XrSystemId system, NativeOpenXRDispatch dispatch) const noexcept;

        /** @brief Forwards the caller's full instance create info and transfers a valid successful handle.
         * @pre The Vulkan loader remains usable through instance retirement. Failed creation retains no Vulkan object here.
         */
        [[nodiscard]] Result<VkInstance> CreateInstance(const OpenXRVulkanLoader &loader, const VkInstanceCreateInfo &info) const;

        /** @brief Returns the selected runtime's exact physical device for the supplied live Vulkan instance. */
        [[nodiscard]] Result<VkPhysicalDevice> SelectPhysicalDevice(VkInstance instance) const;

        /** @brief Forwards complete device create info and transfers a valid successful handle.
         * @pre Physical device came from SelectPhysicalDevice; the caller owns the instance and loader through retirement.
         */
        [[nodiscard]] Result<VkDevice> CreateDevice(const OpenXRVulkanLoader &loader, VkPhysicalDevice physical,
                                                    const VkDeviceCreateInfo &info) const;

    private:
        OpenXRVulkanEnable2Dispatch() = default;

        XrInstance instance_{XR_NULL_HANDLE};
        XrSystemId system_{XR_NULL_SYSTEM_ID};
        NativeOpenXRDispatch dispatch_{};
        XrGraphicsRequirementsVulkan2KHR requirements_{XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR};
        PFN_xrCreateVulkanInstanceKHR createInstance_{};
        PFN_xrGetVulkanGraphicsDevice2KHR selectDevice_{};
        PFN_xrCreateVulkanDeviceKHR createDevice_{};
    };
}  // namespace Horo::XR::OpenXRInternal
