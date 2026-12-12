#include "../../../support/renderer/MultiviewTestSupport.h"
#include "Horo/Runtime/Render/RenderFrontend.h"
#include "OpenXRMultiviewGraph.h"
#include "OpenXRQualificationFrame.h"
#include "OpenXRSwapchainTestSupport.h"
#include "OpenXRVulkanSwapchain.h"
#include "RenderFrontendResourceAccess.h"
#include "TypedIdentityTestSupport.h"
#include "VulkanExternalGraphBackendTestSupport.h"
#include "runtime/renderer/modules/vulkan/VulkanRenderBackendErrors.h"
#include "support/OpenXRCensusTestSupport.h"
#include "support/OpenXRClockTestSupport.h"
#include "support/OpenXREventScriptTestSupport.h"
#include "support/OpenXRFrameScriptTestSupport.h"
#include "support/OpenXRPresentationTestSupport.h"
#include "support/OpenXRQualificationInputTestSupport.h"

#include <catch2/generators/catch_generators.hpp>

namespace {
    using Horo::Result;
    using namespace Horo::Render;
    using namespace Horo::Render::VulkanResourceTest;
    using namespace Horo::Render::VulkanGraphTest;
    using Horo::Render::VulkanExternalTest::ExternalGraphPacket;

    using Horo::Render::VulkanExternalTest::ExternalGraphBackend;
    using Horo::Render::VulkanExternalTest::ExternalGraphProvider;

    namespace XRTest = Horo::Tests::OpenXR;
    namespace NativeXR = Horo::XR::OpenXRInternal;

    class NativeVulkanGraphics final : public NativeXR::IOpenXRGraphicsBinding {
    public:
        XrGraphicsBindingVulkanKHR binding{XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR};

        NativeVulkanGraphics() {
            binding.instance = NativeHandle<VkInstance>(2);
            binding.physicalDevice = NativeHandle<VkPhysicalDevice>(3);
            binding.device = NativeHandle<VkDevice>(1);
            binding.queueFamilyIndex = 3;
        }

        const char *RequiredExtension() const noexcept override {
            return "XR_KHR_vulkan_enable2";
        }

        Horo::Result<void> ValidatePreparation() const override {
            return binding.instance && binding.physicalDevice && binding.device
                       ? Horo::Result<void>::Success()
                       : Horo::Result<void>::Failure(Horo::MakeError(Horo::XR::XRErrors::OperationUnavailable));
        }

        Horo::Result<void> Validate(const Horo::XR::XRSessionId &) const override {
            return Horo::Result<void>::Success();
        }

        Horo::Result<const XrBaseInStructure *> Prepare(XrInstance, XrSystemId, NativeXR::NativeOpenXRDispatch) override {
            return Horo::Result<const XrBaseInStructure *>::Success(reinterpret_cast<const XrBaseInStructure *>(&binding));
        }

        void Release() noexcept override {}
    };

    struct NativeXRSessionFixture {
        XRTest::Script script;
        XRTest::CensusScript census;
        NativeVulkanGraphics graphics;
        XRTest::Fence fence;
        Horo::XR::XRLoaderPreflightSnapshot preflight{XRTest::Preflight()};
        Horo::XR::XRCapabilitySnapshot capabilities{XRTest::Capabilities()};
        Horo::XR::XRFeaturePlan plan{XRTest::Plan(capabilities)};
        std::shared_ptr<XRTest::CensusLibrary> library{std::make_shared<XRTest::CensusLibrary>()};
        NativeXR::OpenXRNativeSession owner{library, graphics, fence};
        Horo::XR::XRSessionId identity{capabilities.System(), {.index = 1, .generation = 1}};

        explicit NativeXRSessionFixture(const bool depth,
                                        const NativeXR::NativeReprojectionRoute route = NativeXR::NativeReprojectionRoute::None,
                                        const bool enable = true, const bool prepared = false, const bool qualifiedClock = false) {
            script.depthExtension = depth && route == NativeXR::NativeReprojectionRoute::None;
            script.synthesisExtension = route == NativeXR::NativeReprojectionRoute::FrameSynthesisExt;
            script.spaceWarpExtension = route == NativeXR::NativeReprojectionRoute::SpaceWarpFb;
            script.clockExtension = qualifiedClock;
            script.extensionCount = 1 + script.depthExtension + script.synthesisExtension + script.spaceWarpExtension + qualifiedClock;
            std::vector<NativeXR::NativeExtensionRequest> extensions;
            if (qualifiedClock) {
                extensions.push_back({XRTest::ClockExtension, true});
                static constexpr std::array<std::string_view, 1> controllerProfiles{XR_META_TOUCH_CONTROLLER_PLUS_EXTENSION_NAME};
                script.extraExtensions = controllerProfiles;
                ++script.extensionCount;
                extensions.push_back({controllerProfiles.front(), true});
            }
            if (script.depthExtension)
                extensions.push_back({XR_KHR_COMPOSITION_LAYER_DEPTH_EXTENSION_NAME, true});
            if (enable && route != NativeXR::NativeReprojectionRoute::None)
                extensions.push_back(
                    {script.synthesisExtension ? XR_EXT_FRAME_SYNTHESIS_EXTENSION_NAME : XR_FB_SPACE_WARP_EXTENSION_NAME, true});
            if (prepared) {
                REQUIRE(owner
                            .PrepareDiscovery({.selection = {.contractVersion = preflight.ContractVersion(),
                                                             .attempt = preflight.Attempt(),
                                                             .backend = preflight.Backend(),
                                                             .installRecord = preflight.InstallRecord(),
                                                             .productProfile = preflight.ProductProfile(),
                                                             .admittedLoaderVersions = {{1, 0, 0}, {1, 1, 63}}},
                                               .requestedApi = preflight.LoaderApiVersion(),
                                               .extensions = extensions})
                            .HasValue());
                REQUIRE(owner.PrepareSession({preflight, preflight.Attempt()}).HasValue());
            } else {
                REQUIRE(owner
                            .Create({.candidate = identity,
                                     .preflight = preflight,
                                     .capabilities = capabilities,
                                     .plan = plan,
                                     .activeAttempt = preflight.Attempt(),
                                     .extensions = extensions})
                            .HasValue());
            }
        }

        void Activate() {
            REQUIRE(owner
                        .Activate({.candidate = identity,
                                   .preflight = preflight,
                                   .capabilities = capabilities,
                                   .plan = plan,
                                   .activeAttempt = preflight.Attempt()})
                        .HasValue());
        }
    };

    /** @brief Complete XR/native/frontend composition with deterministic reverse-order failure cleanup. */
    struct XRBridgeFixture {
        NativeGraphFixture native;
        NativeXRSessionFixture session;
        XRTest::SwapchainScript xr;
        std::unique_ptr<RenderFrontend> frontend;
        NativeXR::OpenXRVulkanSwapchainImages images;
        NativeXR::OpenXRSwapchain swapchain;
        NativeXR::NativeSwapchainRequest request;
        NativeXR::NativeSwapchainAcquisition acquired;

        static std::unique_ptr<RenderFrontend> CreateFrontend(NativeGraphFixture &native) {
            RenderBackendRegistry registry;
            REQUIRE(
                registry.Register({RenderBackendId{"xr-bridge-test"}, "XR bridge test", std::make_unique<ExternalGraphProvider>(native)})
                    .HasValue());
            REQUIRE(registry.Seal().HasValue());
            return SubmissionTest::Take(RenderFrontend::Create(registry, RenderBackendId{"xr-bridge-test"}, {}));
        }

