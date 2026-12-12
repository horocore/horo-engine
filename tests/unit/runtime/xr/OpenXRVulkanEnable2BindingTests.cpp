#include "OpenXRVulkanEnable2Binding.h"

#include <bit>
#include <catch2/catch_test_macros.hpp>
#include <string_view>
#include <vector>

namespace Horo::Tests::OpenXR {
    namespace {
        using namespace XR::OpenXRInternal;

        /** @brief Uses the official signatures so the test exercises the real adapter's dispatch and status handling. */
        struct Runtime final {
            static inline Runtime *current{};
            static inline const auto xr = reinterpret_cast<XrInstance>(1);
            static inline const auto instance = reinterpret_cast<VkInstance>(2);
            static inline const auto physical = reinterpret_cast<VkPhysicalDevice>(3);
            static inline const auto device = reinterpret_cast<VkDevice>(4);
            static constexpr XrSystemId system = 5;

            std::vector<std::string_view> calls;
            XrResult result{XR_SUCCESS};
            VkResult deviceResult{VK_SUCCESS};
            XrVersion minimum{XR_MAKE_VERSION(1, 0, 0)};
            XrVersion maximum{XR_MAKE_VERSION(1, 3, 0)};
            std::uint32_t expectedApi{VK_API_VERSION_1_1};
            std::uint32_t physicalApi{VK_API_VERSION_1_1};
            VkBool32 synchronization2{VK_TRUE};

            Runtime() {
                current = this;
            }

            ~Runtime() {
                current = nullptr;
            }

            static VKAPI_ATTR void VKAPI_CALL Properties(VkPhysicalDevice gpu, VkPhysicalDeviceProperties *properties) {
                CHECK(gpu == physical);
                properties->apiVersion = current->physicalApi;
            }

            static VKAPI_ATTR void VKAPI_CALL Features(VkPhysicalDevice gpu, VkPhysicalDeviceFeatures2 *features) {
                CHECK(gpu == physical);
                REQUIRE(features->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2);
                auto *core12 = static_cast<VkPhysicalDeviceVulkan12Features *>(features->pNext);
                REQUIRE(core12);
                CHECK(core12->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES);
                auto *core13 = static_cast<VkPhysicalDeviceVulkan13Features *>(core12->pNext);
                REQUIRE(core13);
                CHECK(core13->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES);
                core12->timelineSemaphore = VK_TRUE;
                core13->synchronization2 = current->synchronization2;
                core13->dynamicRendering = VK_TRUE;
                current->calls.push_back("features");
            }

            static VKAPI_ATTR void VKAPI_CALL Queues(VkPhysicalDevice gpu, std::uint32_t *count, VkQueueFamilyProperties *families) {
                CHECK(gpu == physical);
                CHECK((families == nullptr || *count == 2));
                *count = 2;
                if (families) {
                    families[0] = {.queueFlags = VK_QUEUE_TRANSFER_BIT, .queueCount = 1};
                    families[1] = {.queueFlags = VK_QUEUE_GRAPHICS_BIT, .queueCount = 1};
                }
            }

            static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL Vulkan(VkInstance selected, const char *name) {
                CHECK(selected == instance);
                if (std::string_view{name} == "vkGetPhysicalDeviceProperties")
                    return std::bit_cast<PFN_vkVoidFunction>(&Properties);
                if (std::string_view{name} == "vkGetPhysicalDeviceQueueFamilyProperties")
                    return std::bit_cast<PFN_vkVoidFunction>(&Queues);
                if (std::string_view{name} == "vkGetPhysicalDeviceFeatures2")
                    return std::bit_cast<PFN_vkVoidFunction>(&Features);
                return nullptr;
            }

            static VKAPI_ATTR void VKAPI_CALL DestroyInstance(VkInstance selected, const VkAllocationCallbacks *) {
                CHECK(selected == instance);
                current->calls.push_back("destroy-instance");
            }

            static VKAPI_ATTR void VKAPI_CALL DestroyDevice(VkDevice selected, const VkAllocationCallbacks *) {
                CHECK(selected == device);
                current->calls.push_back("destroy-device");
            }

