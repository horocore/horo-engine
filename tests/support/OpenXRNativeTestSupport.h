#pragma once

#include "OpenXRNativeNames.h"
#include "OpenXRNativeSession.h"
#include "TypedIdentityTestSupport.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <functional>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace Horo::Tests::OpenXR {
    using namespace Horo::XR;
    using namespace Horo::XR::OpenXRInternal;

    template <typename Handle> Handle NativeHandle(std::uintptr_t value) {
        if constexpr (std::is_pointer_v<Handle>)
            return reinterpret_cast<Handle>(value);
        else
            return static_cast<Handle>(value);
    }

    struct Script final {
        static inline thread_local Script *active{};
        std::string_view fail;
        XrResult failureResult{XR_ERROR_RUNTIME_FAILURE};
        std::string_view absent;
        std::string_view instanceDispatchAbsent;
        std::string_view malformedDispatch;
        PFN_xrGetInstanceProcAddr resolveExtra{};
        std::vector<std::string_view> calls;
        std::vector<std::string> enabledExtensions;
        bool depthExtension{};
        bool handExtension{};
        bool synthesisExtension{};
        bool spaceWarpExtension{};
        bool refuseReprojectionInstance{};
        std::string_view refusedInstanceExtension;
        std::span<const std::string_view> extraExtensions;
        std::uint32_t extraExtensionVersion{1};
        bool gazeExtension{};
        bool legacyVulkan{};   /**< Selects the existing Vulkan-enable1 application bridge in real-loader fixtures. */
        bool clockExtension{}; /**< Optional official native clock extension for same-production-clock tests. */
        std::uint32_t extensionCount{1};
        bool malformedExtension{};
        bool advertiseLayer{};
        bool enabledLayer{};
        bool failRetirement{};
        bool failInstanceRetirement{};
        bool stale{};
        bool staleAfterSession{};
        bool throwAfterInstance{};
        bool throwUnknownAfterInstance{};
        std::uint32_t liveInstances{};
        std::uint32_t liveSessions{};
        std::size_t dispatchLookups{};
        XrSession lastSession{}; /**< Observes the actual script-created native handle; never issues a Horo identity. */

        struct RetirementProbe final {
            OpenXRNativeSession *owner{};
            bool rejectedSession{};
            bool rejectedFull{};
        } retirement;

        Script() {
            REQUIRE(active == nullptr);
            active = this;
        }

        ~Script() {
            active = nullptr;
        }

        static XrResult Record(std::string_view name) {
            active->calls.push_back(name);
            return active->fail == name ? active->failureResult : XR_SUCCESS;
        }

        static XRAPI_ATTR XrResult XRAPI_CALL Layers(std::uint32_t capacity, std::uint32_t *count, XrApiLayerProperties *properties) {
            *count = active->advertiseLayer ? 1U : 0U;
            if (capacity && *count) {
                CopyNativeLiteral(properties[0].layerName, "XR_APILAYER_TEST");
                properties[0].specVersion = XR_MAKE_VERSION(1, 1, 0);
                properties[0].layerVersion = 1;
            }
            return Record("layers");
        }

        static XRAPI_ATTR XrResult XRAPI_CALL Extensions(const char *layer, std::uint32_t capacity, std::uint32_t *count,
                                                         XrExtensionProperties *properties) {
            *count = active->extensionCount;
            if (capacity && *count <= capacity) {
                for (std::uint32_t index = 0; index < *count; ++index) {
                    if (layer)
                        CopyNativeLiteral(properties[index].extensionName, "XR_TEST_layer_extension");
                    else if (active->legacyVulkan)
                        CopyNativeLiteral(properties[index].extensionName, "XR_KHR_vulkan_enable");
                    else
                        CopyNativeLiteral(properties[index].extensionName, "XR_KHR_vulkan_enable2");
                    if (!layer && active->depthExtension && index == 1)
                        CopyNativeLiteral(properties[index].extensionName, "XR_KHR_composition_layer_depth");
                    if (!layer && active->clockExtension && index == (active->depthExtension ? 2U : 1U)) {
#if defined(_WIN32)
                        CopyNativeLiteral(properties[index].extensionName, "XR_KHR_win32_convert_performance_counter_time");
#else
                        CopyNativeLiteral(properties[index].extensionName, "XR_KHR_convert_timespec_time");
#endif
                    }
                    if (!layer && active->handExtension && index == 1U + active->depthExtension + active->clockExtension)
                        CopyNativeLiteral(properties[index].extensionName, XR_EXT_HAND_TRACKING_EXTENSION_NAME);
                    const auto synthesisIndex = 1U + active->depthExtension + active->clockExtension + active->handExtension;
                    if (!layer && active->synthesisExtension && index == synthesisIndex)
                        CopyNativeLiteral(properties[index].extensionName, XR_EXT_FRAME_SYNTHESIS_EXTENSION_NAME);
                    if (!layer && active->spaceWarpExtension && index == synthesisIndex + active->synthesisExtension)
                        CopyNativeLiteral(properties[index].extensionName, XR_FB_SPACE_WARP_EXTENSION_NAME);
                    if (!layer && active->gazeExtension &&
                        index == synthesisIndex + active->synthesisExtension + active->spaceWarpExtension)
                        CopyNativeLiteral(properties[index].extensionName, XR_EXT_EYE_GAZE_INTERACTION_EXTENSION_NAME);
                    const auto extraIndex =
                        synthesisIndex + active->synthesisExtension + active->spaceWarpExtension + active->gazeExtension;
                    if (!layer && index >= extraIndex && index - extraIndex < active->extraExtensions.size()) {
                        const auto name = active->extraExtensions[index - extraIndex];
                        auto &destination = properties[index].extensionName;
                        REQUIRE(name.size() < std::size(destination));
                        std::ranges::copy(name, std::begin(destination));
                        destination[name.size()] = '\0';
                        properties[index].extensionVersion = active->extraExtensionVersion;
                    } else {
                        properties[index].extensionVersion = 1;
                    }
                    if (active->malformedExtension)
                        properties[index].type = XR_TYPE_UNKNOWN;
                }
            }
            return Record("extensions");
        }

        static XRAPI_ATTR XrResult XRAPI_CALL CreateInstance(const XrInstanceCreateInfo *info, XrInstance *instance) {
            active->enabledLayer = info->enabledApiLayerCount == 1 && std::string_view{info->enabledApiLayerNames[0]} == "XR_APILAYER_TEST";
            active->enabledExtensions.clear();
            for (std::uint32_t index = 0; index < info->enabledExtensionCount; ++index)
                active->enabledExtensions.emplace_back(info->enabledExtensionNames[index]);
            const auto result = Record("instance");
            if (XR_SUCCEEDED(result) && !active->refusedInstanceExtension.empty() &&
                std::ranges::find(active->enabledExtensions, active->refusedInstanceExtension) != active->enabledExtensions.end())
                return XR_ERROR_EXTENSION_NOT_PRESENT;
            if (XR_SUCCEEDED(result) && active->refuseReprojectionInstance &&
                std::ranges::any_of(active->enabledExtensions, [](std::string_view name) {
                return name == XR_EXT_FRAME_SYNTHESIS_EXTENSION_NAME || name == XR_FB_SPACE_WARP_EXTENSION_NAME;
            }))
                return XR_ERROR_EXTENSION_NOT_PRESENT;
            if (XR_SUCCEEDED(result)) {
                *instance = NativeHandle<XrInstance>(++active->liveInstances);
            }
            return result;
        }

        static XRAPI_ATTR XrResult XRAPI_CALL DestroyInstance(XrInstance) {
            const auto result = Record("destroy-instance");
            if (active->failInstanceRetirement)
                return XR_ERROR_RUNTIME_FAILURE;
            if (result == XR_SUCCESS)
                --active->liveInstances;
            return result;
        }

        static XRAPI_ATTR XrResult XRAPI_CALL System(XrInstance, const XrSystemGetInfo *, XrSystemId *system) {
            const auto result = Record("system");
            if (XR_SUCCEEDED(result))
                *system = 1;
            return result;
        }

        static XRAPI_ATTR XrResult XRAPI_CALL CreateSession(XrInstance, const XrSessionCreateInfo *, XrSession *session) {
            const auto result = Record("session");
            if (XR_SUCCEEDED(result)) {
                *session = NativeHandle<XrSession>(++active->liveSessions);
                active->lastSession = *session;
                if (active->staleAfterSession)
                    active->stale = true;
            }
            return result;
        }

        static XRAPI_ATTR XrResult XRAPI_CALL DestroySession(XrSession) {
            if (active->retirement.owner) {
                active->retirement.rejectedSession = active->retirement.owner->RetireSession().HasError();
                active->retirement.rejectedFull = active->retirement.owner->Close().HasError();
            }
            const auto result = Record("destroy-session");
            if (active->failRetirement)
                return XR_ERROR_RUNTIME_FAILURE;
            if (result == XR_SUCCESS)
                --active->liveSessions;
            return result;
        }

        static XRAPI_ATTR XrResult XRAPI_CALL GetProc(XrInstance instance, const char *name, PFN_xrVoidFunction *function) {
            ++active->dispatchLookups;
            *function = nullptr;
            if (active->absent == name || (instance != XR_NULL_HANDLE && active->instanceDispatchAbsent == name))
                return XR_ERROR_FUNCTION_UNSUPPORTED;

            struct DispatchEntry {
                std::string_view name;
                PFN_xrVoidFunction function;
            };

            const std::array dispatch{DispatchEntry{"xrEnumerateApiLayerProperties", reinterpret_cast<PFN_xrVoidFunction>(&Layers)},
                                      DispatchEntry{"xrEnumerateInstanceExtensionProperties",
                                                    reinterpret_cast<PFN_xrVoidFunction>(&Extensions)},
                                      DispatchEntry{"xrCreateInstance", reinterpret_cast<PFN_xrVoidFunction>(&CreateInstance)},
                                      DispatchEntry{"xrDestroyInstance", reinterpret_cast<PFN_xrVoidFunction>(&DestroyInstance)},
                                      DispatchEntry{"xrGetSystem", reinterpret_cast<PFN_xrVoidFunction>(&System)},
                                      DispatchEntry{"xrCreateSession", reinterpret_cast<PFN_xrVoidFunction>(&CreateSession)},
                                      DispatchEntry{"xrDestroySession", reinterpret_cast<PFN_xrVoidFunction>(&DestroySession)}};
            const auto entry = std::ranges::find(dispatch, std::string_view{name}, &DispatchEntry::name);
            if (entry == dispatch.end())
                return active->resolveExtra ? active->resolveExtra(instance, name, function) : XR_ERROR_FUNCTION_UNSUPPORTED;
            *function = entry->function;
            return active->malformedDispatch == name ? XR_TIMEOUT_EXPIRED : XR_SUCCESS;
        }
    };

    class Library final : public Platform::DynamicLibrary {
    public:
        bool *destroyed{};

        explicit Library(bool *retired = nullptr) : destroyed(retired) {}

        ~Library() override {
            if (destroyed)
                *destroyed = true;
        }

        void *GetSymbol(std::string_view name) const noexcept override {
            if (Script::active->absent == name)
                return nullptr;
            if (name == "xrGetInstanceProcAddr")
                return reinterpret_cast<void *>(&Script::GetProc);
            if (name == "xrDestroyInstance")
                return reinterpret_cast<void *>(&Script::DestroyInstance);
            return nullptr;
        }
    };

    class Graphics final : public IOpenXRGraphicsBinding {
    public:
        XrBaseInStructure binding{XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR, nullptr};

        const char *RequiredExtension() const noexcept override {
            return "XR_KHR_vulkan_enable2";
        }

        Result<void> ValidatePreparation() const override {
            return Script::active->stale ? Result<void>::Failure(MakeError(XRErrors::CapabilityStale)) : Result<void>::Success();
        }

        Result<void> Validate(const XRSessionId &) const override {
            return Script::active->stale ? Result<void>::Failure(MakeError(XRErrors::CapabilityStale)) : Result<void>::Success();
        }

        Result<const XrBaseInStructure *> Prepare(XrInstance, XrSystemId, NativeOpenXRDispatch) override {
            if (Script::active->throwAfterInstance)
                throw std::runtime_error("injected private graphics failure");
            if (Script::active->throwUnknownAfterInstance)
                throw 7;
            const auto result = Script::Record("graphics");
            return XR_FAILED(result) ? Result<const XrBaseInStructure *>::Failure(MakeError(XRErrors::OperationUnavailable))
                                     : Result<const XrBaseInStructure *>::Success(&binding);
        }

        void Release() noexcept override {
            Script::active->calls.push_back("release-graphics");
        }
    };

    class Fence final : public IOpenXRCompositionFence {
    public:
        std::function<void()> onValidate;

        Result<void> ValidatePreparation(const XRLoaderPreflightSnapshot &preflight,
                                         const XRLoaderPreflightAttempt attempt) const override {
            if (Script::active->stale)
                return Result<void>::Failure(MakeError(XRErrors::CapabilityStale));
            return ValidateXRLoaderPreflight(preflight, attempt, preflight.Backend(), preflight.InstallRecord(),
                                             preflight.ProductProfile());
        }

        Result<void> Validate(const XRSessionId &, const XRLoaderPreflightSnapshot &, const XRFeaturePlan &) const override {
            if (onValidate)
                onValidate();
            return Script::active->stale ? Result<void>::Failure(MakeError(XRErrors::CapabilityStale)) : Result<void>::Success();
        }
    };

    inline XRLoaderPreflightSnapshot Preflight(const XRPreflightProductMode mode = XRPreflightProductMode::Shipping) {
        const XRLoaderPreflightRequest request{.attempt = IdentityValue<XRLoaderPreflightAttempt>(1),
                                               .backend = IdentityValue<XRBackendId>(2),
                                               .installRecord = IdentityValue<XRInstallRecordId>(3),
                                               .productProfile = IdentityValue<XRProductProfileId>(4),
                                               .productMode = mode,
                                               .admittedLoaderVersions = {{1, 0, 0}, {1, 1, 63}}};
        const XRLoaderProbeEvidence evidence{.attempt = request.attempt,
                                             .loader = XRLoaderAvailability::Available,
                                             .runtime = XRRuntimeAvailability::Available,
                                             .system = XRSystemAvailability::Supported,
                                             .loaderApiVersion = {1, 1, 0},
                                             .runtimeGeneration = IdentityValue<XRRuntimeGeneration>(1),
                                             .consumedProbeSteps = 3};
        const auto result = CreateXRLoaderPreflightSnapshot(request, evidence);
        REQUIRE(result.HasValue());
        return result.Value();
    }

    inline XRCapabilitySnapshot Capabilities(std::uint32_t maximumActions = 16, const bool synthesis = false, const bool quad = false) {
        XRCapabilityDescriptor descriptor{.system = {.runtime = IdentityValue<XRRuntimeGeneration>(1),
                                                     .slot = {.index = 1, .generation = 1}},
                                          .revision = IdentityValue<XRCapabilityRevision>(1),
                                          .limits = {.maximumViews = quad ? 4U : 2U,
                                                     .maximumSpaces = 8,
                                                     .maximumActions = maximumActions,
                                                     .maximumDevices = 4}};
        descriptor.states.fill(XRCapabilityState::Available);
        descriptor.states[static_cast<std::size_t>(XRCapability::SpaceWarp)] =
            synthesis ? XRCapabilityState::Available : XRCapabilityState::Unsupported;
        const auto result = XRCapabilitySnapshot::Create(descriptor);
        REQUIRE(result.HasValue());
        return result.Value();
    }

    inline XRFeaturePlan Plan(const XRCapabilitySnapshot &capabilities) {
        const auto result =
            NegotiateXRFeatures(capabilities, capabilities.System(), capabilities.Revision(),
                                {.profile = XRFeatureProfile::Projection1_0,
                                 .requestedLimits = {.maximumViews = 2, .maximumSpaces = 2, .maximumActions = 8, .maximumDevices = 1}});
        REQUIRE(result.plan.has_value());
        return *result.plan;
    }

    struct Fixture final {
        Script script;
        Graphics graphics;
        Fence fence;
        XRLoaderPreflightSnapshot preflight{Preflight()};
        XRCapabilitySnapshot capabilities{Capabilities()};
        XRFeaturePlan plan{Plan(capabilities)};
        std::shared_ptr<Library> library{std::make_shared<Library>()};
        OpenXRNativeSession owner{library, graphics, fence};

        NativeSessionRequest Request(std::uint32_t generation = 1) const {
            return {.candidate = {capabilities.System(), {.index = 1, .generation = generation}},
                    .preflight = preflight,
                    .capabilities = capabilities,
                    .plan = plan,
                    .activeAttempt = preflight.Attempt(),
                    .productMode = preflight.ProductMode()};
        }
    };
}  // namespace Horo::Tests::OpenXR
