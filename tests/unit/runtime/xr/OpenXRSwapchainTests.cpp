#include "OpenXRFrameMetricsTestSupport.h"
#include "OpenXRSwapchain.h"
#include "support/OpenXRSwapchainTestSupport.h"

#include <algorithm>
#include <bit>
#include <catch2/generators/catch_generators.hpp>
#include <thread>

namespace Horo::Tests::OpenXR {
    namespace {
        /** @brief Tests only the native owner's handoff obligations, not concrete renderer completion. */
        class ImagePort final : public IOpenXRSwapchainImages {
        public:
            bool complete{};
            bool rejectImport{};
            bool invalidRegistration{};
            bool rejectRetire{};
            bool stale{};
            bool rejectEnumeration{};
            bool selectAbsentFormat{};
            Render::FramebufferExtent enumeratedExtent{};
            std::uint32_t imports{};
            std::uint32_t retirements{};
            std::function<void()> onImport;

            Result<void> Validate(const NativeSwapchainRequest &) const override {
                return stale ? Result<void>::Failure(MakeError(XRErrors::CapabilityStale)) : Result<void>::Success();
            }

            Result<std::int64_t> SelectFormat(const NativeSwapchainRequest &, std::span<const std::int64_t>) const override {
                return Result<std::int64_t>::Success(selectAbsentFormat ? 99 : 37);
            }

            Result<void> Enumerate(const NativeSwapchainRequest &request, std::uint32_t count,
                                   const IOpenXRSwapchainImageEnumeration &enumeration) override {
                enumeratedExtent = request.texture.extent;
                CHECK(enumeration.IsAvailable());
                std::uint32_t written{};
                CHECK(enumeration.Enumerate(0, &written, nullptr) == XR_SUCCESS);
                CHECK(written == count);
                return rejectEnumeration ? Result<void>::Failure(MakeError(XRErrors::OperationUnavailable)) : Result<void>::Success();
            }

            Result<Render::RenderTextureHandle> Import(const NativeSwapchainRequest &, const XRSwapchainImageId &image,
                                                       std::uint32_t index) override {
                CHECK(image.slot.index == index);
                if (rejectImport)
                    return Result<Render::RenderTextureHandle>::Failure(MakeError(XRErrors::OperationUnavailable));
                if (invalidRegistration)
                    return Result<Render::RenderTextureHandle>::Success({});
                ++imports;
                if (onImport)
                    onImport();
                return Result<Render::RenderTextureHandle>::Success({{1}, 1, imports});
            }

            Result<void> Retire(Render::RenderTextureHandle) override {
                ++retirements;
                return rejectRetire ? Result<void>::Failure(MakeError(XRErrors::OperationUnavailable)) : Result<void>::Success();
            }

            Result<bool> RetirementComplete(Render::RenderTextureHandle) override {
                return Result<bool>::Success(complete);
            }

            Result<void> Reset() override {
                return Result<void>::Success();
            }
        };

        NativeSessionPreparation PrepareFoveationSession(Fixture &fixture, std::span<const NativeExtensionRequest> requested) {
            const auto &preflight = fixture.preflight;
            const NativeDiscoveryRequest discovery{.selection = {.contractVersion = preflight.ContractVersion(),
                                                                 .attempt = preflight.Attempt(),
                                                                 .backend = preflight.Backend(),
                                                                 .installRecord = preflight.InstallRecord(),
                                                                 .productProfile = preflight.ProductProfile(),
                                                                 .admittedLoaderVersions = {{1, 0, 0}, {1, 1, 63}}},
                                                   .requestedApi = preflight.LoaderApiVersion(),
                                                   .extensions = requested};
            const NativeSessionPreparation preparation{preflight, preflight.Attempt()};
            REQUIRE(fixture.owner.PrepareDiscovery(discovery).HasValue());
            REQUIRE(fixture.owner.PrepareSession(preparation).HasValue());
            return preparation;
        }

        struct SwapchainFixture final {
            Fixture session;
            SwapchainScript script;
            ImagePort images;
            OpenXRSwapchain owner{session.owner, images};
            NativeSwapchainRequest request{.target = {session.Request().candidate, {.index = 1, .generation = 1}},
                                           .texture = {.extent = {800, 600},
                                                       .format = Render::RenderTextureFormat::Rgba8Unorm,
                                                       .layerCount = 2,
                                                       .usage = Render::RenderTextureUsage::RenderAttachment}};

            SwapchainFixture() {
                REQUIRE(session.owner.Create(session.Request()).HasValue());
            }

            ~SwapchainFixture() {
                script.fail = {};
                script.timeout = false;
                images.complete = true;
                images.rejectRetire = false;
                CHECK(owner.Close().HasValue());
            }

            void Create() {
                REQUIRE(owner.Create(request, &SwapchainScript::GetProc).HasValue());
            }

            NativeSwapchainAcquisition Import() {
                REQUIRE(owner.Acquire().HasValue());
                const auto waited = owner.Wait(0);
                REQUIRE(waited.HasValue());
                REQUIRE(waited.Value());
                const auto imported = owner.Import();
                REQUIRE(imported.HasValue());
                return imported.Value();
            }
        };
    }  // namespace

