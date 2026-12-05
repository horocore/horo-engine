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

            Runtime() {
                current = this;
            }

            ~Runtime() {
                current = nullptr;
            }

            static VKAPI_ATTR void VKAPI_CALL Properties(VkPhysicalDevice gpu, VkPhysicalDeviceProperties *properties) {
                CHECK(gpu == physical);
                properties->apiVersion = VK_API_VERSION_1_1;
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
                out->minApiVersionSupported = XR_MAKE_VERSION(1, 0, 0);
                out->maxApiVersionSupported = XR_MAKE_VERSION(1, 3, 0);
                current->calls.push_back("requirements");
                return XR_SUCCESS;
            }

            static XRAPI_ATTR XrResult XRAPI_CALL CreateInstance(XrInstance, const XrVulkanInstanceCreateInfoKHR *info, VkInstance *out,
                                                                 VkResult *vk) {
                CHECK(info->systemId == system);
                CHECK(info->pfnGetInstanceProcAddr == &Vulkan);
                CHECK(info->vulkanCreateInfo->pApplicationInfo->apiVersion == VK_API_VERSION_1_1);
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
}  // namespace Horo::Tests::OpenXR
