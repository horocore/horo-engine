#include "host/OpenXRRendererVulkanBinding.h"

#include "Horo/Foundation/Assertions.h"
#include "Horo/XR/XRErrors.h"
#include "VulkanRenderBackendErrors.h"

#include <algorithm>
#include <string_view>
#include <utility>

namespace Horo::XR::OpenXRInternal {
    namespace {
        /** @brief Converts the OpenXR wire version to the backend's native-neutral inclusive interval. */
        Render::VulkanApiVersion VulkanVersion(XrVersion version) noexcept {
            return {XR_VERSION_MAJOR(version), XR_VERSION_MINOR(version), XR_VERSION_PATCH(version)};
        }
    }  // namespace

    /** @copydoc OpenXRRendererVulkanBinding::OpenXRRendererVulkanBinding */
    OpenXRRendererVulkanBinding::OpenXRRendererVulkanBinding(OpenXRVulkanLoader loader,
                                                             Render::Detail::VulkanEditorGraphicsBridge &graphics,
                                                             Render::VulkanHostApiPolicy policy) noexcept
        : loader_(loader), graphics_(graphics), policy_(policy) {}

    /** @copydoc OpenXRRendererVulkanBinding::SelectRuntime */
    Result<void> OpenXRRendererVulkanBinding::SelectRuntime(const NativeDiscoveryBorrow &owner) {
        if (lane_ != std::this_thread::get_id() || runtime_)
            return Result<void>::Failure(MakeError(XRErrors::OperationIncompatible));
        if (std::ranges::none_of(owner.enabledExtensions, [](const char *name) {
            return name && std::string_view{name} == XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME;
        }))
            return Result<void>::Failure(MakeError(XRErrors::LoaderIncompatible));
        auto dispatch = OpenXRVulkanEnable2Dispatch::Resolve(owner.instance, owner.system, {owner.getProc});
        if (dispatch.HasError())
            return Result<void>::Failure(dispatch.ErrorValue());
        const auto &range = dispatch.Value().Requirements();
        auto requirements =
            Render::VulkanHostGraphicsRequirements::Create({}, {},
                                                           Render::VulkanHostApiRange{VulkanVersion(range.minApiVersionSupported),
                                                                                      VulkanVersion(range.maxApiVersionSupported)},
                                                           policy_);
        if (requirements.HasError())
            return Result<void>::Failure(requirements.ErrorValue());
        runtime_.emplace(RuntimeSelection{std::move(dispatch).Value(), std::move(requirements).Value()});
        return Result<void>::Success();
    }

    /** @copydoc IOpenXRGraphicsBinding::RequiredExtension */
    const char *OpenXRRendererVulkanBinding::RequiredExtension() const noexcept {
        return XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME;
    }

    /** @copydoc IOpenXRGraphicsBinding::ValidatePreparation */
    Result<void> OpenXRRendererVulkanBinding::ValidatePreparation() const {
        const auto observed = ObserveGraphics();
        return observed.HasError() ? Result<void>::Failure(observed.ErrorValue()) : Result<void>::Success();
    }

    /** @copydoc OpenXRRendererVulkanBinding::BorrowPreparedBinding */
    Result<const XrGraphicsBindingVulkan2KHR *> OpenXRRendererVulkanBinding::BorrowPreparedBinding() const {
        using Outcome = Result<const XrGraphicsBindingVulkan2KHR *>;
        if (!HasLoader() || !bound_)
            return Outcome::Failure(MakeError(XRErrors::CapabilityStale));
        if (auto current = ValidatePreparation(); current.HasError())
            return Outcome::Failure(current.ErrorValue());
        return Outcome::Success(&binding_);
    }

    /** @copydoc OpenXRRendererVulkanBinding::PreparedGraphicsApi */
    Result<Render::VulkanApiVersion> OpenXRRendererVulkanBinding::PreparedGraphicsApi() const {
        using Outcome = Result<Render::VulkanApiVersion>;
        if (!HasLoader() || !bound_)
            return Outcome::Failure(MakeError(XRErrors::CapabilityStale));
        const auto device = ObserveGraphics();
        if (device.HasError())
            return Outcome::Failure(device.ErrorValue());
        return Outcome::Success(device.Value().enabled.api);
    }