    TEST_CASE("OpenXR stereo projection rejects non-color attachments before native discovery",
              "[unit][xr][native][swapchain][foveation]") {
        Fixture fixture;
        SwapchainScript script;
        ImagePort images;
        OpenXRSwapchain swapchain{fixture.owner, images};
        constexpr std::array extensions{std::string_view{XR_HTC_FOVEATION_EXTENSION_NAME}};
        constexpr std::array requested{NativeExtensionRequest{extensions.front()}};
        fixture.script.extraExtensions = extensions;
        ++fixture.script.extensionCount;
        const auto preparation = PrepareFoveationSession(fixture, requested);
        constexpr Render::RenderTextureDescriptor color{.extent = {800, 600},
                                                        .format = Render::RenderTextureFormat::Rgba8Unorm,
                                                        .layerCount = 2,
                                                        .usage = Render::RenderTextureUsage::RenderAttachment};
        constexpr std::array eyes{Render::FramebufferExtent{800, 540}, Render::FramebufferExtent{760, 600}};
        auto depth = color;
        depth.format = Render::RenderTextureFormat::Depth32Float;
        auto sampled = color;
        sampled.usage = Render::RenderTextureUsage::Sampled;
        for (const auto &texture : {depth, sampled}) {
            REQUIRE(texture.IsValid());
            CHECK(swapchain.StageFixedProjection(preparation, texture, 37, eyes, &SwapchainScript::GetProc).HasError());
            CHECK(swapchain.StageColorProjection(preparation, texture, &SwapchainScript::GetProc).HasError());
            REQUIRE(script.calls.empty());
            CHECK(swapchain.Phase() == NativeSwapchainPhase::Empty);
        }
        REQUIRE(swapchain.StageFixedProjection(preparation, color, 37, eyes, &SwapchainScript::GetProc).Value());
        CHECK(script.creates == 1);
        CHECK(script.foveationModes.size() == 1);
        REQUIRE(swapchain.Close().Value());
        REQUIRE(fixture.owner.Close().HasValue());
    }