            static XRAPI_ATTR XrResult XRAPI_CALL Requirements(XrInstance, XrSystemId selected, XrGraphicsRequirementsVulkan2KHR *out) {
                CHECK(selected == system);
                out->minApiVersionSupported = current->minimum;
                out->maxApiVersionSupported = current->maximum;
                current->calls.push_back("requirements");
                return XR_SUCCESS;
            }

            static XRAPI_ATTR XrResult XRAPI_CALL CreateInstance(XrInstance, const XrVulkanInstanceCreateInfoKHR *info, VkInstance *out,
                                                                 VkResult *vk) {
                CHECK(info->systemId == system);
                CHECK(info->pfnGetInstanceProcAddr == &Vulkan);
                CHECK(info->vulkanCreateInfo->pApplicationInfo->apiVersion == current->expectedApi);
                CHECK(info->vulkanCreateInfo->enabledExtensionCount == 0);
                *out = instance;
                *vk = VK_SUCCESS;
                current->calls.push_back("create-instance");
                return XR_SUCCESS;
            }

            static XRAPI_ATTR XrResult XRAPI_CALL Device(XrInstance, const XrVulkanGraphicsDeviceGetInfoKHR *info, VkPhysicalDevice *out) {
                CHECK(info->systemId == system);
                CHECK(info->vulkanInstance == instance);
                *out = physical;
                current->calls.push_back("select-device");
                return XR_SUCCESS;
            }

            static XRAPI_ATTR XrResult XRAPI_CALL CreateDevice(XrInstance, const XrVulkanDeviceCreateInfoKHR *info, VkDevice *out,
                                                               VkResult *vk) {
                CHECK(info->systemId == system);
                CHECK(info->vulkanPhysicalDevice == physical);
                CHECK(info->vulkanCreateInfo->queueCreateInfoCount == 1);
                CHECK(info->vulkanCreateInfo->pQueueCreateInfos->queueFamilyIndex == 1);
                CHECK(info->vulkanCreateInfo->enabledExtensionCount == 0);
                const auto *core12 = static_cast<const VkPhysicalDeviceVulkan12Features *>(info->vulkanCreateInfo->pNext);
                if (current->expectedApi == VK_API_VERSION_1_3) {
                    REQUIRE(core12);
                    CHECK(core12->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES);
                    CHECK(core12->timelineSemaphore == VK_TRUE);
                    const auto *core13 = static_cast<const VkPhysicalDeviceVulkan13Features *>(core12->pNext);
                    REQUIRE(core13);
                    CHECK(core13->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES);
                    CHECK(core13->dynamicRendering == VK_TRUE);
                    CHECK(core13->synchronization2 == VK_TRUE);
                    CHECK(core13->pNext == nullptr);
                } else {
                    CHECK(core12 == nullptr);
                }
                *vk = current->deviceResult;
                if (*vk == VK_SUCCESS)
                    *out = device;
                current->calls.push_back("create-device");
                return current->result;
            }

            static XRAPI_ATTR XrResult XRAPI_CALL Resolve(XrInstance selected, const char *name, PFN_xrVoidFunction *out) {
                CHECK(selected == xr);
                const std::string_view symbol{name};
                if (symbol == "xrGetVulkanGraphicsRequirements2KHR")
                    *out = std::bit_cast<PFN_xrVoidFunction>(&Requirements);
                else if (symbol == "xrCreateVulkanInstanceKHR")
                    *out = std::bit_cast<PFN_xrVoidFunction>(&CreateInstance);
                else if (symbol == "xrGetVulkanGraphicsDevice2KHR")
                    *out = std::bit_cast<PFN_xrVoidFunction>(&Device);
                else if (symbol == "xrCreateVulkanDeviceKHR")
                    *out = std::bit_cast<PFN_xrVoidFunction>(&CreateDevice);
                else
                    return XR_ERROR_FUNCTION_UNSUPPORTED;
                return XR_SUCCESS;
            }
        };
    }  // namespace

