#include "OpenXRFrameCompositorTestFixture.h"
#include "OpenXRFrameMetricsTestSupport.h"

#include <catch2/catch_approx.hpp>

namespace Horo::Tests::OpenXR {
#if HORO_ENABLE_TELEMETRY
    TEST_CASE("Native XR metrics preserve failed and empty outcomes without physical completion claims", "[xr][native][telemetry]") {
        FrameMetricRecorder metrics;
        metrics.Start();
        bool waitFailed{};
        bool invalidPrediction{};
        XrResult endResult = XR_SUCCESS;
        SECTION("successful empty frame") {}
        SECTION("failed wait") {
            waitFailed = true;
        }
        SECTION("native wait completes with an invalid prediction") {
            invalidPrediction = true;
        }
        SECTION("failed end followed by explicit recovery") {
            endResult = XR_ERROR_RUNTIME_FAILURE;
        }
        SECTION("a result from a different native call cannot accept an empty frame") {
            endResult = XR_TIMEOUT_EXPIRED;
        }
        const bool endFailed = endResult != XR_SUCCESS;
        {
            CompositorFixture fixture;
            REQUIRE(fixture.compositor.Bind({&FrameScript::GetProc}, {}, NativeCompositorColorSpace::RuntimeDefault, metrics.handles)
                        .HasValue());
            if (waitFailed) {
                fixture.script.waitResult = XR_ERROR_RUNTIME_FAILURE;
                CHECK(fixture.compositor.Wait().HasError());
            } else if (invalidPrediction) {
                fixture.script.prediction = 0;
                const auto waited = fixture.compositor.Wait();
                REQUIRE(waited.HasValue());
                CHECK(waited.Value().status == XRFrameStatus::InvalidInput);
                REQUIRE(fixture.compositor.Begin(waited.Value().frame).HasValue());
                fixture.Empty(waited.Value().frame);
            } else {
                const auto frame = fixture.Begin();
                if (endFailed) {
                    REQUIRE(fixture.frames.Abort(frame) == XRFrameStatus::Ok);
                    fixture.script.endResult = endResult;
                    CHECK(fixture.compositor.EndEmpty(frame).HasError());
                    CHECK(fixture.compositor.RetainedFault());
                    CHECK(fixture.frames.Snapshot().phase != XRFramePhase::Idle);
                    fixture.Recover();
                } else {
                    fixture.Empty(frame);
                }
            }
        }
        metrics.Finish();
        CHECK(metrics.sink->Total(NativeFrameMetricOutcome::WaitFailed) == (waitFailed ? 1 : 0));
        CHECK(metrics.sink->Total(NativeFrameMetricOutcome::WaitCompleted) == (waitFailed ? 0 : 1));
        CHECK(metrics.sink->Total(NativeFrameMetricOutcome::BeginCompleted) == (waitFailed ? 0 : 1));
        CHECK(metrics.sink->Total(NativeFrameMetricOutcome::EndFailed) == (endFailed ? 1 : 0));
        CHECK(metrics.sink->Total(NativeFrameMetricOutcome::EndRevoked) == 0);
        CHECK(metrics.sink->Total(NativeFrameMetricOutcome::EmptyAccepted) == (!waitFailed && !endFailed ? 1 : 0));
        CHECK(metrics.sink->Total(NativeFrameMetricOutcome::ProjectionAccepted) == 0);
        bool periodObserved{};
        for (std::size_t index = 0; index < metrics.sink->records.size(); ++index) {
            const auto &descriptor = metrics.sink->descriptors[index];
            CHECK(descriptor.subsystem == "XR.OpenXR");
            if (descriptor.name == "horo.xr.native_frame") {
                REQUIRE(descriptor.dimensions.size() == 1);
                CHECK(descriptor.dimensions[0].key == "outcome");
                constexpr auto outcomes = static_cast<std::size_t>(NativeFrameMetricOutcome::Count);
                CHECK(descriptor.dimensions[0].allowedValues.size() == outcomes);
                CHECK(descriptor.maxSeries == outcomes);
            } else {
                CHECK(descriptor.dimensions.empty());
            }
            if (descriptor.name == "horo.xr.predicted_period") {
                periodObserved = true;
                CHECK(metrics.sink->records[index].value == Catch::Approx(0.011111111));
            }
        }
        CHECK(periodObserved == (!waitFailed && !invalidPrediction));
    }

