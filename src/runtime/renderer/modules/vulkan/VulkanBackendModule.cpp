#include "VulkanBackendInternal.h"
#include "VulkanNativeRuntime.h"
#include "VulkanRenderBackendErrors.h"

#include <exception>
#include <format>

namespace Horo::Render {
    namespace {
        /** @brief Converts direct Vulkan creation into the same owned-handle-or-error contract as runtime-mediated creation. */
        template <typename Handle> Result<Handle> NativeCreation(const char *operation, VkResult status, Handle handle) {
            using Outcome = Result<Handle>;
            if (status != VK_SUCCESS)
                return Outcome::Failure(MakeError(VulkanBackendErrors::NativeCallFailed,
                                                  std::format("{} failed with VkResult {}.", operation, static_cast<int>(status))));
            if (!handle)
                return Outcome::Failure(MakeError(VulkanBackendErrors::NativeCallFailed, "Vulkan creation returned an empty handle."));
            return Outcome::Success(handle);
        }
    }  // namespace

    /** @copydoc IVulkanLoaderPort::CreateGraphicsInstance */
    Result<VkInstance> IVulkanLoaderPort::CreateGraphicsInstance(PFN_vkCreateInstance direct, const VkInstanceCreateInfo &info) {
        if (!direct)
            return Result<VkInstance>::Failure(MakeError(VulkanBackendErrors::EntryPointMissing, "vkCreateInstance"));
        VkInstance instance{};
        const auto created = direct(&info, nullptr, &instance);
        return NativeCreation("vkCreateInstance", created, instance);
    }

    /** @copydoc IVulkanLoaderPort::CreateGraphicsDevice */
    Result<VkDevice> IVulkanLoaderPort::CreateGraphicsDevice(PFN_vkCreateDevice direct, VkPhysicalDevice physical,
                                                             const VkDeviceCreateInfo &info) {
        if (!direct)
            return Result<VkDevice>::Failure(MakeError(VulkanBackendErrors::EntryPointMissing, "vkCreateDevice"));
        VkDevice device{};
        const auto created = direct(physical, &info, nullptr, &device);
        return NativeCreation("vkCreateDevice", created, device);
    }

    /** @copydoc IVulkanCommandPort::PollPresentationAvailability */
    Result<bool> IVulkanCommandPort::PollPresentationAvailability(FramebufferExtent) {
        return Result<bool>::Failure(MakeError(VulkanBackendErrors::PresentationUnsupported));
    }

    /** @copydoc IVulkanCommandPort::ResizePresentation */
    Result<void> IVulkanCommandPort::ResizePresentation(FramebufferExtent, PresentMode) {
        return Result<void>::Failure(MakeError(VulkanBackendErrors::PresentationUnsupported));
    }

    /** @copydoc IVulkanCommandPort::ObservePresentationOutput */
    Result<RenderPresentationOutput> IVulkanCommandPort::ObservePresentationOutput() const {
        return Result<RenderPresentationOutput>::Failure(MakeError(RenderPresentationErrors::OutputUnsupported));
    }

    /** @copydoc IVulkanLoaderPort::CreatePresentationSurface */
    Result<VkSurfaceKHR> IVulkanLoaderPort::CreatePresentationSurface(VkInstance) {
        return Result<VkSurfaceKHR>::Failure(MakeError(VulkanBackendErrors::PresentationUnsupported));
    }

    /** @copydoc IVulkanLoaderPort::DestroyPresentationSurface */
    void IVulkanLoaderPort::DestroyPresentationSurface(VkInstance, VkSurfaceKHR surface) noexcept {
        if (surface != VK_NULL_HANDLE)
            std::terminate();
    }

    /** @copydoc GetVulkanRenderBackendModuleInfo */
    const RenderBackendModuleInfo &GetVulkanRenderBackendModuleInfo() noexcept {
        static const RenderBackendModuleInfo info{
            .id = RenderBackendId{"vulkan"},
            .displayName = "Vulkan",
            .windowRequirements = {.presentation = RenderPresentationKind::Vulkan, .resizable = true, .highPixelDensity = true},
            .supportsInteractivePresentation = false,
        };
        return info;
    }

    /** @copydoc RegisterVulkanRenderBackend */
    Result<void> RegisterVulkanRenderBackend(RenderBackendRegistry &registry, IVulkanLoaderPort &loaderPort,
                                             Detail::VulkanEditorGraphicsBridge *editorBridge) {
        auto runtime = Detail::CreateVulkanNativeRuntime(loaderPort, editorBridge);
        if (!runtime)
            return Result<void>::Failure(MakeError(VulkanBackendErrors::PresentationInUse));
        return Detail::RegisterVulkanRenderBackendWithOwnedRuntimePort(registry, std::move(runtime));
    }

    /** @copydoc CreateVulkanAdapterDiscovery */
    std::unique_ptr<IRenderAdapterDiscovery> CreateVulkanAdapterDiscovery(IVulkanLoaderPort &loaderPort) {
        return Detail::CreateVulkanAdapterDiscoveryWithOwnedRuntimePort(Detail::CreateVulkanNativeRuntime(loaderPort));
    }
}  // namespace Horo::Render