    TEST_CASE("OpenXR fixed foveation publishes only the exact successfully prepared stereo color allocation",
              "[unit][xr][native][swapchain][foveation]") {
        enum class Runtime {
            Unavailable,
            MissingDispatch,
            UnconfirmedDispatch,
            Refuses,
            LosesSession,
            Supports
        };
        const auto runtime = GENERATE(Runtime::Unavailable, Runtime::MissingDispatch, Runtime::UnconfirmedDispatch, Runtime::Refuses,
                                      Runtime::LosesSession, Runtime::Supports);
        Fixture fixture;
        SwapchainScript script;
        ImagePort images;
        OpenXRSwapchain swapchain{fixture.owner, images};
        const std::array extensions{std::string_view{XR_HTC_FOVEATION_EXTENSION_NAME}};
        if (runtime != Runtime::Unavailable) {
            fixture.script.extraExtensions = extensions;
            fixture.script.extensionCount += static_cast<std::uint32_t>(extensions.size());
        }
        if (runtime == Runtime::MissingDispatch)
            fixture.script.absent = "xrApplyFoveationHTC";
        if (runtime == Runtime::UnconfirmedDispatch)
            script.foveationDispatchResult = XR_TIMEOUT_EXPIRED;
        if (runtime == Runtime::Refuses || runtime == Runtime::LosesSession)
            script.fail = "foveation";
        if (runtime == Runtime::LosesSession)
            script.failure = XR_ERROR_SESSION_LOST;
        const std::array requested{NativeExtensionRequest{extensions.front()}};
        const auto preparation = PrepareFoveationSession(fixture, requested);
        const auto native = fixture.owner.BorrowPreparedSession(preparation);
        REQUIRE(native.HasValue());
        const Render::RenderTextureDescriptor color{.extent = {800, 600},
                                                    .format = Render::RenderTextureFormat::Rgba8Unorm,
                                                    .layerCount = 2,
                                                    .usage = Render::RenderTextureUsage::RenderAttachment};
        const std::array eyes{Render::FramebufferExtent{800, 540}, Render::FramebufferExtent{760, 600}};
        auto requestedColor = color;
        script.afterCall = [&](std::string_view operation) {
            if (operation == "foveation")
                requestedColor.extent = {640, 480};
        };
        const auto staged = swapchain.StageFixedProjection(preparation, requestedColor, 37, eyes, &SwapchainScript::GetProc);
        script.afterCall = {};
        if (runtime == Runtime::LosesSession) {
            REQUIRE(staged.HasError());
            CHECK(swapchain.Acquire().HasError());
            CHECK(script.creates == 1);
            CHECK(script.destroys == 1);
            REQUIRE(swapchain.Close().Value());
            REQUIRE(fixture.owner.Close().HasValue());
            return;
        }
        REQUIRE(staged.HasValue());
        CHECK(staged.Value() == (runtime == Runtime::Supports));
        if (runtime == Runtime::UnconfirmedDispatch) {
            CHECK(script.creates == 0);
            CHECK(script.foveationModes.empty());
        }
        CHECK(swapchain.Acquire().HasError());
        auto request = fixture.Request();
        request.extensions = requested;
        REQUIRE(fixture.owner.Activate(request).HasValue());
        const XRSwapchainTargetId target{request.candidate, {.index = 0, .generation = 1}};
        if (staged.Value()) {
            const auto premature = swapchain.PollRelease();
            REQUIRE(premature.HasError());
            CHECK(premature.ErrorValue().code.Value() == XRErrors::OperationIncompatible.code.Value());
            CHECK(swapchain.Phase() == NativeSwapchainPhase::Prepared);
            CHECK(script.releases == 0);
            CHECK(script.fixedFoveationSession == native.Value().session);
            CHECK(script.creates == 1);
            for (std::size_t eye = 0; eye < eyes.size(); ++eye) {
                const auto &subImage = script.fixedProjection[eye];
                CHECK(subImage.swapchain == NativeHandle<XrSwapchain>(1));
                CHECK(subImage.imageArrayIndex == eye);
                CHECK(subImage.imageRect.extent.width == static_cast<std::int32_t>(eyes[eye].width));
                CHECK(subImage.imageRect.extent.height == static_cast<std::int32_t>(eyes[eye].height));
            }
            REQUIRE(swapchain.AdoptFixedProjection(target).HasValue());
            CHECK(images.enumeratedExtent == color.extent);
            CHECK(script.creates == 1);
            CHECK(swapchain.AdoptFixedProjection(target).HasError());
            const std::array invalid{Math::Vec2{2.0F, 0.0F}, Math::Vec2{}};
            CHECK(swapchain.SetProjectionFoveation(invalid).HasError());
            REQUIRE(script.foveationModes.size() == 1);
            const std::array centers{Math::Vec2{-0.5F, 0.3F}, Math::Vec2{0.5F, -0.3F}};
            REQUIRE(swapchain.SetProjectionFoveation(centers).HasValue());
            CHECK(script.foveationModes.back() == XR_FOVEATION_MODE_CUSTOM_HTC);
            REQUIRE(swapchain.Acquire().HasValue());
            CHECK(swapchain.SetProjectionFoveation(std::nullopt).HasError());
            CHECK(script.foveationModes.size() == 2);
            REQUIRE(swapchain.Wait(0).Value());
            REQUIRE(swapchain.PollRelease().Value());
            REQUIRE(swapchain.SetProjectionFoveation(std::nullopt).HasValue());
            CHECK(script.foveationModes.back() == XR_FOVEATION_MODE_FIXED_HTC);
            REQUIRE(swapchain.SetProjectionFoveation(std::nullopt).HasValue());
            CHECK(script.foveationModes.size() == 3);
            SECTION("reusing gaze input during submission cannot suppress the fixed restore") {
                auto pending = std::optional{centers};
                script.afterCall = [&](std::string_view operation) {
                    if (operation == "foveation")
                        pending.reset();
                };
                REQUIRE(swapchain.SetProjectionFoveation(pending).HasValue());
                script.afterCall = {};
                REQUIRE_FALSE(pending);
                CHECK(script.foveationModes.back() == XR_FOVEATION_MODE_CUSTOM_HTC);
                REQUIRE(swapchain.SetProjectionFoveation(std::nullopt).HasValue());
                CHECK(script.foveationModes.back() == XR_FOVEATION_MODE_FIXED_HTC);
                CHECK(script.foveationModes.size() == 5);
            }
            SECTION("ordinary custom refusal retains fixed fallback") {
                script.rejectGazeProfile = GENERATE(false, true);
                if (!script.rejectGazeProfile)
                    script.fail = "foveation";
                CHECK(swapchain.SetProjectionFoveation(centers).HasError());
                script.fail = {};
                REQUIRE(swapchain.SetProjectionFoveation(std::nullopt).HasValue());
                CHECK(script.foveationModes.size() == 5);
                CHECK(script.foveationModes.back() == XR_FOVEATION_MODE_FIXED_HTC);
            }
            SECTION("Unknown native profile blocks rendering until a confirmed fixed restore") {
                const bool restoring = GENERATE(false, true);
                if (restoring)
                    REQUIRE(swapchain.SetProjectionFoveation(centers).HasValue());
                script.fail = "foveation";
                if (restoring)
                    REQUIRE(swapchain.SetProjectionFoveation(std::nullopt).HasError());
                else
                    REQUIRE(swapchain.SetProjectionFoveation(centers).HasError());
                script.fail = {};
                const auto calls = script.calls.size();
                const auto acquire = swapchain.Acquire();
                REQUIRE(acquire.HasError());
                CHECK(acquire.ErrorValue().code.Value() == XRErrors::OperationUnavailable.code.Value());
                CHECK(swapchain.SetProjectionFoveation(centers).HasError());
                CHECK(script.calls.size() == calls);
                REQUIRE(swapchain.SetProjectionFoveation(std::nullopt).HasValue());
                CHECK(script.foveationModes.back() == XR_FOVEATION_MODE_FIXED_HTC);
                REQUIRE(swapchain.Acquire().HasValue());
                REQUIRE(swapchain.Wait(0).Value());
                REQUIRE(swapchain.PollRelease().Value());
            }
            SECTION("The native profile callback cannot acquire an image or initiate a nested restore") {
                bool observed{};
                script.afterCall = [&](std::string_view operation) {
                    if (operation != "foveation" || observed)
                        return;
                    observed = true;
                    CHECK(swapchain.Acquire().HasError());
                    CHECK(swapchain.SetProjectionFoveation(std::nullopt).HasError());
                };
                REQUIRE(swapchain.SetProjectionFoveation(centers).HasValue());
                script.afterCall = {};
                CHECK(observed);
                REQUIRE(swapchain.SetProjectionFoveation(std::nullopt).HasValue());
            }
            SECTION("Close withdraws admission but defers destruction until the profile callback returns") {
                script.afterCall = [&](std::string_view operation) {
                    if (operation != "foveation")
                        return;
                    const auto closed = swapchain.Close();
                    REQUIRE(closed.HasValue());
                    CHECK_FALSE(closed.Value());
                    CHECK(script.destroys == 0);
                };
                CHECK(swapchain.SetProjectionFoveation(centers).HasError());
                script.afterCall = {};
                CHECK(swapchain.Acquire().HasError());
                CHECK(script.destroys == 0);
            }
            SECTION("native loss during either profile update fences new calls") {
                const auto loss = GENERATE(XR_SESSION_LOSS_PENDING, XR_ERROR_SESSION_LOST, XR_ERROR_INSTANCE_LOST);
                const auto restoring = GENERATE(false, true);
                if (restoring)
                    REQUIRE(swapchain.SetProjectionFoveation(centers).HasValue());
                script.fail = "foveation";
                script.failure = loss;
                const auto failed = restoring ? swapchain.SetProjectionFoveation(std::nullopt) : swapchain.SetProjectionFoveation(centers);
                REQUIRE(failed.HasError());
                CHECK(failed.ErrorValue().message.ends_with(std::to_string(static_cast<std::int32_t>(loss))));
                script.fail = {};
                const auto calls = script.calls.size();
                CHECK(swapchain.SetProjectionFoveation(std::nullopt).HasError());
                CHECK(swapchain.SetProjectionFoveation(centers).HasError());
                CHECK(swapchain.Acquire().HasError());
                CHECK(script.calls.size() == calls);
                CHECK(script.destroys == 0);
            }
        } else {
            CHECK(script.creates == script.destroys);
            CHECK(swapchain.AdoptFixedProjection(target).HasError());
            REQUIRE(swapchain.Create({target, color}, &SwapchainScript::GetProc).HasValue());
        }
        REQUIRE(swapchain.Close().Value());
        CHECK(script.creates == script.destroys);
        REQUIRE(fixture.owner.Close().HasValue());
    }

#if HORO_ENABLE_TELEMETRY
    TEST_CASE("OpenXR swapchain metrics distinguish native foveation responses without tracking data",
              "[unit][xr][native][telemetry][foveation]") {
        using enum NativeSwapchainMetricOutcome;
        FrameMetricRecorder metrics;
        metrics.Start();
        Fixture fixture;
        SwapchainScript script;
        ImagePort images;
        OpenXRSwapchain swapchain{fixture.owner, images, metrics.handles.swapchain};
        constexpr std::array extensions{std::string_view{XR_HTC_FOVEATION_EXTENSION_NAME}};
        constexpr std::array requested{NativeExtensionRequest{extensions.front()}};
        fixture.script.extraExtensions = extensions;
        ++fixture.script.extensionCount;
        const auto preparation = PrepareFoveationSession(fixture, requested);
        constexpr Render::RenderTextureDescriptor color{.extent = {800, 600},
                                                        .format = Render::RenderTextureFormat::Rgba8Unorm,
                                                        .layerCount = 2,
                                                        .usage = Render::RenderTextureUsage::RenderAttachment};
        constexpr std::array eyes{Render::FramebufferExtent{800, 540}, Render::FramebufferExtent{760, 600}};
        REQUIRE(swapchain.StageFixedProjection(preparation, color, 37, eyes, &SwapchainScript::GetProc).Value());
        auto request = fixture.Request();
        request.extensions = requested;
        REQUIRE(fixture.owner.Activate(request).HasValue());
        REQUIRE(swapchain.AdoptFixedProjection({request.candidate, {0, 1}}).HasValue());

        // A no-op restore and a malformed local request must not count as native attempts.
        REQUIRE(swapchain.SetProjectionFoveation(std::nullopt).HasValue());
        CHECK(swapchain.SetProjectionFoveation(std::array{Math::Vec2{2, 0}, Math::Vec2{}}).HasError());
        const std::array centers{Math::Vec2{-0.5F, 0.3F}, Math::Vec2{0.5F, -0.3F}};
        script.rejectGazeProfile = true;
        REQUIRE(swapchain.SetProjectionFoveation(centers).HasError());
        script.rejectGazeProfile = false;
        REQUIRE(swapchain.SetProjectionFoveation(std::nullopt).HasValue());
        REQUIRE(swapchain.SetProjectionFoveation(centers).HasValue());
        script.fail = "foveation";
        script.failure = XR_SESSION_LOSS_PENDING;
        REQUIRE(swapchain.SetProjectionFoveation(std::nullopt).HasError());
        REQUIRE(swapchain.Close().Value());
        REQUIRE(fixture.owner.Close().HasValue());
        metrics.Finish();
        CHECK(metrics.sink->Total(FoveationApplied) == 3);
        CHECK(metrics.sink->Total(FoveationFailed) == 1);
        CHECK(metrics.sink->Total(FoveationOwnerLost) == 1);
        REQUIRE(metrics.sink->records.size() == script.foveationModes.size());
        for (const auto &descriptor : metrics.sink->descriptors) {
            CHECK(descriptor.name == "horo.xr.native_swapchain");
            REQUIRE(descriptor.dimensions.size() == 1);
            CHECK(descriptor.dimensions.front().key == "outcome");
            CHECK(descriptor.maxSeries == static_cast<std::size_t>(NativeSwapchainMetricOutcome::Count));
        }
    }
#endif