    TEST_CASE("Native XR wait and begin only publish their documented outcomes", "[xr][native][telemetry][lifecycle]") {
        using enum NativeFrameMetricOutcome;
        FrameMetricRecorder metrics;
        metrics.Start();
        bool badWait{};
        bool discarded{};
        SECTION("wait cannot admit a discarded result") {
            badWait = true;
        }
        SECTION("begin cannot admit a timeout result") {}
        SECTION("begin can report a discarded prior frame") {
            discarded = true;
        }
        {
            CompositorFixture fixture;
            REQUIRE(fixture.compositor.Bind({&FrameScript::GetProc}, {}, NativeCompositorColorSpace::RuntimeDefault, metrics.handles)
                        .HasValue());
            if (badWait) {
                fixture.script.waitResult = XR_FRAME_DISCARDED;
                CHECK(fixture.compositor.Wait().HasError());
                CHECK(fixture.frames.Snapshot().phase == XRFramePhase::WaitReserved);
                CHECK(fixture.script.begins == 0);
            } else {
                const auto waited = fixture.compositor.Wait();
                REQUIRE(waited.HasValue());
                fixture.script.beginResult = discarded ? XR_FRAME_DISCARDED : XR_TIMEOUT_EXPIRED;
                CHECK(fixture.compositor.Begin(waited.Value().frame).HasValue() == discarded);
                if (discarded)
                    fixture.Empty(waited.Value().frame);
                else
                    CHECK(fixture.frames.Snapshot().phase == XRFramePhase::Waited);
            }
            if (!discarded) {
                CHECK(fixture.compositor.RetainedFault());
                CHECK(fixture.compositor.Wait().HasError());
                CHECK(fixture.script.waits == 1);
                CHECK(fixture.script.ends == 0);
                fixture.Recover();
            }
        }
        metrics.Finish();
        CHECK(metrics.sink->Total(WaitFailed) == (badWait ? 1 : 0));
        CHECK(metrics.sink->Total(WaitCompleted) == (badWait ? 0 : 1));
        CHECK(metrics.sink->Total(BeginFailed) == (!badWait && !discarded ? 1 : 0));
        CHECK(metrics.sink->Total(BeginCompleted) == 0);
        CHECK(metrics.sink->Total(BeginDiscarded) == (discarded ? 1 : 0));
        CHECK(metrics.sink->Total(EmptyAccepted) == (discarded ? 1 : 0));
    }