        explicit XRBridgeFixture(const bool depth,
                                 const Detail::VulkanExternalViewDispatch views = {&FakeCreateImageView, &FakeDestroyImageView},
                                 const NativeXR::NativeReprojectionRoute route = NativeXR::NativeReprojectionRoute::None,
                                 const bool enable = true, const bool prepared = false, const bool qualifiedClock = false)
            : session(depth, route, enable, prepared, qualifiedClock), frontend(CreateFrontend(native)),
              images(*frontend, session.graphics, session.graphics.binding, {1}, views), swapchain(session.owner, images),
              request{.target = {session.identity, {.index = 1, .generation = 1}},
                      .texture = {.extent = {640, 480},
                                  .format = depth ? RenderTextureFormat::Depth32Float : RenderTextureFormat::Rgba8Unorm,
                                  .layerCount = 2,
                                  .usage = RenderTextureUsage::RenderAttachment},
                      .role = depth ? NativeXR::NativeSwapchainRole::Depth : NativeXR::NativeSwapchainRole::Color} {
            xr.format = depth ? VK_FORMAT_D32_SFLOAT : VK_FORMAT_R8G8B8A8_UNORM;
            if (route != NativeXR::NativeReprojectionRoute::None) {
                const std::uint32_t right = route == NativeXR::NativeReprojectionRoute::FrameSynthesisExt ? 800 : 640;
                request.reprojection =
                    NativeXR::NativeReprojectionAllocation{session.preflight.Attempt(), route, {{{640, 512}, {right, 512}}}};
                request.role = depth ? NativeXR::NativeSwapchainRole::ReprojectionDepth : NativeXR::NativeSwapchainRole::Motion;
                request.texture.extent = {right, 512};
                request.texture.usage = RenderTextureUsage::RenderAttachment | RenderTextureUsage::Sampled;
                if (!depth) {
                    request.texture.format = RenderTextureFormat::Rgba16Float;
                    xr.format = VK_FORMAT_R16G16B16A16_SFLOAT;
                }
            }
            REQUIRE(images.Bind(swapchain).HasValue());
        }

        ~XRBridgeFixture() {
            native.commandState.state.Complete();
            (void)frontend->ObserveSubmission({.completion = {{1}, 1}, .expectedDeviceIncarnation = 11});
            (void)swapchain.Close();
            // Drain native commands while retaining the selected device and frontend registry.
            (void)native.graph.BeginShutdown();
            (void)native.graph.PollDrain();
            (void)swapchain.Close();
            (void)session.owner.Close();
            (void)frontend->BeginShutdown();
            (void)frontend->PollDrain();
        }

        void Acquire() {
            REQUIRE(swapchain.Create(request, XRTest::SwapchainScript::GetProc).HasValue());
            REQUIRE(swapchain.Acquire().HasValue());
            REQUIRE(swapchain.Wait(0).Value());
            acquired = SubmissionTest::Take(swapchain.Import());
        }

        ExternalGraphPacket Packet() const {
            const bool depth = NativeXR::IsDepthSwapchain(request.role);
            const RenderGraphLogicalState final{RenderGraphSynchronizationAccess::ReadWrite,
                                                depth ? RenderGraphSynchronizationOperation::DepthStencilAttachment
                                                      : RenderGraphSynchronizationOperation::ColorAttachment,
                                                RenderGraphPipelineScope::External,
                                                depth ? RenderGraphTextureLayout::DepthStencilAttachment
                                                      : RenderGraphTextureLayout::ColorAttachment,
                                                {1}};
            return VulkanExternalTest::ExternalGraph(acquired.texture, request.texture, final);
        }

        void Render(const ExternalGraphPacket &packet) {
            auto frame = SubmissionTest::Take(frontend->BeginFrame({1, {640, 480}}));
            const auto executed = frame.ExecuteSubmittedGraph(packet.graph, packet.workloads, packet.submissions);
            INFO((executed.HasError() ? executed.ErrorValue().message : "complete XR frontend/native graph admitted"));
            REQUIRE(executed.HasValue());
            REQUIRE(frame.Present().HasValue());
        }

        void Complete() {
            native.commandState.state.Complete();
            const auto completed = frontend->ObserveSubmission({.completion = {{1}, 1}, .expectedDeviceIncarnation = 11});
            REQUIRE(completed.HasValue());
            REQUIRE(completed.Value());
        }

        void RejectReacquiredStaleGraph(const ExternalGraphPacket &packet) {
            REQUIRE(swapchain.Acquire().HasValue());
            REQUIRE(swapchain.Wait(0).Value());
            const auto replacement = SubmissionTest::Take(swapchain.Import());
            CHECK(replacement.image.slot.index == acquired.image.slot.index);
            CHECK(replacement.image.slot.generation > acquired.image.slot.generation);
            CHECK(replacement.texture != acquired.texture);
            auto staleFrame = SubmissionTest::Take(frontend->BeginFrame({2, {640, 480}}));
            CHECK(staleFrame.ExecuteSubmittedGraph(packet.graph, packet.workloads, packet.submissions).HasError());
            CHECK(native.commandState.state.accepted.size() == 1);
            // No second submission was accepted: resolve this acquisition through the unrendered abort path.
            REQUIRE(swapchain.PollRelease().Value());
            CHECK(xr.releases == 2);
        }
    };

    TEST_CASE("OpenXR production swapchain adapter renders through frontend graph and releases only after native retirement",
              "[unit][xr][vulkan][external][integration]") {
        bool depth{};
        auto route = NativeXR::NativeReprojectionRoute::None;
        SECTION("projection color") {}
        SECTION("projection depth") {
            depth = true;
        }
        SECTION("EXT motion uses signed floating color and asymmetric native bounds") {
            route = NativeXR::NativeReprojectionRoute::FrameSynthesisExt;
        }
        SECTION("FB synthesis depth without KHR projection depth") {
            route = NativeXR::NativeReprojectionRoute::SpaceWarpFb;
            depth = true;
        }
        XRBridgeFixture fixture{depth, {&FakeCreateImageView, &FakeDestroyImageView}, route};
        CHECK(fixture.session.owner.DiscoverReprojection(fixture.session.preflight.Attempt()).HasError());
        CHECK(fixture.swapchain.CurrentReprojection().HasError());
        fixture.Acquire();
        if (route != NativeXR::NativeReprojectionRoute::None) {
            const auto evidence = fixture.swapchain.CurrentReprojection();
            REQUIRE(evidence.HasValue());
            const auto &acquisition = evidence.Value();
            CHECK(acquisition.evidence.image == fixture.acquired.image);
            CHECK(acquisition.evidence.kind ==
                  (depth ? Horo::XR::XRReprojectionImageKind::Depth : Horo::XR::XRReprojectionImageKind::Motion));
            CHECK(acquisition.evidence.allocation.extent == fixture.request.texture.extent);
            CHECK(acquisition.texture == fixture.acquired.texture);
            CHECK(acquisition.eyeExtents == fixture.request.reprojection->eyeExtents);
            CHECK(fixture.xr.created.format == fixture.xr.format);
            CHECK(fixture.xr.created.usageFlags ==
                  (XR_SWAPCHAIN_USAGE_SAMPLED_BIT |
                   (depth ? XR_SWAPCHAIN_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT)));
        } else {
            CHECK(fixture.swapchain.CurrentReprojection().HasError());
        }
        CHECK(fixture.native.resourceState.state.createViewCount == static_cast<int>(fixture.xr.imageCount * 3));
        auto packet = fixture.Packet();
        fixture.Render(packet);
        const auto pending = fixture.swapchain.PollRelease();
        REQUIRE(pending.HasValue());
        CHECK_FALSE(pending.Value());
        CHECK(fixture.swapchain.Current().HasError());
        CHECK(fixture.swapchain.CurrentReprojection().HasError());
        CHECK(fixture.swapchain.BorrowReleased(fixture.acquired.image).HasError());
        CHECK(fixture.xr.releases == 0);
        CHECK(fixture.native.resourceState.state.destroyViewCount == 0);
        fixture.Complete();
        const auto released = fixture.swapchain.PollRelease();
        INFO((released.HasError() ? released.ErrorValue().message : "native XR release progressed"));
        REQUIRE(released.HasValue());
        CHECK(released.Value());
        CHECK(fixture.xr.releases == 1);
        CHECK(fixture.swapchain.BorrowReleased(fixture.acquired.image).HasValue());
        CHECK(fixture.native.resourceState.state.destroyImageCount == 0);
        CHECK(fixture.native.commandState.state.waitCalls == 0);
        fixture.RejectReacquiredStaleGraph(packet);
        REQUIRE(fixture.swapchain.Close().Value());
        CHECK(fixture.xr.destroys == 1);
        CHECK(fixture.native.resourceState.state.createViewCount == static_cast<int>(fixture.xr.imageCount * 3));
        CHECK(fixture.native.resourceState.state.destroyViewCount == static_cast<int>(fixture.xr.imageCount * 3));
    }

