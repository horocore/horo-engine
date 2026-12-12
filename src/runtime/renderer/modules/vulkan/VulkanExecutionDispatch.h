#pragma once

/** @file VulkanExecutionDispatch.h @brief Device-local feature chains and dispatch for the selected Vulkan API route. */

#include "VulkanBackendInternal.h"

namespace Horo::Render::Detail {
    /** @brief Keeps either the core or the KHR query/enable chain alive through one native call. */
    class VulkanExecutionFeatureChain final {
    public:
        explicit VulkanExecutionFeatureChain(const VulkanExecutionRoute route, const VulkanRequiredFeatures enabled = {},
                                             const bool vertexLayer = false, const bool shaderDemote = false,
                                             const bool maintenance = false) noexcept
            : shaderFree_(route == VulkanExecutionRoute::ShaderFree12Khr) {
            core12_.timelineSemaphore = enabled.timelineSemaphore;
            if (shaderFree_) {
                core12_.pNext = &dynamic_;
                dynamic_.pNext = &synchronization_;
                dynamic_.dynamicRendering = enabled.dynamicRendering;
                synchronization_.synchronization2 = enabled.synchronization2;
            } else {
                core12_.pNext = &core13_;
                core12_.shaderOutputLayer = vertexLayer;
                core13_.pNext = maintenance ? &maintenance_ : nullptr;
                core13_.dynamicRendering = enabled.dynamicRendering;
                core13_.synchronization2 = enabled.synchronization2;
                core13_.shaderDemoteToHelperInvocation = shaderDemote;
                maintenance_.swapchainMaintenance1 = maintenance && enabled.AreAvailable();
            }
        }

        VulkanExecutionFeatureChain(const VulkanExecutionFeatureChain &) = delete;
        VulkanExecutionFeatureChain &operator=(const VulkanExecutionFeatureChain &) = delete;

        /** @brief First structure for either VkDeviceCreateInfo or VkPhysicalDeviceFeatures2. */
        [[nodiscard]] void *Head() noexcept {
            return &core12_;
        }

        /** @brief Reads the explicitly queried or enabled features for the chosen command route. */
        [[nodiscard]] VulkanRequiredFeatures Required() const noexcept {
            return {.dynamicRendering = (shaderFree_ ? dynamic_.dynamicRendering : core13_.dynamicRendering) == VK_TRUE,
                    .synchronization2 = (shaderFree_ ? synchronization_.synchronization2 : core13_.synchronization2) == VK_TRUE,
                    .timelineSemaphore = core12_.timelineSemaphore == VK_TRUE};
        }

        [[nodiscard]] bool VertexLayer() const noexcept {
            return core12_.shaderOutputLayer == VK_TRUE;
        }

        [[nodiscard]] bool ShaderDemote() const noexcept {
            return core13_.shaderDemoteToHelperInvocation == VK_TRUE;
        }

        [[nodiscard]] bool Maintenance() const noexcept {
            return maintenance_.swapchainMaintenance1 == VK_TRUE;
        }

    private:
        const bool shaderFree_;
        VkPhysicalDeviceVulkan12Features core12_{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
        VkPhysicalDeviceVulkan13Features core13_{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        VkPhysicalDeviceDynamicRenderingFeaturesKHR dynamic_{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR};
        VkPhysicalDeviceSynchronization2FeaturesKHR synchronization_{.sType =
                                                                         VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES_KHR};
        VkPhysicalDeviceSwapchainMaintenance1FeaturesEXT maintenance_{
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_EXT};
    };

    /** @brief Resolves promoted commands only through their admitted spelling for this device. */
    [[nodiscard]] inline PFN_vkVoidFunction ResolveVulkanExecutionCommand(PFN_vkGetDeviceProcAddr resolver, VkDevice device,
                                                                          VulkanExecutionRoute route, const char *name) {
        if (route == VulkanExecutionRoute::ShaderFree12Khr) {
            constexpr std::array aliases{
                std::pair{"vkCmdBeginRendering", "vkCmdBeginRenderingKHR"},
                std::pair{"vkCmdEndRendering", "vkCmdEndRenderingKHR"},
                std::pair{"vkCmdPipelineBarrier2", "vkCmdPipelineBarrier2KHR"},
                std::pair{"vkQueueSubmit2", "vkQueueSubmit2KHR"},
                std::pair{"vkCmdWriteTimestamp2", "vkCmdWriteTimestamp2KHR"},
                std::pair{"vkCmdCopyBuffer2", "vkCmdCopyBuffer2KHR"},
                std::pair{"vkCmdCopyBufferToImage2", "vkCmdCopyBufferToImage2KHR"},
                std::pair{"vkCmdCopyImageToBuffer2", "vkCmdCopyImageToBuffer2KHR"},
            };
            const auto mapped = std::ranges::find_if(aliases, [name](const auto &alias) {
                return alias.first == std::string_view{name};
            });
            if (mapped != aliases.end())
                name = mapped->second;
        }
        return resolver(device, name);
    }
}  // namespace Horo::Render::Detail
