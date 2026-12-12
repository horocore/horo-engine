#include "host/OpenXRVulkanEnable2Dispatch.h"

#include "Horo/XR/XRErrors.h"

#include <bit>
#include <format>
#include <type_traits>

namespace Horo::XR::OpenXRInternal {
    namespace {
        /** @brief Preserves the official runtime and Vulkan results at the selected graphics boundary. */
        Error NativeFailure(const char *operation, XrResult xr, VkResult vk = VK_SUCCESS) {
            return MakeError(XRErrors::OperationUnavailable,
                             std::format("{} failed (OpenXR {}, Vulkan {})", operation, static_cast<int>(xr), static_cast<int>(vk)));
        }
    }  // namespace

    /** @copydoc OpenXRVulkanEnable2Dispatch::Resolve */
    Result<OpenXRVulkanEnable2Dispatch> OpenXRVulkanEnable2Dispatch::Resolve(XrInstance instance, XrSystemId system,
                                                                             NativeOpenXRDispatch dispatch) {
        using Outcome = Result<OpenXRVulkanEnable2Dispatch>;
        if (!dispatch.getProc || instance == XR_NULL_HANDLE || system == XR_NULL_SYSTEM_ID)
            return Outcome::Failure(MakeError(XRErrors::OperationInvalid));
        const auto resolve = [&](auto &function, const char *name) -> Result<void> {
            PFN_xrVoidFunction address{};
            const auto status = dispatch.getProc(instance, name, &address);
            if (status != XR_SUCCESS)
                return Result<void>::Failure(NativeFailure(name, status));
            if (!address)
                return Result<void>::Failure(MakeError(XRErrors::LoaderIncompatible, name));
            function = std::bit_cast<std::remove_reference_t<decltype(function)>>(address);
            return Result<void>::Success();
        };
        OpenXRVulkanEnable2Dispatch runtime;
        PFN_xrGetVulkanGraphicsRequirements2KHR requirements{};
        if (const auto ready = resolve(requirements, "xrGetVulkanGraphicsRequirements2KHR"); ready.HasError())
            return Outcome::Failure(ready.ErrorValue());
        if (const auto ready = resolve(runtime.createInstance_, "xrCreateVulkanInstanceKHR"); ready.HasError())
            return Outcome::Failure(ready.ErrorValue());
        if (const auto ready = resolve(runtime.selectDevice_, "xrGetVulkanGraphicsDevice2KHR"); ready.HasError())
            return Outcome::Failure(ready.ErrorValue());
        if (const auto ready = resolve(runtime.createDevice_, "xrCreateVulkanDeviceKHR"); ready.HasError())
            return Outcome::Failure(ready.ErrorValue());
        const auto queried = requirements(instance, system, &runtime.requirements_);
        if (queried != XR_SUCCESS)
            return Outcome::Failure(NativeFailure("xrGetVulkanGraphicsRequirements2KHR", queried));
        const auto &range = runtime.requirements_;
        if (range.type != XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR || range.next || XR_VERSION_MAJOR(range.minApiVersionSupported) == 0 ||
            range.minApiVersionSupported > range.maxApiVersionSupported)
            return Outcome::Failure(MakeError(XRErrors::OperationInvalid));
        runtime.instance_ = instance;
        runtime.system_ = system;
        runtime.dispatch_ = dispatch;
        return Outcome::Success(runtime);
    }

    /** @copydoc OpenXRVulkanEnable2Dispatch::Matches */
    bool OpenXRVulkanEnable2Dispatch::Matches(XrInstance instance, XrSystemId system, NativeOpenXRDispatch dispatch) const noexcept {
        return instance_ == instance && system_ == system && dispatch_.getProc == dispatch.getProc;
    }

    /** @copydoc OpenXRVulkanEnable2Dispatch::CreateInstance */
    Result<VkInstance> OpenXRVulkanEnable2Dispatch::CreateInstance(const OpenXRVulkanLoader &loader,
                                                                   const VkInstanceCreateInfo &info) const {
        using Outcome = Result<VkInstance>;
        if (!loader.resolve || !loader.destroyInstance)
            return Outcome::Failure(MakeError(XRErrors::LoaderIncompatible));
        const XrVulkanInstanceCreateInfoKHR
            request{XR_TYPE_VULKAN_INSTANCE_CREATE_INFO_KHR, nullptr, system_, 0, loader.resolve, &info, nullptr};
        VkResult vk{VK_ERROR_INITIALIZATION_FAILED};
        VkInstance vulkanInstance{};
        const auto xr = createInstance_(instance_, &request, &vulkanInstance, &vk);
        if (xr == XR_SUCCESS && vk == VK_SUCCESS && vulkanInstance)
            return Outcome::Success(vulkanInstance);
        if (XR_SUCCEEDED(xr) && vk == VK_SUCCESS && vulkanInstance)
            loader.destroyInstance(vulkanInstance, nullptr);
        return Outcome::Failure(NativeFailure("xrCreateVulkanInstanceKHR", xr, vk));
    }

    /** @copydoc OpenXRVulkanEnable2Dispatch::SelectPhysicalDevice */
    Result<VkPhysicalDevice> OpenXRVulkanEnable2Dispatch::SelectPhysicalDevice(VkInstance instance) const {
        using Outcome = Result<VkPhysicalDevice>;
        if (!instance)
            return Outcome::Failure(MakeError(XRErrors::OperationInvalid));
        const XrVulkanGraphicsDeviceGetInfoKHR selection{XR_TYPE_VULKAN_GRAPHICS_DEVICE_GET_INFO_KHR, nullptr, system_, instance};
        VkPhysicalDevice physical{};
        const auto xr = selectDevice_(instance_, &selection, &physical);
        return xr == XR_SUCCESS && physical ? Outcome::Success(physical)
                                            : Outcome::Failure(NativeFailure("xrGetVulkanGraphicsDevice2KHR", xr));
    }

    /** @copydoc OpenXRVulkanEnable2Dispatch::CreateDevice */
    Result<VkDevice> OpenXRVulkanEnable2Dispatch::CreateDevice(const OpenXRVulkanLoader &loader, VkPhysicalDevice physical,
                                                               const VkDeviceCreateInfo &info) const {
        using Outcome = Result<VkDevice>;
        if (!loader.resolve || !loader.destroyDevice || !physical)
            return Outcome::Failure(MakeError(XRErrors::LoaderIncompatible));
        const XrVulkanDeviceCreateInfoKHR
            request{XR_TYPE_VULKAN_DEVICE_CREATE_INFO_KHR, nullptr, system_, 0, loader.resolve, physical, &info, nullptr};
        VkResult vk{VK_ERROR_INITIALIZATION_FAILED};
        VkDevice device{};
        const auto xr = createDevice_(instance_, &request, &device, &vk);
        if (xr == XR_SUCCESS && vk == VK_SUCCESS && device)
            return Outcome::Success(device);
        if (XR_SUCCEEDED(xr) && vk == VK_SUCCESS && device)
            loader.destroyDevice(device, nullptr);
        return Outcome::Failure(NativeFailure("xrCreateVulkanDeviceKHR", xr, vk));
    }
}  // namespace Horo::XR::OpenXRInternal