    TEST_CASE("OpenXR auxiliary allocation rejects unnegotiated, stale or mismatched native sizing before swapchain dispatch",
              "[unit][xr][vulkan][reprojection]") {
        bool enable = true;
        bool staleAttempt = false;
        bool wrongRoute = false;
        bool wrongEyeBounds = false;
        bool missingWriterUsage = false;
        SECTION("only advertised") {
            enable = false;
        }
        SECTION("stale loader attempt") {
            staleAttempt = true;
        }
        SECTION("unselected route") {
            wrongRoute = true;
        }
        SECTION("wrong scale for either eye") {
            wrongEyeBounds = true;
        }
        SECTION("missing sampled usage") {
            missingWriterUsage = true;
        }
        XRBridgeFixture fixture{false,
                                {&FakeCreateImageView, &FakeDestroyImageView},
                                NativeXR::NativeReprojectionRoute::FrameSynthesisExt,
                                enable};
        if (staleAttempt)
            fixture.request.reprojection->attempt = {};
        if (wrongRoute)
            fixture.request.reprojection->route = NativeXR::NativeReprojectionRoute::SpaceWarpFb;
        if (wrongEyeBounds)
            fixture.request.reprojection->eyeExtents.front().width += 1;
        if (missingWriterUsage)
            fixture.request.texture.usage = RenderTextureUsage::RenderAttachment;
        CHECK(fixture.swapchain.Create(fixture.request, XRTest::SwapchainScript::GetProc).HasError());
        CHECK(fixture.xr.calls.empty());
        CHECK(fixture.swapchain.Phase() == NativeXR::NativeSwapchainPhase::Empty);
    }

    TEST_CASE("OpenXR auxiliary allocation cannot select an unadvertised native Vulkan format", "[unit][xr][vulkan][reprojection]") {
        XRBridgeFixture fixture{false, {&FakeCreateImageView, &FakeDestroyImageView}, NativeXR::NativeReprojectionRoute::SpaceWarpFb};
        fixture.xr.format = VK_FORMAT_R8G8B8A8_UNORM;
        CHECK(fixture.swapchain.Create(fixture.request, XRTest::SwapchainScript::GetProc).HasError());
        CHECK(fixture.xr.creates == 0);
        CHECK(fixture.xr.destroys == 0);
        CHECK(fixture.xr.calls == std::vector<std::string_view>{"formats", "read-formats"});
    }

    TEST_CASE("OpenXR cold auxiliary allocation is adopted once by the exact promoted session without recreating images",
              "[unit][xr][vulkan][reprojection][preactivation]") {
        using enum NativeXR::NativeSwapchainPhase;
        using enum NativeXR::NativeReprojectionRoute;
        const auto route = GENERATE(FrameSynthesisExt, SpaceWarpFb);
        const bool depth = GENERATE(false, true);
        XRBridgeFixture fixture{depth, {&FakeCreateImageView, &FakeDestroyImageView}, route, true, true};
        const auto &owner = fixture.session;
        const auto &request = fixture.request;
        const NativeXR::NativeSessionPreparation session{owner.preflight, owner.preflight.Attempt()};
        const NativeXR::NativePreparedReprojectionSwapchain allocation{request.target.slot, request.texture, request.role,
                                                                       *request.reprojection};
        CHECK_FALSE(owner.owner.Session().IsValid());
        CHECK(fixture.swapchain.AdoptReprojection(owner.identity).HasError());
        auto stale = allocation;
        stale.selection.attempt = Horo::Tests::IdentityValue<Horo::XR::XRLoaderPreflightAttempt>(99);
        CHECK(fixture.swapchain.StageReprojection(session, stale, XRTest::SwapchainScript::GetProc).HasError());
        CHECK(fixture.xr.calls.empty());
        REQUIRE(fixture.swapchain.StageReprojection(session, allocation, XRTest::SwapchainScript::GetProc).HasValue());
        REQUIRE(fixture.swapchain.Phase() == Prepared);
        const auto coldViews = fixture.native.resourceState.state.createViewCount;
        CHECK(coldViews == fixture.xr.imageCount * 3);
        CHECK(fixture.swapchain.Acquire().HasError());
        CHECK(fixture.swapchain.Import().HasError());
        CHECK(fixture.swapchain.AdoptReprojection(owner.identity).HasError());
        CHECK(std::ranges::count(fixture.xr.calls, "acquire") == 0);
        fixture.session.Activate();
        auto replacement = owner.identity;
        ++replacement.slot.generation;
        CHECK(fixture.swapchain.AdoptReprojection(replacement).HasError());
        const auto binding = fixture.session.graphics.binding.device;
        fixture.session.graphics.binding.device = NativeHandle<VkDevice>(5);
        CHECK(fixture.swapchain.AdoptReprojection(owner.identity).HasError());
        fixture.session.graphics.binding.device = binding;
        REQUIRE(fixture.swapchain.AdoptReprojection(owner.identity).HasValue());
        CHECK(fixture.swapchain.Phase() == Available);
        CHECK(fixture.swapchain.AdoptReprojection(owner.identity).HasError());
        CHECK(fixture.xr.creates == 1);
        CHECK(fixture.native.resourceState.state.createViewCount == coldViews);
        REQUIRE(fixture.swapchain.Acquire().HasValue());
        REQUIRE(SubmissionTest::Take(fixture.swapchain.Wait(0)));
        REQUIRE(SubmissionTest::Take(fixture.swapchain.Close()));
        CHECK(fixture.xr.releases == 1);
        CHECK(fixture.xr.destroys == 1);
        CHECK(fixture.native.resourceState.state.destroyViewCount == coldViews);
    }

    std::vector<VkImageViewCreateInfo> coldViewRequests;

    VKAPI_ATTR VkResult VKAPI_CALL RecordColdView(VkDevice device, const VkImageViewCreateInfo *info,
                                                  const VkAllocationCallbacks *callbacks, VkImageView *view) {
        coldViewRequests.push_back(*info);
        return FakeCreateImageView(device, info, callbacks, view);
    }