    TEST_CASE("OpenXR fixed foveation stops native work when its prepared owner goes stale", "[unit][xr][native][swapchain][foveation]") {
        Fixture fixture;
        SwapchainScript script;
        ImagePort images;
        OpenXRSwapchain swapchain{fixture.owner, images};
        constexpr std::string_view extension = XR_HTC_FOVEATION_EXTENSION_NAME;
        constexpr std::array extensions{extension};
        constexpr std::array requested{NativeExtensionRequest{extension}};
        fixture.script.extraExtensions = extensions;
        ++fixture.script.extensionCount;
        const auto preparation = PrepareFoveationSession(fixture, requested);
        const std::string_view revokeAfter = GENERATE("read-formats", "enumerate", "foveation", "destroy");
        const bool refused = revokeAfter == "foveation" || revokeAfter == "destroy";
        if (refused)
            script.fail = "foveation";
        script.afterCall = [&](const std::string_view operation) {
            if (operation == revokeAfter)
                fixture.script.stale = true;
        };
        constexpr Render::RenderTextureDescriptor color{.extent = {800, 600},
                                                        .format = Render::RenderTextureFormat::Rgba8Unorm,
                                                        .layerCount = 2,
                                                        .usage = Render::RenderTextureUsage::RenderAttachment};
        constexpr std::array eyes{Render::FramebufferExtent{800, 540}, Render::FramebufferExtent{760, 600}};
        const auto staged = swapchain.StageFixedProjection(preparation, color, 37, eyes, &SwapchainScript::GetProc);
        CAPTURE(revokeAfter);
        REQUIRE(staged.HasError());
        CHECK(staged.ErrorValue().code.Value() == XRErrors::CapabilityStale.code.Value());
        CHECK(script.foveationModes.size() == (refused ? 1U : 0U));
        CHECK(script.destroys == (refused ? 1U : 0U));
        const unsigned expectedAllocations = revokeAfter == "read-formats" ? 0U : 1U;
        CHECK(script.creates == expectedAllocations);
        REQUIRE(swapchain.Close().Value());
        CHECK(script.destroys == expectedAllocations);
        REQUIRE(fixture.owner.Close().HasValue());
    }

    TEST_CASE("OpenXR compositor borrow requires latest completed release and fences replacement", "[unit][xr][native][swapchain]") {
        SwapchainFixture f;
        f.Create();
        const auto acquired = f.Import();
        REQUIRE_FALSE(f.owner.BorrowReleased(acquired.image).HasValue());
        REQUIRE_FALSE(f.owner.PollRelease().Value());
        REQUIRE_FALSE(f.owner.BorrowReleased(acquired.image).HasValue());
        f.images.complete = true;
        REQUIRE(f.owner.PollRelease().Value());
        REQUIRE(f.owner.BorrowReleased(acquired.image).HasValue());
        REQUIRE(f.owner.Close().Value());
        REQUIRE_FALSE(f.owner.BorrowReleased(acquired.image).HasValue());
        ++f.request.target.slot.generation;
        f.Create();
        REQUIRE_FALSE(f.owner.BorrowReleased(acquired.image).HasValue());
    }