    TEST_CASE("Native XR session loss never publishes frame acceptance", "[xr][native][telemetry][lifecycle]") {
        using enum NativeFrameMetricOutcome;
        FrameMetricRecorder metrics;
        metrics.Start();
        bool lostAtWait{};
        bool lostAtBegin{};
        SECTION("wait reports the session loss grace period") {
            lostAtWait = true;
        }
        SECTION("begin reports the session loss grace period") {
            lostAtBegin = true;
        }
        SECTION("projection end reports the session loss grace period") {}
        {
            CompositorFixture fixture;
            REQUIRE(fixture.compositor.Bind({&FrameScript::GetProc}, {}, NativeCompositorColorSpace::RuntimeDefault, metrics.handles)
                        .HasValue());
            if (lostAtWait) {
                fixture.script.waitResult = XR_SESSION_LOSS_PENDING;
                CHECK(fixture.compositor.Wait().HasError());
            } else if (lostAtBegin) {
                const auto waited = fixture.compositor.Wait();
                REQUIRE(waited.HasValue());
                fixture.script.beginResult = XR_SESSION_LOSS_PENDING;
                CHECK(fixture.compositor.Begin(waited.Value().frame).HasError());
            } else {
                const auto frame = fixture.Begin();
                const auto image = fixture.Acquire(frame);
                const auto plan = fixture.Plan(frame, image);
                const std::array submitted{image};
                REQUIRE(fixture.frames.Submit(frame, submitted) == XRFrameStatus::Ok);
                fixture.images.complete = true;
                REQUIRE(fixture.color.PollRelease().Value());
                REQUIRE(fixture.frames.Release(frame, image) == XRFrameStatus::Ok);
                const std::array targets{NativeProjectionTarget{&fixture.color, image}};
                fixture.script.endResult = XR_SESSION_LOSS_PENDING;
                CHECK(fixture.compositor.EndProjection(frame, plan, targets).HasError());
                CHECK(fixture.frames.Snapshot().phase == XRFramePhase::Idle);
                CHECK(fixture.script.ends == 1);
            }
            CHECK(fixture.compositor.RetainedFault());
            CHECK(fixture.compositor.Wait().HasError());
            fixture.Recover();
        }
        metrics.Finish();
        CHECK(metrics.sink->Total(WaitCompleted) == (lostAtWait ? 0 : 1));
        CHECK(metrics.sink->Total(BeginCompleted) == (!lostAtWait && !lostAtBegin ? 1 : 0));
        CHECK(metrics.sink->Total(ProjectionAccepted) == 0);
        CHECK(metrics.sink->Total(EmptyAccepted) == 0);
        CHECK(metrics.sink->Total(EndFailed) == 0);
        CHECK(metrics.sink->Total(EndRevoked) == 0);
        CHECK(metrics.sink->Total(WaitLossPending) == (lostAtWait ? 1 : 0));
        CHECK(metrics.sink->Total(BeginLossPending) == (lostAtBegin ? 1 : 0));
        CHECK(metrics.sink->Total(EndLossPending) == (!lostAtWait && !lostAtBegin ? 1 : 0));
    }

    TEST_CASE("Native XR projection end clears ownership without accepting a revoked frame", "[xr][native][telemetry]") {
        FrameMetricRecorder metrics;
        metrics.Start();
        {
            CompositorFixture fixture;
            REQUIRE(fixture.compositor.Bind({&FrameScript::GetProc}, {}, NativeCompositorColorSpace::RuntimeDefault, metrics.handles)
                        .HasValue());
            const auto frame = fixture.Begin();
            const auto image = fixture.Acquire(frame);
            const auto plan = fixture.Plan(frame, image);
            const std::array submitted{image};
            REQUIRE(fixture.frames.Submit(frame, submitted) == XRFrameStatus::Ok);
            fixture.images.complete = true;
            REQUIRE(fixture.color.PollRelease().Value());
            REQUIRE(fixture.frames.Release(frame, image) == XRFrameStatus::Ok);
            const std::array targets{NativeProjectionTarget{&fixture.color, image}};
            fixture.script.onEnd = [&] {
                fixture.native.script.stale = true;
            };

            const auto revoked = fixture.compositor.EndProjection(frame, plan, targets);
            REQUIRE(revoked.HasError());
            CHECK(revoked.ErrorValue().code.Value() == XRErrors::CapabilityStale.code.Value());
            CHECK(fixture.frames.Snapshot().phase == XRFramePhase::Idle);
            CHECK(fixture.script.ends == 1);
            CHECK_FALSE(fixture.compositor.RetainedFault());
            fixture.native.script.stale = false;
            CHECK(fixture.compositor.EndProjection(frame, plan, targets).HasError());
            CHECK(fixture.script.ends == 1);

            const auto empty = fixture.Begin();
            REQUIRE(fixture.frames.Abort(empty) == XRFrameStatus::Ok);
            CHECK(fixture.compositor.EndEmpty(empty).HasError());
            CHECK(fixture.frames.Snapshot().phase == XRFramePhase::Idle);
            fixture.native.script.stale = false;
            fixture.script.onEnd = {};
            fixture.Empty(fixture.Begin());
            CHECK(fixture.script.ends == 3);
        }
        metrics.Finish();
        CHECK(metrics.sink->Total(NativeFrameMetricOutcome::ProjectionAccepted) == 0);
        CHECK(metrics.sink->Total(NativeFrameMetricOutcome::EmptyAccepted) == 1);
        CHECK(metrics.sink->Total(NativeFrameMetricOutcome::EndRevoked) == 2);
        CHECK(metrics.sink->Total(NativeFrameMetricOutcome::EndFailed) == 0);
        CHECK(metrics.sink->Total(NativeFrameMetricOutcome::EndLossPending) == 0);
    }