    TEST_CASE("OpenXR Vulkan discards enumerated images when the session is retiring", "[unit][xr][vulkan][external][integration]") {
        coldViewRequests.clear();
        XRBridgeFixture fixture{false, {&RecordColdView, &FakeDestroyImageView}};
        fixture.xr.fail = "read-images";
        fixture.xr.failure = XR_SESSION_LOSS_PENDING;
        const auto created = fixture.swapchain.Create(fixture.request, XRTest::SwapchainScript::GetProc);
        REQUIRE(created.HasError());
        CHECK(coldViewRequests.empty());
        CHECK(fixture.swapchain.Phase() == NativeXR::NativeSwapchainPhase::Empty);
        CHECK(fixture.xr.creates == 1);
        CHECK(fixture.xr.destroys == 1);
    }

    TEST_CASE("OpenXR stereo layer views are prepared before acquisition while only the sampled first eye admits GUI mirroring",
              "[xr][vulkan][mirror]") {
        coldViewRequests.clear();
        XRBridgeFixture fixture{false, {&RecordColdView, &FakeDestroyImageView}};
        fixture.request.texture.usage = RenderTextureUsage::RenderAttachment | RenderTextureUsage::Sampled;
        fixture.Acquire();
        const auto coldCount = static_cast<int>(fixture.xr.imageCount * 3);
        CHECK(fixture.native.resourceState.state.createViewCount == coldCount);
        REQUIRE(coldViewRequests.size() == static_cast<std::size_t>(coldCount));
        for (std::size_t image = 0; image < fixture.xr.imageCount; ++image) {
            const auto &array = coldViewRequests[image * 3];
            CHECK(array.viewType == VK_IMAGE_VIEW_TYPE_2D_ARRAY);
            CHECK(array.subresourceRange.layerCount == 2);
            for (std::uint32_t layer = 0; layer < 2; ++layer) {
                const auto &view = coldViewRequests[image * 3 + layer + 1];
                CHECK(view.image == array.image);
                CHECK(view.viewType == VK_IMAGE_VIEW_TYPE_2D);
                CHECK(view.subresourceRange.baseArrayLayer == layer);
                CHECK(view.subresourceRange.layerCount == 1);
                CHECK(view.subresourceRange.aspectMask == VK_IMAGE_ASPECT_COLOR_BIT);
            }
        }
        const auto *source = ExternalGraphBackend::lastImportedSource;
        REQUIRE(source != nullptr);
        REQUIRE(source->PreparedNativeViews().layerCount == 2);
        CHECK(source->PreparedNativeViews().layers[0] != VK_NULL_HANDLE);
        CHECK(source->PreparedNativeViews().layers[1] != VK_NULL_HANDLE);
        RenderTextureViewDescriptor eye{.texture = fixture.acquired.texture};
        CHECK(source->AdmitsFirstEyeGuiMirror(eye));
        eye.baseLayer = 1;
        CHECK_FALSE(source->AdmitsFirstEyeGuiMirror(eye));
        eye.baseLayer = 0;
        eye.format = RenderTextureFormat::Rgba8UnormSrgb;
        CHECK_FALSE(source->AdmitsFirstEyeGuiMirror(eye));
        fixture.Render(fixture.Packet());
        CHECK(coldViewRequests.size() == static_cast<std::size_t>(coldCount));
        fixture.Complete();
        REQUIRE(fixture.swapchain.PollRelease().Value());
        CHECK(fixture.native.resourceState.state.destroyViewCount == 0);
        REQUIRE(fixture.swapchain.Close().Value());
        CHECK(fixture.native.resourceState.state.createViewCount == coldCount);
        CHECK(fixture.native.resourceState.state.destroyViewCount == coldCount);
    }

    int viewAttempts{};
    int failedViewAttempt{2};

    VKAPI_ATTR VkResult VKAPI_CALL FailSecondView(VkDevice device, const VkImageViewCreateInfo *info,
                                                  const VkAllocationCallbacks *callbacks, VkImageView *view) {
        if (++viewAttempts == failedViewAttempt) {
            *view = VK_NULL_HANDLE;
            return VK_ERROR_OUT_OF_DEVICE_MEMORY;
        }
        return FakeCreateImageView(device, info, callbacks, view);
    }

    TEST_CASE("OpenXR cold image view preparation failure rolls back the prepared prefix before destroying its swapchain",
              "[xr][vulkan][rollback]") {
        viewAttempts = 0;
        SECTION("first eye fails after the array") {
            failedViewAttempt = 2;
        }
        SECTION("second eye fails after the array and first eye") {
            failedViewAttempt = 3;
        }
        XRBridgeFixture fixture{false, {&FailSecondView, &FakeDestroyImageView}};
        const auto created = fixture.swapchain.Create(fixture.request, XRTest::SwapchainScript::GetProc);
        CHECK(created.HasError());
        CHECK(viewAttempts == failedViewAttempt);
        CHECK(fixture.native.resourceState.state.createViewCount == failedViewAttempt - 1);
        CHECK(fixture.native.resourceState.state.destroyViewCount == failedViewAttempt - 1);
        CHECK(fixture.xr.destroys == 1);
        CHECK(std::ranges::find(fixture.xr.calls, "acquire") == fixture.xr.calls.end());
    }

    TEST_CASE("OpenXR cold auxiliary view rollback never exposes an unissued image", "[unit][xr][vulkan][reprojection][preactivation]") {
        using enum NativeXR::NativeSwapchainPhase;
        const bool retry = GENERATE(false, true);
        viewAttempts = 0;
        failedViewAttempt = 3;
        XRBridgeFixture fixture{false,
                                {&FailSecondView, &FakeDestroyImageView},
                                NativeXR::NativeReprojectionRoute::FrameSynthesisExt,
                                true,
                                true};
        const auto &request = fixture.request;
        const auto &preflight = fixture.session.preflight;
        const NativeXR::NativeSessionPreparation session{preflight, preflight.Attempt()};
        const NativeXR::NativePreparedReprojectionSwapchain allocation{request.target.slot, request.texture, request.role,
                                                                       *request.reprojection};
        if (retry)
            fixture.xr.fail = "destroy";
        CHECK(fixture.swapchain.StageReprojection(session, allocation, XRTest::SwapchainScript::GetProc).HasError());
        CHECK(fixture.swapchain.Phase() == (retry ? Closing : Empty));
        CHECK(fixture.native.resourceState.state.createViewCount == 2);
        CHECK(fixture.native.resourceState.state.destroyViewCount == 2);
        CHECK(fixture.xr.destroys == (retry ? 0U : 1U));
        CHECK(fixture.swapchain.Acquire().HasError());
        CHECK(fixture.swapchain.AdoptReprojection(fixture.session.identity).HasError());
        CHECK(std::ranges::count(fixture.xr.calls, "acquire") == 0);
        fixture.xr.fail = {};
        REQUIRE(SubmissionTest::Take(fixture.swapchain.Close()));
        CHECK(fixture.xr.destroys == 1);
    }