    /** @copydoc IOpenXRGraphicsBinding::Validate */
    Result<void> OpenXRRendererVulkanBinding::Validate(const XRSessionId &candidate) const {
        if (lane_ != std::this_thread::get_id() || !candidate.IsValid() || !bound_)
            return Result<void>::Failure(MakeError(XRErrors::OperationIncompatible));
        return ValidatePreparation();
    }

    /** @copydoc IOpenXRGraphicsBinding::Prepare */
    Result<const XrBaseInStructure *> OpenXRRendererVulkanBinding::Prepare(XrInstance instance, XrSystemId system,
                                                                           NativeOpenXRDispatch dispatch) {
        using Outcome = Result<const XrBaseInStructure *>;
        if (!HasLoader() || bound_ || !runtime_->dispatch.Matches(instance, system, dispatch))
            return Outcome::Failure(MakeError(XRErrors::OperationIncompatible));
        auto *port = graphics_.Port();
        const auto observed = ObserveGraphics();
        if (observed.HasError())
            return Outcome::Failure(observed.ErrorValue());
        const auto &device = observed.Value();
        binding_ =
            {XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR, nullptr, device.instance, device.physical, device.device, device.graphicsFamily, 0};
        bound_.emplace(BoundGraphics{port, device.graphicsQueue, device.incarnation});
        return Outcome::Success(reinterpret_cast<const XrBaseInStructure *>(&binding_));
    }

    /** @copydoc IOpenXRGraphicsBinding::Release */
    void OpenXRRendererVulkanBinding::Release() noexcept {
        HORO_INVARIANT(lane_ == std::this_thread::get_id());
        bound_.reset();
        binding_ = {XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR};
    }

    /** @copydoc Render::IVulkanLoaderPort::AcquireLoader */
    Result<void> OpenXRRendererVulkanBinding::AcquireLoader() {
        if (lane_ != std::this_thread::get_id() || !runtime_ || acquired_)
            return Result<void>::Failure(MakeError(XRErrors::OperationIncompatible));
        if (!loader_.resolve || !loader_.destroyInstance || !loader_.destroyDevice)
            return Result<void>::Failure(MakeError(XRErrors::LoaderIncompatible));
        acquired_ = true;
        return Result<void>::Success();
    }

    /** @copydoc Render::IVulkanLoaderPort::GetInstanceProcAddr */
    PFN_vkGetInstanceProcAddr OpenXRRendererVulkanBinding::GetInstanceProcAddr() noexcept {
        return HasLoader() ? loader_.resolve : nullptr;
    }

    /** @copydoc Render::IVulkanLoaderPort::RequiredPresentationExtensions */
    Result<std::vector<std::string>> OpenXRRendererVulkanBinding::RequiredPresentationExtensions() {
        return Result<std::vector<std::string>>::Failure(MakeError(Render::VulkanBackendErrors::PresentationUnsupported));
    }

    /** @copydoc Render::IVulkanLoaderPort::RequiredGraphicsRequirements */
    Result<Render::VulkanHostGraphicsRequirements> OpenXRRendererVulkanBinding::RequiredGraphicsRequirements() {
        using Outcome = Result<Render::VulkanHostGraphicsRequirements>;
        return HasLoader() ? Outcome::Success(runtime_->requirements) : Outcome::Failure(MakeError(XRErrors::OperationIncompatible));
    }

    /** @copydoc Render::IVulkanLoaderPort::CreateGraphicsInstance */
    Result<VkInstance> OpenXRRendererVulkanBinding::CreateGraphicsInstance(PFN_vkCreateInstance, const VkInstanceCreateInfo &info) {
        if (!HasLoader() || vulkanInstance_)
            return Result<VkInstance>::Failure(MakeError(XRErrors::OperationIncompatible));
        const auto created = runtime_->dispatch.CreateInstance(loader_, info);
        if (created.HasValue())
            vulkanInstance_ = created.Value();
        return created;
    }

