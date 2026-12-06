#include "OpenXRApplicationNativeTestSupport.h"
#include "OpenXRRendererVulkanBinding.h"

#include <bit>
#include <catch2/catch_test_macros.hpp>
#include <string_view>

namespace Horo::Tests::OpenXRApplication {
    namespace {
        /** @brief Keeps exact create-info identity and native rollback observable through official enable2 dispatch. */
        struct RendererEnable2Fixture final {
            static inline RendererEnable2Fixture *current{};
            static inline const auto xr = OpenXR::NativeHandle<XrInstance>(1);
            static inline const auto instance = OpenXR::NativeHandle<VkInstance>(2);
            static inline const auto device = OpenXR::NativeHandle<VkDevice>(3);
            static inline const auto physical = OpenXR::NativeHandle<VkPhysicalDevice>(7);
            static constexpr XrSystemId system{11};

            const VkApplicationInfo application{.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3};
            const VkInstanceCreateInfo instanceInfo{.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &application};
            VkPhysicalDeviceVulkan13Features core13{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
                                                    .synchronization2 = VK_TRUE,
                                                    .dynamicRendering = VK_TRUE};
            const VkPhysicalDeviceVulkan12Features core12{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
                                                          .pNext = &core13,
                                                          .timelineSemaphore = VK_TRUE};
            const VkDeviceCreateInfo deviceInfo{.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &core12};
            XrVersion maximumApiVersion{XR_MAKE_VERSION(1, 3, 0)};
            XrResult deviceResult{XR_SUCCESS};
            VkResult deviceVkResult{VK_SUCCESS};
            int physicalQueries{};
            int deviceCreates{};
            int instanceDestroys{};
            int deviceDestroys{};

            RendererEnable2Fixture() {
                current = this;
            }

            ~RendererEnable2Fixture() {
                current = nullptr;
            }

            [[nodiscard]] static Native::NativeDiscoveryBorrow Discovery() {
                static constexpr std::array extensions{XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME};
                return {xr, system, &Resolve, extensions, {1, 0, 0}};
            }

            static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL Vulkan(VkInstance, const char *) {
                return nullptr;
            }

            static VKAPI_ATTR void VKAPI_CALL DestroyInstance(VkInstance selected, const VkAllocationCallbacks *) {
                CHECK(selected == instance);
                ++current->instanceDestroys;
            }

            static VKAPI_ATTR void VKAPI_CALL DestroyDevice(VkDevice selected, const VkAllocationCallbacks *) {
                CHECK(selected == device);
                ++current->deviceDestroys;
            }

            static XRAPI_ATTR XrResult XRAPI_CALL Requirements(XrInstance owner, XrSystemId selected,
                                                               XrGraphicsRequirementsVulkan2KHR *out) {
                CHECK(owner == xr);
                CHECK(selected == system);
                out->minApiVersionSupported = XR_MAKE_VERSION(1, 1, 0);
                out->maxApiVersionSupported = current->maximumApiVersion;
                return XR_SUCCESS;
            }

            static XRAPI_ATTR XrResult XRAPI_CALL CreateInstance(XrInstance owner, const XrVulkanInstanceCreateInfoKHR *info,
                                                                 VkInstance *out, VkResult *vk) {
                CHECK(owner == xr);
                CHECK(info->systemId == system);
                CHECK(info->pfnGetInstanceProcAddr == &Vulkan);
                CHECK(info->vulkanCreateInfo == &current->instanceInfo);
                *out = instance;
                *vk = VK_SUCCESS;
                return XR_SUCCESS;
            }

            static XRAPI_ATTR XrResult XRAPI_CALL SelectPhysical(XrInstance owner, const XrVulkanGraphicsDeviceGetInfoKHR *info,
                                                                 VkPhysicalDevice *out) {
                CHECK(owner == xr);
                CHECK(info->systemId == system);
                CHECK(info->vulkanInstance == instance);
                ++current->physicalQueries;
                *out = physical;
                return XR_SUCCESS;
            }