    TEST_CASE("Native XR projection cadence samples only consecutive frames of the same view configuration", "[xr][native][telemetry]") {
        FrameMetricRecorder metrics;
        metrics.Start(256);
        {
            CompositorFixture fixture;
            REQUIRE(fixture.compositor.Bind({&FrameScript::GetProc}, {}, NativeCompositorColorSpace::RuntimeDefault, metrics.handles)
                        .HasValue());
            const auto project = [&] {
                const auto frame = fixture.Begin();
                const auto image = fixture.Acquire(frame);
                const auto plan = fixture.Plan(frame, image);
                const std::array submitted{image};
                REQUIRE(fixture.frames.Submit(frame, submitted) == XRFrameStatus::Ok);
                fixture.images.complete = true;
                REQUIRE(fixture.color.PollRelease().Value());
                REQUIRE(fixture.frames.Release(frame, image) == XRFrameStatus::Ok);
                const std::array targets{NativeProjectionTarget{&fixture.color, image}};
                REQUIRE(fixture.compositor.EndProjection(frame, plan, targets).HasValue());
                return frame;
            };
            const auto first = project();
            SECTION("restarting the same retained session interrupts the cadence") {
                REQUIRE(fixture.frames.ValidateCurrent(first) == XRFrameStatus::Duplicate);
                using enum XRSessionEvent;
                for (const auto event : {Stopping, Idle, Ready, Started})
                    REQUIRE(fixture.sessions.ApplyEvent(fixture.session, event).HasValue());
                CHECK(fixture.frames.ValidateCurrent(first) == XRFrameStatus::StaleFrame);
            }
            SECTION("an empty frame interrupts the cadence") {
                fixture.Empty(fixture.Begin());
            }
            SECTION("a new view configuration interrupts the cadence") {
                ++fixture.configuration.slot.generation;
                REQUIRE(fixture.frames.BindConfiguration(fixture.configuration, fixture.native.capabilities, {2, 2, 1}) ==
                        XRFrameStatus::Ok);
            }
            project();
            project();
        }
        metrics.Finish();
        std::size_t intervals{};
        for (std::size_t index = 0; index < metrics.sink->descriptors.size(); ++index) {
            const auto &descriptor = metrics.sink->descriptors[index];
            if (descriptor.name != "horo.xr.accepted_projection_interval")
                continue;
            ++intervals;
            CHECK(descriptor.unit == Telemetry::MetricUnit::Seconds);
            CHECK(descriptor.dimensions.empty());
            CHECK(descriptor.maxSeries == 1);
            CHECK(metrics.sink->records[index].value >= 0.0);
        }
        CHECK(intervals == 1);
    }