    /** @copydoc Render::IVulkanLoaderPort::AcceptPhysicalDevice */
    Result<bool> OpenXRRendererVulkanBinding::AcceptPhysicalDevice(VkInstance instance, VkPhysicalDevice physical) {
        using Outcome = Result<bool>;
        if (!HasLoader() || !instance || instance != vulkanInstance_ || !physical)
            return Outcome::Failure(MakeError(XRErrors::OperationIncompatible));
        if (!physical_) {
            const auto selected = runtime_->dispatch.SelectPhysicalDevice(instance);
            if (selected.HasError())
                return Outcome::Failure(selected.ErrorValue());
            physical_ = selected.Value();
        }
        return Outcome::Success(physical == physical_);
    }

    /** @copydoc Render::IVulkanLoaderPort::CreateGraphicsDevice */
    Result<VkDevice> OpenXRRendererVulkanBinding::CreateGraphicsDevice(PFN_vkCreateDevice, VkPhysicalDevice physical,
                                                                       const VkDeviceCreateInfo &info) {
        if (!HasLoader() || !vulkanInstance_ || !physical || physical != physical_ || device_)
            return Result<VkDevice>::Failure(MakeError(XRErrors::OperationIncompatible));
        const auto created = runtime_->dispatch.CreateDevice(loader_, physical, info);
        if (created.HasValue())
            device_ = created.Value();
        return created;
    }

    /** @copydoc Render::IVulkanLoaderPort::SupportsPresentation */
    Result<bool> OpenXRRendererVulkanBinding::SupportsPresentation(VkPhysicalDevice, std::uint32_t) {
        return Result<bool>::Success(false);
    }

    /** @copydoc Render::IVulkanLoaderPort::IsDriverAllowed */
    Result<bool> OpenXRRendererVulkanBinding::IsDriverAllowed(const VkPhysicalDeviceProperties &) {
        return Result<bool>::Success(HasLoader());
    }

    /** @copydoc Render::IVulkanLoaderPort::ReleaseLoader */
    void OpenXRRendererVulkanBinding::ReleaseLoader() noexcept {
        HORO_INVARIANT(lane_ == std::this_thread::get_id() && !bound_);
        device_ = VK_NULL_HANDLE;
        physical_ = VK_NULL_HANDLE;
        vulkanInstance_ = VK_NULL_HANDLE;
        acquired_ = false;
    }

    /** @copydoc OpenXRRendererVulkanBinding::HasLoader */
    bool OpenXRRendererVulkanBinding::HasLoader() const noexcept {
        return lane_ == std::this_thread::get_id() && acquired_;
    }

    /** @copydoc OpenXRRendererVulkanBinding::ObserveGraphics */
    Result<Render::Detail::VulkanGraphicsDevice> OpenXRRendererVulkanBinding::ObserveGraphics() const {
        using Outcome = Result<Render::Detail::VulkanGraphicsDevice>;
        if (!HasLoader() || !device_)
            return Outcome::Failure(MakeError(XRErrors::CapabilityStale));
        const auto *port = graphics_.Port();
        if (!port)
            return Outcome::Failure(MakeError(XRErrors::CapabilityStale));
        const auto queried = port->QueryGraphicsDevice();
        if (queried.HasError())
            return Outcome::Failure(queried.ErrorValue());
        const auto &device = queried.Value();
        if (graphics_.Port() != port || device.instance != vulkanInstance_ || device.physical != physical_ || device.device != device_ ||
            !device.graphicsQueue || device.incarnation == 0 || !runtime_->requirements.Allows(device.enabled.api))
            return Outcome::Failure(MakeError(XRErrors::CapabilityStale));
        if (bound_ && (port != bound_->port || device.incarnation != bound_->incarnation || device.graphicsQueue != bound_->queue ||
                       device.graphicsFamily != binding_.queueFamilyIndex))
            return Outcome::Failure(MakeError(XRErrors::CapabilityStale));
        return queried;
    }
}  // namespace Horo::XR::OpenXRInternal