    TEST_CASE("OpenXR cold stereo target intersects runtime and renderer formats and prepares real Vulkan views",
              "[xr][vulkan][projection-target]") {
        XRBridgeFixture fixture{false, {&FakeCreateImageView, &FakeDestroyImageView}, NativeXR::NativeReprojectionRoute::None, true, true};
        NativeXR::NativeSystemCensus system;
        system.primaryViewCount = 2;
        system.primaryBlendModes[0] = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        system.primaryBlendModeCount = 1;
        auto &left = system.primaryViews[0];
        auto &right = system.primaryViews[1];
        left = {XR_TYPE_VIEW_CONFIGURATION_VIEW, nullptr, 640, 800, 450, 600, 1, 1};
        right = {XR_TYPE_VIEW_CONFIGURATION_VIEW, nullptr, 620, 800, 480, 600, 1, 1};
        NativeXR::NativeSessionCensus census;
        census.formats[0] = VK_FORMAT_R8G8B8A8_UNORM;
        census.formats[1] = VK_FORMAT_R8G8B8A8_SRGB;
        census.formatCount = 2;
        auto support = fixture.frontend->Capabilities().support;
        SECTION("Both views must admit the same array extent") {
            right.maxImageRectWidth = 630;
            CHECK(NativeXR::SelectOpenXRStereoProjectionColor(support, system, census).HasError());
            CHECK(fixture.xr.creates == 0);
            return;
        }
        SECTION("The selected runtime may refuse both supported renderer formats") {
            census.formats[0] = VK_FORMAT_R32G32B32A32_SFLOAT;
            census.formatCount = 1;
            CHECK(NativeXR::SelectOpenXRStereoProjectionColor(support, system, census).HasError());
            CHECK(fixture.xr.creates == 0);
            return;
        }
        SECTION("Preferred sRGB is validated against the renderer's actual attachment usage") {
            CHECK(SubmissionTest::Take(NativeXR::SelectOpenXRStereoProjectionColor(support, system, census)).format ==
                  RenderTextureFormat::Rgba8UnormSrgb);
            support.formats.usages[static_cast<std::size_t>(RenderTextureFormat::Rgba8UnormSrgb)] = RenderTextureUsage::None;
            CHECK(SubmissionTest::Take(NativeXR::SelectOpenXRStereoProjectionColor(support, system, census)).format ==
                  RenderTextureFormat::Rgba8Unorm);
        }
        const auto color = SubmissionTest::Take(NativeXR::SelectOpenXRStereoProjectionColor(support, system, census));
        CHECK(color.extent == FramebufferExtent{640, 480});
        const auto &preflight = fixture.session.preflight;
        const NativeXR::NativeSessionPreparation preparation{preflight, preflight.Attempt()};
        const auto count = fixture.swapchain.StageColorProjection(preparation, color, &XRTest::SwapchainScript::GetProc);
        REQUIRE(count.HasValue());
        CHECK(count.Value() == fixture.xr.imageCount);
        CHECK(fixture.xr.created.width == color.extent.width);
        CHECK(fixture.xr.created.height == color.extent.height);
        CHECK(fixture.xr.created.arraySize == color.layerCount);
        CHECK(fixture.xr.created.format == VK_FORMAT_R8G8B8A8_UNORM);
        CHECK(fixture.xr.created.usageFlags == XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT);
        CHECK(fixture.swapchain.Phase() == NativeXR::NativeSwapchainPhase::Prepared);
        CHECK(fixture.native.resourceState.state.createViewCount == static_cast<int>(fixture.xr.imageCount * 3));
        CHECK(fixture.swapchain.Acquire().HasError());
        CHECK(fixture.swapchain.Import().HasError());
        CHECK(std::ranges::count(fixture.xr.calls, "acquire") == 0);
        fixture.xr.fail = "destroy";
        REQUIRE(fixture.swapchain.Close().HasError());
        CHECK(fixture.native.resourceState.state.destroyViewCount == fixture.native.resourceState.state.createViewCount);
        CHECK(fixture.native.resourceState.state.destroyImageCount == 0);
        CHECK(fixture.xr.destroys == 0);
        fixture.xr.fail = {};
        REQUIRE(SubmissionTest::Take(fixture.swapchain.Close()));
        CHECK(fixture.xr.destroys == 1);
    }

    TEST_CASE("OpenXR adopts only the exact cold stereo allocation and retains its Vulkan views",
              "[xr][vulkan][projection-target][adoption]") {
        XRBridgeFixture fixture{false, {&FakeCreateImageView, &FakeDestroyImageView}, NativeXR::NativeReprojectionRoute::None, true, true};
        const auto &preflight = fixture.session.preflight;
        const NativeXR::NativeSessionPreparation preparation{preflight, preflight.Attempt()};
        REQUIRE(fixture.swapchain.StageColorProjection(preparation, fixture.request.texture, &XRTest::SwapchainScript::GetProc).HasValue());
        const auto viewCount = fixture.native.resourceState.state.createViewCount;
        CHECK(viewCount == fixture.xr.imageCount * 3);
        CHECK(fixture.swapchain.Acquire().HasError());
        CHECK(fixture.swapchain.AdoptColorProjection(fixture.request.target).HasError());
        fixture.session.Activate();

        auto stale = fixture.request.target;
        ++stale.session.slot.generation;
        CHECK(fixture.swapchain.AdoptColorProjection(stale).HasError());
        const auto device = fixture.session.graphics.binding.device;
        fixture.session.graphics.binding.device = NativeHandle<VkDevice>(99);
        const auto wrongDevice = fixture.swapchain.AdoptColorProjection(fixture.request.target);
        fixture.session.graphics.binding.device = device;
        REQUIRE(wrongDevice.HasError());
        CHECK(wrongDevice.ErrorValue().code.Value() == Horo::XR::XRErrors::IdentityStale.code.Value());
        CHECK(fixture.swapchain.Phase() == NativeXR::NativeSwapchainPhase::Prepared);

        REQUIRE(fixture.swapchain.AdoptColorProjection(fixture.request.target).HasValue());
        CHECK(fixture.swapchain.AdoptColorProjection(fixture.request.target).HasError());
        CHECK(fixture.xr.creates == 1);
        CHECK(std::ranges::count(fixture.xr.calls, "read-images") == 1);
        CHECK(fixture.native.resourceState.state.createViewCount == viewCount);
        REQUIRE(fixture.swapchain.Acquire().HasValue());
        REQUIRE(SubmissionTest::Take(fixture.swapchain.Wait(0)));
        const auto image = SubmissionTest::Take(fixture.swapchain.Import());
        CHECK(image.image.target == fixture.request.target);
        CHECK(fixture.native.resourceState.state.createViewCount == viewCount);
        REQUIRE(SubmissionTest::Take(fixture.swapchain.PollRelease()));
        REQUIRE(SubmissionTest::Take(fixture.swapchain.Close()));
        CHECK(fixture.xr.releases == 1);
        CHECK(fixture.xr.destroys == 1);
        CHECK(fixture.native.resourceState.state.destroyViewCount == viewCount);
    }

    TEST_CASE("OpenXR cold stereo allocation retires partially built Vulkan views before retrying native destruction",
              "[xr][vulkan][projection-target]") {
        viewAttempts = 0;
        failedViewAttempt = 5;
        XRBridgeFixture fixture{false, {&FailSecondView, &FakeDestroyImageView}, NativeXR::NativeReprojectionRoute::None, true, true};
        const auto &preflight = fixture.session.preflight;
        const NativeXR::NativeSessionPreparation preparation{preflight, preflight.Attempt()};
        SECTION("The runtime can refuse the exact advertised allocation without preparing any views") {
            fixture.xr.rejectCreateFormat = fixture.xr.format;
            fixture.xr.failure = XR_ERROR_SWAPCHAIN_FORMAT_UNSUPPORTED;
            const auto refused =
                fixture.swapchain.StageColorProjection(preparation, fixture.request.texture, &XRTest::SwapchainScript::GetProc);
            REQUIRE(refused.HasError());
            CHECK(refused.ErrorValue().code.Value() == Horo::XR::XRErrors::OperationUnsupported.code.Value());
            CHECK(fixture.swapchain.Phase() == NativeXR::NativeSwapchainPhase::Empty);
            CHECK(std::ranges::count(fixture.xr.calls, "create") == 1);
            CHECK(fixture.xr.creates == 0);
            CHECK(viewAttempts == 0);
        }
        SECTION("A later attachment failure withdraws all earlier views before native destruction") {
            fixture.xr.fail = "destroy";
            REQUIRE(
                fixture.swapchain.StageColorProjection(preparation, fixture.request.texture, &XRTest::SwapchainScript::GetProc).HasError());
            CHECK(fixture.swapchain.Phase() == NativeXR::NativeSwapchainPhase::Closing);
            CHECK(fixture.native.resourceState.state.createViewCount == failedViewAttempt - 1);
            CHECK(fixture.native.resourceState.state.destroyViewCount == failedViewAttempt - 1);
            CHECK(fixture.xr.destroys == 0);
            CHECK(fixture.swapchain.Acquire().HasError());
            CHECK(std::ranges::count(fixture.xr.calls, "acquire") == 0);
            fixture.xr.fail = {};
            REQUIRE(SubmissionTest::Take(fixture.swapchain.Close()));
            CHECK(fixture.xr.destroys == 1);
        }
    }