            static XRAPI_ATTR XrResult XRAPI_CALL CreateDevice(XrInstance owner, const XrVulkanDeviceCreateInfoKHR *info, VkDevice *out,
                                                               VkResult *vk) {
                CHECK(owner == xr);
                CHECK(info->systemId == system);
                CHECK(info->pfnGetInstanceProcAddr == &Vulkan);
                CHECK(info->vulkanPhysicalDevice == physical);
                CHECK(info->vulkanCreateInfo == &current->deviceInfo);
                CHECK(info->vulkanCreateInfo->pNext == &current->core12);
                ++current->deviceCreates;
                *vk = current->deviceVkResult;
                if (*vk == VK_SUCCESS)
                    *out = device;
                return current->deviceResult;
            }

            static XRAPI_ATTR XrResult XRAPI_CALL Resolve(XrInstance owner, const char *name, PFN_xrVoidFunction *out) {
                CHECK(owner == xr);
                const std::string_view symbol{name};
                if (symbol == "xrGetVulkanGraphicsRequirements2KHR")
                    *out = std::bit_cast<PFN_xrVoidFunction>(&Requirements);
                else if (symbol == "xrCreateVulkanInstanceKHR")
                    *out = std::bit_cast<PFN_xrVoidFunction>(&CreateInstance);
                else if (symbol == "xrGetVulkanGraphicsDevice2KHR")
                    *out = std::bit_cast<PFN_xrVoidFunction>(&SelectPhysical);
                else if (symbol == "xrCreateVulkanDeviceKHR")
                    *out = std::bit_cast<PFN_xrVoidFunction>(&CreateDevice);
                else
                    return XR_ERROR_FUNCTION_UNSUPPORTED;
                return XR_SUCCESS;
            }
        };
    }  // namespace

    TEST_CASE("Renderer-owned enable2 retains the native 1.2 interval under both Vulkan policies",
              "[xr][vulkan][enable2][renderer-owned]") {
        using Fixture = RendererEnable2Fixture;
        using Policy = Render::VulkanHostApiPolicy;
        Fixture runtime;
        runtime.maximumApiVersion = XR_MAKE_VERSION(1, 2, 0);
        RenderNative::VulkanEditorGraphicsBridge graphics;
        const Native::OpenXRVulkanLoader loader{&Fixture::Vulkan, &Fixture::DestroyInstance, &Fixture::DestroyDevice};
        const auto checkRequirements = [&](Native::OpenXRRendererVulkanBinding &binding, const Policy expected) {
            REQUIRE(binding.SelectRuntime(runtime.Discovery()).HasValue());
            // Once selected, the binding reads only its captured requirements.
            runtime.maximumApiVersion = XR_MAKE_VERSION(1, 3, 0);
            REQUIRE(binding.AcquireLoader().HasValue());
            const auto requirements = binding.RequiredGraphicsRequirements();
            REQUIRE(requirements.HasValue());
            CHECK(requirements.Value().Policy() == expected);
            CHECK_FALSE(requirements.Value().Allows({1, 0, 0}));
            CHECK(requirements.Value().Allows({1, 1, 0}));
            CHECK(requirements.Value().Allows({1, 2, 0}));
            CHECK_FALSE(requirements.Value().Allows({1, 2, 1}));
            CHECK_FALSE(requirements.Value().Allows({1, 3, 0}));
            binding.ReleaseLoader();
        };

        SECTION("default composition keeps the core 1.3 device policy") {
            Native::OpenXRRendererVulkanBinding binding(loader, graphics);
            checkRequirements(binding, Policy::Core13);
        }

        SECTION("the explicit shader-free diagnostic propagates its compatibility policy") {
            Native::OpenXRRendererVulkanBinding binding(loader, graphics, Policy::AllowShaderFree12);
            checkRequirements(binding, Policy::AllowShaderFree12);
        }
    }