    TEST_CASE("OpenXR enumeration context forwards captured state and exact native output", "[unit][xr][native][swapchain]") {
        const auto native = NativeHandle<XrSwapchain>(1);
        std::uint32_t calls{};
        XrSwapchain observed{XR_NULL_HANDLE};
        XrSwapchainImageBaseHeader output{XR_TYPE_UNKNOWN};
        auto enumerate = [&](XrSwapchain swapchain, std::uint32_t capacity, std::uint32_t *written,
                             XrSwapchainImageBaseHeader *images) -> XrResult {
            ++calls;
            observed = swapchain;
            CHECK(capacity == 1);
            REQUIRE(images == &output);
            CHECK(images->type == XR_TYPE_UNKNOWN);
            *written = 1;
            return XR_ERROR_RUNTIME_FAILURE;
        };
        OpenXRSwapchainImageEnumeration context{native, enumerate};
        const IOpenXRSwapchainImageEnumeration &port = context;
        CHECK(port.IsAvailable());
        std::uint32_t written{};
        CHECK(port.Enumerate(1, &written, &output) == XR_ERROR_RUNTIME_FAILURE);
        CHECK(calls == 1);
        CHECK(observed == native);
        CHECK(written == 1);
    }

    TEST_CASE("OpenXR enumeration context rejects typed null and null literal", "[unit][xr][native][swapchain]") {
        PFN_xrEnumerateSwapchainImages nullFunction{};
        OpenXRSwapchainImageEnumeration typed{XR_NULL_HANDLE, nullFunction};
        auto nullLiteral = nullptr;
        OpenXRSwapchainImageEnumeration literal{XR_NULL_HANDLE, nullLiteral};
        std::uint32_t written = 17;
        CHECK_FALSE(typed.IsAvailable());
        CHECK_FALSE(literal.IsAvailable());
        CHECK(typed.Enumerate(0, &written, nullptr) == XR_ERROR_FUNCTION_UNSUPPORTED);
        CHECK(literal.Enumerate(0, &written, nullptr) == XR_ERROR_FUNCTION_UNSUPPORTED);
        CHECK(written == 17);
        std::uint32_t calls{};
        auto enumerate = [&](XrSwapchain, std::uint32_t, std::uint32_t *, XrSwapchainImageBaseHeader *) -> XrResult {
            ++calls;
            return XR_SUCCESS;
        };
        OpenXRSwapchainImageEnumeration invalid{XR_NULL_HANDLE, enumerate};
        CHECK_FALSE(invalid.IsAvailable());
        CHECK(invalid.Enumerate(0, &written, nullptr) == XR_ERROR_FUNCTION_UNSUPPORTED);
        CHECK(calls == 0);
    }

    TEST_CASE("OpenXR swapchain creation accepts a capturing resolver", "[unit][xr][native][swapchain]") {
        SwapchainFixture fixture;
        std::uint32_t calls{};
        auto resolver = [&](XrInstance instance, const char *name, PFN_xrVoidFunction *output) -> XrResult {
            ++calls;
            return SwapchainScript::GetProc(instance, name, output);
        };
        REQUIRE(fixture.owner.Create(fixture.request, resolver).HasValue());
        CHECK(calls == 7);
    }

    TEST_CASE("OpenXR swapchain creation rejects null resolver forms before dispatch", "[unit][xr][native][swapchain]") {
        SwapchainFixture fixture;
        PFN_xrGetInstanceProcAddr nullResolver{};
        CHECK(fixture.owner.Create(fixture.request, nullptr).HasError());
        CHECK(fixture.owner.Create(fixture.request, nullResolver).HasError());
        CHECK(fixture.script.calls.empty());
        CHECK(fixture.script.creates == 0);
    }

    TEST_CASE("OpenXR swapchain waits imports retires and releases in native order", "[unit][xr][native][swapchain]") {
        SwapchainFixture fixture;
        fixture.Create();
        CHECK(fixture.script.created.width == 800);
        CHECK(fixture.script.created.height == 600);
        CHECK(fixture.script.created.arraySize == 2);
        CHECK(fixture.script.created.usageFlags == XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT);
        const auto imported = fixture.Import();
        CHECK(imported.image.target == fixture.request.target);
        CHECK(fixture.owner.Current().HasValue());
        const auto pending = fixture.owner.PollRelease();
        REQUIRE(pending.HasValue());
        CHECK_FALSE(pending.Value());
        CHECK(fixture.owner.Current().HasError());
        CHECK(fixture.script.releases == 0);
        CHECK(fixture.owner.Acquire().HasError());
        fixture.images.complete = true;
        const auto released = fixture.owner.PollRelease();
        REQUIRE(released.HasValue());
        CHECK(released.Value());
        CHECK(fixture.images.retirements == 1);
        CHECK(fixture.script.releases == 1);
        CHECK(fixture.owner.PollRelease().HasError());
    }

    TEST_CASE("OpenXR wait timeout retains native ownership and finite retry", "[unit][xr][native][swapchain]") {
        SwapchainFixture fixture;
        fixture.Create();
        REQUIRE(fixture.owner.Acquire().HasValue());
        fixture.script.timeout = true;
        const auto wait = fixture.owner.Wait(1);
        REQUIRE(wait.HasValue());
        CHECK_FALSE(wait.Value());
        CHECK(fixture.owner.Wait(XR_INFINITE_DURATION).HasError());
        CHECK(fixture.owner.Import().HasError());
        CHECK(fixture.owner.PollRelease().HasError());
        const auto close = fixture.owner.Close();
        REQUIRE(close.HasValue());
        CHECK_FALSE(close.Value());
        CHECK(fixture.script.releases == 0);
        CHECK(fixture.script.destroys == 0);
        fixture.script.timeout = false;
        const auto closed = fixture.owner.Close();
        REQUIRE(closed.HasValue());
        CHECK(closed.Value());
        CHECK(fixture.script.releases == 1);
        CHECK(fixture.script.destroys == 1);
    }