    TEST_CASE("Android prepared stereo clear rebinds two native image generations with monotonic renderer receipts",
              "[xr][vulkan][prepared-stereo-qualification]") {
        using Horo::AndroidQualification::OpenXRQualificationClear;
        XRBridgeFixture fixture{false, {&FakeCreateImageView, &FakeDestroyImageView}, NativeXR::NativeReprojectionRoute::None, true, true};
        const auto &preflight = fixture.session.preflight;
        const NativeXR::NativeSessionPreparation preparation{preflight, preflight.Attempt()};
        CHECK(fixture.images.PreparedColorFacts().HasError());
        REQUIRE(fixture.swapchain.StageColorProjection(preparation, fixture.request.texture, &XRTest::SwapchainScript::GetProc).HasValue());
        const auto device = fixture.session.graphics.binding.device;
        fixture.session.graphics.binding.device = NativeHandle<VkDevice>(99);
        const auto stale = fixture.images.PreparedColorFacts();
        fixture.session.graphics.binding.device = device;
        REQUIRE(stale.HasError());
        CHECK(stale.ErrorValue().code.Value() == Horo::XR::XRErrors::CapabilityStale.code.Value());
        const auto color = SubmissionTest::Take(fixture.images.PreparedColorFacts());
        CHECK(color.deviceIncarnation == fixture.frontend->Capabilities().support.deviceIncarnation);
        auto clear = SubmissionTest::Take(OpenXRQualificationClear::Prepare(*fixture.frontend, color));
        fixture.session.Activate();
        REQUIRE(fixture.swapchain.AdoptColorProjection(fixture.request.target).HasValue());
        CHECK(fixture.images.PreparedColorFacts().HasError());

        const auto acquire = [&] {
            REQUIRE(fixture.swapchain.Acquire().HasValue());
            REQUIRE(SubmissionTest::Take(fixture.swapchain.Wait(0)));
            return SubmissionTest::Take(fixture.swapchain.Import());
        };
        const auto firstImage = acquire();
        const auto first = SubmissionTest::Take(clear.Submit(1, firstImage.texture));
        CHECK_FALSE(SubmissionTest::Take(fixture.frontend->ObserveSubmission(first)));
        CHECK(clear.Submit(2, firstImage.texture).HasError());
        CHECK(fixture.native.commandState.state.accepted.size() == 1);
        CHECK_FALSE(SubmissionTest::Take(fixture.swapchain.PollRelease()));
        CHECK(fixture.xr.releases == 0);
        fixture.native.commandState.state.Complete();
        REQUIRE(SubmissionTest::Take(fixture.frontend->ObserveSubmission(first)));
        REQUIRE(SubmissionTest::Take(fixture.swapchain.PollRelease()));
        CHECK(fixture.xr.releases == 1);

        fixture.xr.imageIndex = 1;
        const auto secondImage = acquire();
        CHECK(secondImage.image != firstImage.image);
        CHECK(secondImage.texture != firstImage.texture);
        CHECK(clear.Submit(2, firstImage.texture).HasError());
        const auto second = SubmissionTest::Take(clear.Submit(2, secondImage.texture));
        CHECK(second.completion.queue == first.completion.queue);
        CHECK(second.completion.value > first.completion.value);
        CHECK(second.expectedDeviceIncarnation == first.expectedDeviceIncarnation);
        CHECK(fixture.native.commandState.state.accepted.size() == 2);
        CHECK(fixture.native.encoded.renderingCalls.size() == 2);
        CHECK(fixture.native.encoded.layers == 2);
        CHECK_FALSE(SubmissionTest::Take(fixture.swapchain.PollRelease()));
        fixture.native.commandState.state.Complete();
        REQUIRE(SubmissionTest::Take(fixture.frontend->ObserveSubmission(second)));
        REQUIRE(SubmissionTest::Take(fixture.swapchain.PollRelease()));
        REQUIRE(SubmissionTest::Take(fixture.swapchain.Close()));
        CHECK(fixture.xr.releases == 2);
        CHECK(fixture.xr.creates == 1);
        CHECK(std::ranges::count(fixture.xr.calls, "read-images") == 1);
    }

    /** @brief Routes the real Activity preparation and frame adapter into bounded native test scripts. */
    XrResult XRAPI_CALL ResolveQualificationFrame(XrInstance instance, const char *name, PFN_xrVoidFunction *function) {
        using namespace Horo::Tests::OpenXRAction;
        constexpr std::array resolvers{&XRTest::EventScript::GetProc, &XRTest::FrameScript::GetProc, &XRTest::ClockScript::Resolve,
                                       &XRTest::SwapchainScript::GetProc};
        for (const auto resolve : resolvers)
            if (const auto result = resolve(instance, name, function); result != XR_ERROR_FUNCTION_UNSUPPORTED)
                return result;
        if (std::string_view{name} == "xrLocateViews") {
            *function = std::bit_cast<PFN_xrVoidFunction>(&PresentationScript::Locate);
            return XR_SUCCESS;
        }
        return QualificationScript::Resolve(instance, name, function);
    }