    TEST_CASE("Native XR swapchain metrics count timeouts and retries without image identities", "[xr][native][telemetry]") {
        using enum NativeSwapchainMetricOutcome;
        FrameMetricRecorder metrics;
        metrics.Start();
        {
            CompositorFixture fixture(false, false, false, NativeReprojectionRoute::SpaceWarpFb, false, 1,
                                      XRReprojectionCadenceMode::FixedInterval, metrics.handles.swapchain);
            CHECK(fixture.color.Wait(0).HasError());
            fixture.swapScript.fail = "acquire";
            CHECK(fixture.color.Acquire().HasError());
            fixture.swapScript.fail = {};
            REQUIRE(fixture.color.Acquire().HasValue());
            fixture.swapScript.timeout = true;
            const auto timed = fixture.color.Wait(0);
            REQUIRE(timed.HasValue());
            CHECK_FALSE(timed.Value());
            fixture.swapScript.timeout = false;
            fixture.swapScript.fail = "wait";
            CHECK(fixture.color.Wait(0).HasError());
            fixture.swapScript.fail = {};
            REQUIRE(fixture.color.Wait(0).Value());
            fixture.swapScript.fail = "release";
            CHECK(fixture.color.PollRelease().HasError());
            fixture.swapScript.fail = {};
            REQUIRE(fixture.color.PollRelease().Value());
        }
        metrics.Finish();
        for (const auto outcome : {AcquireCompleted, AcquireFailed, WaitTimeout, WaitReady, WaitFailed, ReleaseCompleted, ReleaseFailed})
            CHECK(metrics.sink->Total(outcome) == 1);
        for (const auto &descriptor : metrics.sink->descriptors) {
            REQUIRE(descriptor.name == "horo.xr.native_swapchain");
            REQUIRE(descriptor.dimensions.size() == 1);
            CHECK(descriptor.dimensions.front().key == "outcome");
            CHECK(descriptor.maxSeries == static_cast<std::size_t>(NativeSwapchainMetricOutcome::Count));
        }
    }

    TEST_CASE("Native XR swapchain loss revokes images without reporting successful release", "[xr][native][telemetry][lifecycle]") {
        using enum NativeSwapchainMetricOutcome;
        FrameMetricRecorder metrics;
        metrics.Start();
        std::string_view call;
        SECTION("acquire") {
            call = "acquire";
        }
        SECTION("wait") {
            call = "wait";
        }
        SECTION("release") {
            call = "release";
        }
        {
            CompositorFixture fixture(false, false, false, NativeReprojectionRoute::SpaceWarpFb, false, 1,
                                      XRReprojectionCadenceMode::FixedInterval, metrics.handles.swapchain);
            fixture.swapScript.failure = XR_SESSION_LOSS_PENDING;
            if (call == "acquire") {
                fixture.swapScript.fail = call;
                CHECK(fixture.color.Acquire().HasError());
            } else {
                REQUIRE(fixture.color.Acquire().HasValue());
                if (call == "wait") {
                    fixture.swapScript.fail = call;
                    CHECK(fixture.color.Wait(0).HasError());
                } else {
                    REQUIRE(fixture.color.Wait(0).Value());
                    const auto imported = fixture.color.Import();
                    REQUIRE(imported.HasValue());
                    fixture.swapScript.fail = call;
                    CHECK_FALSE(fixture.color.PollRelease().Value());
                    CHECK(fixture.swapScript.releases == 0);
                    fixture.images.complete = true;
                    CHECK(fixture.color.PollRelease().HasError());
                    CHECK(fixture.color.BorrowReleased(imported.Value().image).HasError());
                }
            }
            CHECK(fixture.color.Import().HasError());
            CHECK(fixture.color.Acquire().HasError());
            fixture.swapScript.fail = {};
            REQUIRE(fixture.color.Close().Value());
            CHECK(fixture.swapScript.releases == (call == "release" ? 1 : 0));
            CHECK(fixture.swapScript.destroys == 1);
        }
        metrics.Finish();
        CHECK(metrics.sink->Total(AcquireCompleted) == (call == "acquire" ? 0 : 1));
        CHECK(metrics.sink->Total(WaitReady) == (call == "release" ? 1 : 0));
        CHECK(metrics.sink->Total(ReleaseCompleted) == 0);
        CHECK(metrics.sink->Total(AcquireLossPending) == (call == "acquire" ? 1 : 0));
        CHECK(metrics.sink->Total(WaitLossPending) == (call == "wait" ? 1 : 0));
        CHECK(metrics.sink->Total(ReleaseLossPending) == (call == "release" ? 1 : 0));
    }