    TEST_CASE("Renderer-owned enable2 forwards exact Vulkan creation and fences the surface-free device incarnation",
              "[xr][vulkan][enable2][renderer-owned]") {
        using Fixture = RendererEnable2Fixture;
        Fixture runtime;
        PreparedGraphicsPort port;
        port.presentationAvailable = false;
        RenderNative::VulkanEditorGraphicsBridge graphics;
        REQUIRE(graphics.Attach(port));
        Native::OpenXRRendererVulkanBinding binding({&Fixture::Vulkan, &Fixture::DestroyInstance, &Fixture::DestroyDevice}, graphics);
        CHECK(binding.AcquireLoader().HasError());
        REQUIRE(binding.SelectRuntime(runtime.Discovery()).HasValue());
        REQUIRE(binding.AcquireLoader().HasValue());
        CHECK(binding.RequiredPresentationExtensions().HasError());
        const auto requirements = binding.RequiredGraphicsRequirements();
        REQUIRE(requirements.HasValue());
        CHECK(requirements.Value().Allows({1, 3, 0}));
        CHECK_FALSE(requirements.Value().Allows({1, 0, 0}));
        CHECK(binding.ValidatePreparation().HasError());

        const auto instance = binding.CreateGraphicsInstance(nullptr, runtime.instanceInfo);
        REQUIRE(instance.HasValue());
        CHECK(instance.Value() == Fixture::instance);
        const auto foreign = OpenXR::NativeHandle<VkPhysicalDevice>(8);
        REQUIRE_FALSE(binding.AcceptPhysicalDevice(Fixture::instance, foreign).Value());
        CHECK(binding.CreateGraphicsDevice(nullptr, foreign, runtime.deviceInfo).HasError());
        REQUIRE(binding.AcceptPhysicalDevice(Fixture::instance, Fixture::physical).Value());
        CHECK(runtime.physicalQueries == 1);
        CHECK(runtime.deviceCreates == 0);

        SECTION("Both OpenXR and Vulkan must report exact success, rolling back a valid non-admitted device") {
            runtime.deviceResult = XR_TIMEOUT_EXPIRED;
            CHECK(binding.CreateGraphicsDevice(nullptr, Fixture::physical, runtime.deviceInfo).HasError());
            CHECK(runtime.deviceDestroys == 1);
            runtime.deviceVkResult = VK_ERROR_FEATURE_NOT_PRESENT;
            runtime.deviceResult = XR_SUCCESS;
            CHECK(binding.CreateGraphicsDevice(nullptr, Fixture::physical, runtime.deviceInfo).HasError());
            CHECK(runtime.deviceDestroys == 1);
        }

        SECTION("The native session binding borrows only the exact live renderer and revokes reused native handles") {
            const auto device = binding.CreateGraphicsDevice(nullptr, Fixture::physical, runtime.deviceInfo);
            REQUIRE(device.HasValue());
            CHECK(device.Value() == Fixture::device);
            CHECK(binding.Prepare(Fixture::xr, Fixture::system + 1, {&Fixture::Resolve}).HasError());
            const auto prepared = binding.Prepare(Fixture::xr, Fixture::system, {&Fixture::Resolve});
            REQUIRE(prepared.HasValue());
            const auto *selected = reinterpret_cast<const XrGraphicsBindingVulkan2KHR *>(prepared.Value());
            CHECK(selected->device == Fixture::device);
            CHECK(selected->queueIndex == 0);
            CHECK(binding.ValidatePreparation().HasValue());
            ++port.deviceIncarnation;
            CHECK(binding.ValidatePreparation().HasError());
            binding.Release();
            CHECK(runtime.deviceDestroys == 0);
            Fixture::DestroyDevice(Fixture::device, nullptr);
        }

        CHECK(runtime.instanceDestroys == 0);
        Fixture::DestroyInstance(Fixture::instance, nullptr);
        binding.ReleaseLoader();
        CHECK(binding.ValidatePreparation().HasError());
    }
}  // namespace Horo::Tests::OpenXRApplication