    TEST_CASE("OpenXR drains an image whose ready wait loses render admission", "[unit][xr][native][swapchain]") {
        SwapchainFixture fixture;
        fixture.Create();
        REQUIRE(fixture.owner.Acquire().HasValue());
        const auto revokeSession = GENERATE(false, true);
        fixture.script.afterCall = [&](const std::string_view operation) {
            if (operation == "wait") {
                fixture.session.script.stale = revokeSession;
                fixture.images.stale = !revokeSession;
            }
        };

        const auto waited = fixture.owner.Wait(0);
        REQUIRE(waited.HasError());
        CHECK(waited.ErrorValue().code.Value() == XRErrors::CapabilityStale.code.Value());
        CHECK(fixture.owner.Phase() == NativeSwapchainPhase::Ready);
        fixture.session.script.stale = false;
        fixture.images.stale = false;
        CHECK(fixture.owner.Import().HasError());
        REQUIRE(fixture.owner.Close().Value());
        CHECK(fixture.images.imports == 0);
        CHECK(std::ranges::count(fixture.script.calls, "wait") == 1);
        CHECK(fixture.script.releases == 1);
        CHECK(fixture.script.destroys == 1);
    }

    TEST_CASE("Definitive OpenXR swapchain loss fences image work until explicit destruction", "[unit][xr][native][swapchain]") {
        const std::string_view operation = GENERATE("acquire", "wait", "release");
        const auto loss = GENERATE(XR_ERROR_SESSION_LOST, XR_ERROR_INSTANCE_LOST);
        CAPTURE(operation, loss);
        SwapchainFixture fixture;
        fixture.Create();
        fixture.images.complete = true;
        const auto previous = fixture.Import();
        REQUIRE(fixture.owner.PollRelease().Value());
        REQUIRE(fixture.owner.BorrowReleased(previous.image).HasValue());

        const auto checkLoss = [&](const auto &result) {
            REQUIRE(result.HasError());
            CHECK(result.ErrorValue().message.ends_with(std::to_string(static_cast<std::int32_t>(loss))));
        };
        fixture.script.failure = loss;
        if (operation == "acquire") {
            fixture.script.fail = operation;
            checkLoss(fixture.owner.Acquire());
        } else if (operation == "wait") {
            REQUIRE(fixture.owner.Acquire().HasValue());
            fixture.script.fail = operation;
            checkLoss(fixture.owner.Wait(0));
        } else {
            const auto imported = fixture.Import();
            fixture.images.complete = false;
            REQUIRE_FALSE(fixture.owner.PollRelease().Value());
            CHECK(fixture.owner.Current().HasError());
            fixture.script.fail = operation;
            fixture.images.complete = true;
            checkLoss(fixture.owner.PollRelease());
            CHECK(fixture.owner.BorrowReleased(imported.image).HasError());
        }

        CHECK(fixture.owner.BorrowReleased(previous.image).HasError());
        const auto nativeCalls = fixture.script.calls.size();
        fixture.script.fail = {};
        CHECK(fixture.owner.Acquire().HasError());
        CHECK(fixture.owner.Wait(0).HasError());
        CHECK(fixture.owner.Import().HasError());
        CHECK(fixture.script.calls.size() == nativeCalls);
        CHECK(fixture.owner.Close().Value());
        CHECK(fixture.script.calls.size() == nativeCalls + 1);
        CHECK(fixture.script.calls.back() == "destroy");
        CHECK(fixture.script.destroys == 1);
        CHECK(fixture.images.retirements == (operation == "release" ? 2 : 1));
    }

    TEST_CASE("OpenXR reacquired native index never reuses the old acquisition identity", "[unit][xr][native][swapchain]") {
        SwapchainFixture fixture;
        fixture.Create();
        const auto first = fixture.Import();
        fixture.images.complete = true;
        REQUIRE(fixture.owner.PollRelease().Value());
        const auto second = fixture.Import();
        CHECK(second.image.slot.index == first.image.slot.index);
        CHECK(second.image.slot.generation > first.image.slot.generation);
        CHECK(second.texture != first.texture);
        CHECK(second.image != first.image);
    }

    TEST_CASE("OpenXR preparation failure rolls back every created swapchain", "[unit][xr][native][swapchain]") {
        SwapchainFixture fixture;
        SECTION("format enumeration") {
            fixture.script.fail = "formats";
        }
        SECTION("creation") {
            fixture.script.fail = "create";
        }
        SECTION("image enumeration") {
            fixture.script.fail = "enumerate";
        }
        SECTION("typed adapter enumeration") {
            fixture.images.rejectEnumeration = true;
        }
        SECTION("zero images") {
            fixture.script.imageCount = 0;
        }
        SECTION("too many images") {
            fixture.script.imageCount = 65;
        }
        SECTION("too many formats") {
            fixture.script.formatCount = 129;
        }
        SECTION("unadvertised selected format") {
            fixture.images.selectAbsentFormat = true;
        }
        SECTION("missing release dispatch") {
            fixture.session.script.absent = "xrReleaseSwapchainImage";
        }
        CHECK(fixture.owner.Create(fixture.request, &SwapchainScript::GetProc).HasError());
        CHECK(fixture.script.creates == fixture.script.destroys);
        CHECK(fixture.images.imports == 0);
    }

    TEST_CASE("OpenXR projection depth requires actual negotiated extension before native creation", "[unit][xr][native][swapchain]") {
        SwapchainFixture fixture;
        fixture.request.role = NativeSwapchainRole::Depth;
        fixture.request.texture.format = Render::RenderTextureFormat::Depth32Float;
        CHECK(fixture.owner.Create(fixture.request, &SwapchainScript::GetProc).HasError());
        CHECK(fixture.script.creates == 0);
    }

