#include "host/OpenXRVulkanEnable2Binding.h"

#include "Horo/Foundation/Assertions.h"
#include "Horo/XR/XRErrors.h"

#include <algorithm>
#include <array>
#include <bit>
#include <format>
#include <span>
#include <type_traits>
#include <utility>

namespace Horo::XR::OpenXRInternal {
    namespace {
        /** @brief Keeps both official result values actionable at the native graphics boundary. */
        Error NativeFailure(const char *operation, XrResult xr, VkResult vk = VK_SUCCESS) {
            return MakeError(XRErrors::OperationUnavailable,
                             std::format("{} failed (OpenXR {}, Vulkan {})", operation, static_cast<int>(xr), static_cast<int>(vk)));
        }

        /** @brief A failed creation never escapes its exact Vulkan loader's rollback. */
        struct Candidate final {
            const OpenXRVulkanLoader &loader;
            VkInstance instance{};
            VkDevice device{};

            ~Candidate() {
                if (device)
                    loader.destroyDevice(device, nullptr);
                if (instance)
                    loader.destroyInstance(instance, nullptr);
            }
        };

        /** @brief Resolves exactly the four instance-scoped enable2 functions through the selected loader. */
        struct RuntimeVulkan final {
            PFN_xrGetVulkanGraphicsRequirements2KHR requirements{};
            PFN_xrCreateVulkanInstanceKHR createInstance{};
            PFN_xrGetVulkanGraphicsDevice2KHR selectDevice{};
            PFN_xrCreateVulkanDeviceKHR createDevice{};

            [[nodiscard]] static Result<RuntimeVulkan> Resolve(XrInstance instance, PFN_xrGetInstanceProcAddr resolver);
        };

        Result<RuntimeVulkan> RuntimeVulkan::Resolve(XrInstance instance, PFN_xrGetInstanceProcAddr resolver) {
            RuntimeVulkan result;
            const auto resolve = [&](auto &function, const char *name) -> Result<void> {
                PFN_xrVoidFunction address{};
                const auto status = resolver(instance, name, &address);
                if (status != XR_SUCCESS)
                    return Result<void>::Failure(NativeFailure(name, status));
                if (!address)
                    return Result<void>::Failure(MakeError(XRErrors::LoaderIncompatible, name));
                function = std::bit_cast<std::remove_reference_t<decltype(function)>>(address);
                return Result<void>::Success();
            };
            if (const auto ready = resolve(result.requirements, "xrGetVulkanGraphicsRequirements2KHR"); ready.HasError())
                return Result<RuntimeVulkan>::Failure(ready.ErrorValue());
            if (const auto ready = resolve(result.createInstance, "xrCreateVulkanInstanceKHR"); ready.HasError())
                return Result<RuntimeVulkan>::Failure(ready.ErrorValue());
            if (const auto ready = resolve(result.selectDevice, "xrGetVulkanGraphicsDevice2KHR"); ready.HasError())
                return Result<RuntimeVulkan>::Failure(ready.ErrorValue());
            if (const auto ready = resolve(result.createDevice, "xrCreateVulkanDeviceKHR"); ready.HasError())
                return Result<RuntimeVulkan>::Failure(ready.ErrorValue());
            return Result<RuntimeVulkan>::Success(result);
        }

