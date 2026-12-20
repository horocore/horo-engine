#include "EditorVulkanXrViewportAccess.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "Horo/Foundation/Logging/StructuredLogStore.h"
#include "Horo/Runtime/Render/MultiviewSceneExtraction.h"
#include "Horo/Runtime/Render/NullBackendModule.h"
#include "Horo/Runtime/Render/RenderOriginScene.h"
#include "Horo/Runtime/RuntimeHost.h"
#include "Horo/Runtime/Save/SaveCaptureSnapshot.h"
#include "Horo/Runtime/Scene/PrimitiveMesh.h"
#include "Horo/Security/SecureMemory.h"
#include "Horo/Security/SecurityErrors.h"
#include "Horo/WorldStreaming/WorldPartitionRegistry.h"
#include "Horo/WorldStreaming/WorldStreamingRuntimeComposition.h"
#include "Horo/XR/XRAnchorPersistence.h"
#include "Horo/XR/XRSessionErrors.h"
#include "OpenXRApplicationSession.h"
#include "OpenXRApplicationVulkanTestSupport.h"
#include "OpenXRFrameMetricsTestSupport.h"
#include "OpenXRPlatformTime.h"
#include "OpenXRPlayHost.h"
#include "RenderExternalImages.h"
#include "VulkanExternalImages.h"
#include "editor/document/EditorAssetMeshCache.h"
#include "editor/document/RuntimeSceneConversion.h"
#include "editor/renderer/vulkan/EditorViewportRendererVulkan.h"
#include "internal/CharacterSceneFixedAccess.h"
#include "support/OpenXRApplicationNativeTestSupport.h"
#include "support/OpenXRInstalledProductTestFixture.h"
#include "support/OpenXRLightTestSupport.h"
#include "support/OpenXRPassthroughTestSupport.h"
#include "support/OpenXRPlaneCaptureTestSupport.h"
#include "unit/editor/SceneDocumentHierarchyFixture.h"
#include "unit/runtime/physics/CharacterWorldTestHelpers.h"
#include "unit/runtime/world_streaming/WorldStreamingTestUtils.h"

#include <algorithm>
#include <bit>
#include <catch2/catch_approx.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <functional>
#include <iterator>
#include <semaphore>
#include <thread>
#include <type_traits>
#include <utility>

namespace {
    thread_local PFN_xrGetInstanceProcAddr resolveNativePlayFixture{};
}

extern "C" [[gnu::visibility("default")]] XRAPI_ATTR XrResult XRAPI_CALL HoroTestOpenXRResolve(XrInstance instance, const char *name,
                                                                                               PFN_xrVoidFunction *function) {
    if (resolveNativePlayFixture) {
        const auto result = resolveNativePlayFixture(instance, name, function);
        if (result != XR_ERROR_FUNCTION_UNSUPPORTED)
            return result;
    }
    return Horo::Tests::OpenXRApplication::ApplicationNativeScript::Resolve(instance, name, function);
}

static_assert(!std::is_default_constructible_v<Horo::Application::Internal::OpenXRPlayHost::ConstructionKey>);
static_assert(!std::is_aggregate_v<Horo::Application::Internal::OpenXRPlayHost::ConstructionKey>);

namespace Horo::Tests::OpenXRApplication {
    namespace {
        namespace Host = Horo::Application::Internal;
        using OpenXRProduct::RequireValue;

        /** @brief Installs the existing digital action as the left controller's World UI pointer. */
        std::string PointerBindingDocument() {
            auto document = OpenXRProduct::Json::parse(OpenXRProduct::InstalledProductFixture::BindingDocument());
            document["worldUiPointer"] = {{"action", document["actions"][0]["id"]}, {"maximumDistanceMeters", 6.0F}};
            document["poses"].push_back({{"profile", 1},
                                         {"set", 1},
                                         {"role", static_cast<unsigned>(XR::XRTrackedDeviceRole::LeftController)},
                                         {"kind", static_cast<unsigned>(XR::XRTrackedPoseKind::Aim)},
                                         {"path", "/user/hand/left/input/aim/pose"},
                                         {"label", "Aim"}});
            return document.dump();
        }

        struct MountedOriginFixture final {
            const WorldStreaming::WorldStreamingRuntimeCompositionConfig config = Config();
            const std::array<int, 4> serviceInstances{1, 2, 3, 4};
            std::unique_ptr<WorldStreaming::WorldPartitionRegistry> registry = PublishPartition(config.owner);
            WorldStreaming::WorldStreamingRuntimeComposition composition;

            explicit MountedOriginFixture(const WorldStreaming::OriginFrame &origin)
                : composition(RequireValue(
                      WorldStreaming::WorldStreamingRuntimeComposition::CreateWithOrigin(config, Services(), *registry, origin))) {}

        private:
            static WorldStreaming::WorldStreamingRuntimeCompositionConfig Config() {
                using namespace WorldStreaming;
                using TestSupport::IdentityFrom;
                return {.owner = TestSupport::WorldOwner(),
                        .revision = IdentityFrom<StreamingRuntimeCompositionRevision>(1),
                        .schedulerOwner = IdentityFrom<StreamingSchedulerLedgerId>(1),
                        .schedulerLimits = {.concurrentOperations = 1,
                                            .capacityUnits = 1,
                                            .concurrency = {.profile = WorldPartitionProjectProfile::Editor,
                                                            .revision = IdentityFrom<StreamingConcurrencyRevision>(1),
                                                            .loads = 1,
                                                            .activations = 1,
                                                            .retirements = 1}},
                        .maximumFeatureAdapters = 1};
            }

            static std::unique_ptr<WorldStreaming::WorldPartitionRegistry> PublishPartition(
                const WorldStreaming::StreamingRuntimeOwnerToken &owner) {
                using namespace WorldStreaming;
                using TestSupport::IdentityFrom;
                auto registry = RequireValue(WorldPartitionRegistry::Create(IdentityFrom<WorldPartitionRegistryId>(1), owner, {1, 1}));
                const auto anchor = Math::WorldCoordinate64::FromMillimeters(0, 0, 0);
                const auto end = Math::WorldCoordinate64::FromMillimeters(999, 999, 999);
                const auto grid = RequireValue(WorldCellQuantizationPolicy::Create(anchor, 1'000, {0, 0, 0, 0, 0, 0}, 1));
                const auto layer = TestSupport::Layer();
                const std::array layers{WorldLayerDescriptor{layer, "base", WorldLayerOwnership::WorldStreaming, WorldLayerFlags::None}};
                const std::array cells{WorldPartitionCellDescriptor{{0, 0, 0, 0, layer}, {TestSupport::Asset(1)}}};
                auto partition =
                    RequireValue(WorldPartitionDescriptor::Create({}, owner.partition, {anchor, end}, grid, layers, cells, {1, 1, 16}));
                REQUIRE(registry->Publish(std::move(partition), IdentityFrom<WorldPartitionRegistryRevision>(1)).HasValue());
                return registry;
            }

            [[nodiscard]] std::array<WorldStreaming::StreamingRuntimeServiceBinding, 4> Services() const {
                using namespace WorldStreaming;
                using TestSupport::IdentityFrom;
                using enum StreamingRuntimeServiceRole;
                constexpr std::array roles{Planner, AssetProvider, SceneRuntime, FeatureAdapter};
                std::array<StreamingRuntimeServiceBinding, roles.size()> bindings{};
                for (std::size_t i = 0; i < roles.size(); ++i)
                    bindings[i] = {IdentityFrom<StreamingRuntimeServiceId>(i + 1), IdentityFrom<StreamingRuntimeServiceRevision>(1),
                                   roles[i], &serviceInstances[i]};
                return bindings;
            }
        };

        /** @brief Limits initialization diagnostics to eight typed causes and bounded message/identity text per cause. */
        std::string ViewportInitializationError(const Error &error) {
            std::string text;
            const auto *current = &error;
            for (std::size_t depth = 0; current && depth < 8; ++depth) {
                if (!text.empty())
                    text += " <- ";
                text += current->domain.Value().substr(0, 96);
                text += "/";
                text += current->code.Value().substr(0, 96);
                text += ": ";
                text += current->message.substr(0, 256);
                current = current->cause.Get();
            }
            return text;
        }

        ConfigurationSchema XrSchema() {
            ConfigurationSchema schema;
            for (const auto &descriptor : XR::XRProjectSettingDescriptors())
                REQUIRE(schema.Register(descriptor).HasValue());
            REQUIRE(schema.Seal().HasValue());
            return schema;
        }

        /** @brief Revokes through the real operator route while native plane scan dispatch is still active. */
        struct PlaneScanRevocation final {
            static inline PlaneScanRevocation *armed{};
            Editor::IEditorXrPlaneCapturePreview &preview;
            bool observed{};

            explicit PlaneScanRevocation(Editor::IEditorXrPlaneCapturePreview &target) : preview(target) {
                armed = this;
            }

            ~PlaneScanRevocation() {
                if (armed == this)
                    armed = nullptr;
            }

            static XRAPI_ATTR XrResult XRAPI_CALL Start(XrSpatialContextEXT context, const XrSpatialDiscoverySnapshotCreateInfoEXT *info,
                                                        XrFutureEXT *future) {
                const auto result = OpenXR::SpatialCaptureScript::StartScan(context, info, future);
                if (auto *revocation = std::exchange(armed, nullptr)) {
                    revocation->observed = true;
                    revocation->preview.RevokePlaneCapture();
                }
                return result;
            }

            static XRAPI_ATTR XrResult XRAPI_CALL Resolve(XrInstance instance, const char *name, PFN_xrVoidFunction *function) {
                if (std::string_view{name} == "xrCreateSpatialDiscoverySnapshotAsyncEXT") {
                    *function = std::bit_cast<PFN_xrVoidFunction>(&Start);
                    return XR_SUCCESS;
                }
                return OpenXR::SpatialCaptureScript::GetProc(instance, name, function);
            }
        };

        /** @brief Selects the same complete quad profile for instrumented and native Vulkan Play tests. */
        void ConfigureQuadProjection(ApplicationNativeScript &script, ConfigurationResolutionRequest &request) {
            request.invocation.emplace(SettingKey{"xr.capability_profile"},
                                       ConfigurationInputValue{static_cast<std::int64_t>(XR::XRFeatureProfile::FoveatedInsetProjection),
                                                               std::nullopt});
            request.invocation.emplace(SettingKey{"xr.limits.views"}, ConfigurationInputValue{std::int64_t{4}, std::nullopt});
            script.census.advertisesQuad = true;
            script.events.expectedViewConfiguration = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO_WITH_FOVEATED_INSET;
            script.presentation.quad = true;
            script.presentation.count = 4;
            script.frames.expectedViews = 4;
        }

        /** @brief Owns real installation, native preparation and canonical scene/input parents through explicit cleanup. */
        struct ApplicationFixture final {
            static constexpr std::int64_t VignettePercent = 40;
            ApplicationNativeScript script;
            OpenXRProduct::InstalledProductFixture product;
            ConfigurationService configuration{XrSchema()};
            PreparedGraphicsPort graphics;
            std::unique_ptr<ApplicationVulkanFixture> vulkan;
            PreparedGraphicsPort *activeGraphics{&graphics};
            RenderNative::VulkanEditorGraphicsBridge bridge;
            DeterministicClock schedulerClock;
            std::unique_ptr<Runtime::RuntimeHost> scheduler{
                RequireValue(Runtime::RuntimeHost::Create(schedulerClock, {.fixedStep = Duration::FromMilliseconds(10)}))};
            Editor::SceneDocument document;
            const Editor::SceneDocumentTestSupport::HierarchySceneObjects objects{
                Editor::SceneDocumentTestSupport::MakeHierarchyScene(document)};
            Runtime::PrimitiveMeshCache primitives;
            Editor::EditorAssetMeshCache assets;
            Editor::EditorXrSceneSourceOwner source{document, primitives, assets};
            const Runtime::RuntimeSceneDefinition definition{
                RequireValue(Editor::ConvertSceneDocumentToRuntime(document.Snapshot(), Runtime::SceneDefinitionId{1}))};
            std::unique_ptr<Runtime::RuntimeScene> scene{RequireValue(Runtime::RuntimeScene::Create(definition, {1}))};
            Input::InputRouter router;
            Input::InputContextToken inputContext; /**< Outlives all session/play borrowers and is destroyed before its router. */
            std::shared_ptr<const Host::OpenXRApplicationBindings> bindings{product.ReadBindings()};
            std::unique_ptr<Host::OpenXRApplicationSession> session;
            Render::RenderBackendRegistry renderers;
            std::unique_ptr<Render::RenderFrontend> frontend;
            std::unique_ptr<Editor::EditorViewportRendererVulkan> viewport;
            std::unique_ptr<Host::OpenXRPlayHost> play;
            bool admission{true};
            const ErrorCodeDescriptor *admissionFailure{&XR::XRErrors::RuntimeRejected};
            std::function<void()> onCheckAdmission;

            enum class ProjectionFixture {
                Quad,
                QuadPlay,
                QuadPlayStereoRenderer
            };

            enum class ProjectionTiming {
                Synthetic,
                Unsupported,
                Supported
            };

            explicit ApplicationFixture(ProjectionTiming timing, const bool fixedFoveation = false,
                                        const std::uint32_t maximumProjectionViews = 2, ConfigurationResolutionRequest request = {})
                : ApplicationFixture(true, 5, XR::XRProjectFeaturePolicy::Unrequested, XR::XRProjectFeaturePolicy::Unrequested,
                                     XR::XRProjectFeaturePolicy::Unrequested, false, std::nullopt, XR::XRProjectFeaturePolicy::Unrequested,
                                     false, {}, nullptr, false, false, fixedFoveation, maximumProjectionViews, false, timing,
                                     std::move(request)) {}

            explicit ApplicationFixture(ProjectionFixture mode,
                                        const std::optional<XR::XRLoaderApiVersion> maximumLoaderVersion = std::nullopt)
                : ApplicationFixture(true, 5, XR::XRProjectFeaturePolicy::Unrequested, XR::XRProjectFeaturePolicy::Unrequested,
                                     XR::XRProjectFeaturePolicy::Unrequested, false, std::nullopt, XR::XRProjectFeaturePolicy::Unrequested,
                                     false, {}, nullptr, false, false, false, mode == ProjectionFixture::QuadPlayStereoRenderer ? 2U : 4U,
                                     mode != ProjectionFixture::Quad, ProjectionTiming::Synthetic, {}, maximumLoaderVersion) {}

            explicit ApplicationFixture(const bool render = false, const std::int64_t maximumSpaces = 5,
                                        const XR::XRProjectFeaturePolicy depth = XR::XRProjectFeaturePolicy::Unrequested,
                                        const XR::XRProjectFeaturePolicy hands = XR::XRProjectFeaturePolicy::Unrequested,
                                        const XR::XRProjectFeaturePolicy stage = XR::XRProjectFeaturePolicy::Unrequested,
                                        const bool synthesis = false, std::optional<std::string> controllerBindings = std::nullopt,
                                        const XR::XRProjectFeaturePolicy gaze = XR::XRProjectFeaturePolicy::Unrequested,
                                        const bool planePreview = false,
                                        std::shared_ptr<const Host::IOpenXRPassthroughPermission> passthrough = {},
                                        const XR::IXRHandGesturePolicy *handGestures = nullptr, const bool anchorPreview = false,
                                        const bool anchorPersistence = false, const bool fixedFoveation = false,
                                        const std::uint32_t maximumProjectionViews = 2, const bool quadPlay = false,
                                        const ProjectionTiming timing = ProjectionTiming::Synthetic,
                                        ConfigurationResolutionRequest request = {},
                                        const std::optional<XR::XRLoaderApiVersion> maximumLoaderVersion = std::nullopt)
                : product{HORO_TEST_OPENXR_LOADER, std::move(controllerBindings), std::nullopt, maximumLoaderVersion} {
                request.invocation.emplace(SettingKey{"xr.enabled"}, ConfigurationInputValue{true, std::nullopt});
                if (quadPlay)
                    ConfigureQuadProjection(script, request);
                if (planePreview)
                    request.invocation.emplace(SettingKey{"xr.preview.spatial_planes"}, ConfigurationInputValue{true, std::nullopt});
                if (anchorPreview)
                    request.invocation.emplace(SettingKey{"xr.preview.spatial_anchors"}, ConfigurationInputValue{true, std::nullopt});
                if (anchorPersistence)
                    request.invocation.emplace(SettingKey{"xr.persistence.spatial_anchors"}, ConfigurationInputValue{true, std::nullopt});
                if (gaze != XR::XRProjectFeaturePolicy::Unrequested) {
                    request.invocation.emplace(SettingKey{"xr.features.eye_gaze"},
                                               ConfigurationInputValue{static_cast<std::int64_t>(gaze), std::nullopt});
                    script.native.gazeExtension = true;
                    ++script.native.extensionCount;
                    script.census.gazeSupport = XR_TRUE;
                }
                if (fixedFoveation) {
                    request.invocation.emplace(SettingKey{"xr.features.fixed_foveation"},
                                               ConfigurationInputValue{static_cast<std::int64_t>(
                                                                           XR::XRProjectFeaturePolicy::OptionalProjection),
                                                                       std::nullopt});
                    static constexpr std::array extra{std::string_view{XR_HTC_FOVEATION_EXTENSION_NAME}};
                    script.native.extraExtensions = extra;
                    ++script.native.extensionCount;
                }
                if (depth != XR::XRProjectFeaturePolicy::Unrequested) {
                    request.invocation.emplace(SettingKey{"xr.features.depth_composition"},
                                               ConfigurationInputValue{static_cast<std::int64_t>(depth), std::nullopt});
                    script.native.depthExtension = true;
                    ++script.native.extensionCount;
                }
                if (hands != XR::XRProjectFeaturePolicy::Unrequested) {
                    request.invocation.emplace(SettingKey{"xr.features.hand_tracking"},
                                               ConfigurationInputValue{static_cast<std::int64_t>(hands), std::nullopt});
                    request.invocation.emplace(SettingKey{"xr.limits.devices"}, ConfigurationInputValue{std::int64_t{5}, std::nullopt});
                    script.native.handExtension = true;
                    ++script.native.extensionCount;
                    script.census.handsSupported = true;
                }
                if (stage != XR::XRProjectFeaturePolicy::Unrequested)
                    request.invocation.emplace(SettingKey{"xr.features.stage_space"},
                                               ConfigurationInputValue{static_cast<std::int64_t>(stage), std::nullopt});
                if (synthesis) {
                    request.invocation.emplace(SettingKey{"xr.features.space_warp"},
                                               ConfigurationInputValue{static_cast<std::int64_t>(
                                                                           XR::XRProjectFeaturePolicy::OptionalProjection),
                                                                       std::nullopt});
                    script.native.synthesisExtension = true;
                    ++script.native.extensionCount;
                }
                // Play reserves five canonical spaces besides any authored controller pose spaces.
                request.invocation.emplace(SettingKey{"xr.limits.spaces"}, ConfigurationInputValue{maximumSpaces, std::nullopt});
                if (bindings->locomotion)
                    request.invocation.emplace(SettingKey{"xr.locomotion.maximum_vignette_percent"},
                                               ConfigurationInputValue{VignettePercent, std::nullopt});
                if (bindings->locomotion && std::holds_alternative<Host::OpenXRArmSwingBinding>(bindings->locomotion->translation))
                    request.invocation.try_emplace(SettingKey{"xr.limits.devices"}, ConfigurationInputValue{std::int64_t{3}, std::nullopt});
                REQUIRE(configuration.ResolveAndCommit(request).HasValue());
                const auto settings = RequireValue(XR::ResolveXRProjectSettings(configuration.Snapshot()));
                product.policy->passthroughPermission = std::move(passthrough);
                session = std::make_unique<Host::OpenXRApplicationSession>(Host::OpenXRApplicationAuthorities{configuration, *product.host,
                                                                                                              product.Root(),
                                                                                                              product.host->Generation(),
                                                                                                              [this] {
                    if (onCheckAdmission)
                        onCheckAdmission();
                    return admission ? Result<void>::Success() : Result<void>::Failure(MakeError(*admissionFailure));
                }, handGestures},
                                                                           settings, product.Candidate(), *product.policy);
                if (render) {
                    vulkan = std::make_unique<ApplicationVulkanFixture>(timing == ProjectionTiming::Supported);
                    activeGraphics = &vulkan->port;
                    REQUIRE(renderers
                                .Register(
                                    {Render::RenderBackendId{"vulkan"}, "Scripted native Vulkan",
                                     std::make_unique<Render::VulkanExternalTest::ExternalGraphProvider>(vulkan->native,
                                                                                                         Render::RenderBackendId{"vulkan"},
                                                                                                         [this] {
                        vulkan->port.ReleaseDrainedChild();
                    }, maximumProjectionViews, timing == ProjectionTiming::Synthetic)})
                                .HasValue());
                } else {
                    REQUIRE(Render::RegisterNullRenderBackend(renderers).HasValue());
                }
                REQUIRE(bridge.Attach(*activeGraphics));
                REQUIRE(renderers.Seal().HasValue());
                frontend =
                    RequireValue(Render::RenderFrontend::Create(renderers, Render::RenderBackendId{render ? "vulkan" : "null"},
                                                                Render::RenderBackendConfig{}, {}, {.budget = {.maximumBlocks = 4096}}));
                Editor::EditorVulkanViewportCook viewportCook;
                if (render) {
                    const auto cooked = ApplicationVulkanFixture::Cook(false);
                    viewportCook = RequireValue(
                        Editor::LoadEditorVulkanViewportCook(cooked.compiled.payload,
                                                             RequireValue(Render::EncodeReflectedShaderArtifact(cooked.reflected))));
                    const auto shadow = ApplicationVulkanFixture::CookShadow();
                    viewportCook.shadow = RequireValue(
                        Editor::LoadEditorVulkanShadowCook(shadow.compiled.payload,
                                                           RequireValue(Render::EncodeReflectedShaderArtifact(shadow.reflected))));
                }
                viewport = std::make_unique<Editor::EditorViewportRendererVulkan>(*frontend, bridge, std::move(viewportCook));
                if (render) {
                    const auto initialized = viewport->Initialize();
                    INFO((initialized.HasError() ? ViewportInitializationError(initialized.ErrorValue()) : "Viewport initialized."));
                    REQUIRE(initialized.HasValue());
                    const auto cooked = ApplicationVulkanFixture::Cook(true);
                    RequireValue(viewport->PrepareXrProgram(RequireValue(
                        Editor::LoadEditorVulkanMultiviewCook(cooked.compiled.payload,
                                                              RequireValue(Render::EncodeReflectedShaderArtifact(cooked.reflected))))));
                }
            }

            ApplicationFixture(std::string bindingsDocument, ConfigurationResolutionRequest settings, const std::int64_t spaces)
                : ApplicationFixture(true, spaces, XR::XRProjectFeaturePolicy::Unrequested, XR::XRProjectFeaturePolicy::Unrequested,
                                     XR::XRProjectFeaturePolicy::Unrequested, false, std::move(bindingsDocument),
                                     XR::XRProjectFeaturePolicy::Unrequested, false, {}, nullptr, false, false, false, 2, false,
                                     ProjectionTiming::Synthetic, std::move(settings)) {}

            ApplicationFixture(const ApplicationFixture &) = delete;
            ApplicationFixture &operator=(const ApplicationFixture &) = delete;

            /** @brief Delivers real scripted stop events only after the production owner actually requested native exit. */
            Result<bool> ClosePlay() {
                if (!play)
                    return Result<bool>::Success(true);
                const auto closed = play->Close();
                if (closed.HasError() || closed.Value() || !script.events.running || script.events.exits == 0)
                    return closed;
                script.events.Push(XR_SESSION_STATE_STOPPING);
                script.events.Push(XR_SESSION_STATE_IDLE);
                return play->Close();
            }

            ~ApplicationFixture() {
                // Clear only test-injected failure controls. The real owners still perform every native release.
                script.native.fail = {};
                script.native.failRetirement = false;
                script.native.failInstanceRetirement = false;
                script.census.fail = {};
                script.graphics.failure = XR_SUCCESS;
                script.frames.waitResult = XR_SUCCESS;
                script.frames.beginResult = XR_SUCCESS;
                script.frames.endResult = XR_SUCCESS;
                if (vulkan)
                    vulkan->native.commandState.state.Complete();
                if (play) {
                    const auto tail = play->ProgressRenderTail();
                    INFO((tail.HasError() ? OpenXRProduct::ErrorText(tail.ErrorValue()) : "frame tail retired"));
                    auto closed = ClosePlay();
                    if (closed.HasError() || !closed.Value())
                        std::terminate();
                    play.reset();
                }
                if (session && session->Close().HasError())
                    std::terminate();
                session.reset();
                if (vulkan) {
                    static_cast<void>(frontend->BeginShutdown());
                    if (frontend->PollDrain().HasError())
                        std::terminate();
                    vulkan->port.ReleaseDrainedChild();
                }
                viewport.reset();
                frontend.reset();
                bridge.Detach(*activeGraphics);
            }

            void Prepare() {
                RequireValue(session->PrepareDiscovery());
                RequireValue(session->AttachGraphics(*activeGraphics, bridge));
                RequireValue(session->PrepareSession());
            }

            void CreatePlay(Host::OpenXRInputCaptureClock captureClock = {}, XR::OpenXRInternal::NativeFrameMetricHandles metrics = {}) {
                Prepare();
                play = RequireValue(Host::OpenXRPlayHost::Create({*session,
                                                                  router,
                                                                  *viewport,
                                                                  *frontend,
                                                                  bindings,
                                                                  scheduler->DispatchSource(),
                                                                  Duration::FromMilliseconds(10),
                                                                  {objects.parent.value},
                                                                  nullptr,
                                                                  metrics,
                                                                  captureClock}));
            }

            Input::InputActionCollection InputPort(const std::optional<Input::PlayerId> player = std::nullopt) {
                std::vector<Input::ActionDescriptor> registered{{Input::ActionId{"select"},
                                                                 bindings->schema.actions.front().valueType,
                                                                 Input::InputContextId{"gameplay"},
                                                                 true,
                                                                 {{.kind = Input::BindingControlKind::Key, .key = Input::Key::Space}}}};
                if (bindings->schema.actions.size() == 2) {
                    const auto &second = bindings->schema.actions.back();
                    registered.push_back({second.action,
                                          second.valueType,
                                          second.context,
                                          true,
                                          {{.kind = Input::BindingControlKind::Key, .key = Input::Key::Enter}}});
                }
                REQUIRE(router.SetActionMap(registered).HasValue());
                inputContext = router.PushContext(Input::InputContextId{"gameplay"}, Input::InputContextKind::Gameplay);
                return RequireValue(player ? router.ActionCollectionForPlayer(inputContext, *player)
                                           : router.ActionCollection(inputContext));
            }
        };
    }  // namespace

    TEST_CASE("Signed production application discovery retains actual preparation without issuing Ready", "[xr][application][lifecycle]") {
        ApplicationFixture fixture;
        CHECK(fixture.session->BorrowPreparation().HasError());
        fixture.Prepare();
        const auto prepared = fixture.session->BorrowPreparation();
        REQUIRE(prepared.HasValue());
        CHECK(prepared.Value().system.primaryViewCount == 2);
        CHECK(prepared.Value().session.spaceCount == 2);
        CHECK_FALSE(prepared.Value().native.Session().IsValid());
        CHECK_FALSE(fixture.session->RetainedSession().has_value());
        const auto calls = fixture.script.census.calls.size();
        REQUIRE(fixture.session->PrepareSession().HasValue());
        CHECK(fixture.script.census.calls.size() == calls);
        CHECK(fixture.session->PrepareDiscovery().HasError());
        REQUIRE(fixture.session->RetirePreparation().HasValue());
        CHECK(fixture.script.native.liveSessions == 0);
        CHECK(fixture.script.native.liveInstances == 1);
        REQUIRE(fixture.session->Close().HasValue());
        CHECK(fixture.script.native.liveInstances == 0);
    }

    TEST_CASE("Application input preparation can retry a denied replacement session on the original instance",
              "[xr][application][lifecycle]") {
        ApplicationFixture fixture;
        fixture.Prepare();
        REQUIRE(fixture.session->RetirePreparation().HasValue());
        const auto input = fixture.InputPort();
        const XR::OpenXRInternal::NativeTrackingSpaceRequest tracking{RequireValue(XR::XRWorldOriginRevision::Create(1)),
                                                                      XR::XRSpaceKind::Local, Math::Transform{}};
        const auto prepare = [&] {
            return fixture.session->PrepareInput(input, fixture.router, *fixture.bindings, tracking);
        };
        auto &native = fixture.script.native;
        native.fail = "session";
        native.failureResult = XR_ERROR_PERMISSION_INSUFFICIENT;
        const auto failed = prepare();
        REQUIRE(failed.HasError());
        CHECK(failed.ErrorValue().code.Value() == XR::XRErrors::PermissionDenied.code.Value());
        CHECK(fixture.session->BorrowPreparation().HasError());
        CHECK_FALSE(fixture.session->RetainedSession());
        CHECK(native.liveSessions == 0);
        CHECK(native.liveInstances == 1);
        REQUIRE(fixture.session->RetirePreparation().HasValue());

        native.fail = {};
        REQUIRE(prepare().HasValue());
        REQUIRE(fixture.session->BorrowPreparation().HasValue());
        CHECK(native.liveSessions == 1);
        CHECK(std::ranges::count(native.calls, "instance") == 1);
        REQUIRE(fixture.session->RetirePreparation().HasValue());
        CHECK(native.liveSessions == 0);
        CHECK(native.liveInstances == 1);
        REQUIRE(fixture.session->Close().HasValue());
        CHECK(native.liveInstances == 0);
    }

    TEST_CASE("Application native discovery failures preserve verified loader and partial owners for explicit cleanup",
              "[xr][application][lifecycle]") {
        ApplicationFixture fixture;
        SECTION("native instance creation") {
            fixture.script.native.fail = "instance";
        }
        SECTION("native system query") {
            fixture.script.native.fail = "system";
        }
        SECTION("census failure") {
            fixture.script.census.fail = "system-properties";
        }
        SECTION("graphics requirement failure") {
            fixture.script.graphics.failure = XR_ERROR_RUNTIME_FAILURE;
        }
        CHECK(fixture.session->PrepareDiscovery().HasError());
        CHECK(fixture.session->BorrowPreparation().HasError());
        CHECK_FALSE(fixture.session->RetainedSession().has_value());
        fixture.script.native.fail = {};
        fixture.script.census.fail = {};
        fixture.script.graphics.failure = XR_SUCCESS;
        REQUIRE(fixture.session->Close().HasValue());
        CHECK(fixture.script.native.liveInstances == 0);
        CHECK(fixture.script.native.liveSessions == 0);
    }

    TEST_CASE("Application native cleanup ignores revoked admission and retains failed destruction for retry",
              "[xr][application][lifecycle]") {
        ApplicationFixture fixture;
        fixture.Prepare();
        fixture.admission = false;
        CHECK(fixture.session->BorrowPreparation().HasError());
        fixture.script.native.failRetirement = true;
        CHECK(fixture.session->RetirePreparation().HasError());
        CHECK(fixture.script.native.liveSessions == 1);
        fixture.script.native.failRetirement = false;
        REQUIRE(fixture.session->RetirePreparation().HasValue());
        CHECK(fixture.script.native.liveSessions == 0);
        fixture.script.native.failInstanceRetirement = true;
        CHECK(fixture.session->Close().HasError());
        CHECK(fixture.script.native.liveInstances == 1);
        fixture.script.native.failInstanceRetirement = false;
        REQUIRE(fixture.session->Close().HasValue());
        CHECK(fixture.script.native.liveInstances == 0);
    }

    TEST_CASE("Actual application Play rejects an immutable space budget below its canonical reservation", "[xr][application][play]") {
        ApplicationFixture fixture{true, 2};
        fixture.CreatePlay();
        REQUIRE(fixture.play->SetPlayState(Editor::EditorPlayState::Playing).HasValue());
        const auto input = fixture.InputPort();
        REQUIRE(fixture.play->AttachInput(input, fixture.source.Port()).HasValue());
        auto participant = fixture.play->MakeSceneParticipant();
        const auto prepared = participant->Prepare(fixture.definition, fixture.scene->View());
        REQUIRE(prepared.HasError());
        CHECK(prepared.ErrorValue().code.Value() == XR::XRErrors::CapacityExceeded.code.Value());
        CHECK_FALSE(fixture.play->UsesXrScene());
        CHECK(fixture.play->PresentationState() == Host::OpenXRPlayPresentation::Pending);
    }

    TEST_CASE("Selected OpenXR Play calibrates mounted origin before structural publication", "[xr][application][play][mounted_origin]") {
        namespace WS = WorldStreaming;
        ApplicationFixture fixture{true};
        fixture.CreatePlay();
        REQUIRE(fixture.play->SetPlayState(Editor::EditorPlayState::Playing).HasValue());
        REQUIRE(fixture.play->AttachInput(fixture.InputPort(), fixture.source.Port()).HasValue());
        constexpr std::int64_t globalX = 9'007'199'254'740'993;
        const auto originPosition = Math::WorldCoordinate64::FromMillimeters(globalX, 0, 0);
        const auto anchor = Math::WorldCoordinate64::FromMillimeters(globalX + 1000, 2000, 3000);
        const auto origin = RequireValue(
            WS::OriginFrame::Create({RequireValue(WS::OriginFrameId::Create(7)), RequireValue(WS::OriginFrameRevision::Create(3)),
                                     RequireValue(WS::OriginGeneration::Create(1))},
                                    originPosition));
        MountedOriginFixture mounted{origin};
        REQUIRE(mounted.composition.Origin() != nullptr);
        const auto view = RequireValue(fixture.frontend->CreateRenderViewIdentity());
        const WS::OriginRebaseParticipantRequirement requirement{RequireValue(WS::OriginRebaseParticipantId::Create(7)),
                                                                 RequireValue(WS::OriginRebaseParticipantRevision::Create(1))};
        auto adapter = RequireValue(Render::RenderOriginSceneAdapter::Create(*mounted.composition.Origin(), view, requirement, {2, 0, 0}));
        const auto runtime = fixture.scene->View().RuntimeId();
        const Render::RenderOriginSceneSource source{{originPosition,
                                                      Math::WorldCoordinate64::FromMillimeters(9'007'199'254'740'993, 0, -1000)},
                                                     {},
                                                     {},
                                                     runtime.value};
        const auto frame = RequireValue(adapter->Capture(source, Render::RenderOriginCoordinateBasis::OriginRelative));
        std::shared_ptr<const Render::RenderOriginLocalScene> packet =
            std::make_shared<Render::RenderOriginLocalScene>(RequireValue(frame.OriginScene({})));
        bool read{};
        Math::Transform placement{.translation = RequireValue(origin.ToLocal(anchor)).Value()};
        auto participant = fixture.play->MakeSceneParticipant([&](const Runtime::RuntimeSceneView &candidate, Runtime::SceneObjectId root) {
            CHECK(candidate.SameIncarnation(fixture.scene->View()));
            CHECK(root.IsValid());
            read = true;
            return Result<Editor::EditorMountedXrScene>::Success({packet, root, placement});
        });
        SECTION("exact relation is observed at the same native clock before publication") {
            auto prepared = participant->Prepare(fixture.definition, fixture.scene->View());
            REQUIRE(prepared.HasValue());
            CHECK(read);
            CHECK_FALSE(fixture.play->UsesXrScene());
            CHECK(fixture.script.actions.tracking.locatedTime == fixture.script.clock.sample);
            REQUIRE(prepared.Value()->ValidatePublication().HasValue());
            prepared.Value()->Publish();
            CHECK(fixture.play->UsesXrScene());
            const auto retained = fixture.session->RetainedSession();
            REQUIRE(retained.has_value());
            const auto session = fixture.play->ReadReferences(*retained);
            REQUIRE(session.HasValue());
            CHECK(session.Value().local.worldOriginRevision.Value() == 3);
            REQUIRE(mounted.composition.BeginShutdown(mounted.config.owner).HasValue());
            CHECK(fixture.play->UpdateScene(fixture.scene->View()).HasError());
            CHECK_FALSE(fixture.play->UsesXrScene());
        }
        SECTION("mismatched authored placement cannot publish the candidate") {
            placement.translation.x = 1.25F;
            const auto rejected = participant->Prepare(fixture.definition, fixture.scene->View());
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == XR::XRErrors::PoseInvalid.code.Value());
            CHECK(fixture.script.actions.tracking.locatedTime == fixture.script.clock.sample);
            CHECK_FALSE(fixture.play->UsesXrScene());
        }
        SECTION("inferred location cannot publish the candidate") {
            fixture.script.actions.tracking.flags &= ~XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
            const auto rejected = participant->Prepare(fixture.definition, fixture.scene->View());
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == XR::XRErrors::OperationUnavailable.code.Value());
            CHECK_FALSE(fixture.play->UsesXrScene());
        }
        SECTION("definitive native calibration loss withdraws the right owner before cleanup") {
            const auto failure = GENERATE(XR_ERROR_SESSION_LOST, XR_ERROR_INSTANCE_LOST, XR_ERROR_RUNTIME_FAILURE, XR_SESSION_LOSS_PENDING);
            const bool instanceLost = failure == XR_ERROR_INSTANCE_LOST;
            const bool lost = failure == XR_ERROR_SESSION_LOST || instanceLost;
            CAPTURE(failure);
            REQUIRE(fixture.play->ReadSetup().rendererReady);
            auto &native = fixture.script.native;
            native.fail = "locate-space";
            native.failureResult = failure;
            const auto rejected = participant->Prepare(fixture.definition, fixture.scene->View());
            native.fail = {};
            REQUIRE(rejected.HasError());
            const auto &expected =
                failure == XR_ERROR_RUNTIME_FAILURE ? XR::XRErrors::OperationUnavailable : XR::XRErrors::RuntimeUnavailable;
            CHECK(rejected.ErrorValue().domain.Value() == expected.domain.Value());
            CHECK(rejected.ErrorValue().code.Value() == expected.code.Value());
            CHECK(rejected.ErrorValue().message ==
                  "OpenXR observe calibration reference in World failed; native result=" + std::to_string(failure));
            CHECK(std::ranges::count(native.calls, "locate-space") == 1);
            CHECK_FALSE(fixture.play->UsesXrScene());
            CHECK_FALSE(fixture.session->HasInputProjection());
            CHECK(fixture.play->ReadInspection().session == (lost ? XR::XRSessionState::Lost : XR::XRSessionState::Ready));
            CHECK(fixture.play->ReadSetup().rendererReady == !instanceLost);
            REQUIRE(fixture.session->RetainedSession());
            CHECK(native.liveSessions == 1);
            CHECK(fixture.script.swapchain.destroys == 0);

            REQUIRE(fixture.play->PollEvents().HasValue());
            CHECK_FALSE(fixture.session->RetainedSession());
            CHECK(native.liveSessions == 0);
            CHECK(fixture.script.swapchain.destroys == 1);
            CHECK(fixture.script.events.exits == 0);
            CHECK(fixture.script.events.ends == 0);
            REQUIRE(fixture.play->SetPlayState(Editor::EditorPlayState::Idle).HasValue());
            CHECK(fixture.play->RequestSetupTest().HasValue() == !instanceLost);
        }
        SECTION("the retained origin must remain current through the publication gate") {
            auto prepared = participant->Prepare(fixture.definition, fixture.scene->View());
            REQUIRE(prepared.HasValue());
            REQUIRE(mounted.composition.BeginShutdown(mounted.config.owner).HasValue());
            const auto stale = prepared.Value()->ValidatePublication();
            REQUIRE(stale.HasError());
            CHECK(stale.ErrorValue().code.Value() == WS::WorldStreamingErrors::OriginFrameStale.code.Value());
            CHECK_FALSE(fixture.play->UsesXrScene());
            prepared.Value()->Shutdown();
        }
        SECTION("a published rebase retires the old XR session and calibrates the unchanged global anchor again") {
            auto first = RequireValue(participant->Prepare(fixture.definition, fixture.scene->View()));
            REQUIRE(first->ValidatePublication().HasValue());
            first->Publish();
            const auto initialSession = fixture.session->RetainedSession();
            REQUIRE(initialSession.has_value());
            const auto firstSession = *initialSession;
            const auto firstReferences = RequireValue(fixture.play->ReadReferences(firstSession));
            const auto firstWorld = RequireValue(fixture.session->WorldSpace(firstSession));
            CHECK(firstReferences.local.worldOriginRevision.Value() == 3);
            REQUIRE(fixture.session->HasInputProjection());
            fixture.script.events.session = fixture.script.native.lastSession;
            fixture.script.events.Push(XR_SESSION_STATE_READY);
            fixture.script.events.Push(XR_SESSION_STATE_SYNCHRONIZED);
            fixture.script.events.Push(XR_SESSION_STATE_VISIBLE);
            fixture.script.events.Push(XR_SESSION_STATE_FOCUSED);
            REQUIRE(fixture.play->PollEvents().HasValue());
            REQUIRE(fixture.script.events.begins == 1);
            REQUIRE(fixture.play->PresentationState() == Host::OpenXRPlayPresentation::FrameAdmitted);

            const auto policy =
                RequireValue(WS::OriginShiftPolicy::Create({.id = RequireValue(WS::OriginShiftPolicyId::Create(1)),
                                                            .revision = RequireValue(WS::OriginShiftPolicyRevision::Create(1)),
                                                            .frame = origin.Binding().identity,
                                                            .mode = WS::OriginShiftRuntimeMode::EditorPreview}));
            const auto focus = Math::WorldCoordinate64::FromMillimeters(globalX + 2'000'000, 0, 0);
            const auto shift = RequireValue(
                WS::EvaluateOriginShift(policy, {policy.Id(), policy.Revision(), origin, WS::OriginShiftPolicyState::Active},
                                        {RequireValue(WS::OriginShiftRequestId::Create(1)), WS::OriginShiftRequester::Editor, focus}));
            REQUIRE(shift.kind == WS::OriginShiftDecisionKind::RequestShift);
            const std::array required{requirement};
            const std::array participants{static_cast<WS::IOriginRebaseParticipant *>(adapter.get())};
            const WS::OriginRebaseTransactionContext rebase{RequireValue(WS::OriginRebaseTransactionId::Create(1)), shift, origin, 1,
                                                            WS::OriginRebaseLifecycle::Active};
            const auto &config = mounted.config;
            REQUIRE(mounted.composition.PrepareOriginRebase(config.owner, config.revision, rebase, required, participants).HasValue());
            const auto preparedReferences = RequireValue(fixture.play->ReadReferences(firstSession));
            CHECK(preparedReferences.local == firstReferences.local);
            CHECK(preparedReferences.stage == firstReferences.stage);
            CHECK(fixture.play->ReadInspection().status != Editor::EditorXrInspectionStatus::Stale);
            REQUIRE(mounted.composition
                        .CommitOriginRebase(config.owner, config.revision, rebase.transaction, WS::OriginRebaseCommitPoint::PostSimulation)
                        .HasValue());
            WS::TestSupport::RequireError(fixture.play->ReadReferences(firstSession), WS::WorldStreamingErrors::OriginFrameStale);
            CHECK(fixture.play->ReadInspection().status == Editor::EditorXrInspectionStatus::Stale);
            CHECK(fixture.session->RetainedSession() == initialSession);
            CHECK(packet->origin.Get().HasError());
            CHECK(first->ValidatePublication().HasError());
            const auto previousWaits = fixture.script.frames.waits;
            const auto staleFrame = fixture.play->PrepareRenderFrame(1);
            REQUIRE(staleFrame.HasError());
            CHECK(staleFrame.ErrorValue().code.Value() == WS::WorldStreamingErrors::OriginFrameStale.code.Value());
            CHECK(fixture.script.frames.waits == previousWaits);
            const CancellationSource cancellation;
            const auto staleInput = fixture.play->BuildInputSnapshot({.frameNumber = 1, .cancellation = cancellation.Token()}, {});
            REQUIRE(staleInput.HasError());
            CHECK(staleInput.ErrorValue().code.Value() == WS::WorldStreamingErrors::OriginFrameStale.code.Value());
            CHECK_FALSE(fixture.play->UsesXrScene());
            CHECK_FALSE(fixture.session->HasInputProjection());
            REQUIRE(fixture.play->PollEvents().HasValue());
            REQUIRE(fixture.script.events.exits == 1);
            fixture.script.events.Push(XR_SESSION_STATE_STOPPING);
            fixture.script.events.Push(XR_SESSION_STATE_IDLE);
            REQUIRE(fixture.play->PollEvents().HasValue());
            CHECK_FALSE(fixture.session->RetainedSession());
            REQUIRE(fixture.play->BuildInputSnapshot({.frameNumber = 2, .cancellation = cancellation.Token()}, {}).HasValue());

            fixture.scene = RequireValue(Runtime::RuntimeScene::Create(fixture.definition, {2}));
            auto rebasedSource = source;
            rebasedSource.sceneDomain = fixture.scene->View().RuntimeId().value;
            const auto rebasedFrame = RequireValue(adapter->Capture(rebasedSource, Render::RenderOriginCoordinateBasis::OriginRelative));
            packet = std::make_shared<Render::RenderOriginLocalScene>(RequireValue(rebasedFrame.OriginScene({})));
            const auto rebased = RequireValue(packet->origin.Get());
            REQUIRE(rebased.Origin() == focus);
            const auto projectedAnchor = RequireValue(rebased.ToLocal(anchor));
            CHECK(projectedAnchor.Generation().Value() == 2);
            CHECK(RequireValue(rebased.ToGlobal(projectedAnchor)) == anchor);
            placement.translation = projectedAnchor.Value();
            REQUIRE(placement.translation == Math::Vec3{-1999.0F, 2.0F, 3.0F});
            auto &tracking = fixture.script.actions.tracking;
            tracking.locatedPosition = {placement.translation.x, placement.translation.y, placement.translation.z};
            ++fixture.script.clock.sample;
            auto second = RequireValue(participant->Prepare(fixture.definition, fixture.scene->View()));
            CHECK(tracking.locatedTime == fixture.script.clock.sample);
            REQUIRE_FALSE(tracking.references.empty());
            CHECK(tracking.references.back().poseInReferenceSpace.position.x == -placement.translation.x);
            REQUIRE(second->ValidatePublication().HasValue());
            second->Publish();
            first->Shutdown();
            CHECK(fixture.play->UsesXrScene());
            REQUIRE(fixture.session->HasInputProjection());
            const auto replacementSession = fixture.session->RetainedSession();
            REQUIRE(replacementSession.has_value());
            const auto secondSession = *replacementSession;
            CHECK(secondSession != firstSession);
            const auto secondReferences = RequireValue(fixture.play->ReadReferences(secondSession));
            CHECK(secondReferences.local.worldOriginRevision.Value() == 4);
            CHECK(secondReferences.local.id != firstReferences.local.id);
            CHECK(RequireValue(fixture.session->WorldSpace(secondSession)) != firstWorld);
            CHECK(fixture.play->ReadReferences(firstSession).HasError());
            CHECK(fixture.session->BorrowWorldSpace(firstWorld).HasError());
            fixture.script.events.session = fixture.script.native.lastSession;
            fixture.script.events.Push(XR_SESSION_STATE_READY);
            fixture.script.events.Push(XR_SESSION_STATE_SYNCHRONIZED);
            fixture.script.events.Push(XR_SESSION_STATE_VISIBLE);
            fixture.script.events.Push(XR_SESSION_STATE_FOCUSED);
            REQUIRE(fixture.play->PollEvents().HasValue());
            CHECK(fixture.script.events.begins == 2);
            CHECK(fixture.play->PresentationState() == Host::OpenXRPlayPresentation::FrameAdmitted);
        }
        SECTION("expired origin never prepares native tracking") {
            const auto preparedCalls = fixture.script.native.calls.size();
            REQUIRE(mounted.composition.BeginShutdown(mounted.config.owner).HasValue());
            const auto stale = participant->Prepare(fixture.definition, fixture.scene->View());
            REQUIRE(stale.HasError());
            CHECK(stale.ErrorValue().code.Value() == WS::WorldStreamingErrors::OriginFrameStale.code.Value());
            CHECK(fixture.script.native.calls.size() == preparedCalls);
        }
    }

    TEST_CASE("Input revocation cancels the exact unpublished application Play attempt", "[xr][application][play]") {
        bool revoked{};
        ApplicationFixture fixture;
        fixture.CreatePlay();
        REQUIRE(fixture.script.native.liveSessions == 1);
        const auto preparedSessions = std::ranges::count(fixture.script.native.calls, "session");
        const auto input = fixture.InputPort();
        REQUIRE(fixture.play->AttachInput(input, fixture.source.Port()).HasValue());
        auto participant = fixture.play->MakeSceneParticipant();
        fixture.onCheckAdmission = [&] {
            if (!std::exchange(revoked, true))
                static_cast<void>(fixture.play->DetachInput());
        };

        const auto prepared = participant->Prepare(fixture.definition, fixture.scene->View());
        REQUIRE(prepared.HasError());
        CHECK(revoked);
        CHECK(prepared.ErrorValue().code.Value() == XR::XRSessionErrors::ActivationCancelled.code.Value());
        CHECK_FALSE(fixture.play->UsesXrScene());
        CHECK(std::ranges::count(fixture.script.native.calls, "session") == preparedSessions);
        CHECK(fixture.script.native.liveSessions == 1);  // The App owner retains its existing standby until physical retirement.
        fixture.onCheckAdmission = {};
        const auto closed = fixture.play->Close();
        REQUIRE(closed.HasValue());
        CHECK(closed.Value());
        CHECK(fixture.script.native.liveSessions == 0);
        CHECK(fixture.script.actions.liveSets == 0);
    }

    TEST_CASE("XR setup checks a private session and leaves the selected owner available for Play", "[xr][application][setup]") {
        using enum Editor::EditorXrSetupTestState;
        ApplicationFixture fixture{true};
        fixture.CreatePlay();
        const auto initial = fixture.play->ReadSetup();
        REQUIRE(initial.loaderMajor > 0);
        REQUIRE(initial.rendererReady);
        REQUIRE(initial.mayRequestTest);
        REQUIRE(fixture.script.native.liveSessions == 1);
        const auto created = std::ranges::count(fixture.script.native.calls, "session");

        const auto cancelled = RequireValue(fixture.play->RequestSetupTest());
        REQUIRE(fixture.play->RequestSetupTest().HasError());
        fixture.play->CancelSetupTest(cancelled);
        fixture.play->PumpSetupTest();
        CHECK(fixture.play->ReadSetup().test == Cancelled);
        CHECK(fixture.script.native.liveSessions == 1);
        CHECK(std::ranges::count(fixture.script.native.calls, "session") == created);

        const auto next = RequireValue(fixture.play->RequestSetupTest());
        REQUIRE(next != cancelled);
        fixture.play->CancelSetupTest(cancelled);
        CHECK(fixture.play->ReadSetup().test == Queued);
        fixture.play->PumpSetupTest();
        CHECK(fixture.play->ReadSetup().test == Passed);
        CHECK(std::ranges::count(fixture.script.native.calls, "session") == created + 1);
        CHECK(fixture.script.native.liveSessions == 0);
        CHECK_FALSE(fixture.play->UsesXrScene());
        CHECK_FALSE(fixture.session->RetainedSession());
        REQUIRE(fixture.session->PrepareSession().HasValue());
        CHECK(std::ranges::count(fixture.script.native.calls, "session") == created + 2);
        CHECK(fixture.script.native.liveSessions == 1);
        REQUIRE(fixture.play->Close().HasValue());
        CHECK(fixture.script.native.liveSessions == 0);
        CHECK_FALSE(fixture.play->ReadSetup().mayRequestTest);
        CHECK(fixture.play->RequestSetupTest().HasError());
    }

    TEST_CASE("XR setup hands sealed packaged compatibility to the current device qualification", "[xr][application][setup]") {
        using enum Editor::EditorXrSetupTestState;
        ApplicationFixture fixture{true};
        constexpr std::array<std::string_view, 1> displayExtensions{XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME};
        constexpr std::array displayRates{72.0F, 90.0F};
        fixture.script.native.extraExtensions = displayExtensions;
        ++fixture.script.native.extensionCount;
        fixture.script.census.displayRates = displayRates;
        fixture.script.census.implementationVersion = XR_MAKE_VERSION(9, 8, 70'000);
        fixture.CreatePlay();
        REQUIRE(fixture.play->ReadDeviceQualificationPreflight().HasError());
        CHECK_FALSE(fixture.play->ReadSetup().display);
        RequireValue(fixture.play->RequestSetupTest());
        fixture.play->PumpSetupTest();
        REQUIRE(fixture.play->ReadSetup().test == Passed);
        const auto admitted = RequireValue(fixture.play->ReadDeviceQualificationPreflight());
        const auto &row = admitted.Compatibility();
        const auto display = fixture.play->ReadSetup().display;
        REQUIRE(display);
        CHECK(display->refreshRateState == XR::XRCapabilityState::Available);
        REQUIRE(display->refreshRateCount == 2);
        CHECK(display->refreshMilliHertz[0] == 72'000);
        CHECK(display->refreshMilliHertz[1] == 90'000);
        REQUIRE(display->viewCount == 2);
        CHECK(display->viewExtents[0] == Editor::EditorXrDisplayObservation::ViewExtent{1024, 1024});
        CHECK(row.display.refreshMilliHertz == display->refreshMilliHertz);
        CHECK(row.loader.LoaderSource() == XR::XRLoaderSourcePolicy::BundledVerified);
        CHECK(row.loader.RuntimeSelection() == XR::XRRuntimeSelectionPolicy::SystemDefault);
        const Host::OpenXRRuntimeVersion implementation{9, 8, 70'000};
        CHECK(row.runtimeVersion == implementation);
        CHECK(row.loader.LoaderApiVersion() >= row.admittedLoaderApis.minimum);
        CHECK(row.loader.LoaderApiVersion() <= row.admittedLoaderApis.maximum);
        CHECK(row.system.IsValid());
        CHECK(row.system.runtime == row.loader.RuntimeGeneration());
        CHECK(row.platform == fixture.product.platform);
        CHECK(row.component.rendererBridge == fixture.product.policy->component.rendererBridge);
        CHECK(row.profile == XR::XRFeatureProfile::Projection1_0);
        CHECK(row.loaderDigest == fixture.product.loaderSignature.artifactDigest);
        CHECK(row.signedDeploymentDigest == fixture.product.policy->deploymentSignature.artifactDigest);
        const Render::VulkanApiVersion renderer{1, 3, 0};
        CHECK(row.graphicsApi == renderer);
        CHECK(row.externallySuppliedOsAbiCount > 0);
        CHECK(row.referenceSpaceCount == fixture.script.census.spaces);
        CHECK(row.runtimeSwapchainFormatCount == fixture.script.census.formats);
        const auto graphics = static_cast<std::size_t>(Host::OpenXRPackagedRoute::Graphics);
        const auto time = static_cast<std::size_t>(Host::OpenXRPackagedRoute::PlatformTime);
        const auto hands = static_cast<std::size_t>(Host::OpenXRPackagedRoute::HandTracking);
        CHECK(row.extensionRoutes[graphics].state == Native::NativeExtensionState::Enabled);
        CHECK(row.extensionRoutes[time].state == Native::NativeExtensionState::Enabled);
        CHECK(row.extensionRoutes[hands].state == Native::NativeExtensionState::Absent);
        CHECK(row.extensionRoutes[static_cast<std::size_t>(Host::OpenXRPackagedRoute::EyeGazeObservation)].state ==
              Native::NativeExtensionState::Absent);
        CHECK(row.eyeGaze == XR::XRCapabilityState::Unsupported);
        CHECK(row.extensionRoutes[time].discoveredVersion > 0);
        CHECK(fixture.script.native.liveSessions == 0);
        REQUIRE(fixture.session->ValidateDeviceQualification(admitted, fixture.frontend->Capabilities().support).HasValue());

        SECTION("a cancelled replacement keeps the last qualified result current") {
            const auto created = std::ranges::count(fixture.script.native.calls, "session");
            const auto request = RequireValue(fixture.play->RequestSetupTest());
            CHECK(fixture.play->ReadSetup().test == Queued);
            REQUIRE(fixture.play->ReadDeviceQualificationPreflight().HasValue());
            fixture.play->CancelSetupTest(request);
            fixture.play->PumpSetupTest();
            CHECK(fixture.play->ReadSetup().test == Cancelled);
            CHECK(fixture.play->ReadSetup().display.has_value());
            CHECK(std::ranges::count(fixture.script.native.calls, "session") == created);
            const auto retained = RequireValue(fixture.play->ReadDeviceQualificationPreflight());
            CHECK(fixture.session->ValidateDeviceQualification(retained, fixture.frontend->Capabilities().support).HasValue());
            CHECK(fixture.session->ValidateDeviceQualification(admitted, fixture.frontend->Capabilities().support).HasValue());
        }
        SECTION("a changed native device invalidates the retained report") {
            ++fixture.activeGraphics->deviceIncarnation;
            const auto stale = fixture.play->ReadDeviceQualificationPreflight();
            REQUIRE(stale.HasError());
            CHECK(stale.ErrorValue().code.Value() == XR::XRErrors::CapabilityStale.code.Value());
            CHECK(Host::IsOpenXRPackagedEvidenceStale(stale.ErrorValue()));
            fixture.play->RequestSetupRefresh();
            CHECK(fixture.play->ReadSetup().test == Queued);
            CHECK_FALSE(fixture.play->ReadSetup().display);
            fixture.play->PumpSetupTest();
            CHECK(fixture.play->ReadSetup().test == Failed);
            CHECK(fixture.play->ReadSetup().issue == Editor::EditorXrSetupIssue::Stale);
            CHECK_FALSE(fixture.play->ReadSetup().display);
            CHECK(fixture.script.native.liveSessions == 0);
        }
        SECTION("a cancelled retest cannot skip refreshing retained display evidence") {
            const bool refreshBeforeRetest = GENERATE(false, true);
            const auto created = std::ranges::count(fixture.script.native.calls, "session");
            ++fixture.activeGraphics->deviceIncarnation;
            if (refreshBeforeRetest)
                fixture.play->RequestSetupRefresh();
            const auto request = RequireValue(fixture.play->RequestSetupTest());
            fixture.play->CancelSetupTest(request);
            CHECK(fixture.play->ReadSetup().test == Cancelled);
            if (!refreshBeforeRetest)
                fixture.play->RequestSetupRefresh();
            CHECK_FALSE(fixture.play->ReadSetup().display);

            fixture.play->PumpSetupTest();

            CHECK(fixture.play->ReadSetup().test == Failed);
            CHECK(fixture.play->ReadSetup().issue == Editor::EditorXrSetupIssue::Stale);
            CHECK_FALSE(fixture.play->ReadSetup().display);
            CHECK(std::ranges::count(fixture.script.native.calls, "session") == created);
            CHECK(fixture.session->ValidateDeviceQualification(admitted, fixture.frontend->Capabilities().support).HasError());
        }
        SECTION("a failed replacement probe revokes the old result and retires the test session") {
            fixture.script.native.instanceDispatchAbsent = "xrWaitFrame";
            RequireValue(fixture.play->RequestSetupTest());
            fixture.play->PumpSetupTest();
            CHECK(fixture.play->ReadSetup().test == Failed);
            CHECK(fixture.play->ReadDeviceQualificationPreflight().HasError());
            CHECK_FALSE(fixture.play->ReadSetup().display);
            CHECK(fixture.session->ValidateDeviceQualification(admitted, fixture.frontend->Capabilities().support).HasError());
            CHECK(fixture.script.native.liveSessions == 0);
            CHECK(fixture.script.native.liveInstances == 1);
            fixture.script.native.instanceDispatchAbsent = {};
            RequireValue(fixture.play->RequestSetupTest());
            fixture.play->PumpSetupTest();
            const auto replacement = RequireValue(fixture.play->ReadDeviceQualificationPreflight());
            CHECK(fixture.session->ValidateDeviceQualification(replacement, fixture.frontend->Capabilities().support).HasValue());
            CHECK(fixture.session->ValidateDeviceQualification(admitted, fixture.frontend->Capabilities().support).HasError());
        }
        SECTION("loss while reading the test session withdraws the previous qualification") {
            fixture.script.census.fail = GENERATE("read-spaces", "read-formats");
            fixture.script.census.failureResult = XR_SESSION_LOSS_PENDING;
            RequireValue(fixture.play->RequestSetupTest());
            fixture.play->PumpSetupTest();

            CHECK(fixture.play->ReadSetup().test == Failed);
            CHECK(fixture.play->ReadSetup().issue == Editor::EditorXrSetupIssue::Unavailable);
            CHECK_FALSE(fixture.play->ReadSetup().display);
            CHECK(fixture.play->ReadDeviceQualificationPreflight().HasError());
            CHECK(fixture.session->ValidateDeviceQualification(admitted, fixture.frontend->Capabilities().support).HasError());
            CHECK(fixture.script.native.liveSessions == 0);
            CHECK(fixture.script.native.liveInstances == 1);
        }
        SECTION("changing installed-host admission invalidates the prerequisite") {
            fixture.admission = false;
            CHECK(fixture.play->ReadDeviceQualificationPreflight().HasError());
            unsigned admissionChecks = 0;
            fixture.onCheckAdmission = [&] {
                ++admissionChecks;
            };
            fixture.play->RequestSetupRefresh();
            fixture.play->RequestSetupRefresh();
            CHECK(fixture.play->ReadSetup().test == Queued);
            CHECK_FALSE(fixture.play->ReadSetup().display);
            CHECK(admissionChecks == 0);
            fixture.play->PumpSetupTest();
            CHECK(fixture.play->ReadSetup().test == Failed);
            CHECK(fixture.play->ReadSetup().issue == Editor::EditorXrSetupIssue::Unavailable);
            fixture.play->PumpSetupTest();
            CHECK(admissionChecks == 1);
            fixture.onCheckAdmission = {};
        }
        SECTION("expiring installed-host authorization presents stale evidence in Setup and the desktop probe") {
            fixture.admission = false;
            fixture.admissionFailure = &SecurityErrors::CredentialExpired;
            const auto expired = fixture.play->ReadDeviceQualificationPreflight();
            REQUIRE(expired.HasError());
            CHECK(expired.ErrorValue().domain.Value() == SecurityErrors::CredentialExpired.domain.Value());
            CHECK(expired.ErrorValue().code.Value() == SecurityErrors::CredentialExpired.code.Value());
            const auto created = std::ranges::count(fixture.script.native.calls, "session");
            const Host::OpenXRDesktopProbeTarget target{row.platform.operatingSystem, "Actual scripted runtime", "Observed native system",
                                                        row.installDigest};
            const auto probed = fixture.session->ProbeDesktopTarget(*fixture.bindings, target, fixture.frontend->Capabilities().support);
            REQUIRE(probed.HasError());
            CHECK(probed.ErrorValue().domain.Value() == expired.ErrorValue().domain.Value());
            CHECK(probed.ErrorValue().code.Value() == expired.ErrorValue().code.Value());
            CHECK(Host::IsOpenXRPackagedEvidenceStale(probed.ErrorValue()));
            fixture.play->RequestSetupRefresh();
            CHECK(fixture.play->ReadSetup().test == Queued);
            CHECK_FALSE(fixture.play->ReadSetup().display);
            fixture.play->PumpSetupTest();

            const auto report = fixture.play->ReadSetup();
            CHECK(report.test == Failed);
            CHECK(report.issue == Editor::EditorXrSetupIssue::Stale);
            CHECK_FALSE(report.display);
            CHECK(fixture.play->ReadDeviceQualificationPreflight().HasError());
            CHECK(std::ranges::count(fixture.script.native.calls, "session") == created);
            CHECK(fixture.script.native.liveSessions == 0);
        }
        SECTION("current evidence returns after refresh without starting a session") {
            const auto created = std::ranges::count(fixture.script.native.calls, "session");
            fixture.play->RequestSetupRefresh();
            CHECK(fixture.play->ReadSetup().test == Queued);
            CHECK_FALSE(fixture.play->ReadSetup().display);
            fixture.play->PumpSetupTest();
            CHECK(fixture.play->ReadSetup().test == Passed);
            const auto refreshed = fixture.play->ReadSetup().display;
            REQUIRE(refreshed);
            CHECK(refreshed->refreshMilliHertz == display->refreshMilliHertz);
            CHECK(refreshed->viewExtents == display->viewExtents);
            CHECK(std::ranges::count(fixture.script.native.calls, "session") == created);
        }
        SECTION("refresh waits for Play to retire before checking retained evidence") {
            const auto created = std::ranges::count(fixture.script.native.calls, "session");
            REQUIRE(fixture.play->SetPlayState(Editor::EditorPlayState::Playing).HasValue());
            fixture.play->RequestSetupRefresh();
            fixture.admission = false;
            fixture.play->PumpSetupTest();
            CHECK(fixture.play->ReadSetup().test == Queued);
            CHECK_FALSE(fixture.play->ReadSetup().display);

            fixture.admission = true;
            REQUIRE(fixture.play->SetPlayState(Editor::EditorPlayState::Idle).HasValue());
            fixture.play->PumpSetupTest();
            CHECK(fixture.play->ReadSetup().test == Passed);
            CHECK(fixture.play->ReadSetup().display.has_value());
            CHECK(std::ranges::count(fixture.script.native.calls, "session") == created);
        }

        REQUIRE(RequireValue(fixture.ClosePlay()));
        fixture.play.reset();
        RequireValue(fixture.session->Close());
        CHECK(fixture.session->ValidateDeviceQualification(admitted, fixture.frontend->Capabilities().support).HasError());
    }

    TEST_CASE("XR setup rejects unsupported or invalid swapchain formats and withdraws prior qualification", "[xr][application][setup]") {
        using enum Editor::EditorXrSetupTestState;
        using enum Editor::EditorXrSetupIssue;
        ApplicationFixture fixture{true};
        fixture.CreatePlay();
        const auto run = [&] {
            RequireValue(fixture.play->RequestSetupTest());
            fixture.play->PumpSetupTest();
        };
        run();
        REQUIRE(fixture.play->ReadSetup().test == Passed);
        const auto prior = RequireValue(fixture.play->ReadDeviceQualificationPreflight());
        constexpr std::array incompatibleFormats{std::int64_t{VK_FORMAT_D32_SFLOAT}, std::int64_t{VK_FORMAT_R8G8B8A8_SRGB}};
        constexpr std::array malformedFormats{std::int64_t{VK_FORMAT_R8G8B8A8_UNORM}, std::int64_t{VK_FORMAT_R8G8B8A8_UNORM}};
        auto issue = Unsupported;
        const ErrorCodeDescriptor *reason = &XR::XRErrors::OperationUnsupported;
        SECTION("only nonmatching formats, including a real depth format") {
            fixture.script.census.formatPublication = incompatibleFormats;
        }
        SECTION("duplicate native format") {
            fixture.script.census.formatPublication = malformedFormats;
            issue = Invalid;
            reason = &XR::XRErrors::OperationInvalid;
        }
        SECTION("over-capacity native format inventory") {
            fixture.script.census.formats = Native::NativeSessionCensus{}.formats.size() + 1;
            issue = Capacity;
            reason = &XR::XRErrors::CapacityExceeded;
        }

        run();
        CHECK(fixture.play->ReadSetup().test == Failed);
        CHECK(fixture.play->ReadSetup().issue == issue);
        CHECK(fixture.play->ReadDeviceQualificationPreflight().HasError());
        CHECK(fixture.session->ValidateDeviceQualification(prior, fixture.frontend->Capabilities().support).HasError());
        CHECK(fixture.script.native.liveSessions == 0);
        CHECK(fixture.script.native.liveInstances == 1);

        const auto &row = prior.Compatibility();
        const Host::OpenXRDesktopProbeTarget target{row.platform.operatingSystem, "Actual scripted runtime", "Observed native system",
                                                    row.installDigest};
        const auto rejected = fixture.session->ProbeDesktopTarget(*fixture.bindings, target, fixture.frontend->Capabilities().support);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == reason->code.Value());
        CHECK(fixture.script.native.liveSessions == 0);

        constexpr std::array supportedFormats{std::int64_t{VK_FORMAT_D32_SFLOAT}, std::int64_t{VK_FORMAT_R8G8B8A8_UNORM}};
        fixture.script.census.formats = supportedFormats.size();
        fixture.script.census.formatPublication = supportedFormats;
        run();
        REQUIRE(fixture.play->ReadSetup().test == Passed);
        const auto recovered = RequireValue(fixture.play->ReadDeviceQualificationPreflight());
        CHECK(recovered.Compatibility().runtimeSwapchainFormatCount == supportedFormats.size());
        CHECK(fixture.session->ValidateDeviceQualification(recovered, fixture.frontend->Capabilities().support).HasValue());
        CHECK(fixture.session->ValidateDeviceQualification(prior, fixture.frontend->Capabilities().support).HasError());
        CHECK(fixture.script.native.liveSessions == 0);
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    namespace {
        enum class SetupProbeFailure : std::uint8_t {
            Inventory,
            Cleanup,
            Both
        };

        /** @brief Checks the retained native cleanup cause without relying on the redacted UI/wire. */
        void CheckPreflightRetirementFailure(const Error &error) {
            const auto *retirement = error.cause.Get();
            REQUIRE(retirement);
            CHECK(retirement->message.find("xrDestroySession") != std::string::npos);
            CHECK(retirement->message.find(std::to_string(XR_ERROR_RUNTIME_FAILURE)) != std::string::npos);
        }
    }  // namespace

    TEST_CASE("XR setup preserves primary qualification failure alongside retained cleanup",
              "[xr][application][setup][deployment][recovery]") {
        using enum SetupProbeFailure;
        const auto failure = GENERATE(Inventory, Cleanup, Both);
        const bool incompatible = failure != Cleanup;
        const bool cleanup = failure != Inventory;
        CAPTURE(failure);
        constexpr std::array incompatibleFormats{std::int64_t{VK_FORMAT_D32_SFLOAT}, std::int64_t{VK_FORMAT_R8G8B8A8_SRGB}};
        constexpr std::array supportedFormats{std::int64_t{VK_FORMAT_D32_SFLOAT}, std::int64_t{VK_FORMAT_R8G8B8A8_UNORM}};
        ApplicationFixture fixture{true};
        fixture.CreatePlay();
        const auto run = [&] {
            return fixture.session->RunPackagedPreflight(*fixture.bindings, fixture.frontend->Capabilities().support);
        };
        const auto previous = RequireValue(run());
        REQUIRE(fixture.script.native.liveSessions == 0);

        auto &script = fixture.script;
        script.census.formatPublication = incompatible ? incompatibleFormats : supportedFormats;
        script.census.formats = supportedFormats.size();
        script.native.failRetirement = cleanup;
        const auto destroyAttempts = [&] {
            return std::ranges::count(script.native.calls, "destroy-session");
        };
        const auto before = destroyAttempts();
        const auto failed = run();
        REQUIRE(failed.HasError());
        const auto &unsupported = XR::XRErrors::OperationUnsupported;
        const auto &expected = cleanup ? XR::XRSessionErrors::SetupCleanupPending : unsupported;
        const auto &error = failed.ErrorValue();
        CHECK(error.domain.Value() == expected.domain.Value());
        CHECK(error.code.Value() == expected.code.Value());
        CHECK(ErrorChainContains(error, unsupported.domain, unsupported.code) == incompatible);
        if (cleanup)
            CheckPreflightRetirementFailure(error);
        CHECK(destroyAttempts() == before + 1);
        CHECK(script.native.liveSessions == (cleanup ? 1 : 0));
        CHECK(fixture.session->ValidateDeviceQualification(previous, fixture.frontend->Capabilities().support).HasError());

        script.native.failRetirement = false;
        script.census.formatPublication = supportedFormats;
        const auto recovered = RequireValue(run());
        RequireValue(fixture.session->ValidateDeviceQualification(recovered, fixture.frontend->Capabilities().support));
        CHECK(destroyAttempts() == before + (cleanup ? 3 : 2));
        CHECK(script.native.liveSessions == 0);
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("XR setup probes the explicit installed desktop runtime and HMD in the actual package owner",
              "[xr][application][setup][deployment]") {
        ApplicationFixture fixture{true};
        fixture.CreatePlay();
        RequireValue(fixture.play->RequestSetupTest());
        fixture.play->PumpSetupTest();
        auto prior = RequireValue(fixture.play->ReadDeviceQualificationPreflight());
        const auto &row = prior.Compatibility();
        Host::OpenXRDesktopProbeTarget target{row.platform.operatingSystem, "Actual scripted runtime", "Observed native system",
                                              row.installDigest};
        const ErrorCodeDescriptor *error = nullptr;
        SECTION("matches the selected package/runtime/system and retires the new probe") {}
        SECTION("runtime was replaced") {
            target.runtimeName = "A different runtime";
            error = &XR::XRErrors::RuntimeRejected;
        }
        SECTION("explicit target is disconnected or mismatched") {
            target.systemName = "A different headset";
            error = &XR::XRErrors::RuntimeRejected;
        }
        SECTION("host platform is unsupported") {
            target.operatingSystem = "android";
            error = &XR::XRErrors::OperationUnsupported;
        }
        SECTION("package digest was replaced") {
            target.installDigest.bytes[0] ^= 1U;
            error = &XR::XRErrors::LoaderPreflightStale;
        }
        const auto created = std::ranges::count(fixture.script.native.calls, "session");
        const auto probed = fixture.session->ProbeDesktopTarget(*fixture.bindings, target, fixture.frontend->Capabilities().support);
        if (error) {
            REQUIRE(probed.HasError());
            CHECK(probed.ErrorValue().code.Value() == error->code.Value());
            CHECK(Host::IsOpenXRPackagedEvidenceStale(probed.ErrorValue()) == (error == &XR::XRErrors::LoaderPreflightStale));
            CHECK(std::ranges::count(fixture.script.native.calls, "session") == created);
        } else {
            REQUIRE(probed.HasValue());
            REQUIRE(fixture.session->ValidateDeviceQualification(probed.Value(), fixture.frontend->Capabilities().support).HasValue());
            CHECK(fixture.session->ValidateDeviceQualification(prior, fixture.frontend->Capabilities().support).HasError());
            CHECK(std::ranges::count(fixture.script.native.calls, "session") == created + 1);
        }
        CHECK(fixture.script.native.liveSessions == 0);
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("XR setup rejects an ambiguous signed external dependency inventory before opening the native loader",
              "[xr][application][setup]") {
        OpenXRProduct::Json dependencies = {"libc.so.6", "libc.so.6"};
        SECTION("over capacity") {
            dependencies = OpenXRProduct::Json::array();
            for (std::size_t index = 0; index < 33; ++index)
                dependencies.push_back("lib" + std::to_string(index) + ".so");
        }
        SECTION("path rather than ABI name") {
            dependencies = {"vendor/libopenxr_runtime.so"};
        }
        SECTION("duplicate ABI names") {}
        OpenXRProduct::InstalledProductFixture fixture{HORO_TEST_OPENXR_LOADER, std::nullopt, std::move(dependencies)};
        const auto rejected =
            Host::SelectInstalledOpenXRProduct(*fixture.host, fixture.Root(), fixture.host->Generation(), &*fixture.policy, {});
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == XR::XRErrors::OperationUnavailable.code.Value());
    }

    TEST_CASE("XR setup distinguishes busy Play, permission denial, and retained cleanup", "[xr][application][setup]") {
        ApplicationFixture fixture{true};
        fixture.CreatePlay();
        const auto queued = RequireValue(fixture.play->RequestSetupTest());
        SECTION("the owner can enter Play between enqueue and pump") {
            REQUIRE(fixture.play->SetPlayState(Editor::EditorPlayState::Playing).HasValue());
            fixture.play->PumpSetupTest();
            CHECK(fixture.play->ReadSetup().issue == Editor::EditorXrSetupIssue::Busy);
            CHECK(fixture.script.native.liveSessions == 1);
        }
        SECTION("native permission cannot become successful preflight") {
            fixture.script.native.fail = "session";
            fixture.script.native.failureResult = XR_ERROR_PERMISSION_INSUFFICIENT;
            fixture.play->PumpSetupTest();
            CHECK(fixture.play->ReadSetup().issue == Editor::EditorXrSetupIssue::Permission);
            CHECK(fixture.script.native.liveSessions == 0);
            CHECK(fixture.script.native.liveInstances == 1);
            fixture.script.native.fail = {};
            REQUIRE(fixture.play->RequestSetupTest().HasValue());
            fixture.play->PumpSetupTest();
            CHECK(fixture.play->ReadSetup().test == Editor::EditorXrSetupTestState::Passed);
            CHECK(fixture.script.native.liveSessions == 0);
        }
        SECTION("a retained exact session must retire on retry") {
            fixture.script.native.failRetirement = true;
            fixture.play->PumpSetupTest();
            CHECK(fixture.play->ReadSetup().issue == Editor::EditorXrSetupIssue::Cleanup);
            CHECK(fixture.script.native.liveSessions == 1);
            fixture.script.native.failRetirement = false;
            REQUIRE(RequireValue(fixture.play->RequestSetupTest()) != queued);
            fixture.play->PumpSetupTest();
            CHECK(fixture.play->ReadSetup().test == Editor::EditorXrSetupTestState::Passed);
            CHECK(fixture.script.native.liveSessions == 0);
        }
        REQUIRE(fixture.play->Close().HasValue());
    }

    TEST_CASE("XR setup rejects an under-budget profile before entering a native session test", "[xr][application][setup]") {
        ApplicationFixture fixture{false, 4};
        fixture.CreatePlay();
        REQUIRE(fixture.play->RequestSetupTest().HasValue());
        fixture.play->PumpSetupTest();
        CHECK(fixture.play->ReadSetup().issue == Editor::EditorXrSetupIssue::Capacity);
        CHECK(fixture.script.native.liveSessions == 1);
        REQUIRE(fixture.play->Close().HasValue());
    }

    TEST_CASE("Actual application Play remains inactive until canonical scene and renderer preparation succeed",
              "[xr][application][play]") {
        ApplicationFixture fixture;
        fixture.CreatePlay();
        CHECK(fixture.play->PresentationState() == Host::OpenXRPlayPresentation::Inactive);
        CHECK_FALSE(fixture.play->UsesXrScene());
        CHECK_FALSE(fixture.play->MirrorView(1).IsValid());
        CHECK(fixture.play->PrepareRenderFrame(1).HasError());
        CHECK(fixture.play->FinishGui(true).HasError());
        CHECK(fixture.play->ProgressRenderTail().HasValue());
        REQUIRE(fixture.play->SetPlayState(Editor::EditorPlayState::Playing).HasValue());
        auto participant = fixture.play->MakeSceneParticipant();
        CHECK(participant->Prepare(fixture.definition, fixture.scene->View()).HasError());
        const auto input = fixture.InputPort();
        REQUIRE(fixture.play->AttachInput(input, fixture.source.Port()).HasValue());
        CHECK(fixture.play->AttachInput(input, fixture.source.Port()).HasError());
        // This viewport was deliberately never initialized. Real native preparation must roll back;
        // no alternate renderer, camera, made-up image or Ready candidate can cover the failed stage.
        CHECK(participant->Prepare(fixture.definition, fixture.scene->View()).HasError());
        CHECK(fixture.play->PresentationState() == Host::OpenXRPlayPresentation::Pending);
        CHECK_FALSE(fixture.play->MirrorView(1).IsValid());
        fixture.script.native.failRetirement = true;
        CHECK(fixture.play->Close().HasError());
        CHECK(fixture.script.native.liveSessions == 1);
        fixture.script.native.failRetirement = false;
        const auto closed = fixture.play->Close();
        REQUIRE(closed.HasValue());
        CHECK(closed.Value());
        CHECK(fixture.script.native.liveSessions == 0);
        fixture.play.reset();
        CHECK(fixture.script.actions.liveSets == 0);
        CHECK(fixture.script.actions.liveActions == 0);
        CHECK(fixture.script.actions.tracking.spaces == 0);
    }

    namespace {
        /** @brief Declares the actual first-eye generation to the canonical frontend GUI completion lease. */
        class MirrorGui final : public Render::IGuiPassExecutor, public RenderNative::IVulkanGuiEncoder {
        public:
            MirrorGui(GraphGraphicsPort &port, const Render::RenderTextureViewHandle view, const Render::RenderSamplerHandle sampler)
                : port_(port), samples_{{view, sampler, {}}} {}

            Result<Render::GuiCompositionPreparation> PrepareComposition(const Render::FrameToken frame) override {
                return Result<Render::GuiCompositionPreparation>::Success(
                    {frame, Render::GuiCompositionMode::ExplicitGraphicsSubmission, samples_, {}});
            }

            Result<void> RenderDrawData(const Render::GuiCompositionRequest &request) override {
                return port_.ExecuteGui(request, *this);
            }

            Result<void> Record(const VkCommandBuffer command, const RenderNative::VulkanFrameRetentionSlot slot,
                                const std::span<const RenderNative::VulkanGuiSampleBinding> samples,
                                const std::span<const RenderNative::VulkanGuiBufferBinding> buffers) override {
                CHECK(command != VK_NULL_HANDLE);
                CHECK(slot.index < slot.count);
                REQUIRE(samples.size() == 1);
                CHECK(samples[0].view != VK_NULL_HANDLE);
                CHECK(samples[0].sampler != VK_NULL_HANDLE);
                CHECK(buffers.empty());
                ++records;
                return Result<void>::Success();
            }

            unsigned records{};

        private:
            GraphGraphicsPort &port_;
            std::array<Render::GuiSampledResource, 1> samples_;
        };

        class AppInputSample final : public Runtime::RuntimeLifecycleParticipant {
        public:
            explicit AppInputSample(Host::OpenXRPlayHost &play) : play_(play) {}

            Result<void> Startup(const CancellationToken &) override {
                return Result<void>::Success();
            }

            void Shutdown() noexcept override {}

            Result<void> OnFixedUpdate(const Runtime::FixedStepContext &step) override {
                if (onFixed)
                    onFixed(step);
                return Result<void>::Success();
            }

            Result<void> OnPhase(Runtime::RuntimePhase phase, const Runtime::FrameContext &context) override {
                if (phase == Runtime::RuntimePhase::BuildInputSnapshot) {
                    raw_.BeginFrame(context.frameNumber);
                    result.emplace(play_.BuildInputSnapshot(context, raw_.Commit()));
                    if (result->HasValue() && onInput)
                        onInput(context);
                }
                if (phase == Runtime::RuntimePhase::RenderExecution && onRender)
                    onRender(context);
                return Result<void>::Success();
            }

            void CommitFixedUpdate(const Runtime::FixedStepContext &step) noexcept override {
                if (onCommit)
                    onCommit(step);
            }

            std::optional<Result<void>> result;
            std::function<void(const Runtime::FrameContext &)> onInput;
            std::function<void(const Runtime::FrameContext &)> onRender;
            std::function<void(const Runtime::FixedStepContext &)> onFixed;
            std::function<void(const Runtime::FixedStepContext &)> onCommit;

        private:
            Host::OpenXRPlayHost &play_;
            Input::RawInputCollector raw_;
        };

        Result<void> StageTestLocomotion(Host::OpenXRPlayHost &play, Runtime::SceneRuntimeId scene,
                                         Character::CharacterControllerHandle controller, Character::CharacterWorld &world,
                                         const Runtime::FixedStepContext &step, const Host::OpenXRPlayTeleportStep *teleport = nullptr) {
            const Host::OpenXRPlayCharacterStep input{RequireValue(world.ControllerTransform(controller)), step.simulationTick, &world,
                                                      [](void *owner) {
                return static_cast<Character::CharacterWorld *>(owner)->IssueCapability();
            }};
            return play.TickAuthoredCharacter(scene, input, step, teleport);
        }

        void PublishTestLocomotion(Host::OpenXRPlayHost &play, Runtime::SceneRuntimeId scene,
                                   Character::CharacterControllerHandle controller, Character::CharacterWorld &world,
                                   const Runtime::FixedStepContext &step) {
            play.CommitAuthoredCharacter(scene, RequireValue(world.ControllerTransform(controller)), step);
        }

        /** @brief Parks one dispatcher flush outside the nonblocking ingestion queue's mutex. */
        class LocomotionDispatchGate final : public Telemetry::ISink {
        public:
            void Export(const Telemetry::Record &, const Telemetry::InstrumentDescriptor *) override {}

            void Flush() override {
                if (!std::exchange(firstFlush_, false))
                    return;
                entered.release();
                resume.acquire();
            }

            std::binary_semaphore entered{0};
            std::binary_semaphore resume{0};

        private:
            bool firstFlush_{true};
        };

        /** @brief Reads structured XR warnings through the same bounded log store as the editor console. */
        class LocomotionLogCapture final {
        public:
            void Start() {
                REQUIRE_FALSE(Telemetry::Runtime::IsEnabled());
                REQUIRE(Log::Logger::Init({.logDirectory = directory_.Path(),
                                           .baseName = "xr-locomotion-qualification",
                                           .sinkFlushInterval = std::chrono::milliseconds{1},
                                           .subsystemPrefixes = {"editor.xr"},
                                           .additionalSinks = {gate_},
                                           .writeSessionMarkers = false,
                                           .echoToStderr = false}));
                started_ = true;
                Log::Logger::SetLevel(Log::Level::Warn);
                Log::Logger::SetStructuredLogStore(store_);
                REQUIRE(gate_->entered.try_acquire_for(std::chrono::seconds{5}));
                initial_ = Log::Logger::Statistics();
            }

            ~LocomotionLogCapture() {
                if (started_) {
                    Release();
                    Log::Logger::Shutdown();
                    Log::Logger::SetLevel(previousLevel_);
                }
            }

            [[nodiscard]] std::uint64_t AcceptedWarnings() const {
                const auto statistics = Log::Logger::Statistics();
                const auto telemetry = Telemetry::Runtime::GetStatistics();
                CAPTURE(telemetry.contentionDrops, telemetry.queueFullDrops, telemetry.filteredRecords);
                REQUIRE(statistics.droppedRecords == initial_.droppedRecords);
                return statistics.acceptedRecords - initial_.acceptedRecords;
            }

            void Publish() {
                Release();
                REQUIRE(Log::Logger::Flush());
            }

            [[nodiscard]] std::size_t Rejections(const XR::XRLocomotionAdmission status) const {
                const auto snapshot = store_->SnapshotIfChanged(0);
                if (!snapshot)
                    return 0;
                REQUIRE(snapshot->droppedRecordCount == 0);
                return static_cast<std::size_t>(std::ranges::count_if(snapshot->records, [status](const auto &record) {
                    if (record->category != "editor.xr" || record->level != Log::Level::Warn)
                        return false;
                    return std::ranges::any_of(record->fields, [status](const auto &field) {
                        const auto *value = std::get_if<std::uint64_t>(&field.value);
                        return field.key == "xr.locomotion.admission" && value && *value == static_cast<std::uint64_t>(status);
                    });
                }));
            }

        private:
            void Release() noexcept {
                if (!std::exchange(released_, true))
                    gate_->resume.release();
            }

            Packages::TemporaryDirectory directory_{"horo-xr-locomotion-logs"};
            const std::shared_ptr<LocomotionDispatchGate> gate_ = std::make_shared<LocomotionDispatchGate>();
            const std::shared_ptr<Log::StructuredLogStore> store_ = std::make_shared<Log::StructuredLogStore>(32);
            const Log::Level previousLevel_ = Log::Logger::GetLevel();
            Log::LoggerStatistics initial_;
            bool started_{};
            bool released_{};
        };

        /** @brief Builds the ordinary authored stick route using the fixture's existing controller Aim source. */
        std::string StickLocomotionBindingDocument() {
            auto document = OpenXRProduct::Json::parse(PointerBindingDocument());
            document.erase("worldUiPointer");
            document["locomotion"] = {{"actor", 17}, {"speedMetersPerSecond", 2.5}, {"moveAction", "select"}, {"deadZone", 0.1}};
            const auto axis = static_cast<unsigned>(Input::ActionValueType::Axis2D);
            document["actions"][0]["type"] = axis;
            document["controls"][0]["type"] = axis;
            document["controls"][0]["path"] = "/user/hand/left/input/thumbstick";
            return document.dump();
        }

        /** @brief Prepares independent controller command streams sharing the same single-slot Character queue. */
        struct SharedCharacterQueue final {
            std::unique_ptr<Character::CharacterWorld> world;
            Character::CharacterControllerHandle controller;
            Character::CharacterControllerHandle competitor;
        };

        /** @brief Spawns both controllers through the normal owner in a world with one command slot. */
        SharedCharacterQueue SingleCommandCharacterWorld() {
            using namespace Character::TestDetail;
            Character::CharacterWorldSettingsDescriptor limits;
            limits.capacities.maximumControllers = 2;
            limits.capacities.maximumQueuedCommands = 1;
            limits.work.maximumCommandsPerTick = 1;
            auto world = RequireValue(
                Character::CharacterWorld::Prepare(WorldDescriptor(), RequireValue(Character::CharacterWorldSettings::Capture(limits))));
            const auto descriptor = ControllerDescriptor(world->Descriptor());
            const auto controller = RequireValue(world->CreateController(descriptor));
            const auto competitor = RequireValue(world->CreateController(descriptor));
            RequireValue(world->Activate());
            OverlapProbe probe;
            RequireValue(world->SpawnController(controller, probe.Context(world->Descriptor())));
            RequireValue(world->SpawnController(competitor, probe.Context(world->Descriptor())));
            return {std::move(world), controller, competitor};
        }

        /** @brief Drives the installed authored route and a single-slot Character queue through actual fixed dispatches. */
        struct LocomotionPressureFixture final {
            static constexpr auto Unrequested = XR::XRProjectFeaturePolicy::Unrequested;

            ApplicationFixture application{true, 6, Unrequested, Unrequested, Unrequested, false, StickLocomotionBindingDocument()};
            SharedCharacterQueue character = SingleCommandCharacterWorld();
            Character::TestDetail::CommandTrace movement;
            bool saturated{};
            AppInputSample *observed{};

            /** @brief Configures the normal controller source before activating the authored route. */
            LocomotionPressureFixture() {
                application.script.actions.tracking.enabled = true;
                application.script.actions.sample.expectedType = XR_ACTION_TYPE_VECTOR2F_INPUT;
                application.script.actions.sample.vector = {};
            }

            /** @brief Starts the scheduler and establishes a neutral baseline before testing held movement. */
            void Start() {
                auto input = std::make_unique<AppInputSample>(*application.play);
                observed = input.get();
                const auto runtime = application.scene->View().RuntimeId();
                observed->onFixed = [this, runtime](const Runtime::FixedStepContext &step) {
                    TickCharacter(runtime, step);
                };
                observed->onCommit = [this, runtime](const Runtime::FixedStepContext &step) noexcept {
                    PublishTestLocomotion(*application.play, runtime, character.controller, *character.world, step);
                };
                RequireValue(application.scheduler->AddParticipant(std::move(input)));
                RequireValue(application.scheduler->Startup());
                Sample();
                Sample();
                application.script.actions.sample.vector = {0.0F, 1.0F};
            }

            /** @brief Advances the scheduler with a fresh fake-native Input sample. */
            void Sample() {
                application.script.clock.sample += 1'000'000;
                application.schedulerClock.Advance(Duration::FromMilliseconds(10));
                RequireValue(application.scheduler->RunFrame());
                REQUIRE(observed->result);
                RequireValue(*observed->result);
            }

        private:
            /** @brief Submits the XR route before allowing the Character owner to drain the queue. */
            void TickCharacter(Runtime::SceneRuntimeId runtime, const Runtime::FixedStepContext &step) {
                using namespace Character::TestDetail;
                CAPTURE(step.simulationTick, saturated);
                movement = {};
                if (saturated) {
                    auto competing = Movement(character.competitor, step.simulationTick, step.simulationTick);
                    competing.desiredVelocityMetersPerSecond = Math::Vec3{};
                    const auto queued = RequireValue(character.world->QueueMovementCommand(competing));
                    REQUIRE(queued.status == Character::CharacterCommandAdmissionStatus::Deferred);
                }
                RequireValue(StageTestLocomotion(*application.play, runtime, character.controller, *character.world, step));
                RequireValue(character.world->AdvanceFixedTick(FixedTick(step.simulationTick, movement.Observer())));
                CHECK(character.world->TickStatistics().pendingCommands == 0);
            }
        };

        /** @brief Delivers the scripted runtime events for the most recently created Play session. */
        void FocusPlay(auto &fixture) {
            fixture.script.events.session = fixture.script.native.lastSession;
            fixture.script.events.Push(XR_SESSION_STATE_READY);
            fixture.script.events.Push(XR_SESSION_STATE_SYNCHRONIZED);
            fixture.script.events.Push(XR_SESSION_STATE_VISIBLE);
            fixture.script.events.Push(XR_SESSION_STATE_FOCUSED);
            REQUIRE(fixture.play->PollEvents().HasValue());
        }

        std::unique_ptr<Runtime::SceneActivationCandidate> ActivatePlay(auto &fixture, const std::optional<Input::PlayerId> player,
                                                                        Editor::EditorMountedXrGeometryCapture mounted = {}) {
            REQUIRE(fixture.play);
            REQUIRE(fixture.play->SetPlayState(Editor::EditorPlayState::Playing).HasValue());
            const auto input = fixture.InputPort(player);
            REQUIRE(fixture.play->AttachInput(input, fixture.source.Port()).HasValue());
            auto participant = fixture.play->MakeSceneParticipant(std::move(mounted));
            auto candidate = RequireValue(participant->Prepare(fixture.definition, fixture.scene->View()));
            REQUIRE(candidate->ValidatePublication().HasValue());
            candidate->Publish();
            REQUIRE(fixture.play->UsesXrScene());
            FocusPlay(fixture);
            return candidate;
        }

        std::unique_ptr<Runtime::SceneActivationCandidate> PublishPlay(ApplicationFixture &fixture,
                                                                       const std::optional<Input::PlayerId> player = std::nullopt) {
            fixture.CreatePlay();
            return ActivatePlay(fixture, player);
        }
    }  // namespace

    TEST_CASE("XR desktop qualification requires a nonzero runtime implementation major",
              "[xr][application][setup][implementation-version]") {
        using enum Editor::EditorXrSetupTestState;
        using enum Editor::EditorXrSetupIssue;
        const auto implementation = GENERATE(XR_MAKE_VERSION(0, 0, 0), XR_MAKE_VERSION(0, 8, 70'000), XR_MAKE_VERSION(9, 8, 70'000));
        // Raw OpenXR discovery permits major zero; packaged launcher qualification requires a nonzero major.
        const bool qualifiedVersion = XR_VERSION_MAJOR(implementation) != 0;
        CAPTURE(implementation);
        ApplicationFixture fixture{true};
        fixture.script.census.implementationVersion = implementation;
        const auto renderer = fixture.frontend->Capabilities().support;
        const auto component = fixture.product.Candidate().component.IdentityDigest();
        const Host::OpenXRDesktopProbeTarget target{fixture.product.platform.operatingSystem, "Actual scripted runtime",
                                                    "Observed native system", component};
        fixture.CreatePlay();
        const auto initial = fixture.play->ReadSetup();
        REQUIRE(initial.rendererReady);
        REQUIRE(initial.loaderMajor == 1);
        CHECK(RequireValue(fixture.session->BorrowPreparation()).system.runtime.runtimeVersion == implementation);
        RequireValue(fixture.play->RequestSetupTest());
        fixture.play->PumpSetupTest();
        const auto setup = fixture.play->ReadSetup();
        CHECK(setup.loaderMajor == initial.loaderMajor);
        CHECK(setup.rendererReady);
        CHECK(setup.test == (qualifiedVersion ? Passed : Failed));
        CHECK(setup.issue == (qualifiedVersion ? None : Invalid));
        CHECK(setup.display.has_value() == qualifiedVersion);
        CHECK(fixture.play->ReadDeviceQualificationPreflight().HasValue() == qualifiedVersion);
        CHECK(fixture.script.native.liveSessions == 0);

        const auto packaged = fixture.session->ProbeDesktopTarget(*fixture.bindings, target, renderer);
        CHECK(fixture.script.native.liveSessions == 0);
        CHECK(fixture.script.events.begins == 0);
        CHECK(fixture.script.swapchain.creates == 0);
        if (qualifiedVersion) {
            REQUIRE(packaged.HasValue());
            const Host::OpenXRRuntimeVersion version{XR_VERSION_MAJOR(implementation), XR_VERSION_MINOR(implementation),
                                                     XR_VERSION_PATCH(implementation)};
            CHECK(packaged.Value().Compatibility().runtimeVersion == version);
            CHECK(packaged.Value().Compatibility().loader.LoaderApiVersion().major == initial.loaderMajor);
        } else {
            CHECK(packaged.HasError());
            if (packaged.HasError()) {
                const auto &expected = XR::XRErrors::OperationInvalid;
                CHECK(packaged.ErrorValue().domain.Value() == expected.domain.Value());
                CHECK(packaged.ErrorValue().code.Value() == expected.code.Value());
            }
        }
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("XR Setup and desktop preflight require the selected renderer to admit stereo", "[xr][application][setup][selected-stereo]") {
        using enum Editor::EditorXrSetupTestState;
        using enum Editor::EditorXrSetupIssue;
        const auto maximumViews = GENERATE(1U, 2U);
        const bool supportsStereo = maximumViews == 2;
        CAPTURE(maximumViews);
        ApplicationFixture fixture{ApplicationFixture::ProjectionTiming::Synthetic, false, maximumViews};
        const auto renderer = fixture.frontend->Capabilities().support;
        REQUIRE(Render::ResolveMultiviewCapabilities(renderer).maximumViews == maximumViews);
        REQUIRE(renderer.features.Supports(Render::RenderCapability::ViewIndexedShaders));
        const auto component = fixture.product.Candidate().component.IdentityDigest();
        const Host::OpenXRDesktopProbeTarget target{fixture.product.platform.operatingSystem, "Actual scripted runtime",
                                                    "Observed native system", component};
        fixture.CreatePlay();
        REQUIRE(fixture.play->ReadSetup().rendererReady);
        RequireValue(fixture.play->RequestSetupTest());
        fixture.play->PumpSetupTest();
        const auto setup = fixture.play->ReadSetup();
        const auto receipt = fixture.play->ReadDeviceQualificationPreflight();
        CHECK(setup.test == (supportsStereo ? Passed : Failed));
        CHECK(setup.issue == (supportsStereo ? None : Renderer));
        CHECK(setup.display.has_value() == supportsStereo);
        CHECK(receipt.HasValue() == supportsStereo);
        CHECK(fixture.script.native.liveSessions == 0);

        const auto &native = fixture.script.native;
        const auto retirements = std::ranges::count(native.calls, "destroy-session");
        const auto packaged = fixture.session->ProbeDesktopTarget(*fixture.bindings, target, renderer);
        CHECK(std::ranges::count(native.calls, "destroy-session") == retirements + 1);
        CHECK(native.liveSessions == 0);
        CHECK(fixture.script.events.begins == 0);
        CHECK(fixture.script.swapchain.creates == 0);
        if (supportsStereo) {
            REQUIRE(packaged.HasValue());
            const auto &qualified = packaged.Value().Compatibility();
            CHECK(qualified.profile == XR::XRFeatureProfile::Projection1_0);
            CHECK(qualified.display.viewCount == 2);
            CHECK(qualified.renderDeviceIncarnation == renderer.deviceIncarnation);
            CHECK(qualified.renderCapabilityRevision == renderer.capabilityRevision);
        } else {
            CHECK(packaged.HasError());
            if (packaged.HasError()) {
                const auto &expected = XR::XRErrors::OperationIncompatible;
                CHECK(packaged.ErrorValue().domain.Value() == expected.domain.Value());
                CHECK(packaged.ErrorValue().code.Value() == expected.code.Value());
            }
        }
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("XR Setup qualifies only the selected quad target and current renderer", "[xr][application][setup][selected-quad]") {
        using enum Editor::EditorXrSetupTestState;
        using enum Editor::EditorXrSetupIssue;
        using Mode = ApplicationFixture::ProjectionFixture;
        enum class Case {
            Supported,
            MissingRuntime,
            IncompleteRuntime,
            InvalidBaseline,
            StereoRenderer
        };
        const auto mode =
            GENERATE(Case::Supported, Case::MissingRuntime, Case::IncompleteRuntime, Case::InvalidBaseline, Case::StereoRenderer);
        ApplicationFixture fixture{mode == Case::StereoRenderer ? Mode::QuadPlayStereoRenderer : Mode::QuadPlay};
        auto &script = fixture.script;
        if (mode == Case::MissingRuntime)
            script.census.advertisesQuad = false;
        if (mode == Case::IncompleteRuntime)
            script.census.quadViews = 3;
        if (mode == Case::InvalidBaseline)
            script.census.views = 1;
        fixture.CreatePlay();
        RequireValue(fixture.play->RequestSetupTest());
        fixture.play->PumpSetupTest();
        CHECK(script.events.begins == 0);
        CHECK(script.swapchain.creates == 0);
        CHECK(script.native.liveSessions == 0);

        const auto setup = fixture.play->ReadSetup();
        const auto receipt = fixture.play->ReadDeviceQualificationPreflight();
        if (mode == Case::Supported) {
            CHECK(setup.test == Passed);
            REQUIRE(setup.display);
            CHECK(setup.display->viewCount == 4);
            CHECK(setup.display->refreshRateState == XR::XRCapabilityState::Unsupported);
            constexpr std::array quadExtents{Editor::EditorXrDisplayObservation::ViewExtent{1024, 1024},
                                             Editor::EditorXrDisplayObservation::ViewExtent{896, 1024},
                                             Editor::EditorXrDisplayObservation::ViewExtent{768, 1024},
                                             Editor::EditorXrDisplayObservation::ViewExtent{640, 1024}};
            CHECK(setup.display->viewExtents == quadExtents);
            REQUIRE(receipt.HasValue());
            CHECK(receipt.Value().Compatibility().profile == XR::XRFeatureProfile::FoveatedInsetProjection);
            auto renderer = fixture.frontend->Capabilities().support;
            CHECK(fixture.session->ValidateDeviceQualification(receipt.Value(), renderer).HasValue());
            ++renderer.capabilityRevision;
            const auto stale = fixture.session->ValidateDeviceQualification(receipt.Value(), renderer);
            REQUIRE(stale.HasError());
            CHECK(stale.ErrorValue().code.Value() == XR::XRErrors::CapabilityStale.code.Value());
        } else {
            CHECK(setup.test == Failed);
            CHECK(setup.issue == (mode == Case::StereoRenderer ? Renderer : Unsupported));
            CHECK_FALSE(setup.display);
            CHECK(receipt.HasError());
        }
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("XR Setup preserves the selected vendor or core quad route", "[xr][application][setup][quad-extension-fallback]") {
        using enum Editor::EditorXrSetupTestState;
        using enum Editor::EditorXrSetupIssue;
        enum class QuadRoute {
            VendorFallback,
            CoreFallback,
            CoreOfferedVendor
        };
        const auto route = GENERATE(QuadRoute::VendorFallback, QuadRoute::CoreFallback, QuadRoute::CoreOfferedVendor);
        const bool vendorRoute = route == QuadRoute::VendorFallback;
        const bool refusesObservation = route != QuadRoute::CoreOfferedVendor;
        const auto version = vendorRoute ? XR::XRLoaderApiVersion{1, 0, 0} : XR::XRLoaderApiVersion{1, 1, 0};
        ApplicationFixture fixture{ApplicationFixture::ProjectionFixture::QuadPlay, version};
        auto &script = fixture.script;
        if (refusesObservation) {
            script.native.gazeExtension = true;
            script.native.refusedInstanceExtension = XR_EXT_EYE_GAZE_INTERACTION_EXTENSION_NAME;
            ++script.native.extensionCount;
        }
        constexpr std::array vendorExtensions{std::string_view{XR_VARJO_QUAD_VIEWS_EXTENSION_NAME}};
        if (route != QuadRoute::CoreFallback) {
            script.native.extraExtensions = vendorExtensions;
            ++script.native.extensionCount;
        }

        fixture.CreatePlay();
        RequireValue(fixture.play->RequestSetupTest());
        fixture.play->PumpSetupTest();
        CHECK(script.events.begins == 0);
        CHECK(script.swapchain.creates == 0);
        CHECK(script.native.liveSessions == 0);

        const auto setup = fixture.play->ReadSetup();
        const auto receipt = fixture.play->ReadDeviceQualificationPreflight();
        CHECK(setup.requestedProfile == XR::XRFeatureProfile::FoveatedInsetProjection);
        std::vector<std::string> expected{XR_KHR_VULKAN_ENABLE_EXTENSION_NAME, std::string{Native::OpenXRPlatformTimeRoute().extension}};
        if (vendorRoute)
            expected.emplace_back(XR_VARJO_QUAD_VIEWS_EXTENSION_NAME);
        CHECK(std::ranges::count(script.native.calls, "instance") == (refusesObservation ? 2 : 1));
        CHECK(script.native.enabledExtensions == expected);
        CHECK(setup.test == Passed);
        CHECK(setup.issue == None);
        CHECK((setup.display ? setup.display->viewCount : 0U) == 4U);
        REQUIRE(RequireValue(fixture.ClosePlay()));
        fixture.play.reset();
        RequireValue(fixture.session->Close());
        fixture.session.reset();
        CHECK(script.native.liveInstances == 0);

        REQUIRE(receipt.HasValue());
        const auto &compatibility = receipt.Value().Compatibility();
        CHECK(compatibility.loader.LoaderApiVersion() == version);
        CHECK(compatibility.profile == XR::XRFeatureProfile::FoveatedInsetProjection);
        constexpr auto gaze = static_cast<std::size_t>(Host::OpenXRPackagedRoute::EyeGazeObservation);
        CHECK(compatibility.extensionRoutes[gaze].state ==
              (refusesObservation ? Native::NativeExtensionState::ProviderFailed : Native::NativeExtensionState::Absent));
    }

    TEST_CASE("Signed OpenXR 1.0 quad requires its vendor route before creating an instance",
              "[xr][application][setup][quad-extension-fallback]") {
        ApplicationFixture fixture{ApplicationFixture::ProjectionFixture::QuadPlay, XR::XRLoaderApiVersion{1, 0, 0}};
        auto &script = fixture.script;
        script.native.gazeExtension = true;
        script.native.refusedInstanceExtension = XR_EXT_EYE_GAZE_INTERACTION_EXTENSION_NAME;
        ++script.native.extensionCount;

        const auto discovery = fixture.session->PrepareDiscovery();
        REQUIRE(discovery.HasError());
        CHECK(discovery.ErrorValue().domain.Value() == XR::XRErrors::OperationUnsupported.domain.Value());
        CHECK(discovery.ErrorValue().code.Value() == XR::XRErrors::OperationUnsupported.code.Value());
        CHECK(discovery.ErrorValue().message.find(XR_VARJO_QUAD_VIEWS_EXTENSION_NAME) != std::string::npos);
        CHECK(std::ranges::count(script.native.calls, "instance") == 0);
        RequireValue(fixture.session->Close());
        fixture.session.reset();
        CHECK(script.native.liveInstances == 0);
        CHECK(script.native.liveSessions == 0);
    }

    TEST_CASE("Native editor preview and Play use one exclusive session slot", "[xr][application][editor-preview]") {
        const Input::RawInputSnapshot raw{};
        ApplicationFixture fixture{true};
        fixture.CreatePlay();
        const auto input = fixture.InputPort();
        REQUIRE(fixture.play->AttachInput(input, fixture.source.Port()).HasValue());
        const auto source = fixture.scene->View();
        REQUIRE(fixture.play->ReconcileEditorPreview(&source).HasValue());
        CHECK_FALSE(fixture.play->ReadEditorPreview());
        FocusPlay(fixture);
        CHECK_FALSE(fixture.play->ReadEditorPreview());
        fixture.script.clock.sample = 1;
        fixture.script.frames.render = false;
        REQUIRE_FALSE(RequireValue(fixture.play->PrepareRenderFrame(1)));
        CHECK_FALSE(fixture.play->ReadEditorPreview());
        CHECK(fixture.script.presentation.time == 0);
        fixture.script.frames.render = true;
        const auto projectPreviewFrame = [&](const std::uint64_t number) {
            REQUIRE(RequireValue(fixture.play->PrepareRenderFrame(number)));
            auto frame = RequireValue(fixture.frontend->BeginFrame({number, {8, 8}}));
            RequireValue(fixture.play->ExecuteRenderFrame(frame, {}));
            RequireValue(frame.Present());
            RequireValue(fixture.play->FinishGui(true));
            fixture.vulkan->native.commandState.state.Complete();
            RequireValue(fixture.play->ProgressRenderTail());
        };
        projectPreviewFrame(2);
        const auto preview = fixture.play->ReadEditorPreview();
        REQUIRE(preview);
        CHECK(preview->scene == source.RuntimeId());
        CHECK(preview->definitionRevision == source.DefinitionRevision());
        CHECK(preview->world.kind == XR::XRSpaceKind::World);
        CHECK(preview->world.id.session == preview->session);
        CHECK(preview->capabilities.IsValid());
        CHECK_FALSE(preview->cancellation.IsCancellationRequested());
        CHECK_FALSE(fixture.play->CanvasScene().IsValid());
        CHECK(fixture.play->ReadReferences(preview->session).HasError());
        CHECK(fixture.play->RequestSetupTest().HasError());

        SECTION("the existing stereo compositor renders the exact preview scene while Play is idle") {
            CHECK(fixture.play->ReadTrackedReference(preview->session, 2).HasError());
            CHECK(fixture.script.frames.layers == 1);
            CHECK(fixture.script.frames.views == 2);
        }
        SECTION("only an eligible tracked review can bind non-pickable preview draws") {
            const auto prepared = RequireValue(fixture.source.Port().Capture(source.DefinitionRevision(), source));
            REQUIRE_FALSE(prepared->Instances().empty());
            auto ghost = prepared->Instances().front();
            ghost.localToWorld = Math::Mat4::Identity();
            ghost.localToWorld.values[14] = -3.0F;
            ghost.presentation = {{1.0F, 0.6F, 0.2F}, 1.0F};
            const auto sphere =
                RequireValue(fixture.primitives.Acquire(Runtime::PrimitiveMeshDescriptor::Defaults(Runtime::PrimitiveMeshType::Sphere)));
            fixture.vulkan->native.encoded.alternateIndexCount = static_cast<std::uint32_t>(sphere.Data().indices.size());
            auto creation = ghost;
            creation.mesh = {sphere.Id(), 1};
            creation.localBounds = sphere.Data().localBounds;
            creation.localToWorld.values[12] = 0.5F;
            CHECK(std::ranges::find(prepared->Resources(), creation.mesh, &Render::RenderMeshResourceView::handle) ==
                  prepared->Resources().end());
            std::vector<Render::RenderStaticMeshInstance> draws{ghost};
            std::ptrdiff_t expectedGhosts = 1;
            SECTION("a prepared mesh stays attached to its pending review") {}
            SECTION("a creation can use a default mesh absent from the committed Scene") {
                draws.front() = creation;
            }
            SECTION("a transform and a creation from the same review are both rendered") {
                draws.push_back(creation);
                expectedGhosts = 2;
            }
            SECTION("one unknown mesh generation withdraws the entire mixed batch") {
                ++creation.mesh.generation;
                draws.push_back(creation);
                expectedGhosts = 0;
            }
            SECTION("a batch above the limit falls back without admitting a subset") {
                draws.resize(Editor::EditorXrSceneReviewGhosts::MaximumDraws + 1, ghost);
                expectedGhosts = 0;
            }
            CancellationSource review{preview->cancellation};
            const Editor::EditorXrSceneReviewGhosts ghosts{source.RuntimeId(), source.DefinitionRevision(), 7, review.Token(), draws};
            RequireValue(fixture.play->ReconcileEditorPreview(&source, &ghosts));
            auto &tints = fixture.vulkan->port.multiviewTints;
            const std::array neutralTint{1.0F, 1.0F, 1.0F, 0.0F};
            const auto committedDraws = std::ranges::count(tints, neutralTint);
            tints.clear();
            projectPreviewFrame(3);
            const std::array expectedTint{1.0F, 0.6F, 0.2F, 1.0F};
            CHECK(std::ranges::count(tints, expectedTint) == expectedGhosts);
            CHECK(std::ranges::count(tints, neutralTint) == committedDraws);
            const auto stillCurrent = fixture.play->ReadEditorPreview();
            REQUIRE(stillCurrent);
            CHECK(stillCurrent->session == preview->session);
            REQUIRE(RequireValue(fixture.play->PrepareRenderFrame(4)));
            review.RequestCancellation();
            const auto current = fixture.play->RevalidateRenderPresentation(4);
            REQUIRE(current.HasValue());
            CHECK(current.Value() == (expectedGhosts == 0));
            if (current.Value())
                RequireValue(fixture.play->FinishGui(false));
            RequireValue(fixture.play->ProgressRenderTail());
            tints.clear();
            projectPreviewFrame(5);
            CHECK(std::ranges::count(tints, expectedTint) == 0);
            CHECK(fixture.script.frames.layers == 1);
        }
        SECTION("skipped predictions preserve a live tracked planning scope") {
            SECTION("the native runtime declines rendering") {
                fixture.script.frames.render = false;
            }
            SECTION("the prediction misses its presentation deadline") {
                fixture.script.clock.sample = 100'000'000;
            }
            REQUIRE_FALSE(RequireValue(fixture.play->PrepareRenderFrame(3)));
            const auto stillTracked = fixture.play->ReadEditorPreview();
            REQUIRE(stillTracked);
            CHECK(stillTracked->cancellation == preview->cancellation);
            CHECK_FALSE(preview->cancellation.IsCancellationRequested());
        }
        SECTION("tracking loss cancels the exact planning scope until fresh tracked views") {
            const auto validFlags = fixture.script.presentation.flags;
            SECTION("valid but inferred eye position is insufficient") {
                fixture.script.presentation.flags &= ~XR_VIEW_STATE_POSITION_TRACKED_BIT;
                if (RequireValue(fixture.play->PrepareRenderFrame(3)))
                    RequireValue(fixture.play->FinishGui(false));
            }
            SECTION("explicitly invalid eye orientation is insufficient") {
                fixture.script.presentation.flags &= ~(XR_VIEW_STATE_ORIENTATION_VALID_BIT | XR_VIEW_STATE_ORIENTATION_TRACKED_BIT);
                const auto attempted = fixture.play->PrepareRenderFrame(3);
                if (attempted.HasValue() && attempted.Value())
                    RequireValue(fixture.play->FinishGui(false));
            }
            SECTION("a rejected native locate withdraws the prior scope") {
                fixture.script.presentation.malformedFov = true;
                CHECK(fixture.play->PrepareRenderFrame(3).HasError());
            }
            CHECK_FALSE(fixture.play->ReadEditorPreview());
            CHECK(preview->cancellation.IsCancellationRequested());
            RequireValue(fixture.play->ProgressRenderTail());
            REQUIRE(fixture.play->PollEvents().HasValue());
            CHECK_FALSE(fixture.play->ReadEditorPreview());
            fixture.script.presentation.flags = validFlags;
            fixture.script.presentation.malformedFov = false;
            projectPreviewFrame(4);
            const auto recovered = fixture.play->ReadEditorPreview();
            REQUIRE(recovered);
            CHECK(recovered->session == preview->session);
            CHECK(recovered->world == preview->world);
            CHECK(recovered->cancellation != preview->cancellation);
            CHECK_FALSE(recovered->cancellation.IsCancellationRequested());
        }
        SECTION("Play only prepares after native preview exit and retirement") {
            auto participant = fixture.play->MakeSceneParticipant();
            REQUIRE(participant->Prepare(fixture.definition, source).HasError());
            REQUIRE(fixture.play->ReconcileEditorPreview(&source).HasValue());
            const auto reconciled = fixture.play->ReadEditorPreview();
            REQUIRE(reconciled);
            CHECK(reconciled->session == preview->session);
            CHECK_FALSE(RequireValue(fixture.play->RetireEditorPreview()));
            CHECK_FALSE(fixture.play->ReadEditorPreview());
            CHECK(preview->cancellation.IsCancellationRequested());
            CHECK(fixture.script.events.exits == 1);
            CHECK(fixture.script.native.liveSessions == 1);
            REQUIRE(participant->Prepare(fixture.definition, source).HasError());
            fixture.script.events.Push(XR_SESSION_STATE_STOPPING);
            fixture.script.events.Push(XR_SESSION_STATE_IDLE);
            CHECK_FALSE(RequireValue(fixture.play->RetireEditorPreview()));
            CHECK(fixture.script.native.liveSessions == 0);
            REQUIRE(fixture.play->ReconcileEditorPreview(&source).HasValue());
            CHECK(fixture.script.native.liveSessions == 0);
            REQUIRE(fixture.play->SetPlayState(Editor::EditorPlayState::Playing).HasValue());
            const auto beforeCutoff = participant->Prepare(fixture.definition, source);
            REQUIRE(beforeCutoff.HasError());
            CHECK(beforeCutoff.ErrorValue().code.Value() == XR::XRErrors::OperationUnavailable.code.Value());
            CHECK(fixture.script.native.liveSessions == 0);
            const CancellationSource cutoff;
            REQUIRE(fixture.play->BuildInputSnapshot({.frameNumber = 3, .cancellation = cutoff.Token()}, raw).HasValue());
            REQUIRE(RequireValue(fixture.play->RetireEditorPreview()));
            auto play = RequireValue(participant->Prepare(fixture.definition, source));
            REQUIRE(play->ValidatePublication().HasValue());
            play->Publish();
            FocusPlay(fixture);
            CHECK(fixture.play->ReadReferences(preview->session).HasError());
            CHECK(fixture.play->CanvasScene() == source.RuntimeId());
            CHECK(RequireValue(fixture.play->RetireEditorPreview()));
            CHECK(fixture.play->CanvasScene() == source.RuntimeId());
            play->Shutdown();
        }
        SECTION("an authored edit withdraws evidence before the next reconciliation") {
            Editor::EditorHistory history;
            Editor::SceneDocumentCommandExecutor commands{fixture.document, history};
            REQUIRE(commands.Execute(Editor::RenameSceneObjectCommand{fixture.objects.parent, "Renamed tracking root"}).HasValue());
            CHECK_FALSE(fixture.play->ReadEditorPreview());
            CHECK(preview->cancellation.IsCancellationRequested());
            REQUIRE(fixture.play->ReconcileEditorPreview(&source).HasValue());
            CHECK(preview->cancellation.IsCancellationRequested());
        }
        SECTION("losing focus cancels the exact planning scope even if focus is restored in the same event batch") {
            fixture.script.events.Push(XR_SESSION_STATE_VISIBLE);
            fixture.script.events.Push(XR_SESSION_STATE_FOCUSED);
            REQUIRE(fixture.play->PollEvents().HasValue());
            CHECK_FALSE(fixture.play->ReadEditorPreview());
            CHECK(preview->cancellation.IsCancellationRequested());
            projectPreviewFrame(3);
            const auto refocused = fixture.play->ReadEditorPreview();
            REQUIRE(refocused);
            CHECK(refocused->session == preview->session);
            CHECK(refocused->world == preview->world);
            CHECK_FALSE(refocused->cancellation.IsCancellationRequested());
            CHECK(refocused->cancellation != preview->cancellation);
        }
        SECTION("workspace detachment cancels its preview and retains the native exit obligation") {
            REQUIRE(fixture.play->DetachInput().HasValue());
            CHECK(preview->cancellation.IsCancellationRequested());
            CHECK_FALSE(fixture.play->ReadEditorPreview());
            CHECK_FALSE(RequireValue(fixture.play->RetireEditorPreview()));
            CHECK(fixture.script.native.liveSessions == 1);
        }
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("Native editor preview only attempts cold preparation once per failed scene revision", "[xr][application][editor-preview]") {
        const Input::RawInputSnapshot raw{};
        ApplicationFixture fixture;
        fixture.CreatePlay();
        const auto input = fixture.InputPort();
        REQUIRE(fixture.play->AttachInput(input, fixture.source.Port()).HasValue());
        const auto source = fixture.scene->View();
        REQUIRE(fixture.play->ReconcileEditorPreview(&source).HasError());
        const auto nativeSessions = std::ranges::count(fixture.script.native.calls, "session");
        REQUIRE(fixture.play->ReconcileEditorPreview(&source).HasValue());
        CHECK(std::ranges::count(fixture.script.native.calls, "session") == nativeSessions);
        CHECK_FALSE(fixture.play->ReadEditorPreview());
        const CancellationSource cutoff;
        REQUIRE(fixture.play->BuildInputSnapshot({.frameNumber = 1, .cancellation = cutoff.Token()}, raw).HasValue());
        REQUIRE(RequireValue(fixture.play->RetireEditorPreview()));
    }

    TEST_CASE("Selected quad Play renders and submits every native view with the same layout", "[xr][application][play][selected-quad]") {
        ApplicationFixture fixture{ApplicationFixture::ProjectionFixture::QuadPlay};
        auto scene = PublishPlay(fixture);
        auto &script = fixture.script;
        REQUIRE(script.swapchain.created.arraySize == 4);
        CHECK(std::ranges::count(script.census.calls, "quad-views") == 2);
        CHECK(fixture.play->ReadSetup().requestedProfile == XR::XRFeatureProfile::FoveatedInsetProjection);
        script.clock.sample = 1;
        REQUIRE(RequireValue(fixture.play->PrepareRenderFrame(1)));

        auto frame = RequireValue(fixture.frontend->BeginFrame({1, {8, 8}}));
        RequireValue(fixture.play->ExecuteRenderFrame(frame, {}));
        RequireValue(frame.Present());
        RequireValue(fixture.play->FinishGui(true));
        auto &vulkan = fixture.vulkan->native;
        vulkan.commandState.state.Complete();
        RequireValue(fixture.play->ProgressRenderTail());

        CHECK(script.swapchain.releases == 1);
        CHECK(script.frames.ends == 1);
        CHECK(script.frames.layers == 1);
        REQUIRE(script.frames.views == 4);
        REQUIRE(vulkan.encoded.scissors.size() == 4);
        for (std::size_t view = 0; view < script.frames.views; ++view) {
            const auto &subImage = script.frames.encoded[view].subImage;
            CHECK(subImage.imageArrayIndex == view);
            CHECK(subImage.imageRect.extent.width == 1024 - static_cast<std::int32_t>(view) * 128);
            CHECK(subImage.imageRect.extent.width == vulkan.encoded.scissors[view].extent.width);
            CHECK(subImage.imageRect.extent.height == vulkan.encoded.scissors[view].extent.height);
            CHECK(script.frames.encoded[view].next == nullptr);
        }
        CHECK(vulkan.encoded.drawCalls.size() == 4);
        CHECK_FALSE(Editor::EditorVulkanXrViewportAccess::PreviousDepth(*fixture.viewport));
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("Signed XR Setup can observe gaze hardware while Play creates only ordinary tracking actions",
              "[xr][application][setup][gaze]") {
        using enum XR::XRCapabilityState;
        ApplicationFixture fixture{true};
        fixture.script.native.gazeExtension = true;
        ++fixture.script.native.extensionCount;
        fixture.script.census.gazeSupport = XR_TRUE;
        SECTION("reversible packaged Setup reports only policy-gated capability") {
            fixture.CreatePlay();
            RequireValue(fixture.play->RequestSetupTest());
            fixture.play->PumpSetupTest();
            REQUIRE(fixture.play->ReadSetup().test == Editor::EditorXrSetupTestState::Passed);
            const auto receipt = RequireValue(fixture.play->ReadDeviceQualificationPreflight());
            const auto &compatibility = receipt.Compatibility();
            CHECK(compatibility.eyeGaze == DisabledByPolicy);
            constexpr auto route = static_cast<std::size_t>(Host::OpenXRPackagedRoute::EyeGazeObservation);
            CHECK(compatibility.extensionRoutes[route].state == Native::NativeExtensionState::Enabled);
            CHECK(fixture.script.actions.actionNames.empty());
            CHECK(fixture.script.native.liveSessions == 0);
            REQUIRE(RequireValue(fixture.ClosePlay()));
            fixture.play.reset();
            REQUIRE(fixture.session->Close().HasValue());
            CHECK(fixture.session->ValidateDeviceQualification(receipt, fixture.frontend->Capabilities().support).HasError());
        }
        SECTION("normal Play never prepares a gaze action") {
            auto scene = PublishPlay(fixture);
            const auto inspector = fixture.play->ReadInspection();
            const auto gaze =
                std::ranges::find(inspector.capabilities, XR::XRCapability::EyeGaze, &Editor::EditorXrInspectionCapability::kind);
            REQUIRE(gaze != inspector.capabilities.end());
            CHECK(gaze->observed == DisabledByPolicy);
            CHECK(gaze->decision == XR::XRFeatureDecisionState::NotRequested);
            CHECK(std::ranges::find(fixture.script.native.enabledExtensions, XR_EXT_EYE_GAZE_INTERACTION_EXTENSION_NAME) !=
                  fixture.script.native.enabledExtensions.end());
            CHECK_FALSE(fixture.script.actions.actionNames.empty());
            CHECK(std::ranges::none_of(fixture.script.actions.actionNames, [](const auto &name) {
                return std::string_view{name}.find("gaze") != std::string_view::npos;
            }));
            REQUIRE(RequireValue(fixture.ClosePlay()));
            CHECK(fixture.script.actions.liveActions == 0);
            CHECK(fixture.script.native.liveSessions == 0);
        }
        CHECK(std::ranges::count(fixture.script.census.calls, "eye-gaze-properties") == 1);
    }

    TEST_CASE("Signed XR Play submits reconstruction only with platform and operator grants and the exact alpha frame",
              "[xr][application][play][passthrough]") {
        using enum XR::XRProjectFeaturePolicy;

        struct PlatformPermission final : Host::IOpenXRPassthroughPermission {
            bool permitted{true};
            mutable std::optional<XR::XRPassthroughScope> observed;
            mutable Host::OpenXRPlayHost *revokeOnRead{};
            mutable unsigned reads{};
            std::optional<unsigned> denyAtRead;

            bool SupportsReconstruction() const noexcept override {
                return true;
            }

            bool Allows(const XR::XRPassthroughScope &scope) const noexcept override {
                ++reads;
                if (!observed)
                    observed = scope;
                if (auto *play = std::exchange(revokeOnRead, nullptr))
                    play->RevokePassthrough();
                return permitted && (!denyAtRead || reads < *denyAtRead) && observed == scope && scope.session == scope.world.id.session &&
                       scope.world.kind == XR::XRSpaceKind::World;
            }
        };

        bool installAuthority = true;
        bool arm = true;
        bool revokeArmed = false;
        bool revokeDuringStartup = false;
        bool revokeOperatorInFlight = false;
        bool revokeInFlight = false;
        bool revokeOnStatusRead = false;
        bool revokeBeforeSubmit = false;
        bool revokeAtLastCheck = false;
        bool revokeDuringSubmit = false;
        bool revokeDuringBind = false;
        bool revokeBeforeCreate = false;
        bool denyNative = false;
        std::uint32_t layerLimit = 2;
        const auto permission = std::make_shared<PlatformPermission>();
        SECTION("authority and next-session consent") {}
        SECTION("advertisement cannot create platform permission") {
            installAuthority = false;
            arm = false;
        }
        SECTION("an installed permission port does not provide operator consent") {
            arm = false;
        }
        SECTION("Setup revokes its queued one-use consent before entering Play") {
            revokeArmed = true;
        }
        SECTION("the exact scoped platform permission was denied") {
            permission->permitted = false;
        }
        SECTION("the runtime denies the compositor feature even with platform and operator consent") {
            denyNative = true;
        }
        SECTION("the exact native system supports only its ordinary projection layer") {
            layerLimit = 1;
        }
        SECTION("operator revocation during platform admission prevents native activation") {
            revokeBeforeCreate = true;
        }
        SECTION("platform denial during native creation rolls back before starting reconstruction") {
            revokeDuringStartup = true;
        }
        SECTION("operator revocation inside frame permission keeps the projection opaque") {
            revokeDuringBind = true;
        }
        SECTION("platform revocation prevents an already rendered alpha frame from submitting underlay") {
            revokeInFlight = true;
        }
        SECTION("Setup permanently withdraws the live grant when its status read observes platform denial") {
            revokeOnStatusRead = true;
        }
        SECTION("render submission retires denied permission without waiting for the next event poll") {
            revokeBeforeSubmit = true;
        }
        SECTION("late platform denial ends the prepared alpha frame without layers") {
            revokeAtLastCheck = true;
        }
        SECTION("platform denial during frame end withdraws the grant without ending the same frame again") {
            revokeDuringSubmit = true;
        }
        SECTION("Setup revokes its live operator consent before compositor submission") {
            revokeOperatorInFlight = true;
        }

        OpenXR::PassthroughScript native;
        if (denyNative)
            native.createResult = XR_ERROR_NOT_PERMITTED_PASSTHROUGH_FB;
        if (revokeDuringStartup) {
            native.onStartup = [permission](std::string_view phase) {
                if (phase == "feature")
                    permission->permitted = false;
            };
        }
        ApplicationFixture fixture{true,         5,
                                   Unrequested,  Unrequested,
                                   Unrequested,  false,
                                   std::nullopt, Unrequested,
                                   false,        installAuthority ? permission : nullptr};
        constexpr std::array<std::string_view, 1> extensions{XR_FB_PASSTHROUGH_EXTENSION_NAME};
        fixture.script.native.extraExtensions = extensions;
        const auto provider = XR::OpenXRInternal::NativePassthroughExtensionRequest();
        fixture.script.native.extraExtensionVersion = provider ? provider->minimumVersion : 3;
        ++fixture.script.native.extensionCount;
        fixture.script.native.resolveExtra = &OpenXR::PassthroughScript::Resolve;
        fixture.script.census.passthroughCapabilities = XR_PASSTHROUGH_CAPABILITY_BIT_FB;
        fixture.script.census.maximumLayers = layerLimit;
        fixture.CreatePlay();
        Editor::IEditorXrSetup &setup = *fixture.play;
        auto *preview = setup.PassthroughPreview();
        REQUIRE(preview);
        using PreviewState = Editor::EditorXrPassthroughState;
        if (!provider) {
            CHECK(std::ranges::find(fixture.script.native.enabledExtensions, XR_FB_PASSTHROUGH_EXTENSION_NAME) ==
                  fixture.script.native.enabledExtensions.end());
            CHECK(preview->ReadPassthroughPreviewState() == PreviewState::Unavailable);
            CHECK(preview->ArmPassthrough().HasError());
            CHECK(native.featuresCreated == 0);
            return;
        }
        CHECK((std::ranges::find(fixture.script.native.enabledExtensions, XR_FB_PASSTHROUGH_EXTENSION_NAME) !=
               fixture.script.native.enabledExtensions.end()) == installAuthority);
        CHECK(preview->ReadPassthroughPreviewState() == (installAuthority ? PreviewState::Ready : PreviewState::Unavailable));
        if (arm) {
            RequireValue(preview->ArmPassthrough());
            CHECK(preview->ReadPassthroughPreviewState() == PreviewState::Armed);
        }
        if (revokeArmed) {
            preview->RevokePassthrough();
            CHECK(preview->ReadPassthroughPreviewState() == PreviewState::Ready);
        }
        if (!installAuthority)
            CHECK(preview->ArmPassthrough().HasError());
        CHECK(native.featuresCreated == 0);
        CHECK_FALSE(permission->observed);
        if (revokeBeforeCreate)
            permission->revokeOnRead = fixture.play.get();

        auto scene = ActivatePlay(fixture, std::nullopt);
        const bool active = arm && !revokeArmed && permission->permitted && !revokeBeforeCreate && !denyNative && layerLimit >= 2;
        CHECK((fixture.play->ReadPassthroughState() == XR::XRCapabilityState::Available) == active);
        CHECK((preview->ReadPassthroughPreviewState() == PreviewState::Active) == active);
        CHECK(native.featuresCreated == (active || revokeDuringStartup ? 1U : 0U));
        CHECK(native.running == active);
        if (revokeDuringStartup) {
            CHECK(native.starts == 0);
            CHECK_FALSE(native.liveFeature);
        }
        if (revokeBeforeCreate)
            CHECK(fixture.play->ReadPassthroughState() == XR::XRCapabilityState::Unavailable);
        if (denyNative || !permission->permitted) {
            CHECK(fixture.play->ReadPassthroughState() == XR::XRCapabilityState::Denied);
            CHECK(preview->ReadPassthroughPreviewState() == PreviewState::Denied);
        }
        if (arm && !revokeArmed)
            REQUIRE(permission->observed);
        if (active) {
            CHECK(permission->observed->session == *fixture.session->RetainedSession());
            CHECK(permission->observed->world == RequireValue(fixture.session->WorldSpace(permission->observed->session)));
        }
        fixture.script.clock.sample = 1;
        if (revokeDuringBind)
            permission->revokeOnRead = fixture.play.get();
        REQUIRE(RequireValue(fixture.play->PrepareRenderFrame(1)));
        if (revokeDuringBind) {
            CHECK(permission->revokeOnRead == nullptr);
            CHECK_FALSE(native.running);
            CHECK(fixture.play->ReadPassthroughState() == XR::XRCapabilityState::Unavailable);
        }
        auto frame = RequireValue(fixture.frontend->BeginFrame({1, {8, 8}}));
        RequireValue(fixture.play->ExecuteRenderFrame(frame, {}));
        RequireValue(frame.Present());
        RequireValue(fixture.play->FinishGui(true));
        RequireValue(fixture.play->ProgressRenderTail());
        CHECK(fixture.script.frames.ends == 0);
        if (revokeOnStatusRead) {
            permission->permitted = false;
            CHECK(preview->ReadPassthroughPreviewState() == PreviewState::Denied);
            CHECK_FALSE(native.running);
            permission->permitted = true;
            CHECK(fixture.play->ReadPassthroughState() == XR::XRCapabilityState::Denied);
            CHECK(preview->ReadPassthroughPreviewState() == PreviewState::Denied);
        }
        if (revokeInFlight) {
            permission->permitted = false;
            RequireValue(fixture.play->PollEvents());
            CHECK_FALSE(native.running);
            CHECK(fixture.play->ReadPassthroughState() == XR::XRCapabilityState::Denied);
        }
        if (revokeOperatorInFlight) {
            preview->RevokePassthrough();
            CHECK(preview->ReadPassthroughPreviewState() == PreviewState::Unavailable);
        }
        if (revokeBeforeSubmit)
            permission->permitted = false;
        const auto readsBeforeSubmit = permission->reads;
        if (revokeAtLastCheck)
            permission->denyAtRead = readsBeforeSubmit + 2;
        if (revokeDuringSubmit)
            fixture.script.frames.onEnd = [permission] {
                permission->permitted = false;
            };
        fixture.vulkan->native.commandState.state.Complete();
        RequireValue(fixture.play->ProgressRenderTail());
        CHECK(fixture.script.frames.ends == 1);
        if (revokeDuringSubmit) {
            fixture.script.frames.onEnd = {};
            permission->permitted = true;
        }
        if (revokeBeforeSubmit || revokeAtLastCheck || revokeDuringSubmit) {
            CHECK_FALSE(native.running);
            CHECK(fixture.play->ReadPassthroughState() == XR::XRCapabilityState::Denied);
        }
        const bool composed = active && !revokeInFlight && !revokeOnStatusRead && !revokeDuringBind && !revokeOperatorInFlight &&
                              !revokeBeforeSubmit && !revokeAtLastCheck;
        if (composed || revokeBeforeSubmit || revokeAtLastCheck)
            CHECK(permission->reads == readsBeforeSubmit + (composed ? 3U : (revokeBeforeSubmit ? 1U : 2U)));
        const auto expectedLayers = revokeAtLastCheck ? 0U : (composed ? 2U : 1U);
        CHECK(fixture.script.frames.layers == expectedLayers);
        CHECK(fixture.script.frames.projectionFlags ==
              (composed ? std::uint64_t{XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT} : 0U));
        CHECK((fixture.script.frames.passthroughLayer != XR_NULL_HANDLE) == composed);
        RequireValue(fixture.play->SetPlayState(Editor::EditorPlayState::Paused));
        RequireValue(fixture.play->PollEvents());
        CHECK_FALSE(native.running);
        CHECK_FALSE(native.liveFeature);
        CHECK(native.layersDestroyed == (active ? 1U : 0U));
        CHECK(fixture.play->ReadPassthroughState() == XR::XRCapabilityState::Unavailable);
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    namespace {
        class AnchorTestEntropy final : public Security::SecureRandomSource {
        public:
            Result<void> Fill(std::span<std::byte> bytes) override {
                std::ranges::fill(bytes, std::byte{7});
                return Result<void>::Success();
            }
        };

        struct ApplicationAnchorScript final {
            static inline std::optional<XrSpatialAnchorPersistenceNameMSFT> stored;
            static inline bool failRemoval{};

            static XRAPI_ATTR XrResult XRAPI_CALL Create(XrSession, const XrSpatialAnchorCreateInfoMSFT *info, XrSpatialAnchorMSFT *out) {
                CHECK(info->space != XR_NULL_HANDLE);
                CHECK(info->pose.position.x == 0.0F);
                *out = OpenXR::NativeHandle<XrSpatialAnchorMSFT>(901);
                return OpenXR::Script::Record("app-anchor-create");
            }

            static XRAPI_ATTR XrResult XRAPI_CALL CreateSpace(XrSession, const XrSpatialAnchorSpaceCreateInfoMSFT *info, XrSpace *out) {
                *out = OpenXR::NativeHandle<XrSpace>(info->anchor == OpenXR::NativeHandle<XrSpatialAnchorMSFT>(901) ? 902 : 905);
                return OpenXR::Script::Record("app-anchor-space");
            }

            static XRAPI_ATTR XrResult XRAPI_CALL Destroy(XrSpatialAnchorMSFT) {
                return OpenXR::Script::Record("app-anchor-destroy");
            }

            static XRAPI_ATTR XrResult XRAPI_CALL DestroySpace(XrSpace space) {
                if (space == OpenXR::NativeHandle<XrSpace>(902) || space == OpenXR::NativeHandle<XrSpace>(905))
                    return OpenXR::Script::Record("app-anchor-space-destroy");
                return OpenXRAction::ActionScript::DestroySpace(space);
            }

            static XRAPI_ATTR XrResult XRAPI_CALL Locate(XrSpace space, XrSpace base, XrTime time, XrSpaceLocation *location) {
                if (space != OpenXR::NativeHandle<XrSpace>(902) && space != OpenXR::NativeHandle<XrSpace>(905))
                    return OpenXRAction::ActionScript::LocateSpace(space, base, time, location);
                location->locationFlags = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT |
                                          XR_SPACE_LOCATION_POSITION_TRACKED_BIT | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
                location->pose = {{0, 0, 0, 1}, {0, 0, 0}};
                return OpenXR::Script::Record("app-anchor-locate");
            }

            static XRAPI_ATTR XrResult XRAPI_CALL OpenStore(XrSession, XrSpatialAnchorStoreConnectionMSFT *out) {
                *out = OpenXR::NativeHandle<XrSpatialAnchorStoreConnectionMSFT>(903);
                return OpenXR::Script::Record("app-anchor-store-open");
            }

            static XRAPI_ATTR XrResult XRAPI_CALL CloseStore(XrSpatialAnchorStoreConnectionMSFT) {
                return OpenXR::Script::Record("app-anchor-store-close");
            }

            static XRAPI_ATTR XrResult XRAPI_CALL Persist(XrSpatialAnchorStoreConnectionMSFT,
                                                          const XrSpatialAnchorPersistenceInfoMSFT *info) {
                CHECK(std::string_view{info->spatialAnchorPersistenceName.name}.starts_with("horo-a1-"));
                CHECK(info->spatialAnchor != XR_NULL_HANDLE);
                stored = info->spatialAnchorPersistenceName;
                return OpenXR::Script::Record("app-anchor-store-persist");
            }

            static XRAPI_ATTR XrResult XRAPI_CALL Enumerate(XrSpatialAnchorStoreConnectionMSFT, uint32_t capacity, uint32_t *count,
                                                            XrSpatialAnchorPersistenceNameMSFT *entries) {
                *count = stored ? 1 : 0;
                if (stored && capacity != 0)
                    entries[0] = *stored;
                return XR_SUCCESS;
            }

            static XRAPI_ATTR XrResult XRAPI_CALL Restore(XrSession, const XrSpatialAnchorFromPersistedAnchorCreateInfoMSFT *info,
                                                          XrSpatialAnchorMSFT *out) {
                REQUIRE(stored);
                CHECK(std::string_view{info->spatialAnchorPersistenceName.name} == std::string_view{stored->name});
                *out = OpenXR::NativeHandle<XrSpatialAnchorMSFT>(904);
                return OpenXR::Script::Record("app-anchor-store-restore");
            }

            static XRAPI_ATTR XrResult XRAPI_CALL Remove(XrSpatialAnchorStoreConnectionMSFT,
                                                         const XrSpatialAnchorPersistenceNameMSFT *name) {
                REQUIRE(stored);
                CHECK(std::string_view{stored->name} == name->name);
                OpenXR::Script::Record("app-anchor-store-remove");
                if (failRemoval)
                    return XR_ERROR_RUNTIME_FAILURE;
                stored.reset();
                return XR_SUCCESS;
            }

            static XRAPI_ATTR XrResult XRAPI_CALL Resolve(XrInstance, const char *name, PFN_xrVoidFunction *out) {
                const std::array
                    entries{std::pair{"xrCreateSpatialAnchorMSFT", std::bit_cast<PFN_xrVoidFunction>(&Create)},
                            std::pair{"xrCreateSpatialAnchorSpaceMSFT", std::bit_cast<PFN_xrVoidFunction>(&CreateSpace)},
                            std::pair{"xrDestroySpatialAnchorMSFT", std::bit_cast<PFN_xrVoidFunction>(&Destroy)},
                            std::pair{"xrDestroySpace", std::bit_cast<PFN_xrVoidFunction>(&DestroySpace)},
                            std::pair{"xrLocateSpace", std::bit_cast<PFN_xrVoidFunction>(&Locate)},
                            std::pair{"xrCreateSpatialAnchorStoreConnectionMSFT", std::bit_cast<PFN_xrVoidFunction>(&OpenStore)},
                            std::pair{"xrDestroySpatialAnchorStoreConnectionMSFT", std::bit_cast<PFN_xrVoidFunction>(&CloseStore)},
                            std::pair{"xrPersistSpatialAnchorMSFT", std::bit_cast<PFN_xrVoidFunction>(&Persist)},
                            std::pair{"xrEnumeratePersistedSpatialAnchorNamesMSFT", std::bit_cast<PFN_xrVoidFunction>(&Enumerate)},
                            std::pair{"xrCreateSpatialAnchorFromPersistedNameMSFT", std::bit_cast<PFN_xrVoidFunction>(&Restore)},
                            std::pair{"xrUnpersistSpatialAnchorMSFT", std::bit_cast<PFN_xrVoidFunction>(&Remove)}};
                const auto match = std::ranges::find_if(entries, [name](const auto &entry) {
                    return std::string_view{entry.first} == name;
                });
                if (match == entries.end())
                    return XR_ERROR_FUNCTION_UNSUPPORTED;
                *out = match->second;
                return XR_SUCCESS;
            }
        };
    }  // namespace

    TEST_CASE("Signed XR Play anchors the World origin only during one operator grant", "[xr][application][play][anchors]") {
        using enum XR::XRProjectFeaturePolicy;
        using enum Editor::EditorXrSpatialAnchorState;
        const bool policy = GENERATE(false, true);
        ApplicationFixture fixture{true,         6,           Unrequested, Unrequested, Unrequested, false,
                                   std::nullopt, Unrequested, false,       {},          nullptr,     policy};
        constexpr std::array<std::string_view, 1> extensions{XR_MSFT_SPATIAL_ANCHOR_EXTENSION_NAME};
        fixture.script.native.extraExtensions = extensions;
        ++fixture.script.native.extensionCount;
        fixture.script.census.extraProc = &ApplicationAnchorScript::Resolve;
        fixture.CreatePlay();
        auto &preview = *fixture.play->SpatialAnchorPreview();
        CHECK(preview.ReadSpatialAnchorState() == (policy ? Ready : Unavailable));
        const bool requested = GENERATE(false, true);
        if (requested)
            CHECK(preview.ArmSpatialAnchor().HasValue() == policy);
        CHECK(std::ranges::count(fixture.script.native.calls, "app-anchor-create") == 0);
        auto scene = ActivatePlay(fixture, std::nullopt);
        auto cutoff = std::make_unique<AppInputSample>(*fixture.play);
        auto *observed = cutoff.get();
        RequireValue(fixture.scheduler->AddParticipant(std::move(cutoff)));
        RequireValue(fixture.scheduler->Startup());
        const auto sample = [&](const std::int64_t now) {
            fixture.script.clock.sample = now;
            RequireValue(fixture.scheduler->RunFrame());
            REQUIRE(observed->result);
            RequireValue(*observed->result);
        };
        sample(100'000'000);
        CHECK(preview.ReadSpatialAnchorState() == (policy && requested ? Locating : Unavailable));
        sample(220'000'000);
        CHECK(preview.ReadSpatialAnchorState() == (policy && requested ? Localized : Unavailable));
        CHECK(std::ranges::count(fixture.script.native.calls, "app-anchor-create") == (policy && requested ? 1 : 0));
        if (policy && requested) {
            SECTION("operator revocation closes the one-session grant") {
                preview.RevokeSpatialAnchor();
            }
            SECTION("focus interruption closes the grant even when focus returns in the same poll") {
                fixture.script.events.Push(XR_SESSION_STATE_VISIBLE);
                fixture.script.events.Push(XR_SESSION_STATE_FOCUSED);
                RequireValue(fixture.play->PollEvents());
            }
        }
        CHECK(preview.ReadSpatialAnchorState() == Unavailable);
        RequireValue(fixture.play->ProgressRenderTail());
        CHECK(std::ranges::count(fixture.script.native.calls, "app-anchor-destroy") == (policy && requested ? 1 : 0));
        sample(340'000'000);
        CHECK(preview.ReadSpatialAnchorState() == Unavailable);
        fixture.scheduler->Shutdown();
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("Signed XR Play binds durable Save only after independent store consent", "[xr][application][play][anchors][save]") {
        using enum XR::XRProjectFeaturePolicy;
        const auto mode = GENERATE(0, 1, 2, 3);
        const bool policy = mode != 0;
        const bool storageRequested = mode >= 2;
        const bool previewRequested = mode != 2;
        ApplicationFixture fixture{true,        6,     Unrequested, Unrequested, Unrequested, false, std::nullopt,
                                   Unrequested, false, {},          nullptr,     true,        policy};
        constexpr std::array<std::string_view, 2> extensions{XR_MSFT_SPATIAL_ANCHOR_EXTENSION_NAME,
                                                             XR_MSFT_SPATIAL_ANCHOR_PERSISTENCE_EXTENSION_NAME};
        fixture.script.native.extraExtensions = extensions;
        fixture.script.native.extensionCount += static_cast<std::uint32_t>(extensions.size());
        fixture.script.census.extraProc = &ApplicationAnchorScript::Resolve;
        ApplicationAnchorScript::stored.reset();
        fixture.CreatePlay();
        auto &preview = *fixture.play->SpatialAnchorPreview();
        auto &storage = *fixture.play->AnchorStorageConsent();
        using enum Editor::EditorXrAnchorStorageState;
        CHECK(storage.ReadAnchorStorageState() == (policy ? Ready : Unavailable));
        if (storageRequested) {
            RequireValue(storage.ArmAnchorStorage());
            CHECK(storage.ReadAnchorStorageState() == Armed);
        }
        if (previewRequested)
            RequireValue(preview.ArmSpatialAnchor());
        auto scene = ActivatePlay(fixture, std::nullopt);
        auto cutoff = std::make_unique<AppInputSample>(*fixture.play);
        auto *observed = cutoff.get();
        RequireValue(fixture.scheduler->AddParticipant(std::move(cutoff)));
        RequireValue(fixture.scheduler->Startup());
        fixture.script.clock.sample = 100'000'000;
        RequireValue(fixture.scheduler->RunFrame());
        REQUIRE(observed->result);
        RequireValue(*observed->result);

        using namespace Runtime;
        const auto world = RequireValue(SaveWorldId::FromBytes({4}));
        auto firstSave =
            RequireValue(CreateSaveOperation({.operation = 10, .kind = SaveOperationKind::Save, .maximumCompletionCallbacks = 2}));
        ApplicationAnchorScript::failRemoval = false;
        AnchorTestEntropy entropy;
        CHECK(storage.ReadAnchorStorageState() == (storageRequested ? Granted : Unavailable));
        CHECK(std::ranges::count(fixture.script.native.calls, "app-anchor-store-open") == 0);
        CHECK_FALSE(RequireValue(fixture.session->PrepareSpatialAnchorCapture(world, entropy, firstSave.Handle())));
        fixture.script.clock.sample = 220'000'000;
        RequireValue(fixture.scheduler->RunFrame());
        REQUIRE(observed->result);
        RequireValue(*observed->result);
        auto captured = RequireValue(fixture.session->PrepareSpatialAnchorCapture(world, entropy, firstSave.Handle()));
        CHECK(static_cast<bool>(captured) == storageRequested);
        CHECK(std::ranges::count(fixture.script.native.calls, "app-anchor-store-open") == (storageRequested ? 1 : 0));
        if (storageRequested) {
            if (mode == 3) {
                CHECK(firstSave.Handle().RequestCancellation() == SaveCancellationRequestResult::Requested);
                CHECK(firstSave.ObserveCancellation() == SaveCancellationObservation::Cancelled);
                ApplicationAnchorScript::failRemoval = true;
                RequireValue(fixture.play->ProgressRenderTail());
                CHECK(std::ranges::count(fixture.script.native.calls, "app-anchor-store-remove") == 0);
                CHECK(fixture.session->SettleSpatialAnchorCapture(*firstSave.Handle().Snapshot()).HasError());
                CHECK(ApplicationAnchorScript::stored.has_value());
                ApplicationAnchorScript::failRemoval = false;
                RequireValue(fixture.session->SettleSpatialAnchorCapture(*firstSave.Handle().Snapshot()));
                CHECK_FALSE(ApplicationAnchorScript::stored);
                CHECK(std::ranges::count(fixture.script.native.calls, "app-anchor-store-remove") == 2);
                firstSave =
                    RequireValue(CreateSaveOperation({.operation = 11, .kind = SaveOperationKind::Save, .maximumCompletionCallbacks = 2}));
                captured = RequireValue(fixture.session->PrepareSpatialAnchorCapture(world, entropy, firstSave.Handle()));
                REQUIRE(captured);
            }
            CHECK(RequireValue(fixture.session->PrepareSpatialAnchorCapture(world, entropy, firstSave.Handle())) == captured);
            CHECK(std::ranges::count(fixture.script.native.calls, "app-anchor-store-persist") == (mode == 3 ? 2 : 1));
            CHECK(firstSave.PublishProgress(SaveOperationStage::WritingTemporary, {1, 1}) == SaveOperationTransitionResult::Applied);
            CHECK(firstSave.BeginCommit() == SaveCommitGateResult::Entered);
            CHECK(firstSave.PublishProgress(SaveOperationStage::CommitStarted, {1, 1}) == SaveOperationTransitionResult::Applied);
            CHECK(firstSave.Complete(SaveOperationCommitOutcome::Committed) == SaveOperationTransitionResult::Applied);
            RequireValue(fixture.session->SettleSpatialAnchorCapture(*firstSave.Handle().Snapshot()));
            auto cancelledLater =
                RequireValue(CreateSaveOperation({.operation = 12, .kind = SaveOperationKind::Save, .maximumCompletionCallbacks = 2}));
            CHECK(RequireValue(fixture.session->PrepareSpatialAnchorCapture(world, entropy, cancelledLater.Handle())) == captured);
            CHECK(cancelledLater.Handle().RequestCancellation() == SaveCancellationRequestResult::Requested);
            CHECK(cancelledLater.ObserveCancellation() == SaveCancellationObservation::Cancelled);
            RequireValue(fixture.session->SettleSpatialAnchorCapture(*cancelledLater.Handle().Snapshot()));
            CHECK(ApplicationAnchorScript::stored.has_value());
            CHECK(std::ranges::count(fixture.script.native.calls, "app-anchor-store-remove") == (mode == 3 ? 2 : 0));
            CanonicalStateParticipantRegistry registry;
            const auto descriptor = fixture.session->SpatialAnchorSaveDescriptor();
            RequireValue(registry.Register(descriptor, captured));
            auto participants = RequireValue(registry.Snapshot());
            const auto identity = RequireValue(CapturedStateId::FromBytes({9}));
            auto capture = RequireValue(RuntimeSaveCaptureBuilder::Create({identity, {1}, 2, 3, participants.Generation()}, participants));
            RequireValue(capture.CaptureParticipants());
            const auto snapshot = RequireValue(capture.Seal());
            REQUIRE(snapshot.Records().size() == 1);
            CHECK(snapshot.Records().front().ByteLength() == 72);

            auto staged = RequireValue(fixture.session->StageSpatialAnchorRestore(world, snapshot.Records().front().Segment(0)));
            std::vector<std::unique_ptr<IStagedRestoreParticipant>> receipts;
            receipts.push_back(std::move(staged.participant));
            auto operation =
                RequireValue(CreateSaveOperation({.operation = 1, .kind = SaveOperationKind::Load, .maximumCompletionCallbacks = 2}));
            const StagedRestoreContext context{1, participants.Generation(), 2, 3, 1};
            auto transaction =
                RequireValue(StagedRestoreTransaction::Create(context, std::move(operation), participants, std::move(receipts)));
            RequireValue(transaction.Prepare());
            fixture.session->RelocalizeRestoredAnchor();
            CHECK(std::ranges::count(fixture.script.native.calls, "app-anchor-store-restore") == 0);

            class Publication final : public IStagedRestoreAggregatePublication {
            public:
                explicit Publication(IStagedRestoreFinalPublicationCheck &check) noexcept : check_(check) {}

                Result<void> ValidateAndArm() override {
                    return check_.ValidateAndArm();
                }

                void PublishPrepared() noexcept override {}

            private:
                IStagedRestoreFinalPublicationCheck &check_;
            } publication{*staged.check};

            RequireValue(transaction.Activate({participants.Generation(), 2, 3}, publication));
            fixture.session->RelocalizeRestoredAnchor();
            CHECK(std::ranges::count(fixture.script.native.calls, "app-anchor-store-restore") == 1);

            storage.RevokeAnchorStorage();
            CHECK_FALSE(RequireValue(fixture.session->PrepareSpatialAnchorCapture(world, entropy, firstSave.Handle())));
            CHECK(storage.ReadAnchorStorageState() == Unavailable);
        }
        RequireValue(fixture.play->ProgressRenderTail());
        CHECK(std::ranges::count(fixture.script.native.calls, "app-anchor-store-close") == (storageRequested ? 1 : 0));
        if (previewRequested) {
            CHECK(preview.ReadSpatialAnchorState() == Editor::EditorXrSpatialAnchorState::Localized);
            preview.RevokeSpatialAnchor();
            RequireValue(fixture.play->ProgressRenderTail());
        }
        fixture.scheduler->Shutdown();
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("Signed XR Setup spatial plane policy and operator consent are independent", "[xr][application][play][planes]") {
        using enum XR::XRProjectFeaturePolicy;
        using enum Editor::EditorXrPlaneCaptureState;
        const bool policy = GENERATE(false, true);
        OpenXR::SpatialCaptureScript native;
        ApplicationFixture fixture{true, 6, Unrequested, Unrequested, Unrequested, false, std::nullopt, Unrequested, policy};
        constexpr std::array<std::string_view, 3> extensions{XR_EXT_FUTURE_EXTENSION_NAME, XR_EXT_SPATIAL_ENTITY_EXTENSION_NAME,
                                                             XR_EXT_SPATIAL_PLANE_TRACKING_EXTENSION_NAME};
        fixture.script.native.extraExtensions = extensions;
        fixture.script.native.extensionCount += static_cast<std::uint32_t>(extensions.size());
        fixture.script.census.extraProc = &OpenXR::SpatialCaptureScript::GetProc;
        fixture.CreatePlay();
        auto &preview = *fixture.play->PlaneCapturePreview();
        CHECK(preview.ReadPlaneCaptureState() == (policy ? Ready : Unavailable));
        CHECK(fixture.play->ReadPlaneObservations().HasError());
        CHECK((std::ranges::find(fixture.script.native.enabledExtensions, XR_EXT_SPATIAL_PLANE_TRACKING_EXTENSION_NAME) !=
               fixture.script.native.enabledExtensions.end()) == policy);
        CHECK(native.contextStarts == 0);
        if (policy) {
            RequireValue(preview.ArmPlaneCapture());
            CHECK(preview.ReadPlaneCaptureState() == Armed);
            CHECK(fixture.play->ReadPlaneObservations().HasError());
            preview.RevokePlaneCapture();
            CHECK(preview.ReadPlaneCaptureState() == Ready);
        } else {
            CHECK(preview.ArmPlaneCapture().HasError());
        }
        CHECK(native.contextStarts == 0);
        CHECK_FALSE(native.hasContext);
        REQUIRE(RequireValue(fixture.ClosePlay()));
        CHECK(fixture.script.native.liveSessions == 0);
    }

    TEST_CASE("Signed XR Play captures bounded room planes only under its one-session grant", "[xr][application][play][planes]") {
        using enum XR::XRProjectFeaturePolicy;
        using enum Editor::EditorXrPlaneCaptureState;
        OpenXR::SpatialCaptureScript native;
        OpenXR::PlaneSnapshotFixture geometry;
        ApplicationFixture fixture{true, 6, Unrequested, Unrequested, Unrequested, false, PointerBindingDocument(), Unrequested, true};
        fixture.script.actions.tracking.enabled = true;
        constexpr std::array<std::string_view, 3> extensions{XR_EXT_FUTURE_EXTENSION_NAME, XR_EXT_SPATIAL_ENTITY_EXTENSION_NAME,
                                                             XR_EXT_SPATIAL_PLANE_TRACKING_EXTENSION_NAME};
        fixture.script.native.extraExtensions = extensions;
        fixture.script.native.extensionCount += static_cast<std::uint32_t>(extensions.size());
        fixture.script.census.extraProc = &PlaneScanRevocation::Resolve;
        fixture.CreatePlay();
        auto &preview = *fixture.play->PlaneCapturePreview();
        REQUIRE(preview.ReadPlaneCaptureState() == Ready);
        const bool grant = GENERATE(false, true);
        if (grant)
            RequireValue(preview.ArmPlaneCapture());
        constexpr Input::PlayerId player = 7;
        auto scene = ActivatePlay(fixture, player);
        auto cutoff = std::make_unique<AppInputSample>(*fixture.play);
        auto *observed = cutoff.get();
        RequireValue(fixture.scheduler->AddParticipant(std::move(cutoff)));
        RequireValue(fixture.scheduler->Startup());
        const auto sample = [&](const std::int64_t now) {
            fixture.script.clock.sample = now;
            RequireValue(fixture.scheduler->RunFrame());
            REQUIRE(observed->result.has_value());
            RequireValue(*observed->result);
            return fixture.play->ReadPlaneObservations();
        };
        CHECK(sample(100'000'000).HasError());
        native.ready = true;
        CHECK(sample(110'000'000).HasError());
        CHECK(native.contextStarts == (grant ? 1U : 0U));
        CHECK(native.hasContext == grant);
        CHECK(sample(360'000'000).HasError());
        const auto batch = sample(370'000'000);
        REQUIRE(batch.HasValue() == grant);
        if (grant) {
            REQUIRE(batch.Value().Planes().size() == 2);
            CHECK(batch.Value().Scope().space.kind == XR::XRSpaceKind::World);
            CHECK(batch.Value().Planes()[0].classification == XR::XRPlaneClassification::Platform);
            const auto &plane = batch.Value().Planes().front();
            const auto normal = plane.orientation.Rotate({0.0F, 1.0F, 0.0F});
            const XR::XRSpatialHitRequest ray{batch.Value().Scope(),
                                              {plane.centerMeters + normal, -normal, 0.0F, 2.0F},
                                              batch.Value().SampledAt(),
                                              Duration::FromMilliseconds(500),
                                              2};
            const auto hits = RequireValue(fixture.play->QueryPlaneHits(ray));
            REQUIRE(hits.Hits().size() == 1);
            CHECK(hits.Source() == batch.Value().Scope());
            CHECK(hits.SampledAt() == batch.Value().SampledAt());
            CHECK(hits.Hits().front().plane == plane.id);
            CHECK(hits.Hits().front().intersection.distance > 0.99F);
            CHECK(hits.Hits().front().intersection.distance < 1.01F);
            CHECK(hits.Hits().front().confidence == plane.confidence);
            auto pinned = ray;
            pinned.expectedSampledAt = hits.SampledAt();
            pinned.maximumAge = Duration::FromMilliseconds(25);
            REQUIRE(fixture.play->QueryPlaneHits(pinned).HasValue());
            fixture.script.clock.sample = 396'000'000;
            const auto betweenCutoffs = fixture.play->QueryPlaneHits(pinned);
            REQUIRE(betweenCutoffs.HasError());
            CHECK(betweenCutoffs.ErrorValue().code.Value() == XR::XRErrors::TrackingSnapshotStale.code.Value());
            REQUIRE(sample(420'000'000).HasValue());
            const auto expired = fixture.play->QueryPlaneHits(pinned);
            REQUIRE(expired.HasError());
            CHECK(expired.ErrorValue().code.Value() == XR::XRErrors::TrackingSnapshotStale.code.Value());
            CHECK(preview.ReadPlaneCaptureState() == Tracking);
            CHECK(native.scans == 1);
            bool pendingScan = true;
            bool contextRetired = false;
            SECTION("pointer assignment changes during a live plane query") {
                REQUIRE(sample(620'000'000).HasValue());
                const auto pointer = fixture.play->ReadWorldUiPointer(player);
                REQUIRE(pointer);
                REQUIRE(pointer->sample.selectDown);
                REQUIRE(fixture.play->QueryPointedPlanes(*pointer, 2).HasValue());
                fixture.script.clock.onConvert = [&] {
                    fixture.router.AssignKeyboardMouse(player + 1);
                };
                const auto stale = fixture.play->QueryPointedPlanes(*pointer, 2);
                fixture.script.clock.onConvert = {};
                REQUIRE(stale.HasError());
                CHECK(stale.ErrorValue().code.Value() == XR::XRErrors::IdentityStale.code.Value());
                CHECK(fixture.play->ReadPlaneObservations().HasValue());
                preview.RevokePlaneCapture();
            }
            SECTION("operator revokes after the next scan is queued") {
                CHECK(sample(620'000'000).HasValue());
                preview.RevokePlaneCapture();
            }
            SECTION("room geometry expires while the Input cutoff is stalled") {
                REQUIRE(sample(620'000'000).HasValue());
                fixture.script.clock.sample = 1'870'000'000;
                REQUIRE(fixture.play->ReadPlaneObservations().HasValue());
                CHECK(preview.ReadPlaneCaptureState() == Tracking);
                ++fixture.script.clock.sample;
                const auto stale = fixture.play->ReadPlaneObservations();
                REQUIRE(stale.HasError());
                CHECK(stale.ErrorValue().code.Value() == XR::XRErrors::TrackingSnapshotStale.code.Value());
                CHECK(preview.ReadPlaneCaptureState() == WaitingForSample);
                preview.RevokePlaneCapture();
            }
            SECTION("operator revokes during the native scan call") {
                PlaneScanRevocation revocation{preview};
                CHECK(sample(620'000'000).HasError());
                CHECK(revocation.observed);
                CHECK(preview.ReadPlaneCaptureState() == Unavailable);
            }
            SECTION("operator revokes as a native snapshot completes") {
                CHECK(sample(620'000'000).HasValue());
                const auto queries = geometry.calls;
                native.onCompleteScan = [&] {
                    preview.RevokePlaneCapture();
                };
                CHECK(sample(630'000'000).HasError());
                CHECK(geometry.calls == queries);
                CHECK_FALSE(native.hasSnapshot);
                pendingScan = false;
            }
            SECTION("a fresh batch invalidates a placement request pinned to the previous sample") {
                REQUIRE(sample(620'000'000).HasValue());
                const auto replacement = sample(630'000'000);
                REQUIRE(replacement.HasValue());
                REQUIRE(replacement.Value().Scope() == hits.Source());
                REQUIRE(replacement.Value().SampledAt() != hits.SampledAt());
                const auto stale = fixture.play->QueryPlaneHits(pinned);
                REQUIRE(stale.HasError());
                CHECK(stale.ErrorValue().code.Value() == XR::XRErrors::TrackingSnapshotStale.code.Value());
                pinned.now = replacement.Value().SampledAt();
                pinned.expectedSampledAt = replacement.Value().SampledAt();
                REQUIRE(fixture.play->QueryPlaneHits(pinned).HasValue());
                preview.RevokePlaneCapture();
                pendingScan = false;
            }
            SECTION("focus interruption retires plane observations even when the same event batch restores focus") {
                REQUIRE(sample(620'000'000).HasValue());
                const auto queries = geometry.calls;
                fixture.script.events.Push(XR_SESSION_STATE_VISIBLE);
                fixture.script.events.Push(XR_SESSION_STATE_FOCUSED);
                RequireValue(fixture.play->PollEvents());
                CHECK(preview.ReadPlaneCaptureState() == Unavailable);
                CHECK_FALSE(native.hasContext);
                CHECK(sample(630'000'000).HasError());
                CHECK(sample(640'000'000).HasError());
                CHECK(geometry.calls == queries);
                contextRetired = true;
            }
            CHECK(native.scans == 2);
            CHECK(fixture.play->QueryPlaneHits(ray).HasError());
            CHECK(fixture.play->ReadPlaneObservations().HasError());
            if (!contextRetired) {
                native.failDestroy = true;
                CHECK(fixture.play->PollEvents().HasError());
                CHECK(native.hasContext);
                CHECK(fixture.play->ReadPlaneObservations().HasError());
                native.failDestroy = false;
                RequireValue(fixture.play->PollEvents());
            }
            CHECK(native.cancels == (pendingScan ? 1U : 0U));
            CHECK_FALSE(native.hasContext);
            CHECK(preview.ArmPlaneCapture().HasError());
        } else {
            CHECK(native.scans == 0);
            CHECK(geometry.calls == 0);
            CHECK(fixture.play->QueryPlaneHits({}).HasError());
        }
        fixture.scheduler->Shutdown();
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
        CHECK(fixture.play->ReadPlaneObservations().HasError());
    }

    TEST_CASE("Signed XR Play admits only current consenting eye pointing", "[xr][application][play][gaze]") {
        using enum XR::XRProjectFeaturePolicy;
        using enum Editor::EditorXrEyeGazeState;
        ApplicationFixture fixture{true, 6, Unrequested, Unrequested, Unrequested, false, std::nullopt, OptionalDisable};
        fixture.CreatePlay();
        auto &preview = *fixture.play->EyeGazePreview();
        REQUIRE(preview.ReadEyeGazeState() == Ready);
        CHECK(fixture.script.actions.gaze.action == XR_NULL_HANDLE);

        const bool grant = GENERATE(false, true);
        if (grant) {
            RequireValue(preview.ArmEyeGaze());
            CHECK(preview.ReadEyeGazeState() == Armed);
            preview.RevokeEyeGaze();
            CHECK(preview.ReadEyeGazeState() == Ready);
            RequireValue(preview.ArmEyeGaze());
        }
        auto scene = ActivatePlay(fixture, std::nullopt);
        REQUIRE((fixture.script.actions.gaze.action != XR_NULL_HANDLE) == grant);
        auto cutoff = std::make_unique<AppInputSample>(*fixture.play);
        auto *observed = cutoff.get();
        RequireValue(fixture.scheduler->AddParticipant(std::move(cutoff)));
        RequireValue(fixture.scheduler->Startup());
        const auto sample = [&] {
            RequireValue(fixture.scheduler->RunFrame());
            REQUIRE(observed->result.has_value());
            RequireValue(*observed->result);
            return fixture.play->ReadEyeGaze();
        };
        fixture.script.clock.sample = 100'000'000;
        auto &source = fixture.script.actions.gaze;
        source.sampleTime = fixture.script.clock.sample - 1;
        const auto current = sample();
        CHECK(current.has_value() == grant);
        if (grant) {
            REQUIRE(current);
            CHECK(current->Time().runtimeSample.Nanoseconds() == source.sampleTime);
            CHECK(preview.ReadEyeGazeState() == Tracking);
            source.sampleTime = 1;
            CHECK_FALSE(sample().has_value());
            CHECK(preview.ReadEyeGazeState() == WaitingForSample);
            source.sampleTime = fixture.script.clock.sample;
            REQUIRE(sample());
            if (source.locationReads == 0)
                FAIL("Consented gaze did not reach the native owner.");
            const auto reads = source.locationReads;
            SECTION("a retained sample expires between Input cutoffs without polling the eye tracker") {
                const auto revision = fixture.play->ReadInspection().trackingRevision;
                fixture.script.clock.sample = source.sampleTime + 50'000'000;
                CHECK(fixture.play->ReadEyeGaze().has_value());
                ++fixture.script.clock.sample;
                CHECK_FALSE(fixture.play->ReadEyeGaze());
                CHECK(preview.ReadEyeGazeState() == WaitingForSample);
                CHECK(fixture.play->ReadInspection().trackingRevision == revision);
                CHECK(source.locationReads == reads);
                source.sampleTime = fixture.script.clock.sample;
                REQUIRE(sample());
                fixture.script.clock.result = XR_ERROR_RUNTIME_FAILURE;
                CHECK_FALSE(fixture.play->ReadEyeGaze());
                fixture.script.clock.result = XR_SUCCESS;
                fixture.script.clock.sample = source.sampleTime - 1;
                CHECK_FALSE(fixture.play->ReadEyeGaze());
            }
            SECTION("focus interruption revokes even when the same event batch restores focus") {
                fixture.script.events.Push(XR_SESSION_STATE_VISIBLE);
                fixture.script.events.Push(XR_SESSION_STATE_FOCUSED);
                RequireValue(fixture.play->PollEvents());
                CHECK_FALSE(fixture.play->ReadEyeGaze());
                CHECK_FALSE(sample());
                CHECK_FALSE(sample());
                CHECK(source.locationReads == reads);
            }
            SECTION("platform denial withdraws the grant for the remainder of Play") {
                source.poseResult = XR_ERROR_PERMISSION_INSUFFICIENT;
                CHECK_FALSE(sample());
                CHECK(preview.ReadEyeGazeState() == Unavailable);
                source.poseResult = XR_SUCCESS;
                CHECK_FALSE(sample());
                CHECK(source.locationReads == reads);
            }
            SECTION("consent withdrawn during the native activity query prevents the location read") {
                source.onActivity = [&preview] {
                    preview.RevokeEyeGaze();
                };
                CHECK_FALSE(sample());
                CHECK(preview.ReadEyeGazeState() == Unavailable);
                CHECK(source.locationReads == reads);
                source.onActivity = {};
                CHECK_FALSE(sample());
                CHECK(source.locationReads == reads);
            }
            SECTION("consent withdrawn during location discards the returned pose") {
                source.onLocation = [&preview] {
                    preview.RevokeEyeGaze();
                };
                CHECK_FALSE(sample());
                CHECK(preview.ReadEyeGazeState() == Unavailable);
                CHECK(source.locationReads == reads + 1);
                source.onLocation = {};
                CHECK_FALSE(sample());
                CHECK(source.locationReads == reads + 1);
            }
        } else {
            CHECK(source.locationReads == 0);
        }
        fixture.scheduler->Shutdown();
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
        CHECK_FALSE(fixture.play->ReadEyeGaze());
    }

    TEST_CASE("OpenXR gaze rendering uses an explicit Play grant and restores the fixed profile",
              "[xr][application][play][gaze][foveation]") {
        using enum XR::XRProjectFeaturePolicy;
        ApplicationFixture fixture{true,  6,  Unrequested, Unrequested, Unrequested, false, std::nullopt, OptionalDisable,
                                   false, {}, nullptr,     false,       false,       true};
        fixture.CreatePlay();
        auto &preview = *fixture.play->EyeGazePreview();
        REQUIRE(preview.CanArmEyeGazeRendering());
        const auto renderingGrant = GENERATE(false, true);
        if (renderingGrant)
            REQUIRE(preview.ArmEyeGazeRendering());
        else
            RequireValue(preview.ArmEyeGaze());
        auto scene = ActivatePlay(fixture, std::nullopt);
        auto cutoff = std::make_unique<AppInputSample>(*fixture.play);
        RequireValue(fixture.scheduler->AddParticipant(std::move(cutoff)));
        RequireValue(fixture.scheduler->Startup());
        auto &script = fixture.script;
        auto &modes = script.swapchain.foveationModes;
        REQUIRE(modes == std::vector{XR_FOVEATION_MODE_FIXED_HTC});
        script.clock.sample = 1;
        script.actions.gaze.sampleTime = 1;
        RequireValue(fixture.scheduler->RunFrame());
        REQUIRE(fixture.play->ReadEyeGaze());
        const auto project = [&](std::uint64_t number) {
            REQUIRE(RequireValue(fixture.play->PrepareRenderFrame(number)));
            auto frame = RequireValue(fixture.frontend->BeginFrame({number, {8, 8}}));
            RequireValue(fixture.play->ExecuteRenderFrame(frame, {}));
            RequireValue(frame.Present());
            RequireValue(fixture.play->FinishGui(true));
            fixture.vulkan->native.commandState.state.Complete();
            RequireValue(fixture.play->ProgressRenderTail());
            REQUIRE(script.frames.layers == 1);
        };
        project(1);
        script.frames.prediction += 1'000'000;
        project(2);
        std::uint64_t nextFrame = 3;
        std::size_t expectedModes = renderingGrant ? 3 : 1;
        if (renderingGrant) {
            REQUIRE((modes == std::vector{XR_FOVEATION_MODE_FIXED_HTC, XR_FOVEATION_MODE_CUSTOM_HTC}));
            for (const auto &eye : script.swapchain.gazeConfigurations) {
                CHECK(eye.focalCenterOffset.x != 0.0F);
                CHECK(std::abs(eye.focalCenterOffset.x) <= 1.0F);
            }
            SECTION("the user withdraws consent while tracking remains active") {}
            SECTION("consent revoked during the image wait withdraws the frame before binding") {
                script.swapchain.afterCall = [&preview](const std::string_view operation) {
                    if (operation == "wait")
                        preview.RevokeEyeGaze();
                };
                script.frames.prediction += 1'000'000;
                const auto prepared = fixture.play->PrepareRenderFrame(nextFrame++);
                script.swapchain.afterCall = {};
                REQUIRE_FALSE(RequireValue(prepared));
                RequireValue(fixture.play->ProgressRenderTail());
                CHECK_FALSE(fixture.play->ReadEyeGaze());
                CHECK(script.frames.layers == 0);
                CHECK(script.frames.ends == 3);
                CHECK(script.swapchain.releases == 3);
                CHECK(modes.back() == XR_FOVEATION_MODE_FIXED_HTC);
                expectedModes = 4;
            }
            SECTION("late presentation tracking loss invalidates the custom profile without changing Input") {
                const auto revision = fixture.play->ReadInspection().trackingRevision;
                const auto tracked = script.presentation.flags;
                script.presentation.flags &= ~XR_VIEW_STATE_POSITION_TRACKED_BIT;
                script.frames.prediction += 1'000'000;
                REQUIRE_FALSE(RequireValue(fixture.play->PrepareRenderFrame(nextFrame++)));
                RequireValue(fixture.play->ProgressRenderTail());
                CHECK(script.frames.layers == 0);
                CHECK(script.frames.ends == 3);
                CHECK(script.swapchain.releases == 3);
                CHECK(modes.back() == XR_FOVEATION_MODE_FIXED_HTC);
                CHECK(fixture.play->ReadInspection().trackingRevision == revision);
                CHECK(fixture.play->ReadEyeGaze());

                script.presentation.flags = tracked;
                script.frames.prediction += 1'000'000;
                project(nextFrame++);
                CHECK(modes.back() == XR_FOVEATION_MODE_FIXED_HTC);
                script.frames.prediction += 1'000'000;
                project(nextFrame++);
                CHECK(modes.back() == XR_FOVEATION_MODE_CUSTOM_HTC);
                expectedModes = 6;
            }
        } else {
            CHECK(modes == std::vector{XR_FOVEATION_MODE_FIXED_HTC});
        }
        preview.RevokeEyeGaze();
        script.frames.prediction += 1'000'000;
        project(nextFrame);
        CHECK(modes.back() == XR_FOVEATION_MODE_FIXED_HTC);
        CHECK(modes.size() == expectedModes);
        CHECK(fixture.vulkan->native.commandState.state.waitCalls == 0);
        fixture.scheduler->Shutdown();
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("Signed Play withdraws custom foveation before submission and after image retirement",
              "[xr][application][play][gaze][foveation][revocation]") {
        using enum XR::XRProjectFeaturePolicy;
        ApplicationFixture fixture{true,  6,  Unrequested, Unrequested, Unrequested, false, std::nullopt, OptionalDisable,
                                   false, {}, nullptr,     false,       false,       true};
        fixture.CreatePlay();
        auto &preview = *fixture.play->EyeGazePreview();
        REQUIRE(preview.ArmEyeGazeRendering());
        auto scene = ActivatePlay(fixture, std::nullopt);
        RequireValue(fixture.scheduler->AddParticipant(std::make_unique<AppInputSample>(*fixture.play)));
        RequireValue(fixture.scheduler->Startup());
        auto &script = fixture.script;
        script.clock.sample = 1;
        script.actions.gaze.sampleTime = 1;
        RequireValue(fixture.scheduler->RunFrame());
        REQUIRE(fixture.play->ReadEyeGaze());

        REQUIRE(RequireValue(fixture.play->PrepareRenderFrame(1)));
        {
            auto frame = RequireValue(fixture.frontend->BeginFrame({1, {8, 8}}));
            RequireValue(fixture.play->ExecuteRenderFrame(frame, {}));
            RequireValue(fixture.play->FinishGui(true));
            RequireValue(frame.Present());
        }
        auto &graphics = fixture.vulkan->native.commandState.state;
        graphics.Complete();
        RequireValue(fixture.play->ProgressRenderTail());
        REQUIRE(script.frames.layers == 1);
        script.frames.prediction += 1'000'000;

        REQUIRE(RequireValue(fixture.play->PrepareRenderFrame(2)));
        auto frame = RequireValue(fixture.frontend->BeginFrame({2, {8, 8}}));
        RequireValue(fixture.play->ExecuteRenderFrame(frame, {}));
        auto &modes = script.swapchain.foveationModes;
        REQUIRE(modes.back() == XR_FOVEATION_MODE_CUSTOM_HTC);
        bool nativeAccepted{};
        SECTION("a revoked grant withdraws the mirror before GUI borrows it") {
            REQUIRE(fixture.play->MirrorView(2).IsValid());
            preview.RevokeEyeGaze();
            CHECK_FALSE(fixture.play->MirrorView(2).IsValid());
            CHECK_FALSE(RequireValue(fixture.play->RevalidateRenderPresentation(2)));
            frame.Cancel();
        }
        SECTION("a revoked grant after GUI sealing prevents projection submission") {
            RequireValue(fixture.play->FinishGui(true));
            REQUIRE(RequireValue(fixture.play->RevalidateRenderPresentation(2)));
            preview.RevokeEyeGaze();
            CHECK_FALSE(RequireValue(fixture.play->RevalidateRenderPresentation(2)));
            frame.Cancel();
        }
        SECTION("a new cutoff with the same native gaze timestamp retires the old profile") {
            RequireValue(fixture.play->FinishGui(true));
            const auto revision = fixture.play->ReadInspection().trackingRevision;
            ++script.clock.sample;
            RequireValue(fixture.scheduler->RunFrame());
            REQUIRE(fixture.play->ReadInspection().trackingRevision != revision);
            const auto next = fixture.play->ReadEyeGaze();
            REQUIRE(next);
            CHECK(next->Time().runtimeSample.Nanoseconds() == script.actions.gaze.sampleTime);
            CHECK_FALSE(RequireValue(fixture.play->RevalidateRenderPresentation(2)));
            frame.Cancel();
        }
        SECTION("tracking loss at the next cutoff rejects the bound custom profile") {
            script.actions.gaze.active = XR_FALSE;
            ++script.clock.sample;
            RequireValue(fixture.scheduler->RunFrame());
            CHECK_FALSE(fixture.play->ReadEyeGaze());
            CHECK_FALSE(RequireValue(fixture.play->RevalidateRenderPresentation(2)));
            frame.Cancel();
        }
        SECTION("loss of focus rejects the bound custom profile") {
            script.events.Push(XR_SESSION_STATE_VISIBLE);
            RequireValue(fixture.play->PollEvents());
            CHECK_FALSE(fixture.play->ReadEyeGaze());
            CHECK_FALSE(RequireValue(fixture.play->RevalidateRenderPresentation(2)));
            frame.Cancel();
        }
        SECTION("a revoke during native release suppresses the compositor layer") {
            RequireValue(fixture.play->FinishGui(true));
            REQUIRE(RequireValue(fixture.play->RevalidateRenderPresentation(2)));
            RequireValue(frame.Present());
            nativeAccepted = true;
            graphics.Complete();
            script.swapchain.onRelease = [&preview] {
                preview.RevokeEyeGaze();
            };
        }
        RequireValue(fixture.play->ProgressRenderTail());
        script.swapchain.onRelease = {};
        CHECK(script.frames.ends == 2);
        CHECK(script.frames.layers == 0);
        CHECK(script.swapchain.releases == 2);
        CHECK(modes == std::vector{XR_FOVEATION_MODE_FIXED_HTC, XR_FOVEATION_MODE_CUSTOM_HTC, XR_FOVEATION_MODE_FIXED_HTC});
        CHECK(graphics.accepted.size() == (nativeAccepted ? 2 : 1));
        CHECK(graphics.waitCalls == 0);
        fixture.scheduler->Shutdown();
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("XR inspection bounds action metadata and ignores action payload values", "[xr][application][inspection]") {
        const XR::XRSessionId session{{RequireValue(XR::XRRuntimeGeneration::Create(1)), {1, 1}}, {1, 1}};
        XR::XRTrackedDeviceCapabilities features;
        features.values[static_cast<std::size_t>(XR::XRTrackedDeviceCapability::GripPose)] = true;
        const std::array devices{XR::XRTrackedDeviceRecord{{session, {1, 3}},
                                                           XR::XRTrackedDeviceRole::LeftController,
                                                           XR::XRTrackedDeviceState::TrackingLost,
                                                           features},
                                 XR::XRTrackedDeviceRecord{{session, {2, 3}},
                                                           XR::XRTrackedDeviceRole::RightController,
                                                           XR::XRTrackedDeviceState::TrackingLost,
                                                           features}};

        std::array<XR::XRTrackedActionRecord, Editor::EditorXrInspectionSnapshot::MaximumDisplayedActions + 1> actions{};
        actions.front() = {devices[0].id, 0, XR::XRTrackedActionKind::Scalar, true, 1.0F, 0};
        for (std::size_t index = 1; index < actions.size(); ++index)
            actions[index] = {devices[1].id, static_cast<std::uint32_t>(index - 1), XR::XRTrackedActionKind::Scalar, true, 1.0F, 0};
        const auto revision = RequireValue(XR::XRTrackingSnapshotRevision::Create(1));
        const auto origin = RequireValue(XR::XRWorldOriginRevision::Create(1));
        const XR::XRTrackingSnapshotDescriptor descriptor{.session = session,
                                                          .revision = revision,
                                                          .sequence = 1,
                                                          .sampledAt = RequireValue(XR::XRRuntimeTime::Create(100)),
                                                          .worldOriginRevision = origin,
                                                          .focus = XR::XRTrackingFocusState::Focused,
                                                          .visibility = XR::XRTrackingVisibilityState::Visible,
                                                          .state = XR::XRTrackingState::TrackingLost,
                                                          .limits = {2, 1, static_cast<std::uint32_t>(actions.size())},
                                                          .devices = devices,
                                                          .bindingRevision = 8,
                                                          .actions = actions};
        for (const auto scalar : {0.5F, -0.5F}) {
            actions.front().x = scalar;
            const auto snapshot = RequireValue(XR::XRTrackingSnapshot::Create(descriptor, session, origin));
            Editor::EditorXrInspectionSnapshot report;
            Host::CopyOpenXRInspectionTracking(report, snapshot);
            CHECK(report.privacy == Editor::EditorXrInspectionPrivacy::Redacted);
            CHECK(report.actionCount == actions.size());
            CHECK(report.activeActionCount == actions.size());
            CHECK(report.omittedActionCount == 1);
            CHECK(report.actions.back().bindingIndex == report.actions.size() - 2);
            CHECK(report.actions[0].bindingIndex == report.actions[1].bindingIndex);
            CHECK(report.actions[0].deviceGeneration == report.actions[1].deviceGeneration);
            CHECK(report.actions[0].deviceSlot == 1);
            CHECK(report.actions[1].deviceSlot == 2);
            CHECK(report.actions[0].role == XR::XRTrackedDeviceRole::LeftController);
            CHECK(report.actions[1].role == XR::XRTrackedDeviceRole::RightController);
            CHECK(report.actions.front().active);
        }
    }

    TEST_CASE("Installed XR Play preserves controller input through startup profile confirmation", "[xr][application][controller]") {
        using enum XR::XRProjectFeaturePolicy;
        using enum Input::ActionValueType;
        using Editor::EditorXrInspectionStatus;
        const auto type = GENERATE(Digital, Axis1D, Axis2D);
        const bool aim = type == Axis2D;
        const std::string profilePath = "/interaction_profiles/oculus/touch_controller";
        auto document = OpenXRProduct::Json::parse(OpenXRProduct::InstalledProductFixture::BindingDocument());
        document["profiles"][0]["path"] = profilePath;
        document["actions"][0]["type"] = static_cast<unsigned>(type);
        document["controls"][0]["type"] = static_cast<unsigned>(type);
        document["controls"][0]["path"] = type == Digital  ? "/user/hand/left/input/thumbstick/touch"
                                          : type == Axis1D ? "/user/hand/left/input/trigger/value"
                                                           : "/user/hand/left/input/thumbstick";
        document["poses"].push_back({{"profile", 1},
                                     {"set", 1},
                                     {"role", static_cast<unsigned>(XR::XRTrackedDeviceRole::LeftController)},
                                     {"kind", static_cast<unsigned>(aim ? XR::XRTrackedPoseKind::Aim : XR::XRTrackedPoseKind::Grip)},
                                     {"path", aim ? "/user/hand/left/input/aim/pose" : "/user/hand/left/input/grip/pose"},
                                     {"label", aim ? "Aim" : "Grip"}});
        ApplicationFixture fixture{true, 6, Unrequested, Unrequested, Unrequested, false, document.dump()};
        fixture.script.actions.tracking.enabled = true;
        fixture.script.actions.sample.expectedType = type == Digital  ? XR_ACTION_TYPE_BOOLEAN_INPUT
                                                     : type == Axis1D ? XR_ACTION_TYPE_FLOAT_INPUT
                                                                      : XR_ACTION_TYPE_VECTOR2F_INPUT;
        constexpr Input::PlayerId player = 7;
        constexpr Input::PlayerId other = 2;
        fixture.router.AssignKeyboardMouse(other);
        auto scene = PublishPlay(fixture, player);
        const auto generation = fixture.play->ReadInspection().sessionGeneration;
        REQUIRE(generation != 0);
        auto cutoff = std::make_unique<AppInputSample>(*fixture.play);
        auto *observed = cutoff.get();
        REQUIRE(fixture.scheduler->AddParticipant(std::move(cutoff)).HasValue());
        RequireValue(fixture.scheduler->Startup());

        const auto runCutoff = [&](const char *phase = "active controller cutoff") {
            INFO(phase);
            RequireValue(fixture.scheduler->RunFrame());
            REQUIRE(observed->result.has_value());
            RequireValue(*observed->result);
            CHECK_FALSE(fixture.router.ReadAction(fixture.inputContext, Input::ActionId{"select"}, other).down);
            return fixture.router.ReadAction(fixture.inputContext, Input::ActionId{"select"}, player);
        };
        const auto before = runCutoff();
        CHECK(before.down);
        CHECK(before.x == (type == Digital ? 1.0F : type == Axis1D ? 0.5F : 0.25F));
        CHECK(before.y == (type == Axis2D ? -0.5F : 0.0F));
        const auto initial = fixture.play->ReadInspection();
        REQUIRE(initial.status == EditorXrInspectionStatus::Current);
        REQUIRE(initial.trackingRevision != 0);

        const auto currentActions = fixture.router.Actions();
        const std::vector<Input::ActionDescriptor> original(currentActions.begin(), currentActions.end());
        auto mismatched = original;
        mismatched.front().required = !mismatched.front().required;
        REQUIRE(fixture.router.SetActionMap(mismatched).HasValue());
        const auto staleMap = fixture.play->ReadInspection();
        CHECK(staleMap.status == EditorXrInspectionStatus::WaitingForSample);
        CHECK(staleMap.trackingRevision == 0);
        CHECK(staleMap.actionCount == 0);
        CHECK(staleMap.sessionGeneration == generation);
        CHECK_FALSE(runCutoff().down);
        CHECK_FALSE(runCutoff().down);
        REQUIRE(fixture.router.SetActionMap(original).HasValue());
        CHECK_FALSE(runCutoff().down);
        const auto rebound = runCutoff();
        CHECK(rebound.down);
        CHECK(rebound.x == before.x);
        CHECK(rebound.y == before.y);
        CHECK(fixture.play->ReadInspection().sessionGeneration == generation);
        CHECK(fixture.play->ReadInspection().bindingRevision == initial.bindingRevision);

        fixture.script.actions.currentProfiles[0] = fixture.script.actions.Find(profilePath);
        REQUIRE(fixture.script.actions.currentProfiles[0] != XR_NULL_PATH);
        fixture.script.events.interactionProfileChanged = true;
        RequireValue(fixture.play->PollEvents());
        CHECK(fixture.play->ReadInspection().status == EditorXrInspectionStatus::WaitingForSample);
        const auto confirmed = runCutoff();
        CHECK(confirmed.down);
        CHECK(confirmed.x == before.x);
        CHECK(confirmed.y == before.y);
        const auto refreshed = fixture.play->ReadInspection();
        CHECK(refreshed.sessionGeneration == generation);
        CHECK(refreshed.bindingRevision == initial.bindingRevision);
        CHECK(refreshed.trackingRevision > initial.trackingRevision);
        REQUIRE(refreshed.actionCount == 1);
        const auto controllerGeneration = refreshed.actions.front().deviceGeneration;

        fixture.script.actions.tracking.poseActive = XR_FALSE;
        const auto untracked = runCutoff("pose loss with native scalar still active");
        CHECK_FALSE(untracked.down);
        CHECK(untracked.released);
        const auto trackingLost = fixture.play->ReadInspection();
        CHECK(trackingLost.sessionGeneration == generation);
        CHECK(trackingLost.deviceCount == refreshed.deviceCount);
        CHECK(trackingLost.actionCount == 0);
        CHECK_FALSE(runCutoff().released);
        fixture.script.actions.tracking.poseActive = XR_TRUE;
        const auto trackedAgain = runCutoff();
        CHECK(trackedAgain.pressed);
        CHECK(trackedAgain.x == before.x);
        CHECK(trackedAgain.y == before.y);
        const auto resumed = fixture.play->ReadInspection();
        REQUIRE(resumed.actionCount == 1);
        CHECK(resumed.actions.front().deviceGeneration == controllerGeneration);

        fixture.script.events.Push(XR_SESSION_STATE_VISIBLE);
        fixture.script.events.Push(XR_SESSION_STATE_FOCUSED);
        RequireValue(fixture.play->PollEvents());
        CHECK(fixture.play->ReadInspection().trackingRevision == 0);
        const auto neutral = runCutoff("neutral cutoff after focus returns in one event batch");
        CHECK_FALSE(neutral.down);
        CHECK(neutral.released);
        CHECK(runCutoff().pressed);
        CHECK(fixture.play->ReadInspection().sessionGeneration == generation);

        // Both polls can run before Input sees the suspension.
        for (std::uint32_t index = 0; index < Native::OpenXRSessionEvents::MaximumEventsPerPoll; ++index)
            fixture.script.events.Push(XR_SESSION_STATE_FOCUSED);
        RequireValue(fixture.play->PollEvents());
        CHECK(fixture.play->ReadInspection().status == EditorXrInspectionStatus::EventsPending);
        RequireValue(fixture.play->PollEvents());
        CHECK(fixture.play->ReadInspection().status == EditorXrInspectionStatus::WaitingForSample);
        const auto afterBacklog = runCutoff("neutral cutoff after the native backlog drains between frames");
        CHECK_FALSE(afterBacklog.down);
        CHECK(afterBacklog.released);
        CHECK(runCutoff().pressed);

        RequireValue(fixture.play->SetPlayState(Editor::EditorPlayState::Paused));
        RequireValue(fixture.play->SetPlayState(Editor::EditorPlayState::Playing));
        const auto afterPause = runCutoff("neutral cutoff after a Play pause and resume between frames");
        CHECK_FALSE(afterPause.down);
        CHECK(afterPause.released);
        CHECK(runCutoff().pressed);

        fixture.script.actions.currentProfiles[0] = XR_NULL_PATH;
        if (type != Digital) {
            fixture.script.events.interactionProfileChanged = true;
            RequireValue(fixture.play->PollEvents());
        }
        // Digital tests the same confirmed profile change detected by native sampling before notification.
        const auto unplugged = runCutoff("confirmed profile loss");
        const auto retired = fixture.play->ReadInspection();
        CHECK(retired.status == EditorXrInspectionStatus::Stale);
        CHECK(retired.trackingRevision == 0);
        CHECK_FALSE(fixture.play->UsesXrScene());
        CHECK_FALSE(unplugged.down);
        CHECK(unplugged.released);

        RequireValue(fixture.play->PollEvents());
        CHECK(fixture.script.events.exits == 1);
        CHECK(fixture.script.native.liveSessions == 1);
        fixture.script.events.Push(XR_SESSION_STATE_STOPPING);
        fixture.script.events.Push(XR_SESSION_STATE_IDLE);
        RequireValue(fixture.play->PollEvents());
        CHECK(fixture.script.events.ends == 1);
        REQUIRE(fixture.script.native.liveSessions == 0);
        RequireValue(fixture.play->SetPlayState(Editor::EditorPlayState::Idle));
        const auto stopped = runCutoff("neutral cutoff after native stop");
        CHECK_FALSE(stopped.down);
        CHECK_FALSE(stopped.released);
        fixture.script.actions.currentProfiles[0] = fixture.script.actions.Find(profilePath);
        auto replacement = RequireValue(Runtime::RuntimeScene::Create(fixture.definition, {2}));
        auto participant = fixture.play->MakeSceneParticipant();
        auto replacementScene = RequireValue(participant->Prepare(fixture.definition, replacement->View()));
        RequireValue(replacementScene->ValidatePublication());
        replacementScene->Publish();
        RequireValue(fixture.play->SetPlayState(Editor::EditorPlayState::Playing));
        fixture.script.events.session = fixture.script.native.lastSession;
        fixture.script.events.Push(XR_SESSION_STATE_READY);
        fixture.script.events.Push(XR_SESSION_STATE_SYNCHRONIZED);
        fixture.script.events.Push(XR_SESSION_STATE_VISIBLE);
        fixture.script.events.Push(XR_SESSION_STATE_FOCUSED);
        RequireValue(fixture.play->PollEvents());
        scene->Shutdown();
        CHECK(fixture.play->UsesXrScene());
        CHECK(fixture.play->ReadInspection().sessionGeneration != generation);
        CHECK(runCutoff("replacement session cutoff").pressed);
        replacementScene->Shutdown();
    }

    TEST_CASE("Installed XR Play retires queued controller commands before fixed update", "[xr][application][controller][fixed_input]") {
        using enum XR::XRProjectFeaturePolicy;
        auto document = OpenXRProduct::Json::parse(OpenXRProduct::InstalledProductFixture::BindingDocument());
        document["poses"].push_back({{"profile", 1},
                                     {"set", 1},
                                     {"role", static_cast<unsigned>(XR::XRTrackedDeviceRole::LeftController)},
                                     {"kind", static_cast<unsigned>(XR::XRTrackedPoseKind::Grip)},
                                     {"path", "/user/hand/left/input/grip/pose"},
                                     {"label", "Grip"}});
        ApplicationFixture fixture{true, 6, Unrequested, Unrequested, Unrequested, false, document.dump()};
        fixture.script.actions.tracking.enabled = true;
        constexpr Input::PlayerId player = 7;
        auto scene = PublishPlay(fixture, player);
        auto cutoff = std::make_unique<AppInputSample>(*fixture.play);
        auto *observed = cutoff.get();
        RequireValue(fixture.scheduler->AddParticipant(std::move(cutoff)));
        RequireValue(fixture.scheduler->Startup());

        const Input::ActionId select{"select"};
        Input::GameplayInputFrameBuilder commands{Input::ActionId{"move"}, Input::ActionId{"look"}, Input::ActionId{"jump"}, select};
        std::vector<Input::GameplayInputFrame> consumed;
        observed->onFixed = [&](const Runtime::FixedStepContext &step) {
            commands.Capture(fixture.router, fixture.inputContext, player);
            consumed.push_back(commands.Consume(step.simulationTick));
        };
        const auto runFrame = [&](const Duration elapsed = {}) {
            fixture.schedulerClock.Advance(elapsed);
            RequireValue(fixture.scheduler->RunFrame());
            REQUIRE(observed->result);
            RequireValue(*observed->result);
        };

        runFrame();
        commands.Capture(fixture.router, fixture.inputContext, player);
        REQUIRE(commands.LastCaptureStatus() == Input::ActionReadStatus::Resolved);
        REQUIRE(consumed.empty());

        fixture.script.events.Push(XR_SESSION_STATE_VISIBLE);
        fixture.script.events.Push(XR_SESSION_STATE_FOCUSED);
        RequireValue(fixture.play->PollEvents());
        runFrame(Duration::FromMilliseconds(10));
        REQUIRE(consumed.size() == 1);
        CHECK_FALSE(consumed.front().interactPressed);

        fixture.script.actions.sample.boolean = XR_FALSE;
        runFrame();
        CHECK_FALSE(fixture.router.ReadAction(fixture.inputContext, select, player).down);
        fixture.script.actions.sample.boolean = XR_TRUE;
        runFrame();
        commands.Capture(fixture.router, fixture.inputContext, player);
        runFrame(Duration::FromMilliseconds(20));
        REQUIRE(consumed.size() == 3);
        CHECK(consumed[1].interactPressed);
        CHECK_FALSE(consumed[2].interactPressed);
        scene->Shutdown();
    }

    namespace {
        enum class FocusCutoffSource : std::uint8_t {
            NativeRefusalThenVisible,
            NativeRefusalThenFocused,
            NativeFailure,
            PlatformEvent
        };

        /** @brief Uses one signed, tracked hand for held input, pointing and vibration. */
        std::string FocusCutoffBindings() {
            auto document = OpenXRProduct::Json::parse(PointerBindingDocument());
            document["profiles"][0]["path"] = "/interaction_profiles/oculus/touch_controller";
            document["controls"][0]["path"] = "/user/hand/left/input/thumbstick/touch";
            document["haptics"].push_back({{"profile", 1},
                                           {"set", 1},
                                           {"role", static_cast<unsigned>(XR::XRTrackedDeviceRole::LeftController)},
                                           {"path", "/user/hand/left/output/haptic"},
                                           {"label", "Vibration"}});
            return document.dump();
        }

        /** @brief Installs the action sampler with the real profile confirmation and scheduler. */
        const AppInputSample *StartFocusCutoffInput(ApplicationFixture &fixture) {
            auto &script = fixture.script;
            script.actions.currentProfiles[0] = script.actions.Find("/interaction_profiles/oculus/touch_controller");
            REQUIRE(script.actions.currentProfiles[0] != XR_NULL_PATH);
            script.events.interactionProfileChanged = true;
            RequireValue(fixture.play->PollEvents());
            auto sample = std::make_unique<AppInputSample>(*fixture.play);
            const auto *observed = sample.get();
            RequireValue(fixture.scheduler->AddParticipant(std::move(sample)));
            RequireValue(fixture.scheduler->Startup());
            return observed;
        }

        /** @brief Proves an immediate neutral cutoff through native Sync refusal or the normal event. */
        void InterruptFocusCutoff(ApplicationFixture &fixture, const AppInputSample &observed, const FocusCutoffSource source) {
            auto &script = fixture.script;
            if (source == FocusCutoffSource::PlatformEvent) {
                script.events.Push(XR_SESSION_STATE_VISIBLE);
                RequireValue(fixture.play->PollEvents());
            } else {
                script.native.fail = "sync";
                script.native.failureResult =
                    source == FocusCutoffSource::NativeFailure ? XR_ERROR_RUNTIME_FAILURE : XR_SESSION_NOT_FOCUSED;
            }
            RequireValue(fixture.scheduler->RunFrame());
            script.native.fail = {};
            REQUIRE(observed.result);
            const bool failed = source == FocusCutoffSource::NativeFailure;
            CHECK(observed.result->HasError() == failed);
            if (observed.result->HasError() && failed)
                CHECK(observed.result->ErrorValue().message.find(std::to_string(XR_ERROR_RUNTIME_FAILURE)) != std::string::npos);
        }

        /** @brief Checks withdrawal across all consumers that shared the same focused input cutoff. */
        void CheckFocusCutoffWithdrawn(ApplicationFixture &fixture, const Input::PlayerId player,
                                       const Editor::EditorXrHapticPreviewId receipt) {
            using enum Editor::EditorXrHapticHand;
            CHECK(fixture.play->ReadInspection().trackingRevision == 0);
            CHECK_FALSE(fixture.play->ReadInteractionSources(player).HasValue());
            CHECK_FALSE(fixture.play->ReadWorldUiPointer(player));
            auto &preview = *fixture.play->HapticPreview();
            CHECK_FALSE(preview.CanPreviewHaptic(Left));
            fixture.play->PumpHapticPreview();
            CHECK(preview.ReadHapticPreview(receipt) == Editor::EditorXrHapticPreviewState::Cancelled);
        }

        /** @brief Proves that native Sync success cannot replace exact event-driven focus admission. */
        void RecoverFocusCutoff(ApplicationFixture &fixture, const AppInputSample &observed, const FocusCutoffSource source,
                                const Host::OpenXRWorldUiPointerSource &expected) {
            auto &script = fixture.script;
            const auto syncs = script.actions.syncs;
            RequireValue(fixture.scheduler->RunFrame());
            CHECK(script.actions.syncs == syncs);
            CHECK_FALSE(fixture.play->ReadWorldUiPointer(expected.player));
            CHECK_FALSE(fixture.play->HapticPreview()->CanPreviewHaptic(Editor::EditorXrHapticHand::Left));

            if (source == FocusCutoffSource::NativeRefusalThenVisible)
                script.events.Push(XR_SESSION_STATE_VISIBLE);
            script.events.Push(XR_SESSION_STATE_FOCUSED);
            RequireValue(fixture.play->PollEvents());
            CHECK_FALSE(fixture.play->ReadWorldUiPointer(expected.player));
            RequireValue(fixture.scheduler->RunFrame());
            REQUIRE(observed.result);
            CHECK(observed.result->HasValue());
            CHECK(script.actions.syncs == syncs + 1);
            const auto restored = fixture.play->ReadWorldUiPointer(expected.player);
            CHECK(restored.has_value());
            if (restored)
                CHECK(restored->source == expected);
            const auto action = fixture.router.ReadAction(fixture.inputContext, Input::ActionId{"select"}, expected.player);
            CHECK(action.down);
            CHECK(action.pressed);
            CHECK(fixture.play->HapticPreview()->CanPreviewHaptic(Editor::EditorXrHapticHand::Left));
        }
    }  // namespace

    TEST_CASE("Installed XR Play recovers native action focus refusal without replacing the input source",
              "[xr][application][play][focus][recovery]") {
        using enum XR::XRProjectFeaturePolicy;
        using enum Editor::EditorXrHapticHand;
        using enum FocusCutoffSource;
        const auto source = GENERATE(NativeRefusalThenVisible, NativeRefusalThenFocused, NativeFailure, PlatformEvent);
        CAPTURE(source);
        constexpr Input::PlayerId player = 7;
        ApplicationFixture fixture{true, 6, Unrequested, Unrequested, Unrequested, false, FocusCutoffBindings()};
        fixture.script.actions.tracking.enabled = true;
        auto scene = PublishPlay(fixture, player);
        const auto *observed = StartFocusCutoffInput(fixture);
        RequireValue(fixture.scheduler->RunFrame());
        REQUIRE(observed->result);
        RequireValue(*observed->result);
        const auto pointer = fixture.play->ReadWorldUiPointer(player);
        REQUIRE(pointer);
        CHECK(fixture.router.ReadAction(fixture.inputContext, Input::ActionId{"select"}, player).down);

        auto &preview = *fixture.play->HapticPreview();
        REQUIRE(preview.CanPreviewHaptic(Left));
        fixture.script.actions.haptic.boundCount = 1;
        const auto receipt = RequireValue(preview.QueueHapticPreview({Left, 0.45F, Duration::FromMilliseconds(500)}));
        fixture.play->PumpHapticPreview();
        REQUIRE(preview.ReadHapticPreview(receipt) == Editor::EditorXrHapticPreviewState::Submitted);

        InterruptFocusCutoff(fixture, *observed, source);
        const auto neutral = fixture.router.ReadAction(fixture.inputContext, Input::ActionId{"select"}, player);
        CHECK_FALSE(neutral.down);
        CHECK(neutral.released);
        CheckFocusCutoffWithdrawn(fixture, player, receipt);
        if (source != NativeFailure) {
            CHECK(fixture.play->ReadInspection().status == Editor::EditorXrInspectionStatus::Unfocused);
            RecoverFocusCutoff(fixture, *observed, source, pointer->source);
        }
        fixture.scheduler->Shutdown();
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("Installed Play previews vibration through the assigned controller and exact app receipt", "[xr][application][haptics]") {
        using enum XR::XRProjectFeaturePolicy;
        using enum Editor::EditorXrHapticHand;
        using enum Editor::EditorXrHapticPreviewState;
        const std::string profilePath = "/interaction_profiles/oculus/touch_controller";
        auto document = OpenXRProduct::Json::parse(OpenXRProduct::InstalledProductFixture::BindingDocument());
        document["profiles"][0]["path"] = profilePath;
        document["controls"][0]["path"] = "/user/hand/left/input/thumbstick/touch";
        document["poses"].push_back({{"profile", 1},
                                     {"set", 1},
                                     {"role", static_cast<unsigned>(XR::XRTrackedDeviceRole::LeftController)},
                                     {"kind", static_cast<unsigned>(XR::XRTrackedPoseKind::Grip)},
                                     {"path", "/user/hand/left/input/grip/pose"},
                                     {"label", "Grip"}});
        document["haptics"].push_back({{"profile", 1},
                                       {"set", 1},
                                       {"role", static_cast<unsigned>(XR::XRTrackedDeviceRole::LeftController)},
                                       {"path", "/user/hand/left/output/haptic"},
                                       {"label", "Vibration"}});
        ApplicationFixture fixture{true, 6, Unrequested, Unrequested, Unrequested, false, document.dump()};
        fixture.script.actions.tracking.enabled = true;
        constexpr Input::PlayerId player = 7;
        auto scene = PublishPlay(fixture, player);
        fixture.script.actions.currentProfiles[0] = fixture.script.actions.Find(profilePath);
        REQUIRE(fixture.script.actions.currentProfiles[0] != XR_NULL_PATH);
        fixture.script.events.interactionProfileChanged = true;
        RequireValue(fixture.play->PollEvents());
        auto cutoff = std::make_unique<AppInputSample>(*fixture.play);
        auto *observed = cutoff.get();
        RequireValue(fixture.scheduler->AddParticipant(std::move(cutoff)));
        RequireValue(fixture.scheduler->Startup());
        RequireValue(fixture.scheduler->RunFrame());
        REQUIRE(observed->result.has_value());
        RequireValue(*observed->result);

        auto &preview = *fixture.play->HapticPreview();
        auto &native = fixture.script.actions.haptic;
        native.boundCount = 1;
        REQUIRE(preview.CanPreviewHaptic(Left));
        constexpr Editor::EditorXrHapticIntent valid{Left, 0.45F, Duration::FromMilliseconds(125)};
        const auto requireDenial = [&](const Editor::EditorXrHapticIntent intent, const ErrorCodeDescriptor &expected) {
            const auto denied = preview.QueueHapticPreview(intent);
            REQUIRE(denied.HasError());
            CHECK(denied.ErrorValue().domain.Value() == expected.domain.Value());
            CHECK(denied.ErrorValue().code.Value() == expected.code.Value());
        };
        CHECK_FALSE(preview.CanPreviewHaptic(Right));
        requireDenial({Right, valid.amplitude, valid.duration}, XR::XRErrors::OperationUnsupported);
        requireDenial({static_cast<Editor::EditorXrHapticHand>(255), valid.amplitude, valid.duration}, XR::XRErrors::OperationInvalid);
        requireDenial({Left, -0.1F, valid.duration}, XR::XRErrors::OperationInvalid);
        requireDenial({Left, valid.amplitude, Duration::FromMilliseconds(501)}, XR::XRErrors::OperationInvalid);
        const auto request = RequireValue(preview.QueueHapticPreview(valid));
        CHECK(preview.ReadHapticPreview(request) == Queued);
        requireDenial(valid, XR::XRErrors::CapacityExceeded);
        CHECK(native.applies == 0);

        SECTION("submission and cancellation retain the exact receipt") {
            fixture.play->PumpHapticPreview();
            REQUIRE(preview.ReadHapticPreview(request) == Submitted);
            CHECK(native.applies == 1);
            CHECK(native.vibration.duration == valid.duration.ToNanoseconds());
            CHECK(native.vibration.amplitude == valid.amplitude);
            CHECK(native.vibration.frequency == XR_FREQUENCY_UNSPECIFIED);
            preview.CancelHapticPreview({request.value + 1});
            fixture.play->PumpHapticPreview();
            CHECK(preview.ReadHapticPreview(request) == Submitted);
            preview.CancelHapticPreview(request);
            fixture.play->PumpHapticPreview();
            RequireValue(fixture.play->PollEvents());
            CHECK(preview.ReadHapticPreview(request) == Cancelled);
            CHECK(native.stops == 1);
        }
        SECTION("cancelled queue never reaches native output") {
            preview.CancelHapticPreview(request);
            fixture.play->PumpHapticPreview();
            CHECK(preview.ReadHapticPreview(request) == Cancelled);
            CHECK(native.applies == 0);
        }
        SECTION("replaced canonical Input map invalidates a queued output") {
            const auto registered = fixture.router.Actions();
            std::vector<Input::ActionDescriptor> replacement(registered.begin(), registered.end());
            replacement.front().required = !replacement.front().required;
            RequireValue(fixture.router.SetActionMap(replacement));
            requireDenial(valid, XR::XRErrors::IdentityStale);
            fixture.play->PumpHapticPreview();
            CHECK(preview.ReadHapticPreview(request) == Cancelled);
            CHECK(native.applies == 0);
        }
        SECTION("a modal revokes the queued owner and blocks new previews") {
            const auto modal = fixture.router.PushContext(Input::InputContextId{"haptic-modal"}, Input::InputContextKind::ModalRoot);
            CHECK_FALSE(preview.CanPreviewHaptic(Left));
            requireDenial(valid, XR::XRErrors::OperationUnavailable);
            fixture.play->PumpHapticPreview();
            CHECK(preview.ReadHapticPreview(request) == Cancelled);
            CHECK(native.applies == 0);
        }
        SECTION("a modal opened by the native callback retires the submitted vibration") {
            std::optional<Input::InputContextToken> modal;
            native.onApply = [&] {
                modal.emplace(
                    fixture.router.PushContext(Input::InputContextId{"haptic-callback-modal"}, Input::InputContextKind::ModalRoot));
            };
            fixture.play->PumpHapticPreview();
            native.onApply = {};
            CHECK(preview.ReadHapticPreview(request) == Cancelled);
            CHECK(native.applies == 1);
            RequireValue(fixture.play->PollEvents());
            CHECK(native.stops == 1);
        }
        SECTION("runtime refusal reports unsupported without emulation") {
            native.boundCount = 0;
            fixture.play->PumpHapticPreview();
            CHECK(preview.ReadHapticPreview(request) == Unsupported);
            CHECK(native.applies == 0);
        }
        SECTION("focus loss before owner pump cancels the old target") {
            fixture.script.events.Push(XR_SESSION_STATE_VISIBLE);
            RequireValue(fixture.play->PollEvents());
            fixture.play->PumpHapticPreview();
            CHECK(preview.ReadHapticPreview(request) == Cancelled);
            CHECK(native.applies == 0);
            requireDenial(valid, XR::XRErrors::OperationUnavailable);
        }
        SECTION("an unread native event backlog stops output before the next input cutoff") {
            fixture.play->PumpHapticPreview();
            REQUIRE(preview.ReadHapticPreview(request) == Submitted);
            for (std::uint32_t index = 0; index < Native::OpenXRSessionEvents::MaximumEventsPerPoll; ++index)
                fixture.script.events.Push(XR_SESSION_STATE_FOCUSED);
            RequireValue(fixture.play->PollEvents());
            CHECK(native.stops == 1);
            RequireValue(fixture.play->PollEvents());
            fixture.play->PumpHapticPreview();
            CHECK(preview.ReadHapticPreview(request) == Cancelled);
            CHECK(native.stops == 1);
        }
        SECTION("shutdown stops submitted output before releasing the native session") {
            fixture.play->PumpHapticPreview();
            REQUIRE(preview.ReadHapticPreview(request) == Submitted);
            REQUIRE(RequireValue(fixture.ClosePlay()));
            CHECK(native.stops == 1);
            CHECK(fixture.script.native.liveSessions == 0);
        }
        SECTION("retirement reports the first event failure and retries outstanding native cleanup") {
            fixture.play->PumpHapticPreview();
            REQUIRE(preview.ReadHapticPreview(request) == Submitted);
            scene->Shutdown();
            fixture.script.events.Push(XR_SESSION_STATE_VISIBLE);
            native.stopResult = XR_ERROR_RUNTIME_FAILURE;
            const auto failed = fixture.play->PollEvents();
            native.stopResult = XR_SUCCESS;
            REQUIRE(failed.HasError());
            CHECK(failed.ErrorValue().message.find("stop vibration") != std::string::npos);
            CHECK(native.stops == 1);
            CHECK(fixture.script.native.liveSessions == 1);
            CHECK_FALSE(fixture.play->UsesXrScene());
            RequireValue(fixture.play->PollEvents());
            CHECK(native.stops == 2);
            CHECK(fixture.script.native.liveSessions == 0);
        }
        fixture.scheduler->Shutdown();
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("Mounted XR pointing loses its hit when the origin is retired", "[xr][application][play][mounted_origin][pointing]") {
        namespace WS = WorldStreaming;
        using WS::TestSupport::IdentityFrom;
        using enum XR::XRProjectFeaturePolicy;
        constexpr Input::PlayerId player = 7;
        ApplicationFixture fixture{true, 6, Unrequested, Unrequested, Unrequested, false, PointerBindingDocument()};
        fixture.script.actions.tracking.enabled = true;
        fixture.CreatePlay();

        const auto scene = fixture.scene->View();
        const auto box = scene.Find({fixture.objects.child.value});
        REQUIRE(box);
        const std::array drawOwners{*box};
        auto authored = RequireValue(fixture.source.Port().Capture(fixture.definition.Revision(), scene));
        REQUIRE(authored->Instances().size() == 1);
        auto draw = authored->Instances().front();
        draw.localToWorld = Math::Mat4::Identity();
        constexpr std::int64_t worldX = 9'007'199'254'740'993;
        const auto world = Math::WorldCoordinate64::FromMillimeters(worldX, 0, 0);
        const auto origin =
            RequireValue(WS::OriginFrame::Create({IdentityFrom<WS::OriginFrameId>(7), IdentityFrom<WS::OriginFrameRevision>(3),
                                                  IdentityFrom<WS::OriginGeneration>(1)},
                                                 world));
        MountedOriginFixture mounted{origin};
        const auto view = RequireValue(fixture.frontend->CreateRenderViewIdentity());
        const WS::OriginRebaseParticipantRequirement requirement{IdentityFrom<WS::OriginRebaseParticipantId>(7),
                                                                 IdentityFrom<WS::OriginRebaseParticipantRevision>(1)};
        auto adapter = RequireValue(Render::RenderOriginSceneAdapter::Create(*mounted.composition.Origin(), view, requirement, {1, 1, 0}));
        const std::array draws{Render::RenderOriginInstance{Math::WorldCoordinate64::FromMillimeters(worldX + 1000, 2000, 1000), draw}};
        const Render::RenderOriginSceneSource source{{world, Math::WorldCoordinate64::FromMillimeters(worldX, 0, -1000)},
                                                     draws,
                                                     {},
                                                     scene.RuntimeId().value};
        const auto frame = RequireValue(adapter->Capture(source, Render::RenderOriginCoordinateBasis::OriginRelative));
        const auto packet = std::make_shared<const Render::RenderOriginLocalScene>(RequireValue(frame.OriginScene(authored->Resources())));
        const auto &position = fixture.script.actions.tracking.locatedPosition;
        const Math::Transform placement{.translation = {position.x, position.y, position.z}};
        auto active = ActivatePlay(fixture, player, [&](const Runtime::RuntimeSceneView &candidate, Runtime::SceneObjectId root) {
            REQUIRE(candidate.SameIncarnation(scene));
            return Result<Editor::EditorMountedXrScene>::Success({packet, root, placement, drawOwners});
        });
        auto sampler = std::make_unique<AppInputSample>(*fixture.play);
        const auto *observed = sampler.get();
        RequireValue(fixture.scheduler->AddParticipant(std::move(sampler)));
        RequireValue(fixture.scheduler->Startup());
        RequireValue(fixture.scheduler->RunFrame());
        REQUIRE(observed->result);
        RequireValue(*observed->result);

        const auto pointer = fixture.play->ReadWorldUiPointer(player);
        REQUIRE(pointer);
        const auto scope = RequireValue(fixture.play->ReadInteractionSources(player)).Scope();
        REQUIRE(fixture.play->ReadInteractionCandidates(scope, {}).HasValue());
        std::array<Editor::EditorXrGeometryHit, 1> hits;
        const auto result = RequireValue(fixture.play->QueryPlayPointing(*pointer, hits));
        CHECK(result.mounted);
        CHECK(result.structuralRevision == scene.StructuralRevision());
        REQUIRE(result.count == 1);
        CHECK(hits.front().object.value == fixture.objects.child.value);
        RequireValue(mounted.composition.BeginShutdown(mounted.config.owner));
        const auto retired = fixture.play->ReadInteractionSources(player);
        REQUIRE(retired.HasError());
        CHECK(retired.ErrorValue().code.Value() == XR::XRErrors::TrackingSnapshotStale.code.Value());
        CHECK(fixture.play->ReadInteractionCandidates(scope, {}).HasError());
        CHECK_FALSE(fixture.play->ReadWorldUiPointer(player));
        CHECK(fixture.play->QueryPlayPointing(*pointer, hits).HasError());

        fixture.scheduler->Shutdown();
        active->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("Installed Play exposes exact player-scoped interaction geometry from its committed tracking cutoff",
              "[xr][application][interaction]") {
        using enum XR::XRProjectFeaturePolicy;

        struct CaptureProbe {
            mutable std::uint64_t now{100};
        } capture;

        ApplicationFixture fixture{true, 6, Unrequested, OptionalDisable, Unrequested, false, PointerBindingDocument()};
        fixture.script.actions.tracking.enabled = true;
        constexpr Input::PlayerId player = 7;
        fixture.CreatePlay({&capture, [](const void *owner) noexcept -> std::optional<Host::OpenXRInputCaptureStamp> {
            const auto &probe = *static_cast<const CaptureProbe *>(owner);
            return Host::OpenXRInputCaptureStamp{7, probe.now++, 1};
        }});
        auto scene = ActivatePlay(fixture, player);
        CHECK(fixture.play->ReadInteractionSources(player).HasError());
        CHECK_FALSE(fixture.play->ReadListeningScope(player));
        auto cutoff = std::make_unique<AppInputSample>(*fixture.play);
        auto *observed = cutoff.get();
        RequireValue(fixture.scheduler->AddParticipant(std::move(cutoff)));
        RequireValue(fixture.scheduler->Startup());
        const auto sample = [&] {
            RequireValue(fixture.scheduler->RunFrame());
            REQUIRE(observed->result.has_value());
            RequireValue(*observed->result);
        };
        sample();
        CHECK(fixture.play->ReadInteractionSources(2).HasError());
        const auto sources = RequireValue(fixture.play->ReadInteractionSources(player));
        const auto listening = fixture.play->ReadListeningScope(player);
        REQUIRE(listening);
        CHECK(listening->interaction == sources.Scope());
        CHECK(listening->reference.session == sources.Scope().cutoff.session);
        REQUIRE(sources.PoseCaptureTime());
        CHECK(sources.PoseCaptureTime()->earliest.clockDomain == 7);
        CHECK(sources.PoseCaptureTime()->earliest.nanoseconds == 100);
        CHECK(sources.PoseCaptureTime()->latest.nanoseconds == 101);
        const CancellationToken uncancelled;
        CHECK(fixture.play->ReadLocomotionEvidence(sources.Scope(), {.cancellation = uncancelled}).HasError());
        const auto source = [&](const XR::XRTrackedDeviceRole role) {
            const auto found = std::ranges::find(sources.Devices(), role, &XR::XRTrackedDeviceRecord::role);
            REQUIRE(found != sources.Devices().end());
            return found->id;
        };
        const auto controller = source(XR::XRTrackedDeviceRole::LeftController);
        const auto hand = source(XR::XRTrackedDeviceRole::LeftHand);
        const auto confidence = XR::XRTrackingConfidence::High;
        const std::array probes{XR::XRInteractionProbe{controller, XR::XRControllerInteractionPose::Aim,
                                                       XR::XRInteractionRayProbe{{0, 0, -1}, 6}, confidence},
                                XR::XRInteractionProbe{hand, XR::XRHandJoint::IndexTip, XR::XRInteractionDirectProbe{}, confidence},
                                XR::XRInteractionProbe{hand, XR::XRHandJoint::IndexTip, XR::XRInteractionProximityProbe{0.3F}, confidence}};
        const auto syncs = fixture.script.actions.syncs;
        const auto handLocates = fixture.script.hands.locates;
        const auto evidence = RequireValue(fixture.play->ReadInteractionCandidates(sources.Scope(), probes));
        CHECK(fixture.script.actions.syncs == syncs);
        CHECK(fixture.script.hands.locates == handLocates);
        REQUIRE(evidence.Candidates().size() == probes.size());
        CHECK(evidence.Cutoff() == sources.Scope().cutoff);
        CHECK(evidence.Candidates()[0].device == controller);
        CHECK(evidence.Candidates()[1].device == hand);
        CHECK(evidence.Candidates()[0].space.kind == XR::XRSpaceKind::World);
        CHECK(evidence.Candidates()[0].space.id == listening->world);
        CHECK(evidence.Candidates()[0].space == evidence.Candidates()[1].space);
        CHECK(std::get<Math::Ray>(evidence.Candidates()[0].shape).maximumDistance == 6.0F);
        const auto point = std::get<Math::Vec3>(evidence.Candidates()[1].shape);
        const auto proximity = std::get<Math::BoundingSphere>(evidence.Candidates()[2].shape);
        CHECK(proximity.center == point);
        CHECK(proximity.radius == 0.3F);

        const auto &selection = fixture.router.Actions().front().id;
        const Application::Internal::OpenXRPlayControllerPointerRequest pointer{controller,
                                                                                selection,
                                                                                XR::XRControllerInteractionPose::Aim,
                                                                                {{0, 0, -1}, 6},
                                                                                confidence};
        const auto pressed = RequireValue(fixture.play->ReadControllerPointer(sources.Scope(), pointer));
        CHECK(pressed.selectDown);
        CHECK(pressed.ray.maximumDistance == 6.0F);
        const auto worldUi = fixture.play->ReadWorldUiPointer(player);
        REQUIRE(worldUi);
        CHECK(worldUi->source.device == controller);
        CHECK(worldUi->source.scene == sources.Scope().scene);
        CHECK(worldUi->source.assignmentRevision != 0);
        CHECK(worldUi->source.assignmentRevision == sources.Scope().assignmentRevision);
        CHECK(worldUi->cutoff == sources.Scope().cutoff);
        REQUIRE(worldUi->captureTime.poses);
        CHECK(worldUi->captureTime.poses->earliest.captureGeneration == 1);
        REQUIRE(worldUi->captureTime.actions);
        CHECK(worldUi->captureTime.actions->earliest.nanoseconds == 102);
        CHECK(worldUi->captureTime.actions->latest.nanoseconds == 103);
        CHECK(worldUi->sample.space.id.session == worldUi->source.device.session);
        CHECK(worldUi->sample.confidence == confidence);
        CHECK(worldUi->sample.selectDown);
        CHECK(fixture.play->UsesXrScene());
        bool foreignScene{};
        bool foreignPointer{};
        {
            const std::jthread worker{[&] {
                foreignScene = fixture.play->UsesXrScene();
                foreignPointer = fixture.play->ReadWorldUiPointer(player).has_value();
            }};
        }
        CHECK_FALSE(foreignScene);
        CHECK_FALSE(foreignPointer);
        CHECK(worldUi->sample.ray.maximumDistance == 6.0F);
        CHECK_FALSE(fixture.play->ReadWorldUiPointer(2));
        const auto wrongDevice =
            fixture.play->ReadControllerPointer(sources.Scope(), {hand, selection, pointer.pose, pointer.ray, pointer.minimumConfidence});
        REQUIRE(wrongDevice.HasError());
        CHECK(wrongDevice.ErrorValue().code.Value() == XR::XRErrors::OperationUnavailable.code.Value());
        const Input::ActionId foreignAction{"unregistered"};
        const auto wrongAction = fixture.play->ReadControllerPointer(sources.Scope(), {controller, foreignAction, pointer.pose, pointer.ray,
                                                                                       pointer.minimumConfidence});
        REQUIRE(wrongAction.HasError());
        CHECK(wrongAction.ErrorValue().code.Value() == XR::XRErrors::OperationUnsupported.code.Value());
        {
            const auto modal = fixture.router.PushContext(Input::InputContextId{"test-modal"}, Input::InputContextKind::ModalRoot);
            CHECK_FALSE(fixture.play->ReadWorldUiPointer(player));
            const auto blocked = fixture.play->ReadControllerPointer(sources.Scope(), pointer);
            REQUIRE(blocked.HasError());
            CHECK(blocked.ErrorValue().code.Value() == XR::XRErrors::OperationUnavailable.code.Value());
        }
        CHECK(fixture.play->ReadControllerPointer(sources.Scope(), pointer).HasError());
        CHECK(fixture.script.actions.syncs == syncs);
        fixture.play->SetCaptureClock({});
        sample();
        CHECK(fixture.play->ReadWorldUiPointer(player));

        const auto beforeReassignment = RequireValue(fixture.play->ReadInteractionSources(player));
        const auto continuedListening = fixture.play->ReadListeningScope(player);
        REQUIRE(continuedListening);
        CHECK(listening->SharesLineage(*continuedListening));
        CHECK_FALSE(beforeReassignment.PoseCaptureTime());
        fixture.router.AssignKeyboardMouse(player + 1);
        const auto reassigned = fixture.play->ReadInspection();
        CHECK(reassigned.status == Editor::EditorXrInspectionStatus::WaitingForSample);
        CHECK(reassigned.trackingRevision == 0);
        CHECK(reassigned.actionCount == 0);
        const auto staleAssignment = fixture.play->ReadInteractionCandidates(beforeReassignment.Scope(), probes);
        REQUIRE(staleAssignment.HasError());
        CHECK(staleAssignment.ErrorValue().code.Value() == XR::XRErrors::TrackingSnapshotStale.code.Value());
        CHECK(fixture.play->ReadInteractionSources(player).HasError());
        CHECK_FALSE(fixture.play->ReadListeningScope(player));
        CHECK_FALSE(fixture.play->ReadWorldUiPointer(player));

        fixture.script.actions.sample.boolean = XR_FALSE;
        sample();
        const auto newer = RequireValue(fixture.play->ReadInteractionSources(player));
        CHECK(newer.Scope().cutoff.tracking > sources.Scope().cutoff.tracking);
        CHECK(newer.Scope().assignmentRevision != beforeReassignment.Scope().assignmentRevision);
        CHECK_FALSE(RequireValue(fixture.play->ReadControllerPointer(newer.Scope(), pointer)).selectDown);
        CHECK(fixture.play->ReadControllerPointer(sources.Scope(), pointer).HasError());
        const auto stale = fixture.play->ReadInteractionCandidates(sources.Scope(), probes);
        REQUIRE(stale.HasError());
        CHECK(stale.ErrorValue().code.Value() == XR::XRErrors::TrackingSnapshotStale.code.Value());
        auto character = Character::TestDetail::SpawnedActiveWorldWithController();
        const auto authority = RequireValue(character.world->IssueCapability());
        bool observedLocomotion{};
        observed->onFixed = [&](const Runtime::FixedStepContext &step) {
            const auto live = RequireValue(fixture.play->ReadInteractionSources(player));
            const auto evidence = RequireValue(fixture.play->ReadLocomotionEvidence(live.Scope(), step));
            CHECK(evidence.scope == live.Scope());
            CHECK(evidence.fixedTick == step.simulationTick);
            CHECK(evidence.fixedAttempt == step.attemptNumber);
            CHECK(XR::DescribeXRInteractionCutoff(evidence.tracking) == live.Scope().cutoff);
            CHECK_FALSE(evidence.comfort.reducedMotion);
            CHECK(evidence.assignmentRevision != 0);
            XR::XRCharacterLocomotionAdapter unbound;
            const auto rejected = fixture.play->SubmitLocomotionFrame(live.Scope(), unbound, {}, step);
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == XR::XRErrors::IdentityStale.code.Value());
            auto adapter = RequireValue(
                XR::XRCharacterLocomotionAdapter::CreateForFixedStep({fixture.scheduler->DispatchSource(), live.Scope().cutoff.session,
                                                                      player, evidence.assignmentRevision, character.controller, 4.0F},
                                                                     authority, step));
            const auto neutral = RequireValue(fixture.play->SubmitLocomotionFrame(live.Scope(), adapter, {}, step));
            CHECK_FALSE(neutral.command);
            CHECK_FALSE(neutral.comfort);
            CHECK(fixture.play->SubmitLocomotionFrame(sources.Scope(), adapter, {}, step).HasError());
            CHECK(fixture.play->ReadLocomotionEvidence(sources.Scope(), step).HasError());
            {
                const auto modal =
                    fixture.router.PushContext(Input::InputContextId{"locomotion-modal"}, Input::InputContextKind::ModalRoot);
                const auto blocked = fixture.play->ReadLocomotionEvidence(live.Scope(), step);
                REQUIRE(blocked.HasError());
                CHECK(blocked.ErrorValue().code.Value() == XR::XRErrors::OperationUnavailable.code.Value());
            }
            CHECK(fixture.play->ReadLocomotionEvidence(live.Scope(), step).HasError());
            observedLocomotion = true;
        };
        fixture.schedulerClock.Advance(Duration::FromMilliseconds(10));
        sample();
        CHECK(observedLocomotion);
        bool resumedLocomotion{};
        observed->onFixed = [&](const Runtime::FixedStepContext &step) {
            const auto live = RequireValue(fixture.play->ReadInteractionSources(player));
            CHECK(fixture.play->ReadLocomotionEvidence(live.Scope(), step).HasValue());
            resumedLocomotion = true;
        };
        fixture.schedulerClock.Advance(Duration::FromMilliseconds(10));
        sample();
        CHECK(resumedLocomotion);
        observed->onFixed = {};
        fixture.script.actions.sample.active = XR_FALSE;
        sample();
        const auto inactive = RequireValue(fixture.play->ReadInteractionSources(player));
        CHECK(fixture.play->ReadControllerPointer(inactive.Scope(), pointer).HasError());
        fixture.script.events.Push(XR_SESSION_STATE_VISIBLE);
        RequireValue(fixture.play->PollEvents());
        CHECK(fixture.play->ReadInteractionSources(player).HasError());
        CHECK_FALSE(fixture.play->ReadWorldUiPointer(player));
        CHECK(fixture.play->ReadInteractionCandidates(newer.Scope(), probes).HasError());
        CHECK(fixture.play->ReadControllerPointer(inactive.Scope(), pointer).HasError());
        fixture.scheduler->Shutdown();
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
        CHECK(fixture.play->ReadInteractionCandidates(newer.Scope(), probes).HasError());
    }

    TEST_CASE("Play retirement during hand classification rejects the revoked Input cutoff", "[xr][application][play][hands]") {
        using enum XR::XRProjectFeaturePolicy;

        struct RetiringPolicy final : XR::IXRHandGesturePolicy {
            Host::OpenXRPlayHost *play{};
            XR::XRContactPinchGesturePolicy pinch;

            std::optional<std::pair<XR::XRHandGestureKind, XR::XRTrackingConfidence>> Classify(
                const std::span<const XR::XRHandJointRecord> joints) const noexcept override {
                if (play)
                    play->RevokeInput();
                return pinch.Classify(joints);
            }
        } policy;

        ApplicationFixture fixture{true,        5,     Unrequested, OptionalDisable, Unrequested, false, std::nullopt,
                                   Unrequested, false, {},          &policy};
        auto scene = PublishPlay(fixture);
        auto cutoff = std::make_unique<AppInputSample>(*fixture.play);
        auto *observed = cutoff.get();
        RequireValue(fixture.scheduler->AddParticipant(std::move(cutoff)));
        RequireValue(fixture.scheduler->Startup());
        RequireValue(fixture.scheduler->RunFrame());
        REQUIRE(observed->result);
        RequireValue(*observed->result);
        REQUIRE(fixture.play->ReadHandGestures().Candidates().size() == 1);

        policy.play = fixture.play.get();
        RequireValue(fixture.scheduler->RunFrame());
        REQUIRE(observed->result);
        REQUIRE(observed->result->HasError());
        CHECK(observed->result->ErrorValue().code.Value() == XR::XRErrors::TrackingSnapshotStale.code.Value());
        CHECK(fixture.play->ReadHandGestures().Candidates().empty());

        fixture.scheduler->Shutdown();
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("Real installed Play samples bounded hands before Input and revokes candidates on focus or invalid evidence",
              "[xr][application][play][hands]") {
        using enum XR::XRProjectFeaturePolicy;
        ApplicationFixture fixture{true, 5, Unrequested, OptionalDisable};
        enum class Outcome {
            FocusLoss,
            Malformed,
            Replacement,
            PartialCreate,
            LocateUnavailable,
            Unsupported
        };
        auto outcome = Outcome::FocusLoss;
        SECTION("partial tracker creation falls back without retaining either native handle") {
            fixture.script.hands.failRight = true;
            outcome = Outcome::PartialCreate;
        }
        SECTION("missing native locate dispatch falls back without leaving trackers or stopping the baseline session") {
            fixture.script.hands.failLocateLookup = true;
            outcome = Outcome::LocateUnavailable;
        }
        SECTION("discovered extension on an unsupported system falls back") {
            fixture.script.census.handsSupported = false;
            outcome = Outcome::Unsupported;
        }
        SECTION("native loss of focus clears candidates without another locate") {}
        SECTION("later malformed joint count revokes") {
            outcome = Outcome::Malformed;
        }
        SECTION("session loss cancels hand evidence and permits a fresh tracker pair") {
            outcome = Outcome::Replacement;
        }
        using Editor::EditorXrInspectionStatus;
        auto scene = PublishPlay(fixture);
        const auto waiting = fixture.play->ReadInspection();
        CHECK(waiting.status == EditorXrInspectionStatus::WaitingForSample);
        CHECK(waiting.focused);
        CHECK(waiting.sessionGeneration > 0);
        CHECK(waiting.capabilityRevision > 0);
        CHECK(waiting.trackingRevision == 0);
        auto cutoff = std::make_unique<AppInputSample>(*fixture.play);
        auto *observed = cutoff.get();
        REQUIRE(fixture.scheduler->AddParticipant(std::move(cutoff)).HasValue());
        REQUIRE(fixture.scheduler->Startup().HasValue());
        REQUIRE(fixture.scheduler->RunFrame().HasValue());
        REQUIRE(observed->result.has_value());
        INFO((observed->result->HasError() ? OpenXRProduct::ErrorText(observed->result->ErrorValue()) : "Input cutoff committed"));
        REQUIRE(observed->result->HasValue());
        const auto handGestures = fixture.play->ReadHandGestures();
        const auto nativeCalls = fixture.script.native.calls.size();
        const auto handLocates = fixture.script.hands.locates;
        const auto inspection = fixture.play->ReadInspection();
        CHECK(fixture.script.native.calls.size() == nativeCalls);
        CHECK(fixture.script.hands.locates == handLocates);
        CHECK(inspection.status == EditorXrInspectionStatus::Current);
        CHECK(inspection.privacy == Editor::EditorXrInspectionPrivacy::Redacted);
        CHECK(inspection.trackingRevision > 0);
        CHECK(inspection.originRevision > 0);
        CHECK(inspection.bindingRevision > 0);
        CHECK(inspection.sampleNanoseconds > 0);
        CHECK(inspection.sessionGeneration == waiting.sessionGeneration);
        CHECK(inspection.spaces[static_cast<std::size_t>(XR::XRSpaceKind::View)] > 0);
        CHECK(inspection.deviceCount > 0);
        CHECK(fixture.script.hands.locateLookups == (outcome == Outcome::Unsupported ? 0 : 1));
        if (outcome != Outcome::Unsupported && outcome != Outcome::PartialCreate && outcome != Outcome::LocateUnavailable) {
            REQUIRE(handGestures.Candidates().size() == 1);
            CHECK(handGestures.Candidates().front().hand == XR::XRHandedness::Left);
            CHECK(handGestures.Candidates().front().kind == XR::XRHandGestureKind::Pinch);
            CHECK(handGestures.Candidates().front().confidence == XR::XRTrackingConfidence::High);
            CHECK(fixture.script.hands.locates == 2);
            CHECK(inspection.hands[0].validity.position[2] == XR::XRHandTrackingHardLimits::JointsPerHand);
            CHECK(inspection.hands[0].validity.confidence[2] == XR::XRHandTrackingHardLimits::JointsPerHand);
            CHECK(inspection.hands[1].validity.position[2] == 0);
            CHECK(inspection.hands[0].generation > 0);
            CHECK(inspection.hands[0].state == XR::XRTrackedDeviceState::Tracked);
            CHECK_FALSE(inspection.hands[1].state.has_value());
            if (outcome == Outcome::FocusLoss) {
                fixture.script.events.Push(XR_SESSION_STATE_VISIBLE);
                REQUIRE(fixture.play->PollEvents().HasValue());
                CHECK(fixture.play->ReadHandGestures().Candidates().empty());
                const auto unfocused = fixture.play->ReadInspection();
                CHECK(unfocused.status == EditorXrInspectionStatus::Unfocused);
                CHECK(unfocused.trackingRevision == 0);
                CHECK(unfocused.hands[0].validity.position[2] == 0);
                REQUIRE(fixture.scheduler->RunFrame().HasValue());
                CHECK(fixture.script.hands.locates == 2);
            } else if (outcome == Outcome::Malformed) {
                fixture.script.hands.malformed = true;
                REQUIRE(fixture.scheduler->RunFrame().HasValue());
                REQUIRE(observed->result->HasValue());
                CHECK(fixture.play->ReadInspection().trackingRevision > inspection.trackingRevision);
                CHECK(fixture.play->ReadInspection().hands[0].validity.position[2] == 0);
                CHECK(fixture.play->ReadHandGestures().Candidates().empty());
            } else {
                fixture.script.events.pollResult = XR_ERROR_SESSION_LOST;
                REQUIRE(fixture.play->PollEvents().HasValue());
                CHECK(fixture.play->ReadHandGestures().Candidates().empty());
                const auto lost = fixture.play->ReadInspection();
                CHECK(lost.status == EditorXrInspectionStatus::Stale);
                CHECK(lost.trackingRevision == 0);
                REQUIRE(fixture.play->PollEvents().HasValue());
                CHECK_FALSE(fixture.script.hands.live[0]);
                CHECK_FALSE(fixture.script.hands.live[1]);
                REQUIRE(fixture.scheduler->RunFrame().HasValue());  // Canonical Input retirement precedes new reservations.
                fixture.script.events.pollResult = XR_SUCCESS;
                auto next = RequireValue(Runtime::RuntimeScene::Create(fixture.definition, {2}));
                auto participant = fixture.play->MakeSceneParticipant();
                auto replacement = RequireValue(participant->Prepare(fixture.definition, next->View()));
                REQUIRE(replacement->ValidatePublication().HasValue());
                replacement->Publish();
                scene->Shutdown();
                CHECK(fixture.play->UsesXrScene());
                const auto nextInspection = fixture.play->ReadInspection();
                CHECK(nextInspection.sessionGeneration > inspection.sessionGeneration);
                CHECK(nextInspection.trackingRevision == 0);
                CHECK(fixture.script.hands.live[0]);
                CHECK(fixture.script.hands.live[1]);
                CHECK(fixture.script.hands.locateLookups == 2);
                CHECK(fixture.play->ReadHandGestures().Candidates().empty());
                replacement->Shutdown();
            }
        } else {
            CHECK(handGestures.Candidates().empty());
            CHECK(fixture.script.hands.locates == 0);
            CHECK(fixture.script.actions.syncs == 1);
            CHECK_FALSE(fixture.script.hands.live[0]);
            CHECK_FALSE(fixture.script.hands.live[1]);
        }
        fixture.scheduler->Shutdown();
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("Installed XR inspection distinguishes hand policy from missing system support", "[xr][application][play][hands][fallback]") {
        using enum XR::XRProjectFeaturePolicy;
        const bool disabled = GENERATE(false, true);
        ApplicationFixture fixture{true, 5, Unrequested, disabled ? Disabled : OptionalDisable};
        fixture.script.census.handsSupported = disabled;
        auto scene = PublishPlay(fixture);
        const auto expected = disabled ? XR::XRCapabilityState::DisabledByPolicy : XR::XRCapabilityState::Unsupported;
        const auto inspect = [&](const Editor::EditorXrInspectionStatus status) {
            const auto report = fixture.play->ReadInspection();
            CHECK(report.status == status);
            const auto hand =
                std::ranges::find(report.capabilities, XR::XRCapability::HandTracking, &Editor::EditorXrInspectionCapability::kind);
            REQUIRE(hand != report.capabilities.end());
            CHECK(hand->observed == expected);
        };
        inspect(Editor::EditorXrInspectionStatus::WaitingForSample);
        auto cutoff = std::make_unique<AppInputSample>(*fixture.play);
        const auto *observed = cutoff.get();
        RequireValue(fixture.scheduler->AddParticipant(std::move(cutoff)));
        RequireValue(fixture.scheduler->Startup());
        RequireValue(fixture.scheduler->RunFrame());
        REQUIRE(observed->result);
        RequireValue(*observed->result);
        inspect(Editor::EditorXrInspectionStatus::Current);
        CHECK(fixture.script.actions.syncs == 1);
        CHECK(fixture.script.hands.locateLookups == 0);
        CHECK(fixture.script.hands.locates == 0);
        fixture.scheduler->Shutdown();
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("Installed XR Play separates optional hand outages from the exact held controller action",
              "[xr][application][play][hands][fallback]") {
        using enum XR::XRProjectFeaturePolicy;
        enum class HandFault {
            Inactive,
            Malformed,
            Denial,
            UnsupportedDispatch,
            SessionLoss,
            RequiredMalformed
        };
        using enum HandFault;
        const auto fault = GENERATE(Inactive, Malformed, Denial, UnsupportedDispatch, SessionLoss, RequiredMalformed);
        auto document = OpenXRProduct::Json::parse(OpenXRProduct::InstalledProductFixture::BindingDocument());
        document["poses"].push_back({{"profile", 1},
                                     {"set", 1},
                                     {"role", static_cast<unsigned>(XR::XRTrackedDeviceRole::LeftController)},
                                     {"kind", static_cast<unsigned>(XR::XRTrackedPoseKind::Grip)},
                                     {"path", "/user/hand/left/input/grip/pose"},
                                     {"label", "Grip"}});
        ApplicationFixture fixture{true,        6,     Unrequested,    fault == RequiredMalformed ? Required : OptionalDisable,
                                   Unrequested, false, document.dump()};
        fixture.script.actions.tracking.enabled = true;
        constexpr Input::PlayerId player = 7;
        auto scene = PublishPlay(fixture, player);
        auto cutoff = std::make_unique<AppInputSample>(*fixture.play);
        auto *observed = cutoff.get();
        REQUIRE(fixture.scheduler->AddParticipant(std::move(cutoff)).HasValue());
        RequireValue(fixture.scheduler->Startup());
        const auto readAction = [&] {
            return fixture.router.ReadAction(fixture.inputContext, Input::ActionId{"select"}, player);
        };
        const auto runCutoff = [&] {
            RequireValue(fixture.scheduler->RunFrame());
            REQUIRE(observed->result.has_value());
        };
        runCutoff();
        RequireValue(*observed->result);
        REQUIRE(readAction().down);
        REQUIRE(fixture.play->ReadHandGestures().Candidates().size() == 1);
        const auto first = fixture.play->ReadInspection().trackingRevision;

        auto expected = XR::XRCapabilityState::Incompatible;
        auto &hands = fixture.script.hands;
        switch (fault) {
            case Inactive:
                hands.leftActive = false;
                expected = XR::XRCapabilityState::TemporarilyUnavailable;
                break;
            case Malformed:
            case RequiredMalformed:
                hands.malformed = true;
                break;
            case Denial:
                hands.rightLocateResult = XR_ERROR_PERMISSION_INSUFFICIENT;
                expected = XR::XRCapabilityState::Denied;
                break;
            case UnsupportedDispatch:
                hands.rightLocateResult = XR_ERROR_FUNCTION_UNSUPPORTED;
                expected = XR::XRCapabilityState::Unsupported;
                break;
            case SessionLoss:
                hands.rightLocateResult = XR_SESSION_LOSS_PENDING;
                break;
        }
        runCutoff();
        CHECK(fixture.play->ReadHandGestures().Candidates().empty());
        if (fault == SessionLoss || fault == RequiredMalformed) {
            REQUIRE(observed->result->HasError());
            const auto &error = fault == SessionLoss ? XR::XRErrors::RuntimeUnavailable : XR::XRErrors::TrackingSnapshotInvalid;
            CHECK(observed->result->ErrorValue().code.Value() == error.code.Value());
            CHECK_FALSE(readAction().down);
            CHECK(fixture.play->ReadInspection().trackingRevision == 0);
        } else {
            RequireValue(*observed->result);
            CHECK(readAction().down);
            CHECK_FALSE(readAction().pressed);
            const auto after = fixture.play->ReadInspection();
            CHECK(after.trackingRevision > first);
            CHECK(after.hands[0].validity.position[2] == 0);
            const auto hand =
                std::ranges::find(after.capabilities, XR::XRCapability::HandTracking, &Editor::EditorXrInspectionCapability::kind);
            REQUIRE(hand != after.capabilities.end());
            CHECK(hand->observed == expected);
            CHECK(hand->decision == XR::XRFeatureDecisionState::OptionalEnabled);

            const auto priorLocates = hands.locates;
            hands.malformed = false;
            hands.leftActive = true;
            hands.rightLocateResult = XR_SUCCESS;
            runCutoff();
            RequireValue(*observed->result);
            CHECK(readAction().down);
            const bool blocked = fault == Denial || fault == UnsupportedDispatch;
            CHECK(hands.locates == priorLocates + (blocked ? 0 : 2));
            CHECK(fixture.play->ReadHandGestures().Candidates().size() == (blocked ? 0 : 1));
        }
        fixture.scheduler->Shutdown();
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
        CHECK_FALSE(hands.live[0]);
        CHECK_FALSE(hands.live[1]);
    }

    TEST_CASE("Installed XR Play preserves articulated fingertip tracking through palm occlusion",
              "[xr][application][play][hands][partial-joints]") {
        using enum XR::XRHandJoint;
        using XR::XRProjectFeaturePolicy::OptionalDisable;
        using XR::XRProjectFeaturePolicy::Unrequested;
        auto document = OpenXRProduct::Json::parse(OpenXRProduct::InstalledProductFixture::BindingDocument());
        document["poses"].push_back({{"profile", 1},
                                     {"set", 1},
                                     {"role", static_cast<unsigned>(XR::XRTrackedDeviceRole::LeftController)},
                                     {"kind", static_cast<unsigned>(XR::XRTrackedPoseKind::Grip)},
                                     {"path", "/user/hand/left/input/grip/pose"},
                                     {"label", "Grip"}});
        ApplicationFixture fixture{true, 6, Unrequested, OptionalDisable, Unrequested, false, document.dump()};
        fixture.script.actions.tracking.enabled = true;
        const auto mask = [](const XR::XRHandJoint joint) {
            return std::uint32_t{1} << static_cast<unsigned>(joint);
        };
        auto &hands = fixture.script.hands;
        constexpr Input::PlayerId player = 7;
        auto scene = PublishPlay(fixture, player);
        auto cutoff = std::make_unique<AppInputSample>(*fixture.play);
        const auto *observed = cutoff.get();
        REQUIRE(fixture.scheduler->AddParticipant(std::move(cutoff)).HasValue());
        RequireValue(fixture.scheduler->Startup());
        const auto runCutoff = [&](bool first = false) {
            RequireValue(fixture.scheduler->RunFrame());
            REQUIRE(observed->result.has_value());
            RequireValue(*observed->result);
            const auto select = fixture.router.ReadAction(fixture.inputContext, Input::ActionId{"select"}, player);
            CHECK(select.down);
            CHECK(select.pressed == first);
            CHECK_FALSE(select.released);
        };
        const auto pinchDevice = [&] {
            const auto gestures = fixture.play->ReadHandGestures();
            REQUIRE(gestures.Candidates().size() == 1);
            CHECK(gestures.Candidates()[0].kind == XR::XRHandGestureKind::Pinch);
            CHECK(gestures.Candidates()[0].hand == XR::XRHandedness::Left);
            return gestures.Candidates()[0].device;
        };
        const auto validateJoint = [&](const XR::XRDeviceId &device, XR::XRHandJoint joint, bool present) {
            const auto sources = RequireValue(fixture.play->ReadInteractionSources(player));
            const std::array probes{XR::XRInteractionProbe{device, joint, XR::XRInteractionDirectProbe{}, XR::XRTrackingConfidence::High}};
            const auto captured = fixture.play->ReadInteractionCandidates(sources.Scope(), probes);
            if (present)
                CHECK(RequireValue(captured).Candidates().size() == 1);
            else {
                REQUIRE(captured.HasError());
                CHECK(captured.ErrorValue().code.Value() == XR::XRErrors::OperationUnavailable.code.Value());
            }
        };

        hands.leftJointMask = mask(ThumbTip) | mask(IndexTip);
        runCutoff(true);
        const auto device = pinchDevice();
        const auto initial = fixture.play->ReadInspection();
        const auto hand =
            std::ranges::find(initial.capabilities, XR::XRCapability::HandTracking, &Editor::EditorXrInspectionCapability::kind);
        REQUIRE(hand != initial.capabilities.end());
        CHECK(hand->observed == XR::XRCapabilityState::Available);
        CHECK(initial.hands[0].validity.position[2] == 2);
        validateJoint(device, IndexTip, true);
        validateJoint(device, Palm, false);

        hands.leftJointMask |= mask(Palm);
        runCutoff();
        CHECK(pinchDevice() == device);
        validateJoint(device, Palm, true);
        hands.leftJointMask = mask(IndexTip);
        runCutoff();
        CHECK(fixture.play->ReadHandGestures().Candidates().empty());
        validateJoint(device, IndexTip, true);
        validateJoint(device, Palm, false);

        hands.leftActive = false;
        runCutoff();
        CHECK(fixture.play->ReadHandGestures().Candidates().empty());
        const auto lost = fixture.play->ReadInspection();
        CHECK(lost.hands[0].state == XR::XRTrackedDeviceState::TrackingLost);
        CHECK(lost.hands[0].generation == device.slot.generation);
        CHECK(lost.hands[0].validity.position[2] == 0);

        hands.leftActive = true;
        hands.leftJointMask = mask(ThumbTip) | mask(IndexTip);
        runCutoff();
        CHECK(pinchDevice() == device);
        CHECK(fixture.play->ReadInspection().trackingRevision > lost.trackingRevision);
        fixture.scheduler->Shutdown();
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
        CHECK_FALSE(hands.live[0]);
        CHECK_FALSE(hands.live[1]);
    }

    TEST_CASE("Signed Play observes a tracked native reference only for its exact render frame and generation",
              "[xr][application][play][spaces]") {
        const bool fullyTracked = GENERATE(true, false);
        ApplicationFixture fixture{true};
        if (!fullyTracked)
            fixture.script.actions.tracking.flags = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
        auto scene = PublishPlay(fixture);
        const auto session = *fixture.session->RetainedSession();
        fixture.script.clock.sample = 1;
        CHECK(fixture.play->ReadTrackedReference(session, 1).HasError());
        REQUIRE(RequireValue(fixture.play->PrepareRenderFrame(1)));
        const auto observed = fixture.play->ReadTrackedReference(session, 1);
        if (fullyTracked) {
            REQUIRE(observed.HasValue());
            CHECK(observed.Value().frame.session == session);
            CHECK(observed.Value().referenceToWorld.Source() == RequireValue(fixture.play->ReadReferences(session)).local);
            CHECK(observed.Value().referenceToWorld.Target() == RequireValue(fixture.session->WorldSpace(session)));
            CHECK(observed.Value().referenceToWorld.Purpose() == XR::XRPosePurpose::PresentationPrediction);
            CHECK(observed.Value().referenceToWorld.Time().renderPrediction.has_value());
        } else {
            REQUIRE(observed.HasError());
            CHECK(observed.ErrorValue().code.Value() == XR::XRErrors::OperationUnavailable.code.Value());
        }
        CHECK(fixture.play->ReadTrackedReference(session, 2).HasError());

        XrEventDataReferenceSpaceChangePending change{XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING};
        change.session = fixture.script.events.session;
        change.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
        change.changeTime = fixture.script.clock.sample + 100;
        fixture.script.events.referenceChange = change;
        REQUIRE(fixture.play->PollEvents().HasValue());
        CHECK(fixture.play->ReadTrackedReference(session, 1).HasError());
        CHECK_FALSE(fixture.play->UsesXrScene());
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("Installed XR Play moves the tracked view and controller ray with the committed Character",
              "[xr][application][play][locomotion]") {
        using namespace Character::TestDetail;
        using enum XR::XRProjectFeaturePolicy;
        enum class TranslationMode {
            Stick,
            ArmSwing,
            RoomScale
        };
        const auto mode = GENERATE(TranslationMode::Stick, TranslationMode::ArmSwing, TranslationMode::RoomScale);
        const bool armSwing = mode == TranslationMode::ArmSwing;
        const bool roomScale = mode == TranslationMode::RoomScale;
        CAPTURE(armSwing, roomScale);

        auto document = OpenXRProduct::Json::parse(OpenXRProduct::InstalledProductFixture::BindingDocument());
        auto &route = document["locomotion"];
        route = {{"actor", 17}, {"speedMetersPerSecond", 2.5}};
        const auto pose = [&](XR::XRTrackedDeviceRole role, XR::XRTrackedPoseKind kind, const char *path, const char *label) {
            document["poses"].push_back({{"profile", 1},
                                         {"set", 1},
                                         {"role", static_cast<unsigned>(role)},
                                         {"kind", static_cast<unsigned>(kind)},
                                         {"path", path},
                                         {"label", label}});
        };
        const auto leftController = XR::XRTrackedDeviceRole::LeftController;
        const auto rightController = XR::XRTrackedDeviceRole::RightController;
        if (armSwing) {
            route["armSwing"] = {{"gain", 1.25}, {"maximumTrackingGapMilliseconds", 120}};
            pose(leftController, XR::XRTrackedPoseKind::Grip, "/user/hand/left/input/grip/pose", "Grip");
            pose(rightController, XR::XRTrackedPoseKind::Grip, "/user/hand/right/input/grip/pose", "Grip");
        } else {
            if (roomScale) {
                route["roomScale"] = {{"maximumSampleDistanceMeters", 0.4}, {"maximumTrackingGapMilliseconds", 120}};
                route["snapTurn"] = {{"action", "select"}, {"angleRadians", 0.5}, {"engage", 0.7}, {"release", 0.2}};
                const auto scalar = static_cast<unsigned>(Input::ActionValueType::Axis1D);
                document["actions"][0]["type"] = scalar;
                document["controls"][0]["type"] = scalar;
                document["controls"][0]["path"] = "/user/hand/left/input/thumbstick/x";
            } else {
                route["moveAction"] = "select";
                route["deadZone"] = 0.1;
                const auto axis = static_cast<unsigned>(Input::ActionValueType::Axis2D);
                document["actions"][0]["type"] = axis;
                document["controls"][0]["type"] = axis;
                document["controls"][0]["path"] = "/user/hand/left/input/thumbstick";
            }
            pose(leftController, XR::XRTrackedPoseKind::Aim, "/user/hand/left/input/aim/pose", "Aim");
        }
        ApplicationFixture fixture{true, armSwing ? 9 : 6, Unrequested, Unrequested, Unrequested, false, document.dump()};
        const auto cooked = ApplicationVulkanFixture::CookComfort();
        const auto reflection = RequireValue(Render::EncodeReflectedShaderArtifact(cooked.reflected));
        INFO("Prepare the exact comfort shader and resources.");
        RequireValue(fixture.viewport->PrepareXrComfortProgram(
            RequireValue(Editor::LoadEditorVulkanXrComfortCook(cooked.compiled.payload, reflection))));
        auto &commands = fixture.vulkan->native.encoded;
        commands.alternateIndexCount = 3;
        auto &script = fixture.script.actions;
        script.tracking.enabled = true;
        if (armSwing) {
            script.tracking.suggestedPoseBindings = 2;
            script.tracking.pairedGripPositions.emplace(std::array{script.tracking.locatedPosition, script.tracking.locatedPosition});
        } else if (roomScale) {
            script.tracking.headPosition = script.tracking.locatedPosition;
            script.sample.expectedType = XR_ACTION_TYPE_FLOAT_INPUT;
            script.sample.scalar = 0.0F;
        } else {
            script.sample.expectedType = XR_ACTION_TYPE_VECTOR2F_INPUT;
            script.sample.vector = {};
        }
        constexpr Input::PlayerId player = 7;
        auto scene = [&] {
            INFO("activate the signed locomotion route");
            return PublishPlay(fixture, player);
        }();
        auto character = SpawnedActiveWorldWithController();
        const auto runtime = fixture.scene->View().RuntimeId();
        const auto initial = RequireValue(character.world->ControllerTransform(character.controller));

        auto input = std::make_unique<AppInputSample>(*fixture.play);
        auto *observed = input.get();
        CommandTrace movement;
        observed->onFixed = [&](const Runtime::FixedStepContext &step) {
            movement = {};
            CAPTURE(step.simulationTick);
            {
                INFO("stage the XR Character command");
                RequireValue(StageTestLocomotion(*fixture.play, runtime, character.controller, *character.world, step));
            }
            {
                INFO("advance the Character owner");
                RequireValue(character.world->AdvanceFixedTick(FixedTick(step.simulationTick, movement.Observer())));
            }
            PublishTestLocomotion(*fixture.play, runtime, character.controller, *character.world, step);
        };
        observed->onCommit = [&](const Runtime::FixedStepContext &step) noexcept {
            auto forged = step;
            ++forged.attemptNumber;
            PublishTestLocomotion(*fixture.play, runtime, character.controller, *character.world, forged);
            PublishTestLocomotion(*fixture.play, runtime, character.controller, *character.world, step);
        };
        RequireValue(fixture.scheduler->AddParticipant(std::move(input)));
        RequireValue(fixture.scheduler->Startup());
        fixture.script.clock.sample = 1;
        const auto sample = [&] {
            fixture.script.clock.sample += 1'000'000;
            CAPTURE(fixture.script.clock.sample);
            {
                INFO("run the scheduler frame");
                RequireValue(fixture.scheduler->RunFrame());
            }
            REQUIRE(observed->result);
            INFO("commit the XR Input publication");
            RequireValue(*observed->result);
        };
        const auto readRay = [&] {
            const auto sources = RequireValue(fixture.play->ReadInteractionSources(player));
            const auto devices = sources.Devices();
            const auto left = std::ranges::find(devices, leftController, &XR::XRTrackedDeviceRecord::role);
            REQUIRE(left != devices.end());
            const auto kind = armSwing ? XR::XRControllerInteractionPose::Grip : XR::XRControllerInteractionPose::Aim;
            const std::array probes{
                XR::XRInteractionProbe{left->id, kind, XR::XRInteractionRayProbe{{0, 0, -1}, 6}, XR::XRTrackingConfidence::High}};
            const auto candidates = RequireValue(fixture.play->ReadInteractionCandidates(sources.Scope(), probes));
            REQUIRE(candidates.Candidates().size() == 1);
            return std::get<Math::Ray>(candidates.Candidates().front().shape);
        };

        sample();
        const auto baseRay = readRay();
        const auto session = *fixture.session->RetainedSession();
        REQUIRE(RequireValue(fixture.play->PrepareRenderFrame(1)));
        const auto baseReference = RequireValue(fixture.play->ReadTrackedReference(session, 1));
        RequireValue(fixture.play->FinishGui(false));
        RequireValue(fixture.play->ProgressRenderTail());
        fixture.script.frames.prediction += 1'000'000;
        fixture.schedulerClock.Advance(Duration::FromMilliseconds(10));
        sample();  // Establishes the neutral policy baseline.
        constexpr float swingDistance = 0.05F;
        if (armSwing) {
            auto &grips = *script.tracking.pairedGripPositions;
            grips[0].z += swingDistance;
            grips[1].z -= swingDistance;
        } else if (roomScale) {
            script.tracking.headPosition->z -= swingDistance;
        } else {
            script.sample.vector = {0.0F, 1.0F};
        }
        std::uint64_t comfortFrame{};
        observed->onRender = [&](const Runtime::FrameContext &context) {
            comfortFrame = context.frameNumber;
            const auto first = commands.renderingCalls.size();
            REQUIRE(RequireValue(fixture.play->PrepareRenderFrame(context)));
            auto frame = RequireValue(fixture.frontend->BeginFrame({comfortFrame, {8, 8}}));
            RequireValue(fixture.play->ExecuteRenderFrame(frame, {}));
            RequireValue(fixture.play->FinishGui(true));
            RequireValue(frame.Present());
            fixture.vulkan->native.commandState.state.Complete();
            RequireValue(fixture.play->ProgressRenderTail());
            CHECK(fixture.script.frames.layers == 1);

            const auto &writes = fixture.vulkan->port.comfortUniformWrites;
            REQUIRE(writes.size() == 2);
            CHECK(writes[0] == writes[1]);
            CHECK(writes[0][2] > 0.0F);
            CHECK(writes[0][3] > 0.0F);
            if (roomScale)
                CHECK(writes[0][4] == 0.0F);
            else
                CHECK(writes[0][4] > 0.0F);
            CHECK(writes[0][4] <= static_cast<float>(ApplicationFixture::VignettePercent) / 100.0F);
            const auto isOverlay = [](const auto &call) {
                return !call.depth && call.colors == 1 && call.colorLoad == VK_ATTACHMENT_LOAD_OP_LOAD;
            };
            const auto passes = std::span{commands.renderingCalls}.subspan(first);
            REQUIRE(passes.size() >= 2);
            CHECK(std::ranges::count_if(passes, isOverlay) == 2);
            CHECK(isOverlay(passes[passes.size() - 2]));
            CHECK(isOverlay(passes.back()));
            CHECK(passes[passes.size() - 2].colorView != passes.back().colorView);
        };
        fixture.schedulerClock.Advance(Duration::FromMilliseconds(10));
        sample();
        observed->onRender = {};
        REQUIRE(comfortFrame > 0);
        fixture.script.frames.prediction += 1'000'000;
        REQUIRE(movement.movementCount == 1);
        REQUIRE(movement.movements.front().desiredVelocityMetersPerSecond);
        CHECK(movement.movements.front().desiredVelocityMetersPerSecond->z < 0.0F);
        const auto final = RequireValue(character.world->ControllerTransform(character.controller));
        const auto displacement = final.position - initial.position;
        REQUIRE(displacement.z < 0.0F);
        sample();  // The next Input cutoff observes the committed Character placement.
        const auto virtualDisplacement = roomScale ? 0.0F : displacement.z;
        CHECK(readRay().origin.z == Catch::Approx(baseRay.origin.z + virtualDisplacement + (armSwing ? swingDistance : 0.0F)));

        REQUIRE(RequireValue(fixture.play->PrepareRenderFrame(comfortFrame + 1)));
        const auto reference = RequireValue(fixture.play->ReadTrackedReference(session, comfortFrame + 1));
        const auto &basePosition = baseReference.referenceToWorld.Components().positionMeters.value;
        const auto &position = reference.referenceToWorld.Components().positionMeters.value;
        REQUIRE(basePosition);
        REQUIRE(position);
        CHECK(position->z == Catch::Approx(basePosition->z + virtualDisplacement));

        if (roomScale) {
            RequireValue(fixture.play->FinishGui(false));
            RequireValue(fixture.play->ProgressRenderTail());
            fixture.script.frames.prediction += 1'000'000;
            script.sample.scalar = 1.0F;
            fixture.schedulerClock.Advance(Duration::FromMilliseconds(10));
            sample();
            REQUIRE(RequireValue(fixture.play->PrepareRenderFrame(comfortFrame + 2)));
            const auto turned = RequireValue(fixture.play->ReadTrackedReference(session, comfortFrame + 2));
            const auto &turnedPosition = turned.referenceToWorld.Components().positionMeters.value;
            REQUIRE(turnedPosition);
            const auto &head = *script.tracking.headPosition;
            const Math::Vec3 pivot{head.x, head.y, head.z};
            const auto turn = Math::Quaternion::FromAxisAngle({0, 1, 0}, 0.5F);
            const auto expected = pivot + turn.Rotate(*basePosition - pivot);
            CHECK(turnedPosition->x == Catch::Approx(expected.x).margin(0.00001F));
            CHECK(turnedPosition->z == Catch::Approx(expected.z).margin(0.00001F));
        }

        fixture.scheduler->Shutdown();
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("Installed XR Play reports Character queue pressure and recovers after the queue drains",
              "[xr][application][play][locomotion][backpressure]") {
        using enum XR::XRLocomotionAdmission;
        LocomotionPressureFixture fixture;
        auto scene = PublishPlay(fixture.application, 7);
        fixture.Start();
        LocomotionLogCapture log;
        log.Start();
        fixture.saturated = true;
        fixture.Sample();
        REQUIRE(fixture.movement.movementCount == 1);
        CHECK(fixture.movement.movements.front().controller == fixture.character.competitor);
        CHECK(fixture.movement.movements.front().desiredVelocityMetersPerSecond == Math::Vec3{});
        CHECK(log.AcceptedWarnings() == 1);

        fixture.Sample();
        CHECK(fixture.character.world->TickStatistics().commandOverflowCount == 2);
        CHECK(log.AcceptedWarnings() == 1);

        fixture.saturated = false;
        fixture.Sample();
        REQUIRE(fixture.movement.movementCount == 1);
        CHECK(fixture.movement.movements.front().controller == fixture.character.controller);
        REQUIRE(fixture.movement.movements.front().desiredVelocityMetersPerSecond);
        CHECK(fixture.movement.movements.front().desiredVelocityMetersPerSecond->z < 0.0F);
        CHECK(log.AcceptedWarnings() == 1);

        fixture.saturated = true;
        fixture.Sample();
        CHECK(fixture.character.world->TickStatistics().commandOverflowCount == 3);
        CHECK(log.AcceptedWarnings() == 2);
        log.Publish();
        CHECK(log.Rejections(Full) == 2);
        CHECK(log.Rejections(Busy) == 0);

        fixture.application.scheduler->Shutdown();
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.application.ClosePlay()));
    }

    TEST_CASE("Installed XR Play gates authored teleport at the Character commit", "[xr][application][play][locomotion][teleport]") {
        using namespace Character::TestDetail;
        enum class TeleportRoute {
            Primary,
            ReducedMotionOptIn,
            ReducedMotionOptOut,
            ReducedMotionWithoutAlternative
        };
        const auto route = GENERATE(TeleportRoute::Primary, TeleportRoute::ReducedMotionOptIn, TeleportRoute::ReducedMotionOptOut,
                                    TeleportRoute::ReducedMotionWithoutAlternative);
        const bool alternative = route != TeleportRoute::Primary;
        const bool shouldTeleport = route == TeleportRoute::Primary || route == TeleportRoute::ReducedMotionOptIn;
        CAPTURE(alternative, shouldTeleport);
        auto document = OpenXRProduct::Json::parse(OpenXRProduct::InstalledProductFixture::BindingDocument());
        auto &locomotion = document["locomotion"];
        locomotion = {{"actor", 17}, {"speedMetersPerSecond", 2.5}};
        if (route != TeleportRoute::ReducedMotionWithoutAlternative)
            locomotion[alternative ? "reducedMotionTeleport" : "teleport"] = {{"action", "select"}, {"maximumDistanceMeters", 6.0}};
        const auto addPose = [&](const XR::XRTrackedDeviceRole role, const XR::XRTrackedPoseKind kind, const char *path,
                                 const char *label) {
            document["poses"].push_back({{"profile", 1},
                                         {"set", 1},
                                         {"role", static_cast<unsigned>(role)},
                                         {"kind", static_cast<unsigned>(kind)},
                                         {"path", path},
                                         {"label", label}});
        };
        addPose(XR::XRTrackedDeviceRole::LeftController, XR::XRTrackedPoseKind::Aim, "/user/hand/left/input/aim/pose", "Aim");
        if (alternative) {
            locomotion["armSwing"] = {{"gain", 1.25}, {"maximumTrackingGapMilliseconds", 120}};
            addPose(XR::XRTrackedDeviceRole::LeftController, XR::XRTrackedPoseKind::Grip, "/user/hand/left/input/grip/pose", "Grip");
            addPose(XR::XRTrackedDeviceRole::RightController, XR::XRTrackedPoseKind::Grip, "/user/hand/right/input/grip/pose", "Grip");
        }
        ConfigurationResolutionRequest settings;
        settings.invocation.emplace(SettingKey{"xr.locomotion.reduced_motion"}, ConfigurationInputValue{alternative, std::nullopt});
        const bool requestAlternative =
            route == TeleportRoute::ReducedMotionOptIn || route == TeleportRoute::ReducedMotionWithoutAlternative;
        settings.invocation.emplace(SettingKey{"xr.locomotion.teleport_when_reduced"},
                                    ConfigurationInputValue{requestAlternative, std::nullopt});
        settings.invocation.emplace(SettingKey{"xr.locomotion.maximum_vignette_percent"},
                                    ConfigurationInputValue{std::int64_t{40}, std::nullopt});
        settings.invocation.emplace(SettingKey{"xr.locomotion.artificial_speed_cap_centimeters_per_second"},
                                    ConfigurationInputValue{std::int64_t{250}, std::nullopt});
        ApplicationFixture fixture{document.dump(), std::move(settings), alternative ? 9 : 6};
        fixture.script.actions.tracking.enabled = true;
        fixture.script.actions.tracking.suggestedPoseBindings = static_cast<unsigned>(document["poses"].size());
        fixture.script.actions.sample.boolean = XR_FALSE;
        fixture.CreatePlay();
        using Editor::EditorXrTeleportAlternative;
        const auto comfort = fixture.play->ReadSetup().comfort;
        CHECK(comfort.has_value());
        if (comfort) {
            CHECK(comfort->reducedMotion == alternative);
            CHECK(comfort->locomotion ==
                  (alternative ? Editor::EditorXrLocomotionMode::ArmSwing : Editor::EditorXrLocomotionMode::Teleport));
            CHECK(comfort->maximumVignetteOpacity == 0.4F);
            CHECK(comfort->artificialSpeedCapMetersPerSecond == 2.5F);
            CHECK_FALSE(comfort->snapTurnAngleDegrees);
            const auto expected = route == TeleportRoute::ReducedMotionOptIn    ? EditorXrTeleportAlternative::Selected
                                  : route == TeleportRoute::ReducedMotionOptOut ? EditorXrTeleportAlternative::Available
                                                                                : EditorXrTeleportAlternative::Unavailable;
            CHECK(comfort->teleportAlternative == expected);
        }
        auto scene = ActivatePlay(fixture, Input::PlayerId{7});
        auto character = SpawnedActiveWorldWithController();
        const auto runtime = fixture.scene->View().RuntimeId();
        const auto before = RequireValue(character.world->ControllerTransform(character.controller));

        struct DestinationProbe final {
            Math::Vec3 target{0.25F, 1.0F, 0.5F};
            unsigned queries{};
            std::optional<Character::CharacterTeleportRequest> queued;
            bool accepts{true};
        } probe;

        const Host::OpenXRPlayTeleportStep teleport{&probe, [](void *context, const Math::Ray &ray) -> Result<std::optional<Math::Vec3>> {
            auto &state = *static_cast<DestinationProbe *>(context);
            CHECK(ray.maximumDistance == 6.0F);
            ++state.queries;
            return Result<std::optional<Math::Vec3>>::Success(state.accepts ? std::optional{state.target} : std::nullopt);
        }, [](void *context, const Character::CharacterTeleportRequest &request, const CancellationToken &lifetime) {
            CHECK_FALSE(lifetime.IsCancellationRequested());
            static_cast<DestinationProbe *>(context)->queued = request;
            return Result<void>::Success();
        }};
        using FixedAccess = Character::Detail::CharacterSceneFixedAccess;
        OverlapProbe clearance{.calls = 1};
        auto input = std::make_unique<AppInputSample>(*fixture.play);
        auto *observed = input.get();
        observed->onFixed = [&](const Runtime::FixedStepContext &step) {
            const auto old = RequireValue(character.world->ControllerTransform(character.controller));
            RequireValue(StageTestLocomotion(*fixture.play, runtime, character.controller, *character.world, step, &teleport));
            RequireValue(FixedAccess::Stage(*character.world, {step.simulationTick, step.attemptNumber},
                                            {.delta = step.fixedDelta,
                                             .query = clearance.Context(character.world->Descriptor(), step.simulationTick),
                                             .teleport = std::exchange(probe.queued, std::nullopt)}));
            CHECK(RequireValue(character.world->ControllerTransform(character.controller)).position == old.position);
        };
        observed->onCommit = [&](const Runtime::FixedStepContext &step) noexcept {
            FixedAccess::Commit(*character.world, {step.simulationTick, step.attemptNumber});
            PublishTestLocomotion(*fixture.play, runtime, character.controller, *character.world, step);
        };
        RequireValue(fixture.scheduler->AddParticipant(std::move(input)));
        RequireValue(fixture.scheduler->Startup());
        const auto sample = [&] {
            fixture.script.clock.sample += 1'000'000;
            CAPTURE(fixture.script.clock.sample);
            RequireValue(fixture.scheduler->RunFrame());
            REQUIRE(observed->result);
            RequireValue(*observed->result);
            fixture.schedulerClock.Advance(Duration::FromMilliseconds(10));
        };
        sample();
        sample();  // Neutral fixed sample.
        sample();  // Idle tick preserves the last controller publication.
        CHECK(probe.queries == 0);
        const auto idle = RequireValue(character.world->ControllerTransform(character.controller));
        CHECK(idle.position == before.position);
        CHECK(idle.sourceTick < character.world->PublishedTick().completedTick);

        fixture.script.actions.sample.boolean = XR_TRUE;
        sample();
        const unsigned expectedQueries = shouldTeleport ? 1 : 0;
        CHECK(probe.queries == expectedQueries);
        CHECK(RequireValue(character.world->ControllerTransform(character.controller)).position ==
              (shouldTeleport ? probe.target : before.position));
        sample();
        CHECK(probe.queries == expectedQueries);
        const auto committed = RequireValue(character.world->ControllerTransform(character.controller));

        fixture.script.events.Push(XR_SESSION_STATE_VISIBLE);
        fixture.script.events.Push(XR_SESSION_STATE_FOCUSED);
        RequireValue(fixture.play->PollEvents());
        sample();  // Commit the loss before accepting the restored session sample.
        sample();
        sample();
        CHECK(probe.queries == expectedQueries);
        CHECK(RequireValue(character.world->ControllerTransform(character.controller)).position == committed.position);

        probe.accepts = false;
        fixture.script.actions.sample.boolean = XR_FALSE;
        sample();
        fixture.script.actions.sample.boolean = XR_TRUE;
        sample();
        sample();
        CHECK(probe.queries == 2 * expectedQueries);
        CHECK(RequireValue(character.world->ControllerTransform(character.controller)).position == committed.position);
        fixture.scheduler->Shutdown();
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("XR World UI owns a held select gesture before authored teleport runs", "[xr][application][play][locomotion][world_ui]") {
        using namespace Character::TestDetail;
        using Routing = Host::OpenXRWorldUiPressRouting;
        enum class Case {
            Consumed,
            Unresolved,
            OtherAction,
            OtherController,
            StaleCutoff
        };
        const auto mode = GENERATE(Case::Consumed, Case::Unresolved, Case::OtherAction, Case::OtherController, Case::StaleCutoff);
        const bool right = mode == Case::OtherController;
        const bool distinct = right || mode == Case::OtherAction;
        const bool ownsHeldPress = mode == Case::Consumed || mode == Case::Unresolved;
        CAPTURE(right, distinct, ownsHeldPress);
        auto document = OpenXRProduct::Json::parse(PointerBindingDocument());
        if (distinct) {
            const auto role = right ? XR::XRTrackedDeviceRole::RightController : XR::XRTrackedDeviceRole::LeftController;
            auto action = document["actions"][0];
            action["id"] = "teleport";
            action["label"] = "Teleport";
            action["role"] = static_cast<unsigned>(role);
            document["actions"].push_back(action);
            auto control = document["controls"][0];
            control["id"] = 2;
            control["role"] = action["role"];
            control["path"] = right ? "/user/hand/right/input/select/click" : "/user/hand/left/input/menu/click";
            document["controls"].push_back(control);
            document["suggestions"].push_back({{"action", "teleport"}, {"profile", 1}, {"control", 2}});
            if (right) {
                auto aim = document["poses"][0];
                aim["role"] = action["role"];
                aim["path"] = "/user/hand/right/input/aim/pose";
                document["poses"].push_back(aim);
            }
        }
        document["locomotion"] = {{"actor", 17},
                                  {"speedMetersPerSecond", 2.5},
                                  {"teleport", {{"action", distinct ? "teleport" : "select"}, {"maximumDistanceMeters", 6.0}}}};
        ConfigurationResolutionRequest settings;
        if (right)
            settings.invocation.emplace(SettingKey{"xr.limits.devices"}, ConfigurationInputValue{std::int64_t{3}, std::nullopt});
        ApplicationFixture fixture{document.dump(), std::move(settings), right ? 7 : 6};
        fixture.script.actions.tracking.enabled = true;
        fixture.script.actions.tracking.suggestedPoseBindings = static_cast<unsigned>(document["poses"].size());
        if (distinct)
            fixture.script.actions.secondScalarLabel = "Teleport";
        fixture.script.actions.sample.boolean = XR_FALSE;
        constexpr Input::PlayerId player = 7;
        auto scene = PublishPlay(fixture, player);
        auto character = SpawnedActiveWorldWithController();
        const auto runtime = fixture.scene->View().RuntimeId();
        const auto original = RequireValue(character.world->ControllerTransform(character.controller)).position;

        struct DestinationProbe final {
            Math::Vec3 target{0.25F, 1.0F, 0.5F};
            unsigned queries{};
            unsigned queues{};
            std::optional<Character::CharacterTeleportRequest> queued;
        } probe;

        const Host::OpenXRPlayTeleportStep teleport{&probe, [](void *context, const Math::Ray &) -> Result<std::optional<Math::Vec3>> {
            auto &state = *static_cast<DestinationProbe *>(context);
            ++state.queries;
            return Result<std::optional<Math::Vec3>>::Success(state.target);
        }, [](void *context, const Character::CharacterTeleportRequest &request, const CancellationToken &lifetime) {
            CHECK_FALSE(lifetime.IsCancellationRequested());
            auto &state = *static_cast<DestinationProbe *>(context);
            ++state.queues;
            state.queued = request;
            return Result<void>::Success();
        }};

        auto input = std::make_unique<AppInputSample>(*fixture.play);
        auto *observed = input.get();
        Routing routing = Routing::Scene;
        std::optional<XR::XRInteractionCutoff> previous;
        unsigned heldReports{};
        observed->onInput = [&](const Runtime::FrameContext &context) {
            auto pointer = fixture.play->ReadWorldUiPointer(player);
            if (pointer && !pointer->sample.selectDown)
                previous = pointer->cutoff;
            if (routing != Routing::Scene) {
                REQUIRE(pointer);
                REQUIRE(pointer->sample.selectDown);
                ++heldReports;
                if (mode == Case::StaleCutoff) {
                    REQUIRE(previous);
                    pointer->cutoff = *previous;
                }
            }
            fixture.play->ObserveWorldUiPressRouting(context, player, pointer, routing);
        };
        using FixedAccess = Character::Detail::CharacterSceneFixedAccess;
        OverlapProbe clearance{.calls = 1};
        unsigned fixedTicks{};
        observed->onFixed = [&](const Runtime::FixedStepContext &step) {
            ++fixedTicks;
            RequireValue(StageTestLocomotion(*fixture.play, runtime, character.controller, *character.world, step, &teleport));
            RequireValue(FixedAccess::Stage(*character.world, {step.simulationTick, step.attemptNumber},
                                            {.delta = step.fixedDelta,
                                             .query = clearance.Context(character.world->Descriptor(), step.simulationTick),
                                             .teleport = std::exchange(probe.queued, std::nullopt)}));
        };
        observed->onCommit = [&](const Runtime::FixedStepContext &step) noexcept {
            FixedAccess::Commit(*character.world, {step.simulationTick, step.attemptNumber});
            PublishTestLocomotion(*fixture.play, runtime, character.controller, *character.world, step);
        };
        RequireValue(fixture.scheduler->AddParticipant(std::move(input)));
        RequireValue(fixture.scheduler->Startup());
        const auto sample = [&](const bool advance = true) {
            if (advance)
                fixture.schedulerClock.Advance(Duration::FromMilliseconds(10));
            fixture.script.clock.sample += 1'000'000;
            RequireValue(fixture.scheduler->RunFrame());
            REQUIRE(observed->result);
            RequireValue(*observed->result);
        };
        sample(false);
        sample();
        sample();
        REQUIRE(fixedTicks != 0);
        REQUIRE(previous);

        fixture.script.actions.sample.boolean = XR_TRUE;
        routing = mode == Case::Unresolved ? Routing::Unresolved : Routing::WorldUi;
        const auto beforePress = fixedTicks;
        sample(false);
        CHECK(fixedTicks == beforePress);
        CHECK(heldReports == 1);
        CHECK(probe.queries == 0);

        routing = Routing::Scene;
        sample();  // A new Input cutoff loses the canvas while the same press remains held.
        REQUIRE(fixedTicks > beforePress);
        const unsigned initialTeleports = ownsHeldPress ? 0U : 1U;
        CHECK(probe.queries == initialTeleports);
        CHECK(probe.queues == initialTeleports);
        CHECK(RequireValue(character.world->ControllerTransform(character.controller)).position ==
              (ownsHeldPress ? original : probe.target));
        sample();
        CHECK(probe.queries == initialTeleports);
        CHECK(probe.queues == initialTeleports);

        fixture.script.actions.sample.boolean = XR_FALSE;
        sample();
        fixture.script.actions.sample.boolean = XR_TRUE;
        sample();
        CHECK(probe.queries == initialTeleports + 1);
        CHECK(probe.queues == initialTeleports + 1);
        CHECK(RequireValue(character.world->ControllerTransform(character.controller)).position == probe.target);
        fixture.scheduler->Shutdown();
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("Installed XR Play publishes redacted Stage advice for the exact focused cutoff",
              "[xr][application][play][spaces][comfort]") {
        using enum XR::XRProjectFeaturePolicy;
        ApplicationFixture fixture{true, 6, Unrequested, Unrequested, Required};
        fixture.script.census.spaces = 3;
        fixture.script.actions.tracking.enabled = true;
        fixture.script.actions.tracking.suggestedPoseBindings = 0;
        fixture.script.actions.tracking.locatedPosition = {1.35F, 1.6F, 0.0F};
        auto scene = PublishPlay(fixture);
        CHECK_FALSE(fixture.play->ReadInspection().stageBoundary);
        auto cutoff = std::make_unique<AppInputSample>(*fixture.play);
        auto *observed = cutoff.get();
        REQUIRE(fixture.scheduler->AddParticipant(std::move(cutoff)).HasValue());
        RequireValue(fixture.scheduler->Startup());

        const auto inspectCutoff = [&] {
            RequireValue(fixture.scheduler->RunFrame());
            REQUIRE(observed->result);
            RequireValue(*observed->result);
            return fixture.play->ReadInspection();
        };
        const auto near = inspectCutoff();
        REQUIRE(near.status == Editor::EditorXrInspectionStatus::Current);
        CHECK(near.stageBoundary == XR::XRStageBoundaryProximity::Near);
        fixture.script.actions.tracking.locatedPosition.x = 2.0F;
        const auto outside = inspectCutoff();
        CHECK(outside.trackingRevision > near.trackingRevision);
        CHECK(outside.stageBoundary == XR::XRStageBoundaryProximity::Outside);

        fixture.script.events.Push(XR_SESSION_STATE_VISIBLE);
        RequireValue(fixture.play->PollEvents());
        CHECK_FALSE(fixture.play->ReadInspection().stageBoundary);
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("Real installed Play recenter retires reference identities and replacement rereads Stage bounds",
              "[xr][application][play][spaces]") {
        using enum XR::XRProjectFeaturePolicy;
        ApplicationFixture fixture{true, 6, Unrequested, Unrequested, Required};
        fixture.script.census.spaces = 3;
        auto first = PublishPlay(fixture);
        const auto session = *fixture.session->RetainedSession();
        const auto references = RequireValue(fixture.play->ReadReferences(session));
        REQUIRE(references.stage);
        REQUIRE(references.stageBounds);
        CHECK(references.stageBounds->widthMeters == 3.0F);
        CHECK(fixture.script.actions.tracking.boundsReads == 1);
        unsigned admissionCalls = 0;
        fixture.onCheckAdmission = [&] {
            ++admissionCalls;
        };
        CHECK(fixture.play->ReadReferences(session).HasValue());
        CHECK(fixture.script.actions.tracking.boundsReads == 1);
        CHECK(admissionCalls == 0);
        fixture.onCheckAdmission = {};

        XrEventDataReferenceSpaceChangePending change{XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING};
        change.session = fixture.script.events.session;
        change.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_STAGE;
        change.changeTime = fixture.script.clock.sample + 100;
        fixture.script.events.referenceChange = change;
        REQUIRE(fixture.play->PollEvents().HasValue());
        CHECK_FALSE(fixture.play->UsesXrScene());
        const auto stale = fixture.play->ReadReferences(session);
        REQUIRE(stale.HasError());
        CHECK(stale.ErrorValue().code.Value() == XR::XRErrors::IdentityStale.code.Value());
        const auto observed = fixture.play->ReadReferenceChange(session);
        REQUIRE(observed);
        CHECK(observed->kind == XR::XRSpaceKind::Stage);
        CHECK(observed->effectiveTime.Nanoseconds() == change.changeTime);
        CHECK_FALSE(observed->relativePoseKnown);
        CHECK(fixture.script.events.running);

        SECTION("a later notice extends replacement while old native work retires") {
            change.changeTime += 100;
            fixture.script.events.referenceChange = change;
            REQUIRE(fixture.play->PollEvents().HasValue());
            const auto latest = fixture.play->ReadReferenceChange(session);
            REQUIRE(latest);
            CHECK(latest->effectiveTime.Nanoseconds() == change.changeTime);
            REQUIRE(fixture.play->PollEvents().HasValue());
            CHECK(fixture.script.events.exits == 1);
            fixture.script.events.Push(XR_SESSION_STATE_STOPPING);
            fixture.script.events.Push(XR_SESSION_STATE_IDLE);
            REQUIRE(fixture.play->PollEvents().HasValue());
            CHECK(fixture.script.events.ends == 1);
        }
        SECTION("native session loss still fences replacement in the retained instance clock") {
            fixture.script.events.loseEvents = true;
            REQUIRE(fixture.play->PollEvents().HasValue());
        }
        CHECK(fixture.script.actions.tracking.spaces == 0);
        CHECK_FALSE(fixture.session->RetainedSession());
        CHECK(fixture.script.native.liveSessions == 0);
        REQUIRE(fixture.play->ReadReferenceChange(session));
        first->Shutdown();
        auto cutoff = std::make_unique<AppInputSample>(*fixture.play);
        REQUIRE(fixture.scheduler->AddParticipant(std::move(cutoff)).HasValue());
        REQUIRE(fixture.scheduler->Startup().HasValue());
        REQUIRE(fixture.scheduler->RunFrame().HasValue());  // Real neutral Input commit before replacement reservations.
        fixture.script.actions.tracking.bounds.width = 5.0F;
        auto next = RequireValue(Runtime::RuntimeScene::Create(fixture.definition, {2}));
        auto participant = fixture.play->MakeSceneParticipant();
        const auto nativeStarts = std::ranges::count(fixture.script.native.calls, "session");
        const auto premature = participant->Prepare(fixture.definition, next->View());
        REQUIRE(premature.HasError());
        CHECK(premature.ErrorValue().code.Value() == XR::XRErrors::OperationUnavailable.code.Value());
        CHECK(std::ranges::count(fixture.script.native.calls, "session") == nativeStarts);
        CHECK(fixture.script.actions.tracking.boundsReads == 1);
        CHECK(fixture.script.native.liveSessions == 0);
        fixture.script.clock.sample = change.changeTime;
        auto replacement = RequireValue(participant->Prepare(fixture.definition, next->View()));
        REQUIRE(replacement->ValidatePublication().HasValue());
        replacement->Publish();
        const auto current = *fixture.session->RetainedSession();
        CHECK(current != session);
        const auto replaced = RequireValue(fixture.play->ReadReferences(current));
        REQUIRE(replaced.stage);
        REQUIRE(replaced.stageBounds);
        CHECK(replaced.stage->id != references.stage->id);
        CHECK(replaced.stageBounds->widthMeters == 5.0F);
        CHECK(references.stageBounds->widthMeters == 3.0F);
        CHECK(fixture.script.actions.tracking.boundsReads == 2);
        CHECK(fixture.play->ReadReferences(session).HasError());
        CHECK_FALSE(fixture.play->ReadReferenceChange(session));
        replacement->Shutdown();
        fixture.scheduler->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("Real installed Play does not create or query a disabled Stage", "[xr][application][play][spaces]") {
        using enum XR::XRProjectFeaturePolicy;
        ApplicationFixture fixture{true, 6, Unrequested, Unrequested, Disabled};
        fixture.script.census.spaces = 3;
        auto candidate = PublishPlay(fixture);
        const auto session = *fixture.session->RetainedSession();
        const auto references = RequireValue(fixture.play->ReadReferences(session));
        CHECK_FALSE(references.stage);
        CHECK_FALSE(references.stageBounds);
        CHECK(fixture.script.actions.tracking.boundsReads == 0);
        XrEventDataReferenceSpaceChangePending change{XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING};
        change.session = fixture.script.events.session;
        change.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_STAGE;
        change.changeTime = fixture.script.clock.sample + 100;
        fixture.script.events.referenceChange = change;
        REQUIRE(fixture.play->PollEvents().HasValue());
        CHECK(fixture.play->UsesXrScene());
        CHECK_FALSE(fixture.play->ReadReferenceChange(session));
        candidate->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("Real installed Play rejects an admitted Stage beyond its reference-space budget", "[xr][application][play][spaces]") {
        using enum XR::XRProjectFeaturePolicy;
        ApplicationFixture fixture{true, 5, Unrequested, Unrequested, Required};
        fixture.script.census.spaces = 3;
        fixture.CreatePlay();
        REQUIRE(fixture.play->SetPlayState(Editor::EditorPlayState::Playing).HasValue());
        REQUIRE(fixture.play->AttachInput(fixture.InputPort(), fixture.source.Port()).HasValue());
        auto participant = fixture.play->MakeSceneParticipant();
        const auto result = participant->Prepare(fixture.definition, fixture.scene->View());
        REQUIRE(result.HasError());
        CHECK(result.ErrorValue().code.Value() == XR::XRErrors::CapacityExceeded.code.Value());
        CHECK(fixture.script.actions.tracking.references.empty());
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("Real installed Play degrades optional depth and rejects required depth on a color-only renderer",
              "[xr][application][play][features]") {
        auto depth = XR::XRProjectFeaturePolicy::OptionalProjection;
        SECTION("optional depth uses the admitted color projection") {}
        SECTION("required depth rejects the candidate before publication") {
            depth = XR::XRProjectFeaturePolicy::Required;
        }
        ApplicationFixture fixture{true, 5, depth};
        fixture.CreatePlay();
        REQUIRE(fixture.play->SetPlayState(Editor::EditorPlayState::Playing).HasValue());
        REQUIRE(fixture.play->AttachInput(fixture.InputPort(), fixture.source.Port()).HasValue());
        auto participant = fixture.play->MakeSceneParticipant();
        auto candidate = participant->Prepare(fixture.definition, fixture.scene->View());
        CHECK(std::ranges::find(fixture.script.native.enabledExtensions, "XR_KHR_composition_layer_depth") ==
              fixture.script.native.enabledExtensions.end());
        if (depth == XR::XRProjectFeaturePolicy::Required) {
            REQUIRE(candidate.HasError());
            CHECK(candidate.ErrorValue().code.Value() == XR::XRErrors::OperationUnsupported.code.Value());
            CHECK_FALSE(fixture.play->UsesXrScene());
        } else {
            auto scene = RequireValue(std::move(candidate));
            REQUIRE(scene->ValidatePublication().HasValue());
            scene->Publish();
            CHECK(fixture.play->UsesXrScene());
            scene->Shutdown();
        }
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("Selected Play cold prepares the staged Vulkan motion pipeline without activating synthesis",
              "[xr][application][play][reprojection]") {
        using enum XR::XRProjectFeaturePolicy;
        constexpr std::array<std::int64_t, 3> formats{VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R32G32B32A32_SFLOAT, VK_FORMAT_D16_UNORM};
        bool stageBundle = true;
        bool rejectPipeline = false;
        bool request = true;
        bool advertise = true;
        bool refuseExtension = false;
        bool invalidExtent = false;
        SECTION("matching advertised tuple") {}
        SECTION("packaged motion pair absent") {
            stageBundle = false;
        }
        SECTION("selected native pipeline creation failure") {
            rejectPipeline = true;
        }
        SECTION("runtime advertisement is ignored without explicit project policy") {
            request = false;
        }
        SECTION("runtime does not advertise the optional route") {
            advertise = false;
        }
        SECTION("runtime refuses the optional route during instance creation") {
            refuseExtension = true;
        }
        SECTION("runtime supplies an out-of-bounds auxiliary extent") {
            invalidExtent = true;
        }
        ApplicationFixture fixture{true, 5, Unrequested, Unrequested, Unrequested, request};
        if (advertise != fixture.script.native.synthesisExtension) {
            fixture.script.native.synthesisExtension = advertise;
            if (advertise)
                ++fixture.script.native.extensionCount;
            else
                --fixture.script.native.extensionCount;
        }
        fixture.script.native.refuseReprojectionInstance = refuseExtension;
        fixture.script.census.invalidReprojectionExtent = invalidExtent;
        fixture.script.census.formats = formats.size();
        fixture.script.census.formatPublication = formats;
        if (stageBundle) {
            const auto motion = ApplicationVulkanFixture::CookMotion();
            fixture.viewport->StageXrMotionProgram(RequireValue(
                Editor::LoadEditorVulkanMultiviewMotionCook(motion.compiled.payload,
                                                            RequireValue(Render::EncodeReflectedShaderArtifact(motion.reflected)))));
        }
        auto &driver = fixture.vulkan->shader.state;
        const auto pipelines = driver.pipelines;
        const auto destroyedShaders = driver.destroyedShaders;
        if (rejectPipeline)
            driver.pipelineResult = VK_ERROR_OUT_OF_DEVICE_MEMORY;
        auto scene = PublishPlay(fixture);
        const bool enabled = request && advertise && !refuseExtension;
        const bool warmed = enabled && !invalidExtent && stageBundle;
        CHECK(driver.pipelines == pipelines + (warmed ? 1U : 0U));
        CHECK((std::ranges::find(fixture.script.native.enabledExtensions, XR_EXT_FRAME_SYNTHESIS_EXTENSION_NAME) !=
               fixture.script.native.enabledExtensions.end()) == enabled);
        CHECK((fixture.script.census.synthesisEyeQueries > 0) == enabled);
        CHECK(std::ranges::count(fixture.script.native.calls, "instance") == (refuseExtension ? 2 : 1));
        if (warmed) {
            CHECK(driver.colorFormat == VK_FORMAT_R32G32B32A32_SFLOAT);
            CHECK(driver.depthFormat == VK_FORMAT_D16_UNORM);
            CHECK(driver.depthTestEnabled);
            CHECK(driver.depthWriteEnabled);
        }
        if (rejectPipeline)
            CHECK(driver.destroyedShaders >= destroyedShaders + 2);
        driver.pipelineResult = VK_SUCCESS;
        fixture.script.clock.sample = 1;
        REQUIRE(RequireValue(fixture.play->PrepareRenderFrame(1)));
        auto frame = RequireValue(fixture.frontend->BeginFrame({1, {8, 8}}));
        RequireValue(fixture.play->ExecuteRenderFrame(frame, {}));
        RequireValue(frame.Present());
        RequireValue(fixture.play->FinishGui(true));
        fixture.vulkan->native.commandState.state.Complete();
        RequireValue(fixture.play->ProgressRenderTail());
        CHECK(fixture.script.frames.ends == 1);
        CHECK(fixture.script.frames.layers == 1);
        CHECK(std::ranges::none_of(fixture.script.frames.ext, [](const auto &view) {
            return view.type == XR_TYPE_FRAME_SYNTHESIS_INFO_EXT;
        }));
        CHECK(std::ranges::none_of(fixture.script.frames.fb, [](const auto &view) {
            return view.type == XR_TYPE_COMPOSITION_LAYER_SPACE_WARP_INFO_FB;
        }));
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("Selected Play writes exact auxiliary images while projection retains ordinary compositor admission",
              "[xr][application][play][reprojection][depth]") {
        using enum XR::XRProjectFeaturePolicy;
        using namespace Render;
        bool delayAuxiliary = false;
        bool rejectPairedMask = false;
        bool useDepth16 = false;
        SECTION("asymmetric writer with an adjacent predecessor") {}
        SECTION("zero-time auxiliary wait defers release but leaves ordinary projection usable") {
            delayAuxiliary = true;
        }
        SECTION("paired mask allocation failure preserves the motion writer and ordinary projection") {
            rejectPairedMask = true;
        }
        SECTION("D16 eye-view admission falls back to ordinary projection without a paired mask") {
            useDepth16 = true;
        }
        ApplicationFixture fixture{true, 5, Unrequested, Unrequested, Unrequested, true};
        const std::array<std::int64_t, 3> formats{VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R16G16B16A16_SFLOAT,
                                                  useDepth16 ? VK_FORMAT_D16_UNORM : VK_FORMAT_D32_SFLOAT};
        fixture.script.census.formats = formats.size();
        fixture.script.census.formatPublication = formats;
        const auto motion = ApplicationVulkanFixture::CookMotion();
        fixture.viewport->StageXrMotionProgram(RequireValue(
            Editor::LoadEditorVulkanMultiviewMotionCook(motion.compiled.payload,
                                                        RequireValue(Render::EncodeReflectedShaderArtifact(motion.reflected)))));
        const auto coverage = ApplicationVulkanFixture::CookCoverage();
        fixture.viewport->StageXrCoverageProgram(RequireValue(
            Editor::LoadEditorVulkanMultiviewCoverageCook(coverage.compiled.payload,
                                                          RequireValue(Render::EncodeReflectedShaderArtifact(coverage.reflected)))));
        auto &vulkan = fixture.vulkan->native;
        if (rejectPairedMask)
            vulkan.resourceState.state.rejectedImage =
                VulkanResourceTest::NativeResourceState::RejectedImage{VK_FORMAT_R32_SFLOAT, {800, 512}};
        auto scene = PublishPlay(fixture);
        fixture.script.clock.sample = 1;
        const auto previous = [&] {
            return Editor::EditorVulkanXrViewportAccess::PreviousDepth(*fixture.viewport);
        };
        const auto submit = [&](std::uint64_t number) {
            auto frame = RequireValue(fixture.frontend->BeginFrame({number, {8, 8}}));
            REQUIRE(fixture.play->ExecuteRenderFrame(frame, {}).HasValue());
            REQUIRE(frame.Present().HasValue());
            REQUIRE(fixture.play->FinishGui(true).HasValue());
        };
        const auto complete = [&] {
            const auto ended = fixture.script.frames.ends;
            vulkan.commandState.state.Complete();
            REQUIRE(fixture.play->ProgressRenderTail().HasValue());
            if (fixture.script.frames.ends != ended)
                fixture.script.frames.prediction += 1'000'000;
        };

        REQUIRE(fixture.play->PrepareRenderFrame(1).Value());
        CHECK_FALSE(previous());
        submit(1);
        REQUIRE(fixture.play->ProgressRenderTail().HasValue());
        CHECK(fixture.script.frames.ends == 0);
        CHECK_FALSE(previous());
        REQUIRE(vulkan.encoded.renderingCalls.size() >= 2);
        const auto depthImage = [&](const std::size_t offset) {
            const auto barriers = std::span{vulkan.encoded.imageBarriers}.subspan(offset);
            const auto selected = std::ranges::find_if(barriers, [](const auto &barrier) {
                return barrier.newLayout == VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL &&
                       (barrier.subresourceRange.aspectMask & VK_IMAGE_ASPECT_DEPTH_BIT) != 0;
            });
            REQUIRE(selected != barriers.end());
            return selected->image;
        };
        const auto firstDepth = depthImage(0);
        const auto priorCalls = vulkan.encoded.renderingCalls.size();
        const auto priorBarriers = vulkan.encoded.imageBarriers.size();
        complete();
        REQUIRE(fixture.script.swapchain.creates == 3);
        REQUIRE(fixture.script.swapchain.releases == 1);
        if (delayAuxiliary)
            fixture.script.swapchain.timeoutSwapchain = OpenXR::NativeHandle<XrSwapchain>(3);
        REQUIRE(fixture.play->PrepareRenderFrame(2).Value());
        const auto first = previous();
        REQUIRE(first);
        CHECK(first->frame.projectionSequence == 1);
        CHECK(first->eyes.front() != first->eyes.back());
        CHECK(first->state.layout == RenderGraphTextureLayout::DepthStencilAttachment);
        CHECK(RequireValue(fixture.frontend->ResourceState(first->texture)) == RenderResourceState::Ready);

        auto builder = RequireValue(RenderGraphBuilder::Create());
        const auto sample = RequireValue(builder.AddPass(RenderPassKind::Graphics, RenderQueueRole::Graphics));
        const auto retained = RequireValue(builder.ImportTexture(first->texture, RenderGraphResourceClass::Persistent));
        REQUIRE(builder.AddUsage({sample, retained, RenderGraphAccess::Read, RenderGraphUsageKind::Sampled}).HasValue());
        const auto authored = RequireValue(builder.Finalize());
        const auto scheduled = RequireValue(CompileRenderGraph(authored));
        const std::array queue{RenderQueueAssignment{RenderQueueRole::Graphics, first->state.queue}};
        const std::array initial{RenderGraphImportedState{retained, first->state}};
        const auto transition = RequireValue(SynthesizeRenderGraphSynchronization(authored, scheduled, queue, initial));
        REQUIRE(transition.Transitions().size() == 1);
        CHECK(transition.Transitions().front().oldState == first->state);
        CHECK(transition.Transitions().front().newState.layout == RenderGraphTextureLayout::ShaderReadOnly);

        submit(2);
        const auto commands = std::span{vulkan.encoded.renderingCalls}.subspan(priorCalls);
        const bool wroteAuxiliary = !delayAuxiliary && !useDepth16;
        const bool pairedCoverage = wroteAuxiliary && !rejectPairedMask;
        REQUIRE(commands.size() == (pairedCoverage ? 6 : 4));
        CHECK(depthImage(priorBarriers) != firstDepth);
        CHECK_FALSE(previous());
        if (wroteAuxiliary) {
            CHECK(commands[2].extent.width == 640);
            CHECK(commands[3].extent.width == 800);
            CHECK(commands[2].extent.height == 512);
            CHECK(commands[3].extent.height == 512);
            CHECK(commands[2].depth);
            CHECK(commands[3].depth);
            if (pairedCoverage) {
                for (std::size_t eye = 0; eye < 2; ++eye) {
                    const auto &motionRaster = commands[2 + eye];
                    const auto &mask = commands[4 + eye];
                    CHECK(mask.extent.width == motionRaster.extent.width);
                    CHECK(mask.extent.height == motionRaster.extent.height);
                    CHECK(mask.colorView != motionRaster.colorView);
                    CHECK(mask.depth);
                }
            }
            CHECK(fixture.vulkan->port.motionUniformWrites == (pairedCoverage ? 2U : 1U));
        } else {
            for (std::size_t eye = 0; eye < 2; ++eye) {
                CHECK(commands[2 + eye].extent.width == commands[eye].extent.width);
                CHECK(commands[2 + eye].extent.height == commands[eye].extent.height);
            }
            CHECK(fixture.vulkan->port.motionUniformWrites == 1);
        }
        REQUIRE(fixture.play->ProgressRenderTail().HasValue());
        CHECK(fixture.script.frames.ends == 1);
        if (!delayAuxiliary)
            CHECK(fixture.script.swapchain.releases == (useDepth16 ? 3 : 1));
        complete();
        if (delayAuxiliary) {
            CHECK(fixture.script.frames.ends == 1);
            fixture.script.swapchain.timeoutSwapchain = XR_NULL_HANDLE;
            REQUIRE(fixture.play->ProgressRenderTail().HasValue());
            fixture.script.frames.prediction += 1'000'000;
            CHECK(fixture.vulkan->port.motionUniformWrites == 1);
        }
        CHECK(fixture.script.swapchain.releases == 4);
        CHECK(fixture.script.frames.ends == 2);
        CHECK(fixture.script.frames.layers == 1);
        CHECK(std::ranges::all_of(std::span{fixture.script.frames.encoded}.first(fixture.script.frames.views), [](const auto &view) {
            return view.next == nullptr;
        }));
        REQUIRE(fixture.play->PrepareRenderFrame(3).Value());
        const auto second = previous();
        REQUIRE(second);
        CHECK(second->texture != first->texture);
        CHECK(second->frame.projectionSequence == 2);
        REQUIRE(fixture.play->FinishGui(false).HasValue());
        complete();
        REQUIRE(fixture.play->PrepareRenderFrame(4).Value());
        CHECK_FALSE(previous());
        REQUIRE(fixture.play->FinishGui(false).HasValue());
        complete();
        CHECK(fixture.script.frames.ends == 4);
        CHECK(fixture.script.frames.layers == 0);
        CHECK(vulkan.commandState.state.waitCalls == 0);
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    namespace {
        /** @brief Scripted external allocation accepted by the actual selected Vulkan registry and command recorder. */
        struct ViewportWriterImage final : RenderNative::IVulkanExternalTextureSource {
            RenderNative::VulkanEditorDevice device;
            std::uint64_t incarnation{};
            std::uintptr_t id{};
            Render::RenderTextureDescriptor allocation;
            bool depth{};

            Result<void> Validate() const override {
                return Result<void>::Success();
            }

            std::uint64_t DeviceIncarnation() const noexcept override {
                return incarnation;
            }

            const Render::RenderTextureDescriptor &Descriptor() const noexcept override {
                return allocation;
            }

            VkDevice NativeDevice() const noexcept override {
                return device.device;
            }

            VkImage NativeImage() const noexcept override {
                return OpenXR::NativeHandle<VkImage>(id);
            }

            std::uint32_t NativeQueueFamily() const noexcept override {
                return device.graphicsFamily;
            }

            void RecordNativeRetirement(const Render::RenderGraphLogicalState &, bool) const noexcept override {}

            Render::RenderGraphLogicalState AcquiredState() const noexcept override {
                using namespace Render;
                return {RenderGraphSynchronizationAccess::ReadWrite,
                        depth ? RenderGraphSynchronizationOperation::DepthStencilAttachment
                              : RenderGraphSynchronizationOperation::ColorAttachment,
                        RenderGraphPipelineScope::Graphics,
                        depth ? RenderGraphTextureLayout::DepthStencilAttachment : RenderGraphTextureLayout::ColorAttachment,
                        device.graphicsIdentity};
            }

            Render::RenderGraphLogicalState RequiredFinalState() const noexcept override {
                auto state = AcquiredState();
                state.scope = Render::RenderGraphPipelineScope::External;
                return state;
            }
        };

        /** @brief Owns fixture handles for one exact external acquisition before it is queued. */
        template <std::size_t Views> struct ViewportWriterImport final {
            Render::RenderTextureHandle texture;
            std::array<Render::RenderTextureViewHandle, Views> views;
        };

        template <std::size_t Views = 2>
        ViewportWriterImport<Views> ImportWriterImage(Render::RenderFrontend &frontend, std::shared_ptr<const ViewportWriterImage> source) {
            using namespace Render;
            const auto texture = RequireValue(RenderNative::RenderExternalTextureAccess::Import(frontend, source));
            REQUIRE(source->allocation.layerCount == Views);
            ViewportWriterImport<Views> imported{texture};
            for (std::uint32_t eye = 0; eye < imported.views.size(); ++eye) {
                const auto view = RequireValue(
                    frontend.CreateTextureView({.texture = texture,
                                                .format = source->allocation.format,
                                                .aspect = source->depth ? RenderTextureAspect::Depth : RenderTextureAspect::Color,
                                                .baseLayer = eye,
                                                .layerCount = 1}));
                RequireValue(frontend.ProcessResourceRequests());
                RequireValue(frontend.ResourceOperationResult(view.operation));
                imported.views[eye] = view.handle;
            }
            return imported;
        }
    }  // namespace

    TEST_CASE("Selected Play stages the loaded paired reducer before native swapchains and preserves projection fallback",
              "[xr][application][play][reprojection][preactivation]") {
        using namespace Render;
        using enum XR::XRProjectFeaturePolicy;
        using Reduction = std::shared_ptr<IResidentStereoCoverageReducer>;

        struct ScriptedColdKernel final : IResidentStereoCoverageReducer {};

        enum class ColdOutcome {
            Prepared,
            MissingReducer,
            RejectedDepth
        };
        const auto outcome = GENERATE(ColdOutcome::Prepared, ColdOutcome::MissingReducer, ColdOutcome::RejectedDepth);
        const bool reject = outcome == ColdOutcome::MissingReducer;
        const bool rejectDepth = outcome == ColdOutcome::RejectedDepth;
        ApplicationFixture fixture{true, 5, Unrequested, Unrequested, Unrequested, true};
        constexpr std::array<std::int64_t, 3> formats{VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_D32_SFLOAT};
        fixture.script.census.formats = formats.size();
        fixture.script.census.formatPublication = formats;
        if (rejectDepth)
            fixture.script.swapchain.rejectCreateFormat = VK_FORMAT_D32_SFLOAT;
        const auto motion = ApplicationVulkanFixture::CookMotion();
        const auto coverage = ApplicationVulkanFixture::CookCoverage();
        fixture.viewport->StageXrMotionProgram(
            RequireValue(Editor::LoadEditorVulkanMultiviewMotionCook(motion.compiled.payload,
                                                                     RequireValue(EncodeReflectedShaderArtifact(motion.reflected)))));
        fixture.viewport->StageXrCoverageProgram(
            RequireValue(Editor::LoadEditorVulkanMultiviewCoverageCook(coverage.compiled.payload,
                                                                       RequireValue(EncodeReflectedShaderArtifact(coverage.reflected)))));
        // The injected adapter exercises cold ownership and ordering only. Native shader/dispatch qualification is separate.
        fixture.viewport->StageXrCoverageReductionProgram({{1}});
        std::size_t coldPreparations{};
        std::weak_ptr<IResidentStereoCoverageReducer> reducer;
        fixture.vulkan->port.prepareColdReduction = [&](const auto &request) -> Result<Reduction> {
            ++coldPreparations;
            CHECK(fixture.script.swapchain.creates == 0);
            CHECK(request.eyes.front() != request.eyes.back());
            CHECK(request.result != request.reset);
            if (reject)
                return Result<Reduction>::Failure(MakeError(XR::XRErrors::OperationUnavailable));
            auto compiled = std::make_shared<ScriptedColdKernel>();
            reducer = compiled;
            return Result<Reduction>::Success(std::move(compiled));
        };
        auto scene = PublishPlay(fixture);
        REQUIRE(coldPreparations == 1);
        CHECK(reducer.expired() == reject);
        REQUIRE(fixture.script.swapchain.creates == (rejectDepth ? 2 : 3));
        CHECK(fixture.script.swapchain.destroys == (rejectDepth ? 1 : 0));
        CHECK(fixture.script.swapchain.created.format == (reject ? VK_FORMAT_D32_SFLOAT : VK_FORMAT_R8G8B8A8_UNORM));
        fixture.script.clock.sample = 1;
        const auto submit = [&](const std::uint64_t sequence) {
            CAPTURE(sequence);
            REQUIRE(RequireValue(fixture.play->PrepareRenderFrame(sequence)));
            auto frame = RequireValue(fixture.frontend->BeginFrame({sequence, {8, 8}}));
            RequireValue(fixture.play->ExecuteRenderFrame(frame, {}));
            RequireValue(frame.Present());
            RequireValue(fixture.play->FinishGui(true));
            fixture.vulkan->native.commandState.state.Complete();
            RequireValue(fixture.play->ProgressRenderTail());
            fixture.script.frames.prediction += 1'000'000;
        };
        submit(1);
        CHECK(fixture.script.frames.ends == 1);
        CHECK(fixture.script.frames.layers == 1);
        CHECK(std::ranges::none_of(fixture.script.frames.ext, [](const auto &view) {
            return view.type == XR_TYPE_FRAME_SYNTHESIS_INFO_EXT;
        }));
        if (outcome == ColdOutcome::Prepared) {
            // The actual coordinated path must not block ordinary native ends while its staged depth owner owes a wait.
            fixture.script.swapchain.timeoutSwapchain = OpenXR::NativeHandle<XrSwapchain>(2);
            submit(2);
            CHECK(fixture.script.frames.ends == 2);
            CHECK(fixture.script.frames.layers == 1);
            CHECK(fixture.script.swapchain.releases == 3);
            const auto acquires = std::ranges::count(fixture.script.swapchain.calls, "acquire");
            CHECK(acquires == 4);
            submit(3);
            CHECK(fixture.script.frames.ends == 3);
            CHECK(fixture.script.frames.layers == 1);
            CHECK(std::ranges::count(fixture.script.swapchain.calls, "acquire") == acquires + 1);
            CHECK(fixture.script.swapchain.releases == 4);
            fixture.script.swapchain.timeoutSwapchain = XR_NULL_HANDLE;
            RequireValue(fixture.play->ProgressRenderTail());
            CHECK(fixture.script.swapchain.releases == 5);
        }
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
        CHECK(fixture.script.swapchain.destroys == fixture.script.swapchain.creates);
        CHECK(reducer.expired());
    }

    TEST_CASE("Selected Vulkan viewport draws every color and depth subresource of an opaque quad projection",
              "[xr][application][renderer][quad]") {
        using namespace Render;
        using Viewport = Editor::EditorVulkanXrViewportAccess;
        ApplicationFixture fixture{ApplicationFixture::ProjectionFixture::Quad};
        auto &frontend = *fixture.frontend;
        auto &viewport = *fixture.viewport;
        auto &vulkan = fixture.vulkan->native;
        const auto &support = frontend.Capabilities().support;
        auto source = std::make_shared<ViewportWriterImage>();
        source->device = RequireValue(Viewport::Device(viewport));
        source->incarnation = support.deviceIncarnation;
        source->id = 900;
        source->allocation = {.extent = {8, 8},
                              .format = RenderTextureFormat::Rgba8Unorm,
                              .layerCount = 4,
                              .usage = RenderTextureUsage::Sampled | RenderTextureUsage::RenderAttachment};
        auto geometry = RequireValue(fixture.source.Port().Capture(fixture.definition.Revision(), fixture.scene->View()));
        const auto instances = RequireValue(geometry->Update(fixture.scene->View()));
        REQUIRE(instances.size() == 1);
        const auto prepare = [&](bool retainDepth) {
            return Viewport::Prepare(viewport, geometry->Resources(), source->allocation, source->AcquiredState(),
                                     source->RequiredFinalState(), retainDepth);
        };
        CHECK(prepare(true).HasError());
        RequireValue(prepare(false));
        const auto color = ImportWriterImage<4>(frontend, source);

        auto clip = Math::Mat4::Identity();
        clip.values[12] = -2.0F;
        clip.values[13] = -3.0F;
        clip.values[14] = 0.5F;
        const std::array cameras{MultiviewSceneView{0, clip}, MultiviewSceneView{1, clip}, MultiviewSceneView{2, clip},
                                 MultiviewSceneView{3, clip}};
        const std::array rectangles{MultiviewRenderRectangle{0, 0, 8, 8}, MultiviewRenderRectangle{0, 0, 8, 8},
                                    MultiviewRenderRectangle{1, 2, 3, 4}, MultiviewRenderRectangle{2, 1, 4, 2}};
        const MultiviewPublication publication{1, 1, 1, 1, support.deviceIncarnation, support.capabilityRevision};
        CHECK(
            Viewport::Bind(viewport, color.texture, std::span{color.views}.first(2), publication, cameras, instances, nullptr).HasError());
        const auto bind = [&](const Editor::EditorXrProjectionAlpha alpha) {
            return Viewport::Bind(viewport, color.texture, color.views, publication, cameras, instances, nullptr, alpha, nullptr, nullptr,
                                  rectangles);
        };
        CHECK(bind(Editor::EditorXrProjectionAlpha::Premultiplied).HasError());
        RequireValue(bind(Editor::EditorXrProjectionAlpha::Opaque));

        auto frame = RequireValue(frontend.BeginFrame({1, {8, 8}}));
        const auto submission = RequireValue(Viewport::Execute(viewport, frame, {}));
        RequireValue(frame.Present());
        CHECK(RequireValue(Viewport::ResolveSubmission(viewport, submission)) == Viewport::SubmissionState::Accepted);
        REQUIRE(vulkan.encoded.renderingCalls.size() == cameras.size());
        REQUIRE(vulkan.encoded.drawCalls.size() == cameras.size());
        REQUIRE(vulkan.encoded.scissors.size() == cameras.size());
        for (std::size_t index = 0; index < cameras.size(); ++index) {
            const auto &raster = vulkan.encoded.renderingCalls[index];
            const auto &scissor = vulkan.encoded.scissors[index];
            const auto &rectangle = rectangles[index];
            CHECK(raster.extent.width == source->allocation.extent.width);
            CHECK(raster.extent.height == source->allocation.extent.height);
            CHECK(scissor.offset.x == static_cast<std::int32_t>(rectangle.x));
            CHECK(scissor.offset.y == static_cast<std::int32_t>(rectangle.y));
            CHECK(scissor.extent.width == rectangle.width);
            CHECK(scissor.extent.height == rectangle.height);
            CHECK(raster.depth);
            for (std::size_t previous = 0; previous < index; ++previous) {
                CHECK(raster.colorView != vulkan.encoded.renderingCalls[previous].colorView);
                CHECK(raster.depthView != vulkan.encoded.renderingCalls[previous].depthView);
            }
            CHECK(vulkan.encoded.drawCalls[index].firstView == index);
        }

        vulkan.commandState.state.Complete();
        RequireValue(Viewport::Poll(viewport));
        RequireValue(Viewport::Retire(viewport));
        for (const auto view : color.views)
            RequireValue(frontend.ReleaseTextureView(view));
        RequireValue(frontend.ReleaseTexture(color.texture));
        RequireValue(frontend.ProcessResourceRequests());
    }

    TEST_CASE("Selected Vulkan viewport records asymmetric motion depth only after completed projection history",
              "[xr][application][play][reprojection][renderer]") {
        using namespace Render;
        using Viewport = Editor::EditorVulkanXrViewportAccess;
        ApplicationFixture fixture{true};
        auto &frontend = *fixture.frontend;
        auto &viewport = *fixture.viewport;
        auto &vulkan = fixture.vulkan->native;
        const auto device = RequireValue(Viewport::Device(viewport));
        const auto &support = frontend.Capabilities().support;
        const auto cook = ApplicationVulkanFixture::CookMotion();
        enum class CoverageMode {
            Absent,
            Fits,
            Probe,
            SceneGrew
        };
        const auto coverageMode = GENERATE(CoverageMode::Absent, CoverageMode::Fits, CoverageMode::Probe, CoverageMode::SceneGrew);
        const bool withCoverage = coverageMode != CoverageMode::Absent;
        const bool expectProbe = coverageMode == CoverageMode::Probe;
        const bool expectCoverage = coverageMode == CoverageMode::Fits || expectProbe;
        const std::array probe{MultiviewRenderRectangle{1, 2, 3, 4}, MultiviewRenderRectangle{2, 1, 4, 2}};
        viewport.StageXrMotionProgram(
            RequireValue(Editor::LoadEditorVulkanMultiviewMotionCook(cook.compiled.payload,
                                                                     RequireValue(EncodeReflectedShaderArtifact(cook.reflected)))));
        REQUIRE(
            RequireValue(Viewport::PrepareMotionPipeline(viewport, RenderTextureFormat::Rgba16Float, RenderTextureFormat::Depth32Float)));
        if (withCoverage) {
            const auto coverage = ApplicationVulkanFixture::CookCoverage();
            viewport.StageXrCoverageProgram(RequireValue(
                Editor::LoadEditorVulkanMultiviewCoverageCook(coverage.compiled.payload,
                                                              RequireValue(EncodeReflectedShaderArtifact(coverage.reflected)))));
        }
        if (expectProbe)
            REQUIRE(Viewport::RequestCoverageProbe(viewport, probe));
        auto geometry = RequireValue(fixture.source.Port().Capture(fixture.definition.Revision(), fixture.scene->View()));
        const auto initialInstances = RequireValue(geometry->Update(fixture.scene->View()));
        REQUIRE(initialInstances.size() == 1);
        std::vector<RenderStaticMeshInstance> instances(initialInstances.begin(), initialInstances.end());
        const auto initialObjects = geometry->MotionObjects();
        std::vector<RenderMotionObjectId> objects(initialObjects.begin(), initialObjects.end());
        if (coverageMode == CoverageMode::SceneGrew) {
            instances.push_back(instances.front());
            objects.push_back(RenderMotionObjectId{objects.front().value + 1});
        }
        const auto makeImage = [&](const std::uintptr_t native, const FramebufferExtent extent, const RenderTextureFormat format,
                                   const bool isDepth) {
            auto source = std::make_shared<ViewportWriterImage>();
            source->device = device;
            source->incarnation = support.deviceIncarnation;
            source->id = native;
            source->allocation = {.extent = extent,
                                  .format = format,
                                  .layerCount = 2,
                                  .usage = RenderTextureUsage::Sampled | RenderTextureUsage::RenderAttachment};
            source->depth = isDepth;
            return source;
        };
        const auto firstSource = makeImage(900, {8, 8}, RenderTextureFormat::Rgba8Unorm, false);
        const auto secondSource = makeImage(901, {8, 8}, RenderTextureFormat::Rgba8Unorm, false);
        const auto motionSource = makeImage(902, {6, 5}, RenderTextureFormat::Rgba16Float, false);
        const auto depthSource = makeImage(903, {6, 5}, RenderTextureFormat::Depth32Float, true);
        const Viewport::AuxiliaryPlan plan{{motionSource->allocation, motionSource->AcquiredState(), motionSource->RequiredFinalState()},
                                           {depthSource->allocation, depthSource->AcquiredState(), depthSource->RequiredFinalState()},
                                           {{{4, 5}, {6, 3}}}};
        if (expectProbe)
            vulkan.resourceState.state.rejectedImage = VulkanResourceTest::NativeResourceState::RejectedImage{VK_FORMAT_R32_SFLOAT, {6, 5}};
        const auto prepared = RequireValue(Viewport::PreparePairedTargets(viewport, geometry->Resources(), firstSource->allocation,
                                                                          firstSource->AcquiredState(), firstSource->RequiredFinalState(),
                                                                          plan, initialInstances.size()));
        CHECK(Viewport::IsPrepared(viewport, prepared));
        CHECK_FALSE(Viewport::HasPreparedReduction(viewport, prepared));
        const auto first = ImportWriterImage(frontend, firstSource);
        const auto second = ImportWriterImage(frontend, secondSource);
        const auto motion = ImportWriterImage(frontend, motionSource);
        const auto depth = ImportWriterImage(frontend, depthSource);
        const Viewport::AuxiliaryImages pair{motion.texture, depth.texture, motion.views, depth.views};

        auto clip = Math::Mat4::Identity();
        clip.values[12] = -2.0F;
        clip.values[13] = -3.0F;
        clip.values[14] = 0.5F;
        std::array eyes{MultiviewSceneView{0, clip}, MultiviewSceneView{1, clip}};
        MultiviewPublication publication{1, 1, 1, 1, support.deviceIncarnation, support.capabilityRevision};
        Viewport::MotionInput motionFrame{{publication, 1, 1'000'000}, objects};
        const auto predecessor = motionFrame.frame;
        CHECK(Viewport::Bind(viewport, first.texture, first.views, publication, eyes, instances, &motionFrame,
                             Editor::EditorXrProjectionAlpha::Opaque, &pair)
                  .HasError());
        const std::array colorRects{MultiviewRenderRectangle{1, 1, 5, 7}, MultiviewRenderRectangle{2, 0, 6, 4}};
        auto outside = colorRects;
        ++outside.back().width;
        CHECK(Viewport::Bind(viewport, first.texture, first.views, publication, eyes, instances, &motionFrame,
                             Editor::EditorXrProjectionAlpha::Opaque, nullptr, nullptr, outside)
                  .HasError());
        RequireValue(Viewport::Bind(viewport, first.texture, first.views, publication, eyes, instances, &motionFrame,
                                    Editor::EditorXrProjectionAlpha::Opaque, nullptr, nullptr, colorRects));
        const auto mirror = Viewport::Mirror(viewport, publication.frame, first.views.front());
        REQUIRE(mirror.sampledView == first.views.front());
        CHECK(mirror.u0 == 1.0F / 8.0F);
        CHECK(mirror.u1 == 6.0F / 8.0F);
        CHECK(mirror.v0 == 1.0F / 8.0F);
        CHECK(mirror.v1 == 1.0F);
        const auto submit = [&](const std::uint64_t sequence) {
            CHECK_FALSE(Viewport::TakeCoverage(viewport, motionFrame.frame));
            auto frame = RequireValue(frontend.BeginFrame({sequence, {8, 8}}));
            const auto encoded = RequireValue(Viewport::Execute(viewport, frame, {}));
            CHECK(RequireValue(Viewport::ResolveSubmission(viewport, encoded)) == Viewport::SubmissionState::Pending);
            RequireValue(frame.Present());
            CHECK(RequireValue(Viewport::ResolveSubmission(viewport, encoded)) == Viewport::SubmissionState::Accepted);
            auto other = encoded;
            ++other.signal.value;
            CHECK(Viewport::ResolveSubmission(viewport, other).HasError());
            CHECK_FALSE(Viewport::TakeCoverage(viewport, motionFrame.frame));
            vulkan.commandState.state.Complete();
            RequireValue(Viewport::Poll(viewport));
            if (expectCoverage && sequence == 2) {
                CHECK_FALSE(Viewport::TakeCoverage(viewport, predecessor));
                const auto coverage = Viewport::TakeCoverage(viewport, motionFrame.frame);
                REQUIRE(coverage);
                CHECK(coverage->frame == motionFrame.frame);
                CHECK(coverage->predecessor == predecessor);
                CHECK(coverage->texture.IsValid());
                CHECK(coverage->eyes.front() != coverage->eyes.back());
                const std::array expectedRectangles{MultiviewRenderRectangle{0, 0, expectProbe ? 8U : 4U, expectProbe ? 8U : 5U},
                                                    MultiviewRenderRectangle{0, 0, expectProbe ? 8U : 6U, expectProbe ? 8U : 3U}};
                CHECK(coverage->rectangles == expectedRectangles);
                CHECK(coverage->extent == (expectProbe ? firstSource->allocation.extent : motionSource->allocation.extent));
                CHECK(coverage->completion == encoded.signal);
                CHECK(coverage->pixels.has_value() == expectProbe);
                CHECK(coverage->auxiliary.has_value() == !expectProbe);
                if (expectProbe) {
                    REQUIRE(coverage->pixels);
                    CHECK(coverage->pixels->tiles == probe);
                    CHECK(coverage->pixels->count == 20);
                } else {
                    REQUIRE(coverage->auxiliary);
                    CHECK(coverage->auxiliary->motion == pair.motion);
                    CHECK(coverage->auxiliary->depth == pair.depth);
                    CHECK(coverage->auxiliary->motionViews == pair.motionViews);
                    CHECK(coverage->auxiliary->depthViews == pair.depthViews);
                }
            }
            CHECK_FALSE(Viewport::TakeCoverage(viewport, motionFrame.frame));
            // This is the fixture's caller-supplied projection result, independent of any GPU coverage claim.
            Viewport::CompleteMotion(viewport, motionFrame.frame, true);
        };
        submit(1);
        REQUIRE(vulkan.encoded.scissors.size() >= colorRects.size());
        for (std::size_t eye = 0; eye < colorRects.size(); ++eye) {
            const auto &scissor = vulkan.encoded.scissors[eye];
            const auto &rectangle = colorRects[eye];
            CHECK(scissor.offset.x == static_cast<std::int32_t>(rectangle.x));
            CHECK(scissor.offset.y == static_cast<std::int32_t>(rectangle.y));
            CHECK(scissor.extent.width == rectangle.width);
            CHECK(scissor.extent.height == rectangle.height);
        }
        const auto previousDraws = vulkan.encoded.drawCalls.size();
        REQUIRE(previousDraws == instances.size() * 2);
        CHECK(fixture.vulkan->port.motionUniformWrites == 0);
        const auto begins = vulkan.encoded.renderingCalls.size();
        ++publication.frame;
        ++motionFrame.frame.projectionSequence;
        motionFrame.frame.predictedDisplayTimeNanoseconds += 1'000'000;
        motionFrame.frame.publication = publication;
        eyes.back().worldToClip.values[12] += 0.125F;
        RequireValue(Viewport::Bind(viewport, second.texture, second.views, publication, eyes, instances, &motionFrame,
                                    Editor::EditorXrProjectionAlpha::Opaque, expectProbe ? nullptr : &pair));
        submit(2);
        REQUIRE(vulkan.encoded.coverageCopies.size() == (expectProbe ? 2 : 0));
        if (expectProbe) {
            const auto &copy = vulkan.encoded.coverageCopies;
            CHECK(copy[0].imageSubresource.baseArrayLayer == 0);
            CHECK(copy[0].imageOffset.x == 1);
            CHECK(copy[1].imageSubresource.baseArrayLayer == 1);
            CHECK(copy[1].imageOffset.x == 2);
            CHECK(copy[1].bufferOffset == 12 * sizeof(float));
        }
        const auto expected = coverageMode == CoverageMode::Fits ? 6U : 4U;
        CHECK(vulkan.encoded.drawCalls.size() == previousDraws + expected * instances.size());
        REQUIRE(vulkan.encoded.renderingCalls.size() == begins + expected);
        const auto commands = std::span{vulkan.encoded.renderingCalls}.subspan(begins);
        CHECK(commands[2].extent.width == (expectProbe ? 8U : 4U));
        CHECK(commands[2].extent.height == (expectProbe ? 8U : 5U));
        CHECK(commands[3].extent.width == (expectProbe ? 8U : 6U));
        CHECK(commands[3].extent.height == (expectProbe ? 8U : 3U));
        CHECK(commands[2].depth);
        CHECK(commands[3].depth);
        CHECK(commands[2].colorClear.color.float32[3] == 0.0F);
        CHECK(commands[3].colorClear.color.float32[3] == 0.0F);
        CHECK(fixture.vulkan->port.motionUniformWrites == (coverageMode == CoverageMode::Fits ? 2 : 1) * instances.size());
        CHECK(vulkan.commandState.state.accepted.size() == 2);
        CHECK(vulkan.commandState.state.waitCalls == 0);
        RequireValue(Viewport::Retire(viewport));
        CHECK_FALSE(Viewport::IsPrepared(viewport, prepared));
        for (const auto &image : {first, second, motion, depth}) {
            for (const auto view : image.views)
                RequireValue(frontend.ReleaseTextureView(view));
            RequireValue(frontend.ReleaseTexture(image.texture));
        }
        RequireValue(frontend.ProcessResourceRequests());
    }

    TEST_CASE("Real installed Play suspends XR admission while the bounded event poll has unread work", "[xr][application][play][events]") {
        ApplicationFixture fixture{true};
        auto scene = PublishPlay(fixture);
        using enum Host::OpenXRPlayPresentation;
        REQUIRE(fixture.play->PresentationState() == FrameAdmitted);
        fixture.script.clock.sample = 1;
        REQUIRE(fixture.play->PrepareRenderFrame(1).Value());
        REQUIRE(fixture.play->FinishGui(false).HasValue());
        const auto polls = fixture.script.events.polls;
        for (std::uint32_t index = 0; index < Native::OpenXRSessionEvents::MaximumEventsPerPoll; ++index)
            fixture.script.events.Push(XR_SESSION_STATE_FOCUSED);
        fixture.script.events.Push(XR_SESSION_STATE_VISIBLE);

        REQUIRE(fixture.play->PollEvents().HasValue());
        CHECK(fixture.play->PresentationState() == Pending);
        const auto inspecting = fixture.play->ReadInspection();
        CHECK(inspecting.status == Editor::EditorXrInspectionStatus::EventsPending);
        CHECK(inspecting.trackingRevision == 0);
        CHECK_FALSE(inspecting.focused);
        CHECK(fixture.script.events.polls - polls == Native::OpenXRSessionEvents::MaximumEventsPerPoll);
        REQUIRE(fixture.play->ProgressRenderTail().HasValue());
        CHECK(fixture.script.frames.ends == 0);
        const auto prepared = fixture.play->PrepareRenderFrame(2);
        REQUIRE(prepared.HasValue());
        CHECK_FALSE(prepared.Value());
        CHECK(fixture.script.frames.waits == 1);
        CHECK_FALSE(fixture.play->MirrorView(1).IsValid());
        REQUIRE(fixture.play->PollEvents().HasValue());
        CHECK(fixture.play->PresentationState() == FrameAdmitted);
        CHECK(fixture.script.frames.ends == 1);
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("Real installed Play consumes runtime loss before the frame tail and fences future preparation",
              "[xr][application][play][events]") {
        const Input::RawInputSnapshot raw{};
        const CancellationSource cancellation;
        ApplicationFixture fixture{true};
        auto scene = PublishPlay(fixture);
        fixture.script.clock.sample = 1;
        REQUIRE(fixture.play->PrepareRenderFrame(1).Value());
        REQUIRE(fixture.play->FinishGui(false).HasValue());
        bool instanceLost = false;
        SECTION("session loss preserves the same selected discovery for a new Play occurrence") {
            fixture.script.events.pollResult = XR_ERROR_SESSION_LOST;
        }
        SECTION("instance loss rejects reuse of the startup-selected graphics binding") {
            fixture.script.events.loseInstance = true;
            instanceLost = true;
        }
        REQUIRE(fixture.play->PollEvents().HasValue());
        CHECK_FALSE(fixture.play->UsesXrScene());
        CHECK_FALSE(fixture.play->MirrorView(1).IsValid());
        CHECK(fixture.script.frames.ends == 0);
        CHECK(fixture.script.swapchain.releases == 0);
        REQUIRE(fixture.play->PollEvents().HasValue());
        CHECK(fixture.script.native.liveSessions == 0);
        CHECK(fixture.script.native.liveInstances == 1);
        CHECK(fixture.script.frames.ends == 0);
        CHECK(fixture.script.swapchain.releases == 0);
        CHECK(fixture.script.events.ends == 0);
        CHECK(fixture.vulkan->native.commandState.state.waitCalls == 0);
        // The application must commit the neutral Input cutoff before another occurrence can reserve a source.
        REQUIRE(fixture.play->BuildInputSnapshot({.frameNumber = 2, .cancellation = cancellation.Token()}, raw).HasValue());
        REQUIRE(fixture.play->SetPlayState(Editor::EditorPlayState::Idle).HasValue());
        auto replacement = RequireValue(Runtime::RuntimeScene::Create(fixture.definition, {2}));
        auto participant = fixture.play->MakeSceneParticipant();
        auto prepared = participant->Prepare(fixture.definition, replacement->View());
        if (instanceLost) {
            REQUIRE(prepared.HasError());
            CHECK(prepared.ErrorValue().code.Value() == XR::XRErrors::RuntimeUnavailable.code.Value());
            CHECK_FALSE(fixture.play->ReadSetup().rendererReady);
            CHECK(fixture.play->RequestSetupTest().HasError());
        } else {
            auto preparedScene = RequireValue(std::move(prepared));
            REQUIRE(preparedScene->ValidatePublication().HasValue());
            preparedScene->Publish();
            scene->Shutdown();  // A delayed outgoing candidate cannot retire the replacement.
            CHECK(fixture.play->UsesXrScene());
            CHECK(fixture.script.native.liveSessions == 1);
            preparedScene->Shutdown();
        }
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("Real installed Play closes nonrendering and failed predictions through the native zero-layer protocol",
              "[xr][application][play][frame]") {
        ApplicationFixture fixture{true};
        auto scene = PublishPlay(fixture);
        fixture.script.clock.sample = 1;
        SECTION("native runtime declines rendering") {
            INFO("native runtime declines rendering");
            fixture.script.frames.render = false;
        }
        SECTION("native wait failure retains no borrowed eye") {
            INFO("native wait failure retains no borrowed eye");
            fixture.script.frames.waitResult = XR_ERROR_RUNTIME_FAILURE;
        }
        SECTION("prediction misses actual converted deadline") {
            INFO("prediction misses actual converted deadline");
            fixture.script.clock.sample = 100'000'000;
        }
        SECTION("successful acquisition is explicitly aborted before submission") {
            INFO("successful acquisition is explicitly aborted before submission");
            REQUIRE(fixture.play->PrepareRenderFrame(1).Value());
            CHECK_FALSE(fixture.play->MirrorView(1).IsValid());
            REQUIRE(fixture.play->FinishGui(false).HasValue());
            REQUIRE(fixture.play->ProgressRenderTail().HasValue());
            CHECK(fixture.script.frames.layers == 0);
            scene->Shutdown();
            REQUIRE(RequireValue(fixture.ClosePlay()));
            CHECK(fixture.script.events.exits == 1);
            CHECK(fixture.script.events.ends == 1);
            return;
        }
        const auto prepared = fixture.play->PrepareRenderFrame(1);
        CHECK((prepared.HasError() || !prepared.Value()));
        CHECK_FALSE(fixture.play->MirrorView(1).IsValid());
        static_cast<void>(fixture.play->ProgressRenderTail());
        scene->Shutdown();
        fixture.script.frames.waitResult = XR_SUCCESS;
        fixture.script.frames.beginResult = XR_SUCCESS;
        REQUIRE(RequireValue(fixture.ClosePlay()));
        CHECK(fixture.script.events.exits == 1);
        CHECK(fixture.script.events.ends == 1);
    }

    TEST_CASE("OpenXR Play locates presentation poses only when the projection image is ready",
              "[xr][application][play][frame][late-pose]") {
        using Deadline = XR::OpenXRInternal::NativeFrameDeadline;
        XR::OpenXRInternal::NativeFrameMetricHandles metrics;
#if HORO_ENABLE_TELEMETRY
        OpenXR::FrameMetricRecorder recorder;
        recorder.Start();
        metrics = recorder.handles;
#endif
        ApplicationFixture fixture{true};
        fixture.CreatePlay({}, metrics);
        auto scene = ActivatePlay(fixture, std::nullopt);
        auto cutoff = std::make_unique<AppInputSample>(*fixture.play);
        REQUIRE(fixture.scheduler->AddParticipant(std::move(cutoff)).HasValue());
        REQUIRE(fixture.scheduler->Startup().HasValue());
        REQUIRE(fixture.scheduler->RunFrame().HasValue());
        const auto inputRevision = fixture.play->ReadInspection().trackingRevision;
        REQUIRE(inputRevision != 0);
        auto &script = fixture.script;
        const auto located = [&] {
            return std::ranges::count(script.native.calls, "locate-views");
        };
        const auto previousLocations = located();
        script.clock.sample = 1;
        script.swapchain.timeout = true;
        REQUIRE_FALSE(RequireValue(fixture.play->PrepareRenderFrame(1)));
        CHECK(located() == previousLocations);
        CHECK(script.frames.waits == 1);
        CHECK(script.swapchain.releases == 0);

        [[maybe_unused]] std::array<unsigned, 4> expectedDeadlines{};
        script.swapchain.timeout = false;
        SECTION("the renderer and compositor use one late view pose at the original prediction") {
            script.presentation.eyeHeight = 0.125F;
            REQUIRE(RequireValue(fixture.play->PrepareRenderFrame(2)));
            expectedDeadlines[static_cast<std::size_t>(Deadline::WithinBudget)] = 1;
            CHECK(located() == previousLocations + 1);
            CHECK(script.presentation.time == script.frames.prediction);
            auto frame = RequireValue(fixture.frontend->BeginFrame({2, {8, 8}}));
            RequireValue(fixture.play->ExecuteRenderFrame(frame, {}));
            RequireValue(frame.Present());
            RequireValue(fixture.play->FinishGui(true));
            fixture.vulkan->native.commandState.state.Complete();
            RequireValue(fixture.play->ProgressRenderTail());
            REQUIRE(script.frames.layers == 1);
            REQUIRE(script.frames.views == 2);
            CHECK(script.frames.encoded[0].pose.position.y == Catch::Approx(0.125F));
            CHECK(script.frames.encoded[1].pose.position.y == Catch::Approx(0.125F));
        }
        SECTION("a malformed late pose drains the acquired image without publishing a projection") {
            script.presentation.malformedFov = true;
            const auto rejected = fixture.play->PrepareRenderFrame(2);
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == XR::XRErrors::ViewPlanInvalid.code.Value());
            CHECK(located() == previousLocations + 1);
            RequireValue(fixture.play->ProgressRenderTail());
            CHECK(script.frames.layers == 0);
        }
        SECTION("an expired frame is retired without sampling obsolete views") {
            script.clock.sample = 100'000'000;
            REQUIRE_FALSE(RequireValue(fixture.play->PrepareRenderFrame(2)));
            expectedDeadlines[static_cast<std::size_t>(Deadline::DisplayMissed)] = 1;
            CHECK(located() == previousLocations);
            CHECK(script.frames.layers == 0);
        }
        SECTION("image wait crossing the CPU or display deadline cannot admit a projection") {
            const auto deadline = GENERATE(Deadline::CpuSubmissionMissed, Deadline::DisplayMissed);
            script.swapchain.afterCall = [&](const std::string_view operation) {
                if (operation == "wait")
                    script.clock.sample = script.frames.prediction - (deadline == Deadline::CpuSubmissionMissed ? 1 : 0);
            };
            const auto prepared = fixture.play->PrepareRenderFrame(2);
            script.swapchain.afterCall = {};
            CHECK_FALSE(RequireValue(prepared));
            CHECK(script.frames.ends == 1);
            CHECK(script.swapchain.releases == 1);
            expectedDeadlines[static_cast<std::size_t>(deadline)] = 1;
            if (prepared.Value())
                RequireValue(fixture.play->FinishGui(false));
            RequireValue(fixture.play->ProgressRenderTail());
            CHECK(script.frames.layers == 0);
            CHECK(fixture.vulkan->native.encoded.renderingCalls.empty());
        }
        SECTION("clock conversion failure after locating the presentation pose retains actionable zero-layer debt") {
            script.clock.onConvert = [&] {
                if (located() > previousLocations)
                    script.clock.result = XR_ERROR_TIME_INVALID;
            };
            const auto prepared = fixture.play->PrepareRenderFrame(2);
            script.clock.onConvert = {};
            script.clock.result = XR_SUCCESS;
            CHECK(prepared.HasError());
            if (prepared.HasError()) {
                CHECK(prepared.ErrorValue().code.Value() == XR::XRErrors::OperationUnavailable.code.Value());
                CHECK(prepared.ErrorValue().message.find(std::to_string(XR_ERROR_TIME_INVALID)) != std::string::npos);
            } else if (prepared.Value()) {
                RequireValue(fixture.play->FinishGui(false));
            }
            expectedDeadlines.back() = 1;
            RequireValue(fixture.play->ProgressRenderTail());
            CHECK(script.frames.layers == 0);
            CHECK(fixture.vulkan->native.encoded.renderingCalls.empty());
        }
        CHECK(script.frames.waits == 1);
        CHECK(script.frames.ends == 1);
        CHECK(script.swapchain.releases == 1);
        CHECK(fixture.play->ReadInspection().trackingRevision == inputRevision);
        CHECK(fixture.vulkan->native.commandState.state.waitCalls == 0);
        fixture.scheduler->Shutdown();
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
#if HORO_ENABLE_TELEMETRY
        recorder.Finish();
        for (unsigned index = 0; index < expectedDeadlines.size(); ++index)
            CHECK(recorder.sink->Total("horo.xr.cpu_deadline", index) == expectedDeadlines[index]);
#endif
    }

    namespace {
        enum class FrameFailurePoint : std::uint8_t {
            Wait,
            Begin,
            End
        };

        /** @brief Drives the ordinary frame entry through the exact native failure under test. */
        Result<void> FailNativeFrame(ApplicationFixture &fixture, const FrameFailurePoint point, const XrResult failure) {
            auto &frames = fixture.script.frames;
            if (point == FrameFailurePoint::Wait)
                frames.waitResult = failure;
            if (point == FrameFailurePoint::Begin)
                frames.beginResult = failure;
            const auto prepared = fixture.play->PrepareRenderFrame(1);
            if (prepared.HasError())
                return Result<void>::Failure(prepared.ErrorValue());
            REQUIRE(point == FrameFailurePoint::End);
            REQUIRE(prepared.Value());
            auto frame = RequireValue(fixture.frontend->BeginFrame({1, {8, 8}}));
            RequireValue(fixture.play->ExecuteRenderFrame(frame, {}));
            RequireValue(frame.Present());
            RequireValue(fixture.play->FinishGui(true));
            RequireValue(fixture.play->ProgressRenderTail());
            CHECK(frames.ends == 0);
            fixture.vulkan->native.commandState.state.Complete();
            frames.endResult = failure;
            return fixture.play->ProgressRenderTail();
        }
    }  // namespace

    TEST_CASE("Native frame loss withdraws installed Play admission before the next event", "[xr][application][play][frame][recovery]") {
        const auto point = GENERATE(FrameFailurePoint::Wait, FrameFailurePoint::Begin, FrameFailurePoint::End);
        const auto failure = GENERATE(XR_ERROR_SESSION_LOST, XR_ERROR_INSTANCE_LOST, XR_ERROR_RUNTIME_FAILURE);
        const bool loss = failure != XR_ERROR_RUNTIME_FAILURE;
        CAPTURE(point, failure);
        using enum XR::XRProjectFeaturePolicy;
        constexpr Input::PlayerId player = 7;
        ApplicationFixture fixture{true, 6, Unrequested, Unrequested, Unrequested, false, PointerBindingDocument()};
        fixture.script.actions.tracking.enabled = true;
        auto scene = PublishPlay(fixture, player);
        auto sampler = std::make_unique<AppInputSample>(*fixture.play);
        const auto *observed = sampler.get();
        RequireValue(fixture.scheduler->AddParticipant(std::move(sampler)));
        RequireValue(fixture.scheduler->Startup());
        fixture.script.clock.sample = 1;
        RequireValue(fixture.scheduler->RunFrame());
        REQUIRE(observed->result);
        RequireValue(*observed->result);
        REQUIRE(fixture.play->ReadWorldUiPointer(player));
        REQUIRE(fixture.play->ReadSetup().rendererReady);

        const auto failed = FailNativeFrame(fixture, point, failure);
        REQUIRE(failed.HasError());
        CHECK(failed.ErrorValue().message.find(std::to_string(failure)) != std::string::npos);
        const auto inspection = fixture.play->ReadInspection();
        using Editor::EditorXrInspectionStatus;
        CHECK(inspection.status == (loss ? EditorXrInspectionStatus::Stale : EditorXrInspectionStatus::Current));
        CHECK(fixture.play->ReadWorldUiPointer(player).has_value() == !loss);
        if (loss) {
            CHECK(inspection.trackingRevision == 0);
            CHECK_FALSE(inspection.focused);
        }
        CHECK(fixture.play->ReadSetup().rendererReady == (failure != XR_ERROR_INSTANCE_LOST));
        CHECK(fixture.script.frames.ends == (point == FrameFailurePoint::End ? 1 : 0));
        CHECK(fixture.script.swapchain.releases == (point == FrameFailurePoint::End ? 1 : 0));
        CHECK(fixture.script.events.exits == 0);

        fixture.scheduler->Shutdown();
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
        CHECK(fixture.script.frames.ends == (point == FrameFailurePoint::End ? 1 : 0));
        if (loss) {
            CHECK(fixture.script.events.exits == 0);
            CHECK(fixture.script.events.ends == 0);
        }
        CHECK(fixture.script.native.liveSessions == 0);
    }

    namespace {
        /** @brief Injects one late native presentation failure after the current Input cutoff and image import. */
        Result<bool> FailPresentationLocate(ApplicationFixture &fixture, const std::string_view operation, const XrResult failure) {
            auto &script = fixture.script;
            if (failure != XR_SUCCESS) {
                script.native.fail = operation;
                script.native.failureResult = failure;
            } else if (operation == "locate-views") {
                script.presentation.malformedFov = true;
            } else {
                script.actions.tracking.flags = XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
            }
            const auto prior = std::ranges::count(script.native.calls, operation);
            auto prepared = fixture.play->PrepareRenderFrame(1);
            script.native.fail = {};
            CHECK(std::ranges::count(script.native.calls, operation) == prior + 1);
            CHECK(script.swapchain.imageCalls.size() == 2);
            CHECK(script.swapchain.releases == 0);
            return prepared;
        }

        /** @brief Confirms that only definitive owner loss abandons the normal native frame tail. */
        void CheckPresentationLossTail(ApplicationFixture &fixture, const bool loss) {
            RequireValue(fixture.play->ProgressRenderTail());
            const auto &script = fixture.script;
            CHECK(script.frames.ends == (loss ? 0 : 1));
            CHECK(script.frames.layers == 0);
            CHECK(script.swapchain.imageCalls.size() == (loss ? 2 : 3));
            CHECK(script.swapchain.releases == (loss ? 0 : 1));
            CHECK(script.swapchain.destroys == 0);
            CHECK(fixture.vulkan->native.encoded.renderingCalls.empty());
        }
    }  // namespace

    TEST_CASE("Definitive late OpenXR presentation loss withdraws the installed current action and frame",
              "[xr][application][play][frame][recovery][late-pose]") {
        const auto operation = GENERATE(std::string_view{"locate-views"}, std::string_view{"locate-space"});
        const auto failure =
            GENERATE(XR_ERROR_SESSION_LOST, XR_ERROR_INSTANCE_LOST, XR_ERROR_RUNTIME_FAILURE, XR_SESSION_LOSS_PENDING, XR_SUCCESS);
        const bool loss = failure == XR_ERROR_SESSION_LOST || failure == XR_ERROR_INSTANCE_LOST;
        CAPTURE(operation, failure);
        using enum XR::XRProjectFeaturePolicy;
        using Editor::EditorXrInspectionStatus;
        constexpr Input::PlayerId player = 7;
        ApplicationFixture fixture{true, 6, Unrequested, Unrequested, Unrequested, false, PointerBindingDocument()};
        fixture.script.actions.tracking.enabled = true;
        auto scene = PublishPlay(fixture, player);
        auto sampler = std::make_unique<AppInputSample>(*fixture.play);
        const auto *observed = sampler.get();
        RequireValue(fixture.scheduler->AddParticipant(std::move(sampler)));
        RequireValue(fixture.scheduler->Startup());
        fixture.script.clock.sample = 1;
        RequireValue(fixture.scheduler->RunFrame());
        REQUIRE(observed->result);
        RequireValue(*observed->result);
        REQUIRE(fixture.play->ReadWorldUiPointer(player));

        const auto failed = FailPresentationLocate(fixture, operation, failure);
        REQUIRE(failed.HasError());
        if (failure != XR_SUCCESS) {
            const auto &expected =
                loss || failure == XR_SESSION_LOSS_PENDING ? XR::XRErrors::RuntimeUnavailable : XR::XRErrors::OperationUnavailable;
            CHECK(failed.ErrorValue().domain.Value() == expected.domain.Value());
            CHECK(failed.ErrorValue().code.Value() == expected.code.Value());
            CHECK(failed.ErrorValue().message.find(std::to_string(failure)) != std::string::npos);
        }
        const auto inspection = fixture.play->ReadInspection();
        CHECK(inspection.status == (loss ? EditorXrInspectionStatus::Stale : EditorXrInspectionStatus::Current));
        CHECK(fixture.play->ReadWorldUiPointer(player).has_value() == !loss);
        CHECK(fixture.play->ReadSetup().rendererReady == (failure != XR_ERROR_INSTANCE_LOST));
        CheckPresentationLossTail(fixture, loss);

        fixture.scheduler->Shutdown();
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
        CHECK(fixture.script.swapchain.destroys == 1);
        if (loss) {
            CHECK(fixture.script.frames.ends == 0);
            CHECK(fixture.script.swapchain.imageCalls.size() == 2);
            CHECK(fixture.script.events.exits == 0);
            CHECK(fixture.script.events.ends == 0);
        }
    }

    namespace {
        /** @brief Drives the installed color owner to the native image call under test. */
        Result<void> FailColorImage(ApplicationFixture &fixture, const std::string_view operation, const XrResult failure) {
            auto &swapchain = fixture.script.swapchain;
            if (operation != "release") {
                swapchain.fail = operation;
                swapchain.failure = failure;
                const auto prepared = fixture.play->PrepareRenderFrame(1);
                swapchain.fail = {};
                return prepared.HasError() ? Result<void>::Failure(prepared.ErrorValue()) : Result<void>::Success();
            }
            REQUIRE(RequireValue(fixture.play->PrepareRenderFrame(1)));
            auto frame = RequireValue(fixture.frontend->BeginFrame({1, {8, 8}}));
            RequireValue(fixture.play->ExecuteRenderFrame(frame, {}));
            RequireValue(frame.Present());
            RequireValue(fixture.play->FinishGui(true));
            RequireValue(fixture.play->ProgressRenderTail());
            fixture.vulkan->native.commandState.state.Complete();
            swapchain.fail = operation;
            swapchain.failure = failure;
            auto retired = fixture.play->ProgressRenderTail();
            swapchain.fail = {};
            return retired;
        }
    }  // namespace

    namespace {
        /** @brief Stages signed paired allocations through the actual coordinated reprojection route. */
        void PrepareCoordinatedLossFixture(ApplicationFixture &fixture) {
            using namespace Render;

            struct ScriptedColdKernel final : IResidentStereoCoverageReducer {};

            static constexpr std::array<std::int64_t, 3> formats{VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R16G16B16A16_SFLOAT,
                                                                 VK_FORMAT_D32_SFLOAT};
            fixture.script.census.formats = formats.size();
            fixture.script.census.formatPublication = formats;
            const auto motion = ApplicationVulkanFixture::CookMotion();
            fixture.viewport->StageXrMotionProgram(
                RequireValue(Editor::LoadEditorVulkanMultiviewMotionCook(motion.compiled.payload,
                                                                         RequireValue(EncodeReflectedShaderArtifact(motion.reflected)))));
            const auto coverage = ApplicationVulkanFixture::CookCoverage();
            fixture.viewport->StageXrCoverageProgram(RequireValue(
                Editor::LoadEditorVulkanMultiviewCoverageCook(coverage.compiled.payload,
                                                              RequireValue(EncodeReflectedShaderArtifact(coverage.reflected)))));
            fixture.viewport->StageXrCoverageReductionProgram({{1}});
            fixture.vulkan->port.prepareColdReduction = [](const auto &) -> Result<std::shared_ptr<IResidentStereoCoverageReducer>> {
                return Result<std::shared_ptr<IResidentStereoCoverageReducer>>::Success(std::make_shared<ScriptedColdKernel>());
            };
            fixture.script.clock.sample = 1;
        }

        /** @brief Publishes accepted recording without forcing the fake queue to finish. */
        void SubmitAuxiliaryLossFrame(ApplicationFixture &fixture, const std::uint64_t number) {
            auto frame = RequireValue(fixture.frontend->BeginFrame({number, {8, 8}}));
            RequireValue(fixture.play->ExecuteRenderFrame(frame, {}));
            RequireValue(frame.Present());
            RequireValue(fixture.play->FinishGui(true));
        }

        /** @brief Drives coordinated acquire/wait or omitted release on the first auxiliary owner. */
        Result<void> FailCoordinatedImage(ApplicationFixture &fixture, const std::string_view operation, const XrResult failure) {
            auto &swapchain = fixture.script.swapchain;
            if (operation == "release") {
                swapchain.timeoutSwapchain = OpenXR::NativeHandle<XrSwapchain>(2);
                REQUIRE(RequireValue(fixture.play->PrepareRenderFrame(2)));
                SubmitAuxiliaryLossFrame(fixture, 2);
            }
            swapchain.failureSwapchain = OpenXR::NativeHandle<XrSwapchain>(1);
            swapchain.fail = operation;
            swapchain.failure = failure;
            auto call = [&]() -> Result<void> {
                if (operation == "release")
                    return fixture.play->ProgressRenderTail();
                const auto prepared = fixture.play->PrepareRenderFrame(2);
                return prepared.HasError() ? Result<void>::Failure(prepared.ErrorValue()) : Result<void>::Success();
            }();
            swapchain.fail = {};
            swapchain.timeoutSwapchain = XR_NULL_HANDLE;
            return call;
        }
    }  // namespace

    TEST_CASE("Definitive first auxiliary image loss stops coordinated Play and its sibling native image calls",
              "[xr][application][play][reprojection][recovery]") {
        const auto operation = GENERATE(std::string_view{"acquire"}, std::string_view{"wait"}, std::string_view{"release"});
        using enum XR::XRProjectFeaturePolicy;
        ApplicationFixture fixture{true, 5, Unrequested, Unrequested, Unrequested, true};
        PrepareCoordinatedLossFixture(fixture);
        auto scene = PublishPlay(fixture);
        REQUIRE(RequireValue(fixture.play->PrepareRenderFrame(1)));
        SubmitAuxiliaryLossFrame(fixture, 1);
        fixture.vulkan->native.commandState.state.Complete();
        RequireValue(fixture.play->ProgressRenderTail());
        REQUIRE(fixture.script.frames.ends == 1);
        fixture.script.frames.prediction += 1'000'000;

        const auto failure = XR_ERROR_INSTANCE_LOST;
        const auto failed = FailCoordinatedImage(fixture, operation, failure);
        CAPTURE(operation);
        CHECK(failed.HasError());
        if (failed.HasError())
            CHECK(failed.ErrorValue().message.find(std::to_string(failure)) != std::string::npos);
        auto &swapchain = fixture.script.swapchain;
        using ImageCall = std::pair<std::string_view, XrSwapchain>;
        const ImageCall expected{operation, OpenXR::NativeHandle<XrSwapchain>(1)};
        const auto faultCall = std::ranges::find(swapchain.imageCalls, expected);
        REQUIRE(faultCall != swapchain.imageCalls.end());
        CHECK(std::next(faultCall) == swapchain.imageCalls.end());
        CHECK_FALSE(fixture.play->ReadSetup().rendererReady);
        const auto inspection = fixture.play->ReadInspection().status;
        CHECK(inspection == Editor::EditorXrInspectionStatus::Stale);
        CHECK(fixture.script.frames.ends == 1);
        CHECK(swapchain.destroys == 0);

        if (inspection != Editor::EditorXrInspectionStatus::Stale) {
            fixture.script.events.Push(XR_SESSION_STATE_LOSS_PENDING);
            RequireValue(fixture.play->PollEvents());
        }
        if (operation == "release" && failed.HasError() && inspection == Editor::EditorXrInspectionStatus::Stale) {
            CHECK_FALSE(RequireValue(fixture.play->Close()));
            CHECK(swapchain.destroys < 3);
            CHECK(fixture.script.native.liveSessions == 1);
        }
        fixture.vulkan->native.commandState.state.Complete();
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
        CHECK(swapchain.destroys == 3);
        CHECK(fixture.script.frames.ends == 1);
    }

    TEST_CASE("Native color image loss withdraws installed Play before the next event", "[xr][application][play][frame][recovery]") {
        const auto operation = GENERATE(std::string_view{"acquire"}, std::string_view{"wait"}, std::string_view{"release"});
        const auto failure = GENERATE(XR_ERROR_SESSION_LOST, XR_ERROR_INSTANCE_LOST, XR_ERROR_RUNTIME_FAILURE);
        const bool loss = failure != XR_ERROR_RUNTIME_FAILURE;
        CAPTURE(operation, failure);
        using enum XR::XRProjectFeaturePolicy;
        constexpr Input::PlayerId player = 7;
        ApplicationFixture fixture{true, 6, Unrequested, Unrequested, Unrequested, false, PointerBindingDocument()};
        fixture.script.actions.tracking.enabled = true;
        auto scene = PublishPlay(fixture, player);
        auto sampler = std::make_unique<AppInputSample>(*fixture.play);
        const auto *observed = sampler.get();
        RequireValue(fixture.scheduler->AddParticipant(std::move(sampler)));
        RequireValue(fixture.scheduler->Startup());
        fixture.script.clock.sample = 1;
        RequireValue(fixture.scheduler->RunFrame());
        REQUIRE(observed->result);
        RequireValue(*observed->result);
        REQUIRE(fixture.play->ReadWorldUiPointer(player));

        const auto failed = FailColorImage(fixture, operation, failure);
        REQUIRE(failed.HasError());
        CHECK(failed.ErrorValue().message.find(std::to_string(failure)) != std::string::npos);
        using Editor::EditorXrInspectionStatus;
        const auto inspection = fixture.play->ReadInspection();
        CHECK(inspection.status == (loss ? EditorXrInspectionStatus::Stale : EditorXrInspectionStatus::Current));
        CHECK(fixture.play->ReadWorldUiPointer(player).has_value() == !loss);
        CHECK(fixture.play->ReadSetup().rendererReady == (failure != XR_ERROR_INSTANCE_LOST));
        CHECK(fixture.script.frames.ends == 0);
        const auto imageCalls = fixture.script.swapchain.imageCalls.size();
        if (loss && inspection.status != EditorXrInspectionStatus::Stale) {
            fixture.script.events.Push(XR_SESSION_STATE_LOSS_PENDING);
            RequireValue(fixture.play->PollEvents());
        }
        fixture.scheduler->Shutdown();
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
        if (loss) {
            CHECK_FALSE(inspection.focused);
            CHECK(inspection.trackingRevision == 0);
            CHECK(fixture.script.swapchain.imageCalls.size() == imageCalls);
            CHECK(fixture.script.events.exits == 0);
            CHECK(fixture.script.events.ends == 0);
            CHECK(fixture.script.frames.ends == 0);
        }
        CHECK(fixture.script.native.liveSessions == 0);
    }

    TEST_CASE("Real installed Play recovers a terminal native begin fault through repeated bounded Close",
              "[xr][application][play][frame][recovery]") {
        ApplicationFixture fixture{true};
        auto scene = PublishPlay(fixture);
        fixture.script.clock.sample = 1;
        fixture.script.frames.beginResult = XR_ERROR_RUNTIME_FAILURE;
        const auto prepared = fixture.play->PrepareRenderFrame(1);
        INFO((prepared.HasError() ? OpenXRProduct::ErrorText(prepared.ErrorValue()) : "unexpected preparation success"));
        REQUIRE(prepared.HasError());
        CHECK(prepared.ErrorValue().code.Value() == XR::XRErrors::OperationUnavailable.code.Value());
        CHECK(prepared.ErrorValue().message.find("begin frame") != std::string::npos);
        CHECK(fixture.script.frames.begins == 1);
        CHECK(fixture.script.frames.ends == 0);
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
        REQUIRE(RequireValue(fixture.ClosePlay()));
        CHECK(fixture.script.frames.ends == 0);
        CHECK(fixture.script.events.ends == 0);
        CHECK(fixture.script.events.exits == 0);
        CHECK(fixture.script.native.liveSessions == 0);
        CHECK(fixture.script.actions.liveSets == 0);
        CHECK(fixture.script.actions.liveActions == 0);
        CHECK(fixture.script.actions.tracking.spaces == 0);
        CHECK(fixture.vulkan->native.commandState.state.waitCalls == 0);
    }

    TEST_CASE("Real installed Play retains its acquired first eye through actual scene and GUI queue completion",
              "[xr][application][play][frame][gui]") {
        ApplicationFixture fixture{true};
        auto scene = PublishPlay(fixture);
        fixture.script.clock.sample = 1;
        const auto sampler = RequireValue(fixture.frontend->CreateSampler({}));
        const auto cooked = ApplicationVulkanFixture::Cook(true);
        const auto layout = RequireValue(Render::PrepareMaterialBindingLayout(cooked.reflected.reflection));
        REQUIRE(RequireValue(Render::ComputeMaterialParameterBufferByteSize(layout, {1})) == 2640);
        REQUIRE(fixture.frontend->ProcessResourceRequests().HasValue());
        REQUIRE(fixture.frontend->ResourceOperationResult(sampler.operation).HasValue());

        REQUIRE(fixture.play->PrepareRenderFrame(1).Value());
        auto frame = RequireValue(fixture.frontend->BeginFrame({1, {8, 8}}));
        REQUIRE(fixture.play->ExecuteRenderFrame(frame, {}).HasValue());
        CHECK(fixture.vulkan->port.multiviewUniformWrites > 0);
        const auto mirror = fixture.play->MirrorView(1);
        REQUIRE(mirror.IsValid());
        CHECK_FALSE(fixture.play->MirrorView(2).IsValid());
        MirrorGui gui{fixture.vulkan->port, mirror.sampledView, sampler.handle};
        RequireValue(frame.ComposeGui(gui));
        CHECK(gui.records == 1);
        REQUIRE(frame.Present().HasValue());
        REQUIRE(fixture.play->FinishGui(true).HasValue());
        CHECK_FALSE(fixture.play->MirrorView(1).IsValid());
        RequireValue(fixture.play->ProgressRenderTail());
        CHECK(fixture.script.swapchain.releases == 0);
        CHECK(fixture.script.frames.ends == 0);
        fixture.vulkan->native.commandState.state.Complete();
        RequireValue(fixture.play->ProgressRenderTail());
        CHECK(fixture.script.swapchain.releases == 1);
        CHECK(fixture.script.frames.ends == 1);
        CHECK(fixture.script.frames.layers == 1);
        CHECK(fixture.script.frames.views == 2);
        REQUIRE(fixture.frontend->ReleaseSampler(sampler.handle).HasValue());
        auto participant = fixture.play->MakeSceneParticipant();
        // Dispatch through the actual canonical const-reference interface, rather than its default no-op retirement.
        auto retirement = RequireValue(participant->PrepareRetirement(fixture.scene->View()));
        REQUIRE(retirement);
        REQUIRE(retirement->ValidatePublication().HasValue());
        retirement->Publish();
        scene->Shutdown();
        REQUIRE(fixture.play->ProgressRenderTail().HasValue());
        REQUIRE(RequireValue(fixture.ClosePlay()));
        CHECK(fixture.script.events.exits == 1);
        CHECK(fixture.script.events.ends == 1);
        CHECK(fixture.script.native.liveSessions == 0);
    }

    /** @brief Drives the ordinary projection timing policy through native submission, cancellation and observed queue completion. */
    static void CheckProjectionTiming(ApplicationFixture &fixture, const bool adaptive, const XrSwapchain imageOwner) {
        auto &script = fixture.script;
        auto &graphics = fixture.vulkan->native.commandState.state;
        graphics.queryResults = {100, 1, 9'500'100, 1};
        constexpr std::uint64_t cancelledFrame = 3;
        constexpr std::uint64_t firstScaledFrame = 7;
        constexpr int recommended = 1024;
        constexpr int scaled = recommended * 95 / 100;
        std::uint32_t observations{};
        for (std::uint64_t number = 1; number <= firstScaledFrame; ++number) {
            CAPTURE(number, adaptive);
            script.clock.sample = script.frames.prediction - script.frames.period / 2;
            REQUIRE(RequireValue(fixture.play->PrepareRenderFrame(number)));
            auto frame = RequireValue(fixture.frontend->BeginFrame({number, {8, 8}}));
            RequireValue(fixture.play->ExecuteRenderFrame(frame, {}));
            RequireValue(fixture.play->FinishGui(true));
            if (number == cancelledFrame) {
                frame.Cancel();
            } else {
                RequireValue(frame.Present());
                RequireValue(fixture.play->ProgressRenderTail());
                CHECK(graphics.queryReads == observations);
                CHECK(script.frames.ends == number - 1);
                graphics.Complete();
                if (adaptive)
                    ++observations;
            }
            RequireValue(fixture.play->ProgressRenderTail());
            CHECK(script.frames.ends == number);
            CHECK(script.swapchain.releases == number);
            CHECK(graphics.queryReads == observations);
            if (number == cancelledFrame) {
                CHECK(script.frames.layers == 0);
            } else {
                REQUIRE(script.frames.layers == 1);
                REQUIRE(script.frames.views == 2);
                const auto expected = adaptive && number == firstScaledFrame ? scaled : recommended;
                for (const auto &eye : std::span{script.frames.encoded}.first(2)) {
                    CHECK(eye.subImage.swapchain == imageOwner);
                    CHECK(eye.subImage.imageRect.extent.width == expected);
                    CHECK(eye.subImage.imageRect.extent.height == expected);
                }
            }
            script.frames.prediction += script.frames.period;
        }
        CHECK(graphics.waitCalls == 0);
    }

    TEST_CASE("Signed Play scales projection rectangles only from completed GPU timestamps", "[xr][application][play][frame][timing]") {
        using Timing = ApplicationFixture::ProjectionTiming;
        const auto timing = GENERATE(Timing::Unsupported, Timing::Supported);
        ApplicationFixture fixture{timing};
        auto scene = PublishPlay(fixture);
        CheckProjectionTiming(fixture, timing == Timing::Supported, OpenXR::NativeHandle<XrSwapchain>(1));
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }

    TEST_CASE("Signed Play retains required fixed foveation across optional extension refusal",
              "[xr][application][play][frame][timing][foveation][required-foveation]") {
        enum class Route {
            Supported,
            OptionalExtensionRefused,
            Missing
        };
        const auto route = GENERATE(Route::Supported, Route::OptionalExtensionRefused, Route::Missing);
        CAPTURE(route);
        ConfigurationResolutionRequest request;
        request.invocation.emplace(SettingKey{"xr.features.fixed_foveation"},
                                   ConfigurationInputValue{static_cast<std::int64_t>(XR::XRProjectFeaturePolicy::Required), std::nullopt});
        ApplicationFixture fixture{ApplicationFixture::ProjectionTiming::Supported, route != Route::Missing, 2, std::move(request)};
        auto &script = fixture.script;
        if (route == Route::Missing) {
            const auto discovery = fixture.session->PrepareDiscovery();
            REQUIRE(discovery.HasError());
            CHECK(discovery.ErrorValue().domain.Value() == XR::XRErrors::OperationUnsupported.domain.Value());
            CHECK(discovery.ErrorValue().code.Value() == XR::XRErrors::OperationUnsupported.code.Value());
            CHECK(std::ranges::count(script.native.calls, "instance") == 0);
            CHECK(script.native.liveInstances == 0);
            CHECK(script.native.liveSessions == 0);
            return;
        }
        if (route == Route::OptionalExtensionRefused) {
            script.native.gazeExtension = true;
            script.native.refusedInstanceExtension = XR_EXT_EYE_GAZE_INTERACTION_EXTENSION_NAME;
            ++script.native.extensionCount;
        }
        XR::OpenXRInternal::NativeFrameMetricHandles handles;
#if HORO_ENABLE_TELEMETRY
        OpenXR::FrameMetricRecorder metrics;
        metrics.Start(256);
        handles = metrics.handles;
#endif
        fixture.CreatePlay({}, handles);
        CHECK(std::ranges::count(script.native.calls, "instance") == (route == Route::OptionalExtensionRefused ? 2 : 1));
        CHECK(std::ranges::count(script.native.enabledExtensions, std::string{XR_HTC_FOVEATION_EXTENSION_NAME}) == 1);
        CHECK(std::ranges::count(script.native.enabledExtensions, std::string{XR_EXT_EYE_GAZE_INTERACTION_EXTENSION_NAME}) == 0);
        auto scene = ActivatePlay(fixture, std::nullopt);
        REQUIRE(script.swapchain.foveationModes == std::vector{XR_FOVEATION_MODE_FIXED_HTC});
        CHECK(script.swapchain.creates == 1);
        CheckProjectionTiming(fixture, false, OpenXR::NativeHandle<XrSwapchain>(1));
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
        CHECK(script.swapchain.destroys == 1);
#if HORO_ENABLE_TELEMETRY
        metrics.Finish();
        CHECK(metrics.sink->Total(XR::XRFeatureDecisionState::Required) == 1);
        CHECK(metrics.sink->Total(XR::XRFeatureDecisionState::BaselineProjection) == 0);
#endif
    }

    TEST_CASE("Signed Play uses adaptive resolution only when optional fixed foveation falls back",
              "[xr][application][play][frame][timing][foveation]") {
        using Timing = ApplicationFixture::ProjectionTiming;
        const bool refused = GENERATE(false, true);
        CAPTURE(refused);
        ApplicationFixture fixture{Timing::Supported, true};
        auto &swapchain = fixture.script.swapchain;
        if (refused)
            swapchain.fail = "foveation";
        XR::OpenXRInternal::NativeFrameMetricHandles handles;
#if HORO_ENABLE_TELEMETRY
        OpenXR::FrameMetricRecorder metrics;
        metrics.Start(256);
        handles = metrics.handles;
#endif
        fixture.CreatePlay({}, handles);
        auto scene = ActivatePlay(fixture, std::nullopt);
        REQUIRE(swapchain.foveationModes == std::vector{XR_FOVEATION_MODE_FIXED_HTC});
        CHECK(swapchain.fixedProjection[0].swapchain == OpenXR::NativeHandle<XrSwapchain>(1));
        CHECK(swapchain.fixedProjection[1].swapchain == swapchain.fixedProjection[0].swapchain);
        CHECK(swapchain.creates == (refused ? 2 : 1));
        CHECK(swapchain.destroys == (refused ? 1 : 0));

        CheckProjectionTiming(fixture, refused, OpenXR::NativeHandle<XrSwapchain>(refused ? 2 : 1));
        CHECK(swapchain.foveationModes.size() == 1);
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
        CHECK(swapchain.destroys == swapchain.creates);
#if HORO_ENABLE_TELEMETRY
        metrics.Finish();
        using enum XR::XRFeatureDecisionState;
        CHECK(metrics.sink->Total(OptionalEnabled) == (refused ? 0 : 1));
        CHECK(metrics.sink->Total(BaselineProjection) == (refused ? 1 : 0));
        CHECK(metrics.sink->Total(NotRequested) == 0);
        CHECK(metrics.sink->Total(OptionalDisabled) == 0);
        CHECK(metrics.sink->Total(Required) == 0);
#endif
    }

    TEST_CASE("Real installed Play admits only the exact native queue-accepted projection", "[xr][application][play][frame][submission]") {
        ApplicationFixture fixture{true};
        auto scene = PublishPlay(fixture);
        auto &graphics = fixture.vulkan->native.commandState.state;
        fixture.script.clock.sample = 1;
        enum class NativeOutcome {
            Cancel,
            Accept,
            Reject
        };
        std::uint64_t number{};
        for (const auto outcome : {NativeOutcome::Cancel, NativeOutcome::Accept, NativeOutcome::Reject}) {
            ++number;
            CAPTURE(number);
            REQUIRE(RequireValue(fixture.play->PrepareRenderFrame(number)));
            auto frame = RequireValue(fixture.frontend->BeginFrame({number, {8, 8}}));
            RequireValue(fixture.play->ExecuteRenderFrame(frame, {}));
            // Sealing GUI precedes the product host's native Present.
            RequireValue(fixture.play->FinishGui(true));
            RequireValue(fixture.play->ProgressRenderTail());
            CHECK(fixture.script.frames.ends == number - 1);
            CHECK(fixture.script.swapchain.releases == number - 1);
            switch (outcome) {
                case NativeOutcome::Cancel:
                    frame.Cancel();
                    break;
                case NativeOutcome::Accept:
                    RequireValue(frame.Present());
                    graphics.Complete();
                    break;
                case NativeOutcome::Reject:
                    // A real native submit failure closes this Vulkan graph owner to further submissions.
                    graphics.submitResult = VK_ERROR_OUT_OF_DEVICE_MEMORY;
                    REQUIRE(frame.Present().HasError());
                    break;
            }
            RequireValue(fixture.play->ProgressRenderTail());
            CHECK(fixture.script.frames.ends == number);
            CHECK(fixture.script.swapchain.releases == number);
            CHECK(fixture.script.frames.layers == (outcome == NativeOutcome::Accept ? 1 : 0));
            fixture.script.frames.prediction += 1'000'000;
        }
        scene->Shutdown();
        REQUIRE(RequireValue(fixture.ClosePlay()));
    }
}  // namespace Horo::Tests::OpenXRApplication

#include "OpenXRRealVulkanReprojectionSmoke.inl"

namespace Horo::Tests::OpenXRApplication {
    TEST_CASE("Selected XR depth history keeps ordinary projection on optional second allocation failure", "[xr][vulkan][host][depth]") {
        using namespace Render;
        ApplicationFixture fixture{true};
        const auto cooked = ApplicationVulkanFixture::CookMotion();
        fixture.viewport->StageXrMotionProgram(
            RequireValue(Editor::LoadEditorVulkanMultiviewMotionCook(cooked.compiled.payload,
                                                                     RequireValue(EncodeReflectedShaderArtifact(cooked.reflected)))));
        REQUIRE(fixture.viewport->PrepareXrMotionPipeline(RenderTextureFormat::Rgba16Float, RenderTextureFormat::Depth32Float).Value());
        const auto baseline = fixture.frontend->MemorySnapshot();
        auto &native = fixture.vulkan->native.resourceState.state;
        const auto priorViews = native.createViewCount;
        native.failCreateViewCall = priorViews + 4;
        const auto device = RequireValue(Editor::EditorVulkanXrViewportAccess::Device(*fixture.viewport));
        const RenderTextureDescriptor color{.extent = {8, 8},
                                            .layerCount = 2,
                                            .usage = RenderTextureUsage::RenderAttachment | RenderTextureUsage::Sampled};
        const RenderGraphLogicalState acquired{RenderGraphSynchronizationAccess::ReadWrite,
                                               RenderGraphSynchronizationOperation::ColorAttachment, RenderGraphPipelineScope::Graphics,
                                               RenderGraphTextureLayout::ColorAttachment, device.graphicsIdentity};
        auto final = acquired;
        final.scope = RenderGraphPipelineScope::External;
        REQUIRE(fixture.viewport->PrepareXrGraph({}, color, acquired, final, true).HasValue());
        CHECK(native.createViewCount == priorViews + 4);
        REQUIRE(Editor::EditorVulkanXrViewportAccess::Retire(*fixture.viewport).HasValue());
        CHECK(fixture.frontend->MemorySnapshot().allocationCount == baseline.allocationCount);
        CHECK(fixture.frontend->MemorySnapshot().committedBackingBytes == baseline.committedBackingBytes);
        CHECK(fixture.frontend->UploadSnapshot().pendingRequests == 0);
    }

    TEST_CASE("Actual XR viewport retires failed depth prefixes and admits a fresh preparation", "[xr][vulkan][host][lifecycle]") {
        ApplicationFixture fixture{true};
        auto &frontend = *fixture.frontend;
        auto &state = fixture.vulkan->native.resourceState.state;
        const auto baseline = frontend.MemorySnapshot();
        int failingCall = 1;
        SECTION("depth native realization") {}
        SECTION("first eye view") {
            failingCall = 2;
        }
        SECTION("second eye view after a successful prefix") {
            failingCall = 3;
        }
        state.failCreateViewCall = state.createViewCount + failingCall;
        const auto device = OpenXRProduct::RequireValue(Editor::EditorVulkanXrViewportAccess::Device(*fixture.viewport));
        const Render::RenderTextureDescriptor color{.extent = {8, 8},
                                                    .layerCount = 2,
                                                    .usage =
                                                        Render::RenderTextureUsage::RenderAttachment | Render::RenderTextureUsage::Sampled};
        const Render::RenderGraphLogicalState acquired{Render::RenderGraphSynchronizationAccess::ReadWrite,
                                                       Render::RenderGraphSynchronizationOperation::ColorAttachment,
                                                       Render::RenderGraphPipelineScope::Graphics,
                                                       Render::RenderGraphTextureLayout::ColorAttachment, device.graphicsIdentity};
        auto final = acquired;
        final.scope = Render::RenderGraphPipelineScope::External;
        const auto failed = fixture.viewport->PrepareXrGraph({}, color, acquired, final);
        INFO((failed.HasError() ? OpenXRProduct::ErrorText(failed.ErrorValue()) : "unexpected successful injected realization"));
        REQUIRE(failed.HasError());
        CHECK(failed.ErrorValue().code.Value() == Render::VulkanBackendErrors::ResourceCreationFailed.code.Value());
        const auto original = failed.ErrorValue();
        state.failCreateViewCall = 0;
        REQUIRE(Editor::EditorVulkanXrViewportAccess::Retire(*fixture.viewport).HasValue());
        CHECK(frontend.UploadSnapshot().pendingRequests == 0);
        CHECK(frontend.MemorySnapshot().reservationCount == baseline.reservationCount);
        CHECK(frontend.MemorySnapshot().allocationCount == baseline.allocationCount);
        CHECK(frontend.MemorySnapshot().committedBackingBytes == baseline.committedBackingBytes);
        REQUIRE(fixture.viewport->PrepareXrGraph({}, color, acquired, final).HasValue());
        CHECK(failed.ErrorValue().code.Value() == original.code.Value());
        CHECK(failed.ErrorValue().message == original.message);
        REQUIRE(Editor::EditorVulkanXrViewportAccess::Retire(*fixture.viewport).HasValue());
        CHECK(frontend.MemorySnapshot().allocationCount == baseline.allocationCount);
        CHECK(frontend.MemorySnapshot().committedBackingBytes == baseline.committedBackingBytes);
        CHECK(fixture.vulkan->native.commandState.state.waitCalls == 0);
    }
}  // namespace Horo::Tests::OpenXRApplication