    TEST_CASE("Android frame helper clears one adopted stereo target and preserves native frame debt on abort",
              "[xr][vulkan][one-frame-qualification]") {
        using namespace Horo::AndroidQualification;
        using namespace Horo::Tests::OpenXRAction;
        using namespace Horo::XR;
        enum class Outcome {
            Projection,
            RejectSubmit,
            Pause,
            RuntimeLoss,
            ActiveInput,
            StartupStage,
            StartupLocal,
            StartupView,
            StartupPause,
            StartupExit,
            StartupEvents,
            StartupWait
        };
        const auto expected = GENERATE(Outcome::Projection, Outcome::RejectSubmit, Outcome::Pause, Outcome::RuntimeLoss,
                                       Outcome::ActiveInput, Outcome::StartupStage, Outcome::StartupLocal, Outcome::StartupView,
                                       Outcome::StartupPause, Outcome::StartupExit, Outcome::StartupEvents, Outcome::StartupWait);
        const bool acceptsProjection = expected == Outcome::Projection || expected == Outcome::StartupStage;
        XRBridgeFixture fixture{false, {&FakeCreateImageView, &FakeDestroyImageView}, NativeXR::NativeReprojectionRoute::None, true, true,
                                true};
        auto &native = fixture.session;
        const auto attempt = native.preflight.Attempt();
        const auto preparation = NativeXR::NativeSessionPreparation{native.preflight, attempt};
        QualificationScript actions;
        PresentationScript presentation;
        XRTest::ClockScript clock;
        XRTest::FrameScript frames;
        XRTest::EventScript events;
        XRTest::EventScript::active = &events;
        native.census.extraProc = &ResolveQualificationFrame;
        const auto system = SubmissionTest::Take(native.owner.DiscoverSystem(attempt));
        const auto session = SubmissionTest::Take(native.owner.DiscoverSession(preparation));
        for (std::size_t eye = 0; eye < system.primaryViewCount; ++eye) {
            fixture.request.texture.extent.width =
                std::max(fixture.request.texture.extent.width, system.primaryViews[eye].recommendedImageRectWidth);
            fixture.request.texture.extent.height =
                std::max(fixture.request.texture.extent.height, system.primaryViews[eye].recommendedImageRectHeight);
        }
        REQUIRE(fixture.swapchain.StageColorProjection(preparation, fixture.request.texture, &XRTest::CensusScript::GetProc).HasValue());
        OpenXRQualificationInput input{native.owner};
        REQUIRE(input.Prepare(preparation, &XRTest::CensusScript::GetProc).HasValue());
        OpenXRQualificationFrame host{native.owner,
                                      fixture.swapchain,
                                      fixture.images,
                                      input,
                                      *fixture.frontend,
                                      native.preflight,
                                      {&XRTest::CensusScript::GetProc}};
        const auto started = host.Start(system, session);
        INFO((started.HasError() ? started.ErrorValue().message : "real Activity frame helper activated"));
        INFO((started.HasError() && started.ErrorValue().cause ? started.ErrorValue().cause.Get()->message : ""));
        REQUIRE(started.HasValue());
        events.session = SubmissionTest::Take(native.owner.Borrow(native.owner.Session())).session;
        const auto queueReference = [&events](XrReferenceSpaceType space) {
            events.referenceChange = XrEventDataReferenceSpaceChangePending{XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING,
                                                                            nullptr,
                                                                            events.session,
                                                                            space,
                                                                            1,
                                                                            XR_FALSE};
        };
        using Phase = OpenXRQualificationFrameFailure;
        Phase startupFailure = Phase::None;
        switch (expected) {
            case Outcome::StartupLocal:
                queueReference(XR_REFERENCE_SPACE_TYPE_LOCAL);
                startupFailure = Phase::ReferenceLocal;
                break;
            case Outcome::StartupView:
                queueReference(XR_REFERENCE_SPACE_TYPE_VIEW);
                startupFailure = Phase::ReferenceView;
                break;
            case Outcome::StartupPause:
                startupFailure = Phase::ActivityPause;
                break;
            case Outcome::StartupExit:
                events.Push(XR_SESSION_STATE_EXITING);
                startupFailure = Phase::SessionExit;
                break;
            case Outcome::StartupEvents:
                events.pollResult = XR_ERROR_RUNTIME_FAILURE;
                startupFailure = Phase::Events;
                break;
            case Outcome::StartupWait:
                events.Push(XR_SESSION_STATE_READY);
                frames.waitResult = XR_ERROR_RUNTIME_FAILURE;
                startupFailure = Phase::Open;
                break;
            default:
                break;
        }
        if (startupFailure != Phase::None) {
            host.Pump(startupFailure != Phase::ActivityPause);
            CHECK(host.FailurePhase() == startupFailure);
            if (events.running) {
                host.Pump(false);
                events.Push(XR_SESSION_STATE_STOPPING);
                host.Pump(false);
            }
            REQUIRE(host.Observation());
            REQUIRE(host.Observation()->HasError());
            CHECK(host.Observation()->ErrorValue().code.Value() == XRErrors::OperationUnavailable.code.Value());
            CHECK(host.FailurePhase() == startupFailure);
            CHECK(frames.layers == 0);
            CHECK(fixture.xr.releases == 0);
            REQUIRE(host.Retire().Value());
            REQUIRE(input.Close().HasValue());
            REQUIRE(native.owner.RetireSession().HasValue());
            REQUIRE(host.FinishRetirement().HasValue());
            XRTest::EventScript::active = nullptr;
            return;
        }
        events.Push(XR_SESSION_STATE_READY);
        frames.render = false;
        if (expected == Outcome::StartupStage) {
            queueReference(XR_REFERENCE_SPACE_TYPE_STAGE);
            host.Pump(true);
            CHECK(events.begins == 0);
            CHECK(frames.waits == 0);
            REQUIRE(host.FailurePhase() == Phase::None);
        }
        host.Pump(true);
        CHECK(frames.waits == 1);
        CHECK(frames.begins == 1);
        CHECK(frames.ends == 1);
        CHECK(frames.layers == 0);
        CHECK(clock.conversions == 0);
        CHECK_FALSE(host.Finished());
        if (expected == Outcome::StartupStage) {
            queueReference(XR_REFERENCE_SPACE_TYPE_STAGE);
            host.Pump(true);
            CHECK(frames.waits == 1);
            CHECK(events.exits == 0);
            CHECK(host.FailurePhase() == Phase::None);
        }
        if (expected == Outcome::ActiveInput) {
            Horo::Input::RawInputCollector raw;
            std::uint64_t rawFrame{};
            const auto pump = [&](bool resumed = true, bool windowFocused = true, bool windowFocusInterrupted = false) {
                raw.BeginFrame(++rawFrame);
                raw.SetWindowState({.focused = windowFocused});
                clock.sample += 1'000'000;
                host.Pump(resumed, &raw.Commit(), windowFocusInterrupted);
            };
            const Horo::Input::ActionId primary{"xr.qualify.primary"};
            const Horo::Input::ActionId squeeze{"xr.qualify.squeeze"};
            const Horo::Input::ActionId stick{"xr.qualify.stick"};
            actions.native.currentProfiles[1] = actions.native.Find("/interaction_profiles/oculus/touch_controller");
            REQUIRE(actions.native.currentProfiles[1] != XR_NULL_PATH);
            events.Push(XR_SESSION_STATE_VISIBLE);
            events.Push(XR_SESSION_STATE_FOCUSED);
            pump();
            INFO((input.SampleRefusal() ? input.SampleRefusal()->message : "native sample reached committed canonical Input"));
            CHECK(input.SampleRefusal() == nullptr);
            CHECK(input.ReadCommitted(primary).pressed);
            CHECK(input.ReadCommitted(squeeze).x == actions.native.sample.scalar);
            const auto axis = input.ReadCommitted(stick);
            CHECK(axis.x == actions.native.sample.vector.x);
            CHECK(axis.y == actions.native.sample.vector.y);
            CHECK(actions.native.syncs == 1);

            events.Push(XR_SESSION_STATE_VISIBLE);
            events.Push(XR_SESSION_STATE_FOCUSED);
            const auto beforeInterruption = clock.conversions;
            pump();
            CHECK(actions.native.syncs == 1);
            CHECK(clock.conversions == beforeInterruption);
            CHECK(input.ReadCommitted(primary).released);
            CHECK(input.ReadCommitted(squeeze).x == 0);
            CHECK(input.ReadCommitted(stick).y == 0);

            pump();
            CHECK(input.ReadCommitted(primary).pressed);
            const auto beforeWindowLoss = actions.native.syncs;
            pump(true, false);
            CHECK(actions.native.syncs == beforeWindowLoss);
            CHECK_FALSE(input.ReadCommitted(primary).down);
            pump();
            CHECK(input.ReadCommitted(primary).pressed);
            const auto beforeWindowReentry = actions.native.syncs;
            pump(true, true, true);
            CHECK(actions.native.syncs == beforeWindowReentry);
            CHECK(input.ReadCommitted(primary).released);
            pump();
            CHECK(input.ReadCommitted(primary).pressed);
            actions.native.tracking.poseActive = XR_FALSE;
            pump();
            CHECK(input.ReadCommitted(primary).released);
            CHECK(input.ReadCommitted(stick).x == 0);
            actions.native.tracking.poseActive = XR_TRUE;
            pump();
            CHECK(input.ReadCommitted(primary).pressed);

            native.script.fail = "sync";
            pump();
            CHECK(input.SampleRefusal() != nullptr);
            CHECK(input.ReadCommitted(primary).released);
            native.script.fail = {};
            pump();
            CHECK(input.ReadCommitted(primary).pressed);

            const auto beforeOtherRole = actions.native.syncs;
            actions.native.currentProfiles[0] = actions.native.currentProfiles[1];
            pump();
            CHECK(input.SampleRefusal() == nullptr);
            CHECK(input.ReadCommitted(primary).down);
            CHECK_FALSE(input.ReadCommitted(primary).released);
            CHECK(input.ReadCommitted(stick).x == actions.native.sample.vector.x);
            CHECK(actions.native.syncs == beforeOtherRole + 1);
            int profilesRead{};
            actions.native.onProfile = [&] {
                if (++profilesRead == 2)
                    actions.native.currentProfiles[0] = XR_NULL_PATH;
            };
            pump();
            actions.native.onProfile = {};
            CHECK(profilesRead == 4);
            CHECK(input.SampleRefusal() == nullptr);
            CHECK(input.ReadCommitted(primary).down);
            CHECK_FALSE(input.ReadCommitted(primary).released);

            actions.native.profileResult = XR_ERROR_RUNTIME_FAILURE;
            pump();
            REQUIRE(input.SampleRefusal());
            CHECK(input.SampleRefusal()->code.Value() == XRErrors::OperationUnavailable.code.Value());
            CHECK(input.ReadCommitted(primary).released);
            actions.native.profileResult = XR_SUCCESS;
            pump();
            CHECK(input.ReadCommitted(primary).pressed);

            const auto beforeProfileChange = actions.native.syncs;
            actions.native.currentProfiles[1] = actions.native.Find("/interaction_profiles/meta/touch_controller_plus");
            REQUIRE(actions.native.currentProfiles[1] != XR_NULL_PATH);
            pump();
            CHECK(actions.native.syncs == beforeProfileChange);
            CHECK(input.ReadCommitted(primary).released);
            REQUIRE(input.SampleRefusal());
            CHECK(input.SampleRefusal()->code.Value() == XRErrors::ActionProfileChanged.code.Value());
            pump();
            CHECK(input.SampleRefusal() == nullptr);
            CHECK(input.ReadCommitted(primary).pressed);
            CHECK(actions.native.syncs == beforeProfileChange + 1);
            CHECK(actions.native.attaches == 1);

            const auto beforeUnknown = actions.native.syncs;
            actions.native.currentProfiles[1] = XR_NULL_PATH;
            pump();
            CHECK(actions.native.syncs == beforeUnknown);
            CHECK(input.ReadCommitted(primary).released);
            REQUIRE(input.SampleRefusal());
            CHECK(input.SampleRefusal()->code.Value() == XRErrors::ActionProfileChanged.code.Value());
            pump(false);
            events.Push(XR_SESSION_STATE_STOPPING);
            pump(false);
            CHECK(events.ends == 1);
            REQUIRE(host.Observation());
            CHECK(host.Observation()->HasError());
            CHECK(host.FailurePhase() == Phase::ActivityPause);
            REQUIRE(host.Retire().Value());
            REQUIRE(input.Close().HasValue());
            REQUIRE(native.owner.RetireSession().HasValue());
            REQUIRE(host.FinishRetirement().HasValue());
            XRTest::EventScript::active = nullptr;
            return;
        }
        frames.render = true;
        fixture.xr.timeout = true;
        host.Pump(true);
        host.Pump(true);
        CHECK(frames.begins == 2);
        CHECK(frames.ends == 1);
        CHECK(fixture.xr.releases == 0);
        CHECK(clock.conversions == 0);
        fixture.xr.timeout = false;
        if (expected == Outcome::RejectSubmit)
            fixture.native.commandState.state.submitResult = VK_ERROR_OUT_OF_HOST_MEMORY;
        host.Pump(true);
        CHECK(presentation.time == frames.prediction);
        CHECK(clock.conversions == 1);
        CHECK(frames.ends == 1);
        CHECK(fixture.xr.releases == 0);
        CHECK_FALSE(host.Finished());
        if (expected == Outcome::RejectSubmit) {
            CHECK(fixture.native.commandState.state.accepted.empty());
        } else {
            REQUIRE(fixture.native.encoded.renderingCalls.size() == 1);
            CHECK(fixture.native.encoded.layers == 2);
            CHECK(fixture.native.encoded.renderingCalls.front().colorLoad == VK_ATTACHMENT_LOAD_OP_CLEAR);
            if (expected == Outcome::Pause) {
                host.Pump(false);
                CHECK(fixture.xr.releases == 0);
                CHECK(frames.ends == 1);
                CHECK_FALSE(host.Observation());
            }
            if (expected == Outcome::RuntimeLoss) {
                events.loseInstance = true;
                host.Pump(true);
                REQUIRE(host.Observation());
                CHECK(host.Observation()->HasError());
                CHECK(host.FailurePhase() == Phase::SessionLoss);
                REQUIRE_FALSE(SubmissionTest::Take(host.Retire()));
                CHECK(fixture.xr.destroys == 0);
                fixture.native.commandState.state.Complete();
                REQUIRE(SubmissionTest::Take(host.Retire()));
                CHECK(fixture.xr.releases == 0);
                CHECK(frames.ends == 1);
                REQUIRE(input.Close().HasValue());
                REQUIRE(native.owner.RetireSession().HasValue());
                REQUIRE(host.FinishRetirement().HasValue());
                XRTest::EventScript::active = nullptr;
                return;
            }
            fixture.native.commandState.state.Complete();
        }
        host.Pump(expected != Outcome::Pause);
        CHECK(frames.ends == 2);
        CHECK(fixture.xr.releases == 1);
        if (!acceptsProjection) {
            CHECK(frames.layers == 0);
        } else {
            CHECK(frames.layers == 1);
            CHECK(frames.views == 2);
            CHECK(frames.encoded[0].subImage.imageArrayIndex == 0);
            CHECK(frames.encoded[1].subImage.imageArrayIndex == 1);
        }
        host.Pump(true);
        CHECK(events.exits == 1);
        CHECK_FALSE(host.Observation());
        events.Push(XR_SESSION_STATE_STOPPING);
        host.Pump(true);
        REQUIRE(host.Observation());
        CHECK(host.Observation()->HasValue() == acceptsProjection);
        CHECK(host.FailurePhase() == (expected == Outcome::Pause          ? Phase::ActivityPause
                                      : expected == Outcome::RejectSubmit ? Phase::Progress
                                                                          : Phase::None));
        CHECK(events.ends == 1);
        CHECK(fixture.xr.creates == 1);
        CHECK(std::ranges::count(fixture.xr.calls, "read-images") == 1);
        REQUIRE(host.Retire().Value());
        REQUIRE(input.Close().HasValue());
        REQUIRE(native.owner.RetireSession().HasValue());
        REQUIRE(host.FinishRetirement().HasValue());
        XRTest::EventScript::active = nullptr;
    }

#include "../renderer/OpenXRMultiviewGraphTests.inl"
}  // namespace