    TEST_CASE("Undocumented swapchain outcomes cannot publish image ownership", "[xr][native][telemetry][lifecycle]") {
        using enum NativeSwapchainMetricOutcome;
        FrameMetricRecorder metrics;
        metrics.Start();
        std::string_view call;
        SECTION("an unexpected acquire result cannot issue an image") {
            call = "acquire";
        }
        SECTION("an unexpected wait result cannot make the image ready") {
            call = "wait";
        }
        SECTION("an unexpected release result cannot issue release evidence") {
            call = "release";
        }
        {
            CompositorFixture fixture(false, false, false, NativeReprojectionRoute::SpaceWarpFb, false, 1,
                                      XRReprojectionCadenceMode::FixedInterval, metrics.handles.swapchain);
            fixture.swapScript.failure = XR_FRAME_DISCARDED;
            if (call == "acquire") {
                fixture.swapScript.fail = call;
                CHECK(fixture.color.Acquire().HasError());
            } else {
                REQUIRE(fixture.color.Acquire().HasValue());
                if (call == "wait") {
                    fixture.swapScript.fail = call;
                    CHECK(fixture.color.Wait(0).HasError());
                } else {
                    REQUIRE(fixture.color.Wait(0).Value());
                    const auto imported = fixture.color.Import();
                    REQUIRE(imported.HasValue());
                    fixture.swapScript.fail = call;
                    CHECK_FALSE(fixture.color.PollRelease().Value());
                    fixture.images.complete = true;
                    CHECK(fixture.color.PollRelease().HasError());
                    CHECK(fixture.color.BorrowReleased(imported.Value().image).HasError());
                }
            }
            CHECK(fixture.color.Import().HasError());
            CHECK(fixture.color.Acquire().HasError());
            CHECK(fixture.color.PollRelease().HasError());
            fixture.swapScript.fail = {};
            REQUIRE(fixture.color.Close().Value());
            CHECK(fixture.swapScript.releases == (call == "release" ? 1 : 0));
            CHECK(fixture.swapScript.destroys == 1);
        }
        metrics.Finish();
        CHECK(metrics.sink->Total(AcquireFailed) == (call == "acquire" ? 1 : 0));
        CHECK(metrics.sink->Total(AcquireCompleted) == (call == "acquire" ? 0 : 1));
        CHECK(metrics.sink->Total(WaitFailed) == (call == "wait" ? 1 : 0));
        CHECK(metrics.sink->Total(WaitReady) == (call == "release" ? 1 : 0));
        CHECK(metrics.sink->Total(ReleaseFailed) == (call == "release" ? 1 : 0));
        CHECK(metrics.sink->Total(ReleaseCompleted) == 0);
    }