    TEST_CASE("OpenXR swapchain preparation aborts on loss-pending results before admitting images", "[unit][xr][native][swapchain]") {
        SwapchainFixture fixture;
        const auto stage = GENERATE("formats", "read-formats", "create", "enumerate");
        fixture.script.fail = stage;
        fixture.script.failure = XR_SESSION_LOSS_PENDING;
        const auto created = fixture.owner.Create(fixture.request, &SwapchainScript::GetProc);
        REQUIRE(created.HasError());
        CHECK(fixture.owner.Phase() == NativeSwapchainPhase::Empty);
        CHECK(fixture.owner.Acquire().HasError());
        const auto &calls = fixture.script.calls;
        const bool reachedAllocation = fixture.script.fail == "create" || fixture.script.fail == "enumerate";
        CHECK(fixture.script.creates == (reachedAllocation ? 1 : 0));
        CHECK(fixture.script.destroys == fixture.script.creates);
        CHECK(std::ranges::count(calls, "enumerate") == (fixture.script.fail == "enumerate" ? 1 : 0));
    }

    TEST_CASE("OpenXR import failure and invalid native index keep release obligations", "[unit][xr][native][swapchain]") {
        SwapchainFixture fixture;
        fixture.Create();
        SECTION("import fails before renderer submission") {
            fixture.images.rejectImport = true;
            REQUIRE(fixture.owner.Acquire().HasValue());
        }
        SECTION("runtime index is corrupt") {
            fixture.script.imageIndex = 999;
            CHECK(fixture.owner.Acquire().HasError());
        }
        REQUIRE(fixture.owner.Wait(0).Value());
        CHECK(fixture.owner.Import().HasError());
        CHECK(fixture.images.imports == 0);
        REQUIRE(fixture.owner.PollRelease().Value());
        CHECK(fixture.script.releases == 1);
    }

    TEST_CASE("OpenXR release without a renderer import cannot authorize compositor submission", "[unit][xr][native][swapchain]") {
        SwapchainFixture fixture;
        fixture.Create();
        REQUIRE(fixture.owner.Acquire().HasValue());
        REQUIRE(fixture.owner.Wait(0).Value());
        const XRSwapchainImageId image{fixture.request.target, {.index = fixture.script.imageIndex, .generation = 1}};
        REQUIRE(fixture.owner.ValidateAcquisition(image).HasValue());
        SECTION("frame cancelled before import") {}
        SECTION("renderer declined import") {
            fixture.images.rejectImport = true;
            REQUIRE(fixture.owner.Import().HasError());
            fixture.images.rejectImport = false;
        }
        REQUIRE(fixture.owner.PollRelease().Value());
        CHECK(fixture.script.releases == 1);
        CHECK(fixture.images.retirements == 0);
        CHECK(fixture.owner.BorrowReleased(image).HasError());

        const auto next = fixture.Import();
        fixture.images.complete = true;
        REQUIRE(fixture.owner.PollRelease().Value());
        CHECK(fixture.owner.BorrowReleased(next.image).HasValue());
        CHECK(fixture.owner.BorrowReleased(image).HasError());
        CHECK(fixture.script.releases == 2);
    }

    TEST_CASE("OpenXR drains an invalid renderer registration without retiring a nonexistent texture", "[unit][xr][native][swapchain]") {
        SwapchainFixture fixture;
        fixture.Create();
        REQUIRE(fixture.owner.Acquire().HasValue());
        REQUIRE(fixture.owner.Wait(0).Value());
        fixture.images.invalidRegistration = true;
        fixture.images.rejectRetire = true;
        const auto imported = fixture.owner.Import();
        REQUIRE(imported.HasError());
        CHECK(imported.ErrorValue().code.Value() == XRErrors::OperationInvalid.code.Value());
        CHECK(fixture.owner.Phase() == NativeSwapchainPhase::Ready);
        fixture.images.invalidRegistration = false;
        CHECK(fixture.owner.Import().HasError());
        CHECK(fixture.owner.Current().HasError());
        const auto closed = fixture.owner.Close();
        CHECK(fixture.images.retirements == 0);
        REQUIRE(closed.HasValue());
        CHECK(closed.Value());
        CHECK(fixture.script.releases == 1);
        CHECK(fixture.script.destroys == 1);
    }

    TEST_CASE("OpenXR drains renderer registrations revoked during import", "[unit][xr][native][swapchain]") {
        SwapchainFixture fixture;
        fixture.Create();
        REQUIRE(fixture.owner.Acquire().HasValue());
        REQUIRE(fixture.owner.Wait(0).Value());
        const auto revokeSession = GENERATE(false, true);
        fixture.images.onImport = [&] {
            fixture.session.script.stale = revokeSession;
            fixture.images.stale = !revokeSession;
        };

        const auto imported = fixture.owner.Import();
        REQUIRE(imported.HasError());
        CHECK(imported.ErrorValue().code.Value() == XRErrors::CapabilityStale.code.Value());
        CHECK(fixture.owner.Phase() == NativeSwapchainPhase::Imported);
        CHECK(fixture.script.releases == 0);
        fixture.session.script.stale = false;
        fixture.images.stale = false;
        CHECK(fixture.owner.Current().HasError());
        fixture.images.complete = true;
        REQUIRE(fixture.owner.Close().Value());
        CHECK(fixture.images.retirements == 1);
        CHECK(fixture.script.releases == 1);
        CHECK(fixture.script.destroys == 1);
    }

    TEST_CASE("OpenXR render retirement failure revokes publication and remains retryable", "[unit][xr][native][swapchain]") {
        SwapchainFixture fixture;
        fixture.Create();
        fixture.Import();
        fixture.images.rejectRetire = true;
        CHECK(fixture.owner.PollRelease().HasError());
        CHECK(fixture.owner.Current().HasError());
        CHECK(fixture.script.releases == 0);
        fixture.images.rejectRetire = false;
        fixture.images.complete = true;
        REQUIRE(fixture.owner.PollRelease().Value());
        CHECK(fixture.images.retirements == 2);
        CHECK(fixture.script.releases == 1);
    }