        /** @brief Validates the requested Vulkan API and selects one graphics queue on the runtime-owned physical device. */
        Result<std::uint32_t> SelectQueue(const OpenXRVulkanLoader &loader, VkInstance instance, VkPhysicalDevice physical,
                                          std::uint32_t api) {
            using Outcome = Result<std::uint32_t>;
            const auto properties =
                std::bit_cast<PFN_vkGetPhysicalDeviceProperties>(loader.resolve(instance, "vkGetPhysicalDeviceProperties"));
            const auto queues = std::bit_cast<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(
                loader.resolve(instance, "vkGetPhysicalDeviceQueueFamilyProperties"));
            if (!properties || !queues)
                return Outcome::Failure(MakeError(XRErrors::LoaderIncompatible));
            VkPhysicalDeviceProperties facts{};
            properties(physical, &facts);
            if (VK_API_VERSION_VARIANT(facts.apiVersion) != 0 || facts.apiVersion < api)
                return Outcome::Failure(MakeError(XRErrors::OperationUnsupported));

            std::array<VkQueueFamilyProperties, 64> families{};
            std::uint32_t count{};
            queues(physical, &count, nullptr);
            if (count > families.size())
                return Outcome::Failure(MakeError(XRErrors::CapacityExceeded));
            const auto requested = count;
            queues(physical, &count, families.data());
            if (count != requested)
                return Outcome::Failure(MakeError(XRErrors::OperationInvalid));
            const auto candidates = std::span{families}.first(count);
            const auto found = std::ranges::find_if(candidates, [](const auto &family) {
                return family.queueCount > 0 && (family.queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0;
            });
            return found == candidates.end() ? Outcome::Failure(MakeError(XRErrors::OperationUnsupported))
                                             : Outcome::Success(static_cast<std::uint32_t>(found - candidates.begin()));
        }

        /** @brief Checks the runtime's actual interval before issuing Vulkan work. */
        Result<XrGraphicsRequirementsVulkan2KHR> ReadRequirements(const RuntimeVulkan &runtime, XrInstance xr, XrSystemId system) {
            using Outcome = Result<XrGraphicsRequirementsVulkan2KHR>;
            XrGraphicsRequirementsVulkan2KHR requirements{XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR};
            const auto queried = runtime.requirements(xr, system, &requirements);
            if (queried != XR_SUCCESS)
                return Outcome::Failure(NativeFailure("xrGetVulkanGraphicsRequirements2KHR", queried));
            if (requirements.type != XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR || requirements.next ||
                XR_VERSION_MAJOR(requirements.minApiVersionSupported) == 0 ||
                requirements.minApiVersionSupported > requirements.maxApiVersionSupported)
                return Outcome::Failure(MakeError(XRErrors::OperationInvalid));
            return Outcome::Success(requirements);
        }

        /** @brief Creates the explicitly requested Vulkan instance through the exact XR system's runtime. */
        Result<void> CreateInstance(const RuntimeVulkan &runtime, XrInstance xr, XrSystemId system, Candidate &candidate,
                                    std::uint32_t api) {
            const VkApplicationInfo application{.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
                                                .pApplicationName = "Horo Engine",
                                                .apiVersion = api};
            const VkInstanceCreateInfo info{.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &application};
            const XrVulkanInstanceCreateInfoKHR
                request{XR_TYPE_VULKAN_INSTANCE_CREATE_INFO_KHR, nullptr, system, 0, candidate.loader.resolve, &info, nullptr};
            VkResult vk{VK_ERROR_INITIALIZATION_FAILED};
            VkInstance instance{};
            const auto status = runtime.createInstance(xr, &request, &instance, &vk);
            if (XR_SUCCEEDED(status) && vk == VK_SUCCESS)
                candidate.instance = instance;
            if (status != XR_SUCCESS || vk != VK_SUCCESS || !candidate.instance)
                return Result<void>::Failure(NativeFailure("xrCreateVulkanInstanceKHR", status, vk));
            return Result<void>::Success();
        }

        /** @brief Borrows only the physical device selected by OpenXR for this Vulkan instance. */
        Result<VkPhysicalDevice> SelectPhysicalDevice(const RuntimeVulkan &runtime, XrInstance xr, XrSystemId system, VkInstance instance) {
            using Outcome = Result<VkPhysicalDevice>;
            const XrVulkanGraphicsDeviceGetInfoKHR selection{XR_TYPE_VULKAN_GRAPHICS_DEVICE_GET_INFO_KHR, nullptr, system, instance};
            VkPhysicalDevice physical{};
            const auto result = runtime.selectDevice(xr, &selection, &physical);
            return result == XR_SUCCESS && physical ? Outcome::Success(physical)
                                                    : Outcome::Failure(NativeFailure("xrGetVulkanGraphicsDevice2KHR", result));
        }

        /** @brief Creates one queue using runtime-mediated device creation; no desktop or window extensions are requested. */
        Result<void> CreateDevice(const RuntimeVulkan &runtime, XrInstance xr, XrSystemId system, VkPhysicalDevice physical,
                                  std::uint32_t family, Candidate &candidate,
                                  const VkPhysicalDeviceVulkan12Features *enabledFeatures = nullptr) {
            constexpr float priority = 1.0F;
            const VkDeviceQueueCreateInfo queue{.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                                .queueFamilyIndex = family,
                                                .queueCount = 1,
                                                .pQueuePriorities = &priority};
            const VkDeviceCreateInfo info{.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
                                          .pNext = enabledFeatures,
                                          .queueCreateInfoCount = 1,
                                          .pQueueCreateInfos = &queue};
            const XrVulkanDeviceCreateInfoKHR
                request{XR_TYPE_VULKAN_DEVICE_CREATE_INFO_KHR, nullptr, system, 0, candidate.loader.resolve, physical, &info, nullptr};
            VkResult vk{VK_ERROR_INITIALIZATION_FAILED};
            VkDevice device{};
            const auto status = runtime.createDevice(xr, &request, &device, &vk);
            if (XR_SUCCEEDED(status) && vk == VK_SUCCESS)
                candidate.device = device;
            if (status != XR_SUCCESS || vk != VK_SUCCESS || !candidate.device)
                return Result<void>::Failure(NativeFailure("xrCreateVulkanDeviceKHR", status, vk));
            return Result<void>::Success();
        }

        /** @brief Reads the actual baseline bits through the selected Vulkan instance and physical device. */
        Result<bool> HasRendererFeatures(const Candidate &candidate, VkPhysicalDevice physical) {
            const auto query = std::bit_cast<PFN_vkGetPhysicalDeviceFeatures2>(
                candidate.loader.resolve(candidate.instance, "vkGetPhysicalDeviceFeatures2"));
            if (!query)
                return Result<bool>::Failure(MakeError(XRErrors::LoaderIncompatible));
            VkPhysicalDeviceVulkan13Features core13{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
            VkPhysicalDeviceVulkan12Features core12{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, .pNext = &core13};
            VkPhysicalDeviceFeatures2 features{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &core12};
            query(physical, &features);
            return Result<bool>::Success(core13.dynamicRendering == VK_TRUE && core13.synchronization2 == VK_TRUE &&
                                         core12.timelineSemaphore == VK_TRUE);
        }
    }  // namespace

    /** @copydoc OpenXRVulkanEnable2Binding::OpenXRVulkanEnable2Binding */
    OpenXRVulkanEnable2Binding::OpenXRVulkanEnable2Binding(OpenXRVulkanLoader loader) noexcept : loader_(loader) {}

    /** @copydoc OpenXRVulkanEnable2Binding::~OpenXRVulkanEnable2Binding */
    OpenXRVulkanEnable2Binding::~OpenXRVulkanEnable2Binding() {
        HORO_INVARIANT_MSG(!binding_.instance && !binding_.device, "Retire the native OpenXR session before the Vulkan binding");
    }

    /** @copydoc OpenXRVulkanEnable2Binding::ProbeVulkan13 */
    OpenXRVulkan13Observation OpenXRVulkanEnable2Binding::ProbeVulkan13(XrInstance instance, XrSystemId system,
                                                                        NativeOpenXRDispatch dispatch) const {
        using enum OpenXRVulkan13Outcome;
        if (ValidatePreparation().HasError() || !instance || !system || !dispatch.getProc || binding_.instance)
            return {};
        const auto runtime = RuntimeVulkan::Resolve(instance, dispatch.getProc);
        if (runtime.HasError())
            return {};
        const auto requirements = ReadRequirements(runtime.Value(), instance, system);
        if (requirements.HasError())
            return {};
        const auto minimum = requirements.Value().minApiVersionSupported;
        const auto maximum = requirements.Value().maxApiVersionSupported;
        constexpr auto requested = XR_MAKE_VERSION(1, 3, 0);
        if (requested < minimum || requested > maximum)
            return {minimum, maximum, RuntimeApiUnsupported};

        Candidate candidate{loader_};
        if (CreateInstance(runtime.Value(), instance, system, candidate, VK_API_VERSION_1_3).HasError())
            return {minimum, maximum, ProbeFailed};
        const auto physical = SelectPhysicalDevice(runtime.Value(), instance, system, candidate.instance);
        if (physical.HasError())
            return {minimum, maximum, ProbeFailed};
        const auto queue = SelectQueue(loader_, candidate.instance, physical.Value(), VK_API_VERSION_1_3);
        if (queue.HasError()) {
            const bool unsupported = queue.ErrorValue().code.Value() == XRErrors::OperationUnsupported.code.Value();
            return {minimum, maximum, unsupported ? PhysicalDeviceUnsupported : ProbeFailed};
        }
        const auto features = HasRendererFeatures(candidate, physical.Value());
        if (features.HasError())
            return {minimum, maximum, ProbeFailed};
        if (!features.Value())
            return {minimum, maximum, RendererFeaturesUnsupported};
        VkPhysicalDeviceVulkan13Features core13{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
                                                .synchronization2 = VK_TRUE,
                                                .dynamicRendering = VK_TRUE};
        const VkPhysicalDeviceVulkan12Features core12{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
                                                      .pNext = &core13,
                                                      .timelineSemaphore = VK_TRUE};
        const auto created = CreateDevice(runtime.Value(), instance, system, physical.Value(), queue.Value(), candidate, &core12);
        return {minimum, maximum, created.HasValue() ? DeviceCreated : ProbeFailed};
    }

    /** @copydoc OpenXRVulkanEnable2Binding::RequiredExtension */
    const char *OpenXRVulkanEnable2Binding::RequiredExtension() const noexcept {
        return XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME;
    }

    /** @copydoc OpenXRVulkanEnable2Binding::ValidatePreparation */
    Result<void> OpenXRVulkanEnable2Binding::ValidatePreparation() const {
        if (std::this_thread::get_id() != lane_)
            return Result<void>::Failure(MakeError(XRErrors::OperationIncompatible));
        if (!loader_.resolve || !loader_.destroyInstance || !loader_.destroyDevice)
            return Result<void>::Failure(MakeError(XRErrors::LoaderIncompatible));
        return Result<void>::Success();
    }

    /** @copydoc OpenXRVulkanEnable2Binding::Validate */
    Result<void> OpenXRVulkanEnable2Binding::Validate(const XRSessionId &candidate) const {
        if (!candidate.IsValid())
            return Result<void>::Failure(MakeError(XRErrors::IdentityInvalid));
        return ValidatePreparation();
    }

    /** @copydoc OpenXRVulkanEnable2Binding::Prepare */
    Result<const XrBaseInStructure *> OpenXRVulkanEnable2Binding::Prepare(XrInstance instance, XrSystemId system,
                                                                          NativeOpenXRDispatch dispatch) {
        using Outcome = Result<const XrBaseInStructure *>;
        if (auto ready = ValidatePreparation(); ready.HasError())
            return Outcome::Failure(ready.ErrorValue());
        if (!instance || !system || !dispatch.getProc || binding_.instance)
            return Outcome::Failure(MakeError(XRErrors::OperationIncompatible));
        const auto runtime = RuntimeVulkan::Resolve(instance, dispatch.getProc);
        if (runtime.HasError())
            return Outcome::Failure(runtime.ErrorValue());
        const auto requirements = ReadRequirements(runtime.Value(), instance, system);
        if (requirements.HasError())
            return Outcome::Failure(requirements.ErrorValue());
        constexpr auto requested = XR_MAKE_VERSION(1, 1, 0);
        if (requested < requirements.Value().minApiVersionSupported || requested > requirements.Value().maxApiVersionSupported)
            return Outcome::Failure(MakeError(XRErrors::OperationUnsupported));
        Candidate candidate{loader_};
        if (auto created = CreateInstance(runtime.Value(), instance, system, candidate, VK_API_VERSION_1_1); created.HasError())
            return Outcome::Failure(created.ErrorValue());
        const auto physical = SelectPhysicalDevice(runtime.Value(), instance, system, candidate.instance);
        if (physical.HasError())
            return Outcome::Failure(physical.ErrorValue());
        const auto queue = SelectQueue(loader_, candidate.instance, physical.Value(), VK_API_VERSION_1_1);
        if (queue.HasError())
            return Outcome::Failure(queue.ErrorValue());
        if (auto created = CreateDevice(runtime.Value(), instance, system, physical.Value(), queue.Value(), candidate); created.HasError())
            return Outcome::Failure(created.ErrorValue());
        binding_ = {XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR,
                    nullptr,
                    std::exchange(candidate.instance, VK_NULL_HANDLE),
                    physical.Value(),
                    std::exchange(candidate.device, VK_NULL_HANDLE),
                    queue.Value(),
                    0};
        return Outcome::Success(std::bit_cast<const XrBaseInStructure *>(&binding_));
    }

    /** @copydoc OpenXRVulkanEnable2Binding::Release */
    void OpenXRVulkanEnable2Binding::Release() noexcept {
        if (std::this_thread::get_id() != lane_)
            return;
        if (binding_.device)
            loader_.destroyDevice(binding_.device, nullptr);
        if (binding_.instance)
            loader_.destroyInstance(binding_.instance, nullptr);
        binding_ = {XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR};
    }
}  // namespace Horo::XR::OpenXRInternal