    TEST_CASE("Vulkan enable2 binds the OpenXR-selected graphics device and rolls back rejected creation", "[xr][vulkan][enable2]") {
        Runtime runtime;
        OpenXRVulkanEnable2Binding binding({&Runtime::Vulkan, &Runtime::DestroyInstance, &Runtime::DestroyDevice});
        bool succeeds = true;
        bool destroysDevice = true;
        SECTION("both APIs accept the same selected physical device and graphics queue") {}
        SECTION("XR success cannot admit a Vulkan failure") {
            runtime.deviceResult = VK_ERROR_FEATURE_NOT_PRESENT;
            succeeds = false;
            destroysDevice = false;
        }
        SECTION("an undocumented OpenXR success status destroys the unadmitted device") {
            runtime.result = XR_SESSION_LOSS_PENDING;
            succeeds = false;
        }
        const auto result = binding.Prepare(Runtime::xr, Runtime::system, {&Runtime::Resolve});
        CHECK(result.HasValue() == succeeds);
        if (result.HasValue()) {
            const auto *selected = std::bit_cast<const XrGraphicsBindingVulkan2KHR *>(result.Value());
            CHECK(selected->type == XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR);
            CHECK(selected->physicalDevice == Runtime::physical);
            CHECK(selected->queueFamilyIndex == 1);
            CHECK(selected->queueIndex == 0);
        }
        binding.Release();
        binding.Release();
        std::vector<std::string_view> expected{"requirements", "create-instance", "select-device", "create-device"};
        if (destroysDevice)
            expected.push_back("destroy-device");
        expected.push_back("destroy-instance");
        CHECK(runtime.calls == expected);
    }

    TEST_CASE("Vulkan enable2 measures and tests the explicit renderer 1.3 baseline", "[xr][vulkan][enable2]") {
        using enum OpenXRVulkan13Outcome;
        Runtime runtime;
        runtime.expectedApi = VK_API_VERSION_1_3;
        runtime.physicalApi = VK_API_VERSION_1_3;
        OpenXRVulkanEnable2Binding binding({&Runtime::Vulkan, &Runtime::DestroyInstance, &Runtime::DestroyDevice});
        auto expected = DeviceCreated;
        bool refusesLegacy = false;
        std::vector<std::string_view> calls{"requirements",  "create-instance", "select-device",   "features",
                                            "create-device", "destroy-device",  "destroy-instance"};
        SECTION("feature-enabled native device is created and retired without publishing a binding") {}
        SECTION("the same runtime can admit the 1.3 probe while refusing the later 1.1 session binding") {
            runtime.minimum = XR_MAKE_VERSION(1, 2, 0);
            refusesLegacy = true;
        }
        SECTION("a runtime capped below 1.3 never sees a Vulkan allocation") {
            runtime.maximum = XR_MAKE_VERSION(1, 2, 255);
            expected = RuntimeApiUnsupported;
            calls = {"requirements"};
        }
        SECTION("an unsuitable selected physical device never reaches feature or device creation") {
            runtime.physicalApi = VK_API_VERSION_1_2;
            expected = PhysicalDeviceUnsupported;
            calls = {"requirements", "create-instance", "select-device", "destroy-instance"};
        }
        SECTION("missing renderer feature prevents device creation") {
            runtime.synchronization2 = VK_FALSE;
            expected = RendererFeaturesUnsupported;
            calls = {"requirements", "create-instance", "select-device", "features", "destroy-instance"};
        }
        SECTION("runtime refusal preserves the measured interval and rolls back") {
            runtime.deviceResult = VK_ERROR_FEATURE_NOT_PRESENT;
            expected = ProbeFailed;
            calls = {"requirements", "create-instance", "select-device", "features", "create-device", "destroy-instance"};
        }
        const auto result = binding.ProbeVulkan13(Runtime::xr, Runtime::system, {&Runtime::Resolve});
        CHECK(result.minimum == runtime.minimum);
        CHECK(result.maximum == runtime.maximum);
        CHECK(result.outcome == expected);
        if (refusesLegacy) {
            CHECK(binding.Prepare(Runtime::xr, Runtime::system, {&Runtime::Resolve}).HasError());
            calls.push_back("requirements");
        }
        binding.Release();
        CHECK(runtime.calls == calls);
    }
}  // namespace Horo::Tests::OpenXR