    TEST_CASE("OpenXR release or destruction failure retains exact native resources for retry", "[unit][xr][native][swapchain]") {
        SwapchainFixture fixture;
        fixture.Create();
        fixture.Import();
        fixture.images.complete = true;
        SECTION("release") {
            fixture.script.fail = "release";
            CHECK(fixture.owner.Close().HasError());
            CHECK(fixture.script.releases == 0);
            CHECK(fixture.script.destroys == 0);
        }
        SECTION("destroy") {
            fixture.script.fail = "destroy";
            CHECK(fixture.owner.Close().HasError());
            CHECK(fixture.script.releases == 1);
            CHECK(fixture.script.destroys == 0);
        }
        fixture.script.fail = {};
        REQUIRE(fixture.owner.Close().Value());
        CHECK(fixture.script.releases == 1);
        CHECK(fixture.script.destroys == 1);
    }

    TEST_CASE("OpenXR recreation uses a fresh target and keeps old imports pinned during shutdown", "[unit][xr][native][swapchain]") {
        SwapchainFixture fixture;
        fixture.Create();
        fixture.Import();
        const auto pending = fixture.owner.Close();
        REQUIRE(pending.HasValue());
        CHECK_FALSE(pending.Value());
        CHECK(fixture.owner.Current().HasError());
        CHECK(fixture.owner.Create(fixture.request, &SwapchainScript::GetProc).HasError());
        CHECK(fixture.script.destroys == 0);
        fixture.images.complete = true;
        REQUIRE(fixture.owner.Close().Value());
        CHECK(fixture.owner.Create(fixture.request, &SwapchainScript::GetProc).HasError());
        ++fixture.request.target.slot.generation;
        REQUIRE(fixture.owner.Create(fixture.request, &SwapchainScript::GetProc).HasValue());
    }

    TEST_CASE("OpenXR actual native session loss permits destruction without fabricated image release", "[unit][xr][native][swapchain]") {
        SwapchainFixture fixture;
        fixture.Create();
        REQUIRE(fixture.owner.Acquire().HasValue());
        fixture.script.fail = "wait";
        fixture.script.failure = XR_ERROR_SESSION_LOST;
        CHECK(fixture.owner.Wait(0).HasError());
        CHECK(fixture.owner.Import().HasError());
        SECTION("swapchain destruction succeeds") {}
        SECTION("unconfirmed destruction keeps ownership until a successful retry") {
            fixture.script.fail = "destroy";
            fixture.script.failure = XR_TIMEOUT_EXPIRED;
            CHECK(fixture.owner.Close().HasError());
            CHECK(fixture.script.releases == 0);
            CHECK(fixture.script.destroys == 0);
            CHECK(std::ranges::count(fixture.script.calls, "destroy") == 1);
        }
        fixture.script.fail = {};
        REQUIRE(fixture.owner.Close().Value());
        CHECK(fixture.script.calls.back() == "destroy");
        CHECK(fixture.script.releases == 0);
        CHECK(fixture.script.destroys == 1);
    }

    TEST_CASE("OpenXR confirms release without publishing a compositor receipt after revocation", "[unit][xr][native][swapchain]") {
        SwapchainFixture fixture;
        fixture.Create();
        const auto previous = fixture.Import();
        fixture.images.complete = true;
        const auto revokeSession = GENERATE(false, true);
        fixture.script.onRelease = [&] {
            fixture.session.script.stale = revokeSession;
            fixture.images.stale = !revokeSession;
        };

        REQUIRE(fixture.owner.PollRelease().Value());
        CHECK(fixture.owner.Phase() == NativeSwapchainPhase::Available);
        CHECK(fixture.script.releases == 1);
        fixture.session.script.stale = false;
        fixture.images.stale = false;
        fixture.script.onRelease = {};
        CHECK(fixture.owner.BorrowReleased(previous.image).HasError());

        const auto next = fixture.Import();
        REQUIRE(fixture.owner.PollRelease().Value());
        CHECK(fixture.owner.BorrowReleased(next.image).HasValue());
        CHECK(fixture.script.releases == 2);
        REQUIRE(fixture.owner.Close().Value());
        CHECK(fixture.script.releases == 2);
    }

    TEST_CASE("OpenXR drains a native acquisition revoked before image publication", "[unit][xr][native][swapchain]") {
        SwapchainFixture fixture;
        fixture.Create();
        const auto revokeSession = GENERATE(false, true);
        fixture.script.afterCall = [&](const std::string_view operation) {
            if (operation == "acquire") {
                fixture.session.script.stale = revokeSession;
                fixture.images.stale = !revokeSession;
            }
        };

        const auto acquisition = fixture.owner.Acquire();
        REQUIRE(acquisition.HasError());
        CHECK(acquisition.ErrorValue().code.Value() == XRErrors::CapabilityStale.code.Value());
        CHECK(fixture.owner.Phase() == NativeSwapchainPhase::Acquired);
        CHECK(fixture.script.releases == 0);

        fixture.session.script.stale = false;
        fixture.images.stale = false;
        REQUIRE(fixture.owner.Wait(0).Value());
        CHECK(fixture.owner.Import().HasError());
        REQUIRE(fixture.owner.Close().Value());
        CHECK(fixture.images.imports == 0);
        CHECK(fixture.script.releases == 1);
        CHECK(fixture.script.destroys == 1);
        REQUIRE(fixture.script.imageCalls.size() == 3);
        CHECK(fixture.script.imageCalls[1].first == "wait");
        CHECK(fixture.script.imageCalls.back().first == "release");
    }

    TEST_CASE("OpenXR stale session device and wrong thread cannot publish imported images", "[unit][xr][native][swapchain]") {
        SwapchainFixture fixture;
        fixture.Create();
        fixture.Import();
        SECTION("device admission revoked") {
            fixture.images.stale = true;
            CHECK(fixture.owner.Current().HasError());
        }
        SECTION("session fence revoked") {
            fixture.session.script.stale = true;
            CHECK(fixture.owner.Current().HasError());
        }
        SECTION("wrong thread") {
            bool rejected{};
            std::thread worker([&] {
                rejected = fixture.owner.Acquire().HasError();
            });
            worker.join();
            CHECK(rejected);
        }
        CHECK(fixture.script.releases == 0);
    }
}  // namespace Horo::Tests::OpenXR