    TEST_CASE("XR color coverage is sampled only after native projection acceptance", "[xr][native][telemetry][resolution]") {
        XrResult endResult = XR_SUCCESS;
        bool saturated{};
        bool aborted{};
        SECTION("logical abort during native end withdraws acceptance") {
            aborted = true;
        }
        SECTION("runtime accepts the scaled projection") {
            // The fixture defaults to a successful native submission and an available metrics queue.
        }
        SECTION("runtime rejects the same projection") {
            endResult = XR_ERROR_RUNTIME_FAILURE;
        }
        SECTION("a result from a different native call cannot accept a projection") {
            endResult = XR_TIMEOUT_EXPIRED;
        }
        SECTION("runtime accepts while telemetry drops records") {
            saturated = true;
        }
        const bool rejected = endResult != XR_SUCCESS;
        FrameMetricRecorder metrics;
        metrics.Start(saturated ? 2U : 128U);
        {
            CompositorFixture fixture;
            REQUIRE(fixture.compositor.Bind({&FrameScript::GetProc}, {}, NativeCompositorColorSpace::RuntimeDefault, metrics.handles)
                        .HasValue());
            const auto frame = fixture.Begin();
            const auto image = fixture.Acquire(frame);
            const auto plan = fixture.Plan(frame, image, nullptr, false, 85);
            fixture.images.complete = true;
            const std::array submitted{image};
            REQUIRE(fixture.frames.Submit(frame, submitted) == XRFrameStatus::Ok);
            REQUIRE(fixture.color.PollRelease().Value());
            REQUIRE(fixture.frames.Release(frame, image) == XRFrameStatus::Ok);
            fixture.script.endResult = endResult;
            const std::array targets{NativeProjectionTarget{&fixture.color, image}};
            const auto dropped = Telemetry::Runtime::GetStatistics().droppedRecords;
            if (aborted)
                fixture.script.onEnd = [&] {
                    CHECK(fixture.frames.Abort(frame) == XRFrameStatus::Ok);
                };
            CHECK(fixture.compositor.EndProjection(frame, plan, targets).HasError() == (rejected || aborted));
            if (aborted) {
                CHECK(fixture.frames.Snapshot().phase == XRFramePhase::Idle);
                CHECK(fixture.script.ends == 1);
            }
            if (saturated)
                CHECK(Telemetry::Runtime::GetStatistics().droppedRecords > dropped);
            if (rejected) {
                CHECK(fixture.compositor.RetainedFault());
                CHECK(fixture.frames.Snapshot().phase != XRFramePhase::Idle);
                fixture.Recover();
            }
        }
        metrics.Finish();
        std::size_t count{};
        for (std::size_t index = 0; index < metrics.sink->descriptors.size(); ++index) {
            const auto &descriptor = metrics.sink->descriptors[index];
            if (descriptor.name != "horo.xr.projection_color_coverage")
                continue;
            ++count;
            CHECK(descriptor.unit == Telemetry::MetricUnit::Ratio);
            CHECK(descriptor.dimensions.empty());
            CHECK(descriptor.maxSeries == 1);
            CHECK(metrics.sink->records[index].value == Catch::Approx(0.85 * 0.85));
        }
        CHECK(count == (rejected || saturated || aborted ? 0U : 1U));
        if (aborted) {
            CHECK(metrics.sink->Total(NativeFrameMetricOutcome::ProjectionAccepted) == 0);
            CHECK(metrics.sink->Total(NativeFrameMetricOutcome::EndRevoked) == 1);
        }
    }

    TEST_CASE("XR fixed foveation metrics describe the published plan only", "[xr][native][telemetry]") {
        using enum XRFeatureDecisionState;
        FrameMetricRecorder metrics;
        metrics.Start();
        metrics.handles.RecordFixedFoveationPlan(NotRequested);
        metrics.handles.RecordFixedFoveationPlan(OptionalEnabled);
        metrics.handles.RecordFixedFoveationPlan(OptionalDisabled);
        metrics.handles.RecordFixedFoveationPlan(static_cast<XRFeatureDecisionState>(255));
        metrics.Finish();

        CHECK(metrics.sink->Total(NotRequested) == 1);
        CHECK(metrics.sink->Total(OptionalEnabled) == 1);
        CHECK(metrics.sink->Total(OptionalDisabled) == 1);
        CHECK(metrics.sink->Total(Required) == 0);
        CHECK(metrics.sink->Total(BaselineProjection) == 0);
        REQUIRE(metrics.sink->records.size() == 3);
        for (const auto &descriptor : metrics.sink->descriptors) {
            REQUIRE(descriptor.name == "horo.xr.fixed_foveation_plan");
            REQUIRE(descriptor.dimensions.size() == 1);
            CHECK(descriptor.maxSeries == 5);
        }
    }

    TEST_CASE("XR Stage metrics expose classifications and omit malformed samples", "[xr][native][telemetry]") {
        using enum XRStageBoundaryProximity;
        FrameMetricRecorder metrics;
        metrics.Start();
        metrics.handles.RecordStageBoundary(Inside);
        metrics.handles.RecordStageBoundary(Near);
        metrics.handles.RecordStageBoundary(Outside);
        metrics.handles.RecordStageBoundary(static_cast<XRStageBoundaryProximity>(255));
        metrics.Finish();
        CHECK(metrics.sink->Total(Inside) == 1);
        CHECK(metrics.sink->Total(Near) == 1);
        CHECK(metrics.sink->Total(Outside) == 1);
        REQUIRE(metrics.sink->records.size() == 3);
        for (const auto &descriptor : metrics.sink->descriptors) {
            REQUIRE(descriptor.name == "horo.xr.stage_boundary");
            REQUIRE(descriptor.dimensions.size() == 1);
            CHECK(descriptor.maxSeries == 3);
        }
    }

    TEST_CASE("XR comfort telemetry exposes only accepted projection outcomes", "[xr][native][telemetry][comfort]") {
        FrameMetricRecorder metrics;
        metrics.Start();
        metrics.handles.RecordAcceptedProjectionComfort(true);
        metrics.handles.RecordAcceptedProjectionComfort(false);
        metrics.handles.RecordAcceptedProjectionComfort(true);
        metrics.Finish();
        CHECK(metrics.sink->Total("horo.xr.projection_comfort", 0) == 1);
        CHECK(metrics.sink->Total("horo.xr.projection_comfort", 1) == 2);
        REQUIRE(metrics.sink->records.size() == 3);
        for (const auto &descriptor : metrics.sink->descriptors) {
            CHECK(descriptor.name == "horo.xr.projection_comfort");
            REQUIRE(descriptor.dimensions.size() == 1);
            CHECK(descriptor.dimensions[0].key == "outcome");
            CHECK((descriptor.dimensions[0].allowedValues == std::vector<std::string>{"without_vignette", "with_vignette"}));
            CHECK(descriptor.maxSeries == 2);
        }
    }

    TEST_CASE("XR timing metrics correlate cutoffs with the exact native prediction", "[xr][native][telemetry]") {
        CHECK_FALSE(NativeFrameMetricHandles{}.MeasuresRenderCompletion());
        FrameMetricRecorder metrics;
        metrics.Start();
        REQUIRE(metrics.handles.MeasuresRenderCompletion());
        {
            CompositorFixture fixture;
            fixture.Bind();
            const auto frame = fixture.Begin();
            const auto prediction = fixture.frames.Snapshot().predictedDisplayTime;
            const auto early =
                fixture.compositor.ObservePacing(frame, IdentityValue<XRRenderPredictionTime>(prediction.Nanoseconds() - 2'000'000));
            const auto lateCpu =
                fixture.compositor.ObservePacing(frame, IdentityValue<XRRenderPredictionTime>(prediction.Nanoseconds() - 1));
            const auto lateRender = fixture.compositor.ObservePacing(frame, prediction);
            REQUIRE(early.HasValue());
            REQUIRE(lateCpu.HasValue());
            REQUIRE(lateRender.HasValue());
            for (const auto deadline : {early.Value().deadline, lateCpu.Value().deadline, lateRender.Value().deadline}) {
                metrics.handles.RecordCpuDeadline(deadline);
                metrics.handles.RecordRenderCompletion(deadline);
            }
            fixture.Empty(frame);
            CHECK(fixture.compositor.ObservePacing(frame, prediction).HasError());
        }
        metrics.handles.RecordCpuDeadline(std::nullopt);
        metrics.handles.RecordRenderCompletion(std::nullopt);
        metrics.Finish();
        for (unsigned index = 0; index < 4; ++index)
            CHECK(metrics.sink->Total("horo.xr.cpu_deadline", index) == 1);
        CHECK(metrics.sink->Total("horo.xr.render_completion", 0) == 2);
        CHECK(metrics.sink->Total("horo.xr.render_completion", 1) == 1);
        CHECK(metrics.sink->Total("horo.xr.render_completion", 2) == 1);
        REQUIRE(metrics.sink->records.size() == 8);
        for (const auto &descriptor : metrics.sink->descriptors) {
            REQUIRE(descriptor.dimensions.size() == 1);
            CHECK(descriptor.maxSeries == (descriptor.name == "horo.xr.cpu_deadline" ? 4U : 3U));
        }
    }
#endif
}  // namespace Horo::Tests::OpenXR
