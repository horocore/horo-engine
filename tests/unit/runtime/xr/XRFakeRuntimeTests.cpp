#include "Horo/XR/XRFakeRuntime.h"
#include "Horo/XR/XRSessionErrors.h"
#include "support/AllocationProbe.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <string>
#include <thread>

namespace Horo::XR {
    namespace {
        template <typename T> T Generation(const std::uint64_t value) {
            auto created = T::Create(value);
            REQUIRE(created.HasValue());
            return created.Value();
        }

        XRCapabilitySnapshot Capabilities(const std::uint64_t runtime = 1) {
            XRCapabilityDescriptor descriptor;
            descriptor.system = {.runtime = Generation<XRRuntimeGeneration>(runtime), .slot = {.index = 2, .generation = 1}};
            descriptor.revision = Generation<XRCapabilityRevision>(runtime);
            descriptor.limits = {.maximumViews = 4, .maximumSpaces = 8, .maximumActions = 8, .maximumDevices = 4};
            descriptor.states.fill(XRCapabilityState::Available);
            const auto snapshot = XRCapabilitySnapshot::Create(descriptor);
            REQUIRE(snapshot.HasValue());
            return snapshot.Value();
        }

        XRFeaturePlan Plan(const XRCapabilitySnapshot &capabilities, const std::span<const XRFeatureRequest> features = {}) {
            const auto result =
                NegotiateXRFeatures(capabilities, capabilities.System(), capabilities.Revision(),
                                    {.profile = XRFeatureProfile::Projection1_0,
                                     .requestedLimits = {.maximumViews = 2, .maximumSpaces = 2, .maximumActions = 4, .maximumDevices = 1},
                                     .features = features});
            REQUIRE(result.status == XRFeatureNegotiationStatus::Ok);
            return *result.plan;
        }

        XRSessionId Activate(XRFakeRuntime &runtime, const std::uint64_t generation = 1) {
            const auto capabilities = Capabilities(generation);
            auto result = runtime.Activate(capabilities, Plan(capabilities), {.maximumViews = 2, .maximumImages = 1, .maximumLayers = 1});
            REQUIRE(result.HasValue());
            return result.Value();
        }

        XRFakeStep Event(const XRSessionEvent event) {
            return {.event = event, .executeFrame = false, .shouldRender = false};
        }

        XRFakeStep Frame(const XRSessionId &session, const std::int64_t time = 100, const bool lost = false,
                         const std::uint32_t viewCount = 2) {
            XRFakeStep step;
            step.prediction = XRRenderPredictionTime::Create(time).Value();
            step.viewCount = viewCount;
            const auto origin = Generation<XRWorldOriginRevision>(1);
            for (std::uint32_t i = 0; i < viewCount; ++i) {
                XRPoseDescriptor descriptor{.session = session,
                                            .source = {.id = {session, {.index = i + 1, .generation = 1}},
                                                       .kind = XRSpaceKind::View,
                                                       .worldOriginRevision = origin},
                                            .target = {.id = {session, {.index = viewCount + 1, .generation = 1}},
                                                       .kind = XRSpaceKind::Local,
                                                       .worldOriginRevision = origin},
                                            .purpose = XRPosePurpose::PresentationPrediction,
                                            .time = {.runtimeSample = XRRuntimeTime::Create(time).Value(),
                                                     .renderPrediction = step.prediction}};
                if (!lost) {
                    descriptor.components.positionMeters = {.value = Math::Vec3{}, .validity = XRPoseComponentValidity::Tracked};
                    descriptor.components.orientation = {.value = Math::Quaternion{}, .validity = XRPoseComponentValidity::Tracked};
                    descriptor.components.confidence = XRTrackingConfidence::High;
                    descriptor.components.loss = XRTrackingLossState::None;
                }
                const auto pose = XRPoseSample::Create(descriptor, session, origin);
                REQUIRE(pose.HasValue());
                step.views[i] = pose.Value();
            }
            step.actionSampleTime = XRRuntimeTime::Create(time - 1).Value();
            step.actionCount = 1;
            step.actions[0] = {.action = {session, {.index = 1, .generation = 1}}, .value = {1, 0}, .active = true};
            return step;
        }

        TEST_CASE("Fake XR owns scripts and publishes deterministic focused frames without allocation", "[unit][xr][fake]") {
            XRFakeRuntime runtime;
            const auto session = Activate(runtime);
            std::array script{Event(XRSessionEvent::Started), Event(XRSessionEvent::BecameVisible), Event(XRSessionEvent::BecameFocused),
                              Frame(session)};
            REQUIRE(runtime.LoadScript(session, script) == XRFrameStatus::Ok);
            script[3].actionCount = 0;
            for (int i = 0; i < 3; ++i)
                REQUIRE(runtime.Step(session).status == XRFrameStatus::Ok);
            const auto before = Horo::Tests::AllocationProbe::Count();
            const auto outcome = runtime.Step(session);
            const auto after = Horo::Tests::AllocationProbe::Count();
            REQUIRE(before == after);
            REQUIRE(outcome.status == XRFrameStatus::Ok);
            REQUIRE(outcome.consumed);
            REQUIRE(outcome.nextStep == 4);
            REQUIRE(outcome.frame.predictedDisplayTime.Nanoseconds() == 100);
            REQUIRE(outcome.frame.acquiredImages == 1);
            REQUIRE(outcome.frame.releasedImages == 1);
            REQUIRE(outcome.viewCount == 2);
            REQUIRE(outcome.actions[0].active);
            REQUIRE(runtime.Step(session).status == XRFrameStatus::Unavailable);
        }

        TEST_CASE("Fake XR rejects SpaceWarp plans before retiring its current script", "[unit][xr][fake][lifecycle]") {
            XRFakeRuntime runtime;
            const auto session = Activate(runtime);
            const std::array script{Event(XRSessionEvent::Started), Frame(session)};
            REQUIRE(runtime.LoadScript(session, script) == XRFrameStatus::Ok);

            const auto replacement = Capabilities(2);
            constexpr std::array requests{
                XRFeatureRequest{XRCapability::SpaceWarp, XRFeatureRequirementKind::Optional, XRFeatureFallback::BaselineProjection}};
            const auto unsupported = Plan(replacement, requests);
            REQUIRE(unsupported.Decision(XRCapability::SpaceWarp).state == XRFeatureDecisionState::OptionalEnabled);
            const auto rejected = runtime.Activate(replacement, unsupported, {2, 1, 1});
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == XRErrors::OperationUnsupported.code.Value());
            CHECK(runtime.Snapshot().session == session);
            REQUIRE(runtime.Step(session).status == XRFrameStatus::Ok);
            const auto frame = runtime.Step(session);
            REQUIRE(frame.status == XRFrameStatus::Ok);
            CHECK(frame.nextStep == script.size());
            CHECK(frame.frame.releasedImages == 1);
        }

        TEST_CASE("Fake XR cannot promise cancellable haptics or replace a running script with a tracked interaction plan",
                  "[unit][xr][fake][lifecycle][haptics]") {
            const auto capabilities = Capabilities();
            const auto tracked = NegotiateXRFeatures(capabilities, capabilities.System(), capabilities.Revision(),
                                                      {.profile = XRFeatureProfile::TrackedInteraction1_0,
                                                       .requestedLimits = {2, 2, 4, 2}});
            REQUIRE(tracked.plan.has_value());
            REQUIRE(tracked.plan->Decision(XRCapability::Haptics).state == XRFeatureDecisionState::Required);
            REQUIRE(tracked.plan->Decision(XRCapability::CancellableHaptics).state == XRFeatureDecisionState::Required);
            XRFakeRuntime runtime;
            const auto reject = [&] {
                const auto result = runtime.Activate(capabilities, *tracked.plan, {2, 1, 1});
                REQUIRE(result.HasError());
                CHECK(result.ErrorValue().code.Value() == XRErrors::OperationUnsupported.code.Value());
            };
            SECTION("An unsupported profile cannot start a session") {
                reject();
                CHECK_FALSE(runtime.Snapshot().session.IsValid());
            }
            SECTION("A running projection keeps its script and cursor") {
                const auto session = Activate(runtime);
                const std::array script{Event(XRSessionEvent::Started), Frame(session)};
                REQUIRE(runtime.LoadScript(session, script) == XRFrameStatus::Ok);
                REQUIRE(runtime.Step(session).status == XRFrameStatus::Ok);
                reject();
                CHECK(runtime.Snapshot().session == session);
                const auto frame = runtime.Step(session);
                REQUIRE(frame.status == XRFrameStatus::Ok);
                CHECK(frame.nextStep == script.size());
                CHECK(frame.frame.releasedImages == 1);
            }
        }

        TEST_CASE("Fake XR loses projection without discarding focused controller samples", "[unit][xr][fake]") {
            XRFakeRuntime runtime;
            const auto session = Activate(runtime);
            auto incompleteProjection = Frame(session, 100, true);
            incompleteProjection.failure = XRFakeFailure::Acquire;
            const std::array script{Event(XRSessionEvent::Started),       Event(XRSessionEvent::BecameVisible),
                                    Event(XRSessionEvent::BecameFocused), incompleteProjection,
                                    Event(XRSessionEvent::FocusLost),     Frame(session, 200)};
            REQUIRE(runtime.LoadScript(session, script) == XRFrameStatus::Ok);
            for (int i = 0; i < 3; ++i)
                REQUIRE(runtime.Step(session).status == XRFrameStatus::Ok);
            auto outcome = runtime.Step(session);
            REQUIRE(outcome.status == XRFrameStatus::Ok);
            REQUIRE(outcome.actions[0].active);
            REQUIRE(outcome.actions[0].value[0] == 1);
            REQUIRE(outcome.views[0]->Components().loss == XRTrackingLossState::FullyLost);
            CHECK(outcome.frame.shouldRender);
            CHECK(outcome.frame.acquiredImages == 0);
            CHECK(outcome.frame.releasedImages == 0);
            CHECK(outcome.failure == XRFakeFailure::None);
            REQUIRE(runtime.Step(session).status == XRFrameStatus::Ok);
            outcome = runtime.Step(session);
            REQUIRE(outcome.status == XRFrameStatus::Ok);
            REQUIRE_FALSE(outcome.actions[0].active);
            CHECK(outcome.actions[0].value[0] == 0);
        }

        TEST_CASE("Fake XR rejects off-thread operations without retiring the owner's script", "[unit][xr][fake][lifecycle]") {
            XRFakeRuntime runtime;
            const auto capabilities = Capabilities();
            const auto plan = Plan(capabilities);
            const auto session = Activate(runtime);
            const std::array script{Event(XRSessionEvent::Started), Frame(session)};
            REQUIRE(runtime.LoadScript(session, script) == XRFrameStatus::Ok);
            REQUIRE(runtime.Step(session).status == XRFrameStatus::Ok);

            std::string activationError;
            XRFrameStatus load{};
            XRFakeOutcome scripted;
            XRFakeOutcome supplied;
            XRSessionSnapshot snapshot;
            std::thread foreign{[&] {
                const auto activated = runtime.Activate(capabilities, plan, {2, 1, 1}, XRSessionPreparation::InputAndUi);
                if (activated.HasError())
                    activationError = activated.ErrorValue().code.Value();
                load = runtime.LoadScript(session, {});
                scripted = runtime.Step(session);
                supplied = runtime.Step(session, script.back());
                snapshot = runtime.Snapshot();
                runtime.Shutdown();
            }};
            foreign.join();

            CHECK(activationError == XRSessionErrors::WrongThread.code.Value());
            CHECK(load == XRFrameStatus::WrongThread);
            CHECK(scripted.status == XRFrameStatus::WrongThread);
            CHECK(supplied.status == XRFrameStatus::WrongThread);
            CHECK(scripted.nextStep == 0);
            CHECK(supplied.nextStep == 0);
            CHECK_FALSE(snapshot.session.IsValid());
            CHECK(runtime.Snapshot().session == session);
            const auto frame = runtime.Step(session);
            REQUIRE(frame.status == XRFrameStatus::Ok);
            CHECK(frame.consumed);
            CHECK(frame.nextStep == 2);
        }

        TEST_CASE("Fake XR rejects partial quad configurations and steps before publishing or consuming", "[unit][xr][fake][frame]") {
            XRFakeRuntime runtime;
            const auto prior = Activate(runtime);
            const auto capabilities = Capabilities(2);
            const auto quad = NegotiateXRFeatures(capabilities, capabilities.System(), capabilities.Revision(),
                                                  {.profile = XRFeatureProfile::FoveatedInsetProjection, .requestedLimits = {4, 2, 4, 1}});
            REQUIRE(quad.status == XRFeatureNegotiationStatus::Ok);
            REQUIRE(quad.plan);
            const auto partial = runtime.Activate(capabilities, *quad.plan, {2, 1, 1});
            REQUIRE(partial.HasError());
            CHECK(partial.ErrorValue().code.Value() == XRErrors::OperationInvalid.code.Value());
            CHECK(runtime.Snapshot().session == prior);

            const auto activated = runtime.Activate(capabilities, *quad.plan, {4, 1, 1});
            REQUIRE(activated.HasValue());
            const auto session = activated.Value();
            REQUIRE(runtime.Step(session, Event(XRSessionEvent::Started)).status == XRFrameStatus::Ok);
            const auto partialFrame = Frame(session);
            CHECK(runtime.LoadScript(session, std::span{&partialFrame, 1}) == XRFrameStatus::InvalidInput);
            const auto rejected = runtime.Step(session, partialFrame);
            CHECK(rejected.status == XRFrameStatus::InvalidInput);
            CHECK_FALSE(rejected.consumed);
            CHECK(rejected.nextStep == 1);
            const auto accepted = runtime.Step(session, Frame(session, 100, false, 4));
            CHECK(accepted.status == XRFrameStatus::Ok);
            CHECK(accepted.consumed);
            CHECK(accepted.viewCount == 4);
        }

        TEST_CASE("Fake XR failure sequences close all frame debt and admit subsequent work", "[unit][xr][fake]") {
            for (const auto failure : {XRFakeFailure::Wait, XRFakeFailure::Begin, XRFakeFailure::Locate, XRFakeFailure::Acquire,
                                       XRFakeFailure::Submit, XRFakeFailure::Release, XRFakeFailure::End}) {
                XRFakeRuntime runtime;
                const auto session = Activate(runtime);
                auto failed = Frame(session);
                failed.failure = failure;
                const std::array script{Event(XRSessionEvent::Started), failed, Frame(session, 200)};
                REQUIRE(runtime.LoadScript(session, script) == XRFrameStatus::Ok);
                REQUIRE(runtime.Step(session).status == XRFrameStatus::Ok);
                const auto outcome = runtime.Step(session);
                REQUIRE(outcome.status == XRFrameStatus::Unavailable);
                REQUIRE(outcome.consumed);
                REQUIRE(outcome.failure == failure);
                REQUIRE(outcome.actionCount == 0);
                if (failure == XRFakeFailure::Submit)
                    REQUIRE(outcome.frame.phase == XRFramePhase::ImagesAcquired);
                if (failure == XRFakeFailure::Release)
                    REQUIRE(outcome.frame.phase == XRFramePhase::RendererSubmitted);
                if (failure == XRFakeFailure::End)
                    REQUIRE(outcome.frame.phase == XRFramePhase::ImagesReleased);
                REQUIRE(runtime.Step(session).status == XRFrameStatus::Ok);
            }
        }

        TEST_CASE("Fake XR recovers from an end failure after view loss already aborted rendering", "[unit][xr][fake][lifecycle]") {
            XRFakeRuntime runtime;
            const auto session = Activate(runtime);
            REQUIRE(runtime.Step(session, Event(XRSessionEvent::Started)).status == XRFrameStatus::Ok);
            auto lost = Frame(session, 100, true);
            lost.failure = XRFakeFailure::End;
            const auto failed = runtime.Step(session, lost);
            REQUIRE(failed.consumed);
            CHECK(failed.status == XRFrameStatus::Unavailable);
            CHECK(failed.failure == XRFakeFailure::End);
            CHECK(failed.frame.acquiredImages == 0);
            CHECK(failed.actionCount == 0);

            const auto recovered = runtime.Step(session, Frame(session, 200));
            REQUIRE(recovered.status == XRFrameStatus::Ok);
            CHECK(recovered.frame.frame.sequence > failed.frame.frame.sequence);
            CHECK(recovered.frame.releasedImages == 1);
        }

        TEST_CASE("Fake XR invalid script replacement and activation leave the prior publication intact", "[unit][xr][fake]") {
            XRFakeRuntime runtime;
            const auto session = Activate(runtime);
            const std::array script{Event(XRSessionEvent::Started), Frame(session)};
            REQUIRE(runtime.LoadScript(session, script) == XRFrameStatus::Ok);
            auto invalid = Frame(session);
            invalid.actionCount = 65;
            REQUIRE(runtime.LoadScript(session, std::span{&invalid, 1}) == XRFrameStatus::CapacityExceeded);
            invalid = Frame(session);
            invalid.actions[0].value[0] = std::numeric_limits<float>::quiet_NaN();
            REQUIRE(runtime.LoadScript(session, std::span{&invalid, 1}) == XRFrameStatus::InvalidInput);
            invalid = Frame(session);
            invalid.actions[0].kind = XRFakeActionKind::Count;
            REQUIRE(runtime.LoadScript(session, std::span{&invalid, 1}) == XRFrameStatus::InvalidInput);
            const auto replacement = Capabilities(2);
            for (std::uint8_t i = 0; i < static_cast<std::uint8_t>(XRSessionPreparation::Count); ++i) {
                REQUIRE(runtime
                            .Activate(replacement, Plan(replacement), {.maximumViews = 2, .maximumImages = 1, .maximumLayers = 1},
                                      static_cast<XRSessionPreparation>(i))
                            .HasError());
                REQUIRE(runtime.Snapshot().session == session);
            }
            REQUIRE(runtime.Step(session).status == XRFrameStatus::Ok);
            REQUIRE(runtime.Step(session).status == XRFrameStatus::Ok);
        }

        TEST_CASE("Fake XR script allocation failure preserves the active script cursor", "[unit][xr][fake]") {
            XRFakeRuntime runtime;
            const auto session = Activate(runtime);
            const std::array active{Event(XRSessionEvent::Started), Frame(session)};
            REQUIRE(runtime.LoadScript(session, active) == XRFrameStatus::Ok);
            REQUIRE(runtime.Step(session).nextStep == 1);
            const std::array replacement{Frame(session, 200)};
            XRFrameStatus status{};
            {
                Horo::Tests::AllocationProbe::ScopedFailure fail;
                status = runtime.LoadScript(session, replacement);
            }
            CHECK(status == XRFrameStatus::CapacityExceeded);
            const auto preserved = runtime.Step(session);
            REQUIRE(preserved.status == XRFrameStatus::Ok);
            CHECK(preserved.nextStep == 2);
            CHECK(preserved.frame.predictedDisplayTime == active[1].prediction);
            CHECK(runtime.LoadScript(session, replacement) == XRFrameStatus::Ok);
        }

        TEST_CASE("Fake XR script boundaries reject unsupported stale and malformed evidence", "[unit][xr][fake]") {
            XRFakeRuntime runtime;
            const auto session = Activate(runtime);
            auto step = Frame(session);
            step.shouldRender = false;
            step.failure = XRFakeFailure::Acquire;
            REQUIRE(runtime.LoadScript(session, std::span{&step, 1}) == XRFrameStatus::Unsupported);
            step = Frame(session);
            step.event = static_cast<XRSessionEvent>(255);
            REQUIRE(runtime.LoadScript(session, std::span{&step, 1}) == XRFrameStatus::InvalidInput);
            step = Frame(session);
            step.actionCount = 2;
            step.actions[1] = step.actions[0];
            REQUIRE(runtime.LoadScript(session, std::span{&step, 1}) == XRFrameStatus::Duplicate);
            step = Frame(session);
            step.prediction = {};
            REQUIRE(runtime.LoadScript(session, std::span{&step, 1}) == XRFrameStatus::InvalidInput);
            const std::array unordered{Frame(session, 200), Frame(session, 100)};
            REQUIRE(runtime.LoadScript(session, unordered) == XRFrameStatus::InvalidInput);
            std::vector<XRFakeStep> oversized(XRFakeLimits::MaximumSteps + 1);
            REQUIRE(runtime.LoadScript(session, oversized) == XRFrameStatus::CapacityExceeded);
            oversized.resize(XRFakeLimits::MaximumSteps);
            std::fill(oversized.begin(), oversized.end(), Event(XRSessionEvent::Started));
            REQUIRE(runtime.LoadScript(session, oversized) == XRFrameStatus::Ok);
            REQUIRE(runtime.Step({}).status == XRFrameStatus::InvalidInput);
            const std::array illegal{Event(XRSessionEvent::BecameFocused)};
            REQUIRE(runtime.LoadScript(session, illegal) == XRFrameStatus::Ok);
            const auto rejected = runtime.Step(session);
            REQUIRE(rejected.status == XRFrameStatus::OutOfOrder);
            REQUIRE_FALSE(rejected.consumed);
            REQUIRE(rejected.nextStep == 0);
            REQUIRE(runtime.Snapshot().state == XRSessionState::Ready);
            const std::array notRunning{Frame(session)};
            REQUIRE(runtime.LoadScript(session, notRunning) == XRFrameStatus::Ok);
            const auto unavailable = runtime.Step(session);
            REQUIRE(unavailable.status == XRFrameStatus::Unavailable);
            REQUIRE(unavailable.consumed);
        }

        TEST_CASE("Fake XR can resume the same retained session after Idle", "[unit][xr][fake][lifecycle]") {
            XRFakeRuntime runtime;
            const auto session = Activate(runtime);
            const std::array script{Event(XRSessionEvent::Started), Event(XRSessionEvent::Stopping), Event(XRSessionEvent::Idle),
                                    Event(XRSessionEvent::Ready),   Event(XRSessionEvent::Started),  Frame(session)};
            REQUIRE(runtime.LoadScript(session, script) == XRFrameStatus::Ok);
            REQUIRE(runtime.Step(session).session.state == XRSessionState::Running);
            REQUIRE(runtime.Step(session).session.state == XRSessionState::Stopping);
            const auto idle = runtime.Step(session);
            REQUIRE(idle.session.state == XRSessionState::Inactive);
            CHECK_FALSE(idle.session.session.IsValid());
            SECTION("the queued script resumes") {}
            SECTION("the script can be replaced while Idle") {
                REQUIRE(runtime.LoadScript(session, std::span{script}.subspan(3)) == XRFrameStatus::Ok);
            }
            auto foreign = session;
            ++foreign.slot.generation;
            CHECK(runtime.Step(foreign).status == XRFrameStatus::StaleSession);
            const auto ready = runtime.Step(session);
            REQUIRE(ready.status == XRFrameStatus::Ok);
            CHECK(ready.session.state == XRSessionState::Ready);
            CHECK(ready.session.session == session);
            REQUIRE(runtime.Step(session).session.state == XRSessionState::Running);
            const auto frame = runtime.Step(session);
            CHECK(frame.status == XRFrameStatus::Ok);
            CHECK(frame.frame.frame.session == session);
        }

        TEST_CASE("Fake XR runtime restart fences old scripts and shutdown permanently closes admission", "[unit][xr][fake]") {
            XRFakeRuntime runtime;
            const auto first = Activate(runtime);
            const std::array script{Event(XRSessionEvent::Started), Frame(first)};
            REQUIRE(runtime.LoadScript(first, script) == XRFrameStatus::Ok);
            REQUIRE(runtime.Step(first).status == XRFrameStatus::Ok);
            const auto old = runtime.Step(first);
            const std::array loss{Event(XRSessionEvent::InstanceLost)};
            REQUIRE(runtime.LoadScript(first, loss) == XRFrameStatus::Ok);
            REQUIRE(runtime.Step(first).session.state == XRSessionState::Lost);
            const auto second = Activate(runtime, 2);
            REQUIRE(runtime.Step(first).status == XRFrameStatus::StaleSession);
            REQUIRE(runtime.LoadScript(second, script) == XRFrameStatus::StaleSession);
            const std::array fresh{Event(XRSessionEvent::Started), Frame(second)};
            REQUIRE(runtime.LoadScript(second, fresh) == XRFrameStatus::Ok);
            REQUIRE(runtime.Step(second).status == XRFrameStatus::Ok);
            REQUIRE(runtime.Step(second).frame.frame.sequence > old.frame.frame.sequence);
            runtime.Shutdown();
            runtime.Shutdown();
            REQUIRE(runtime.Step(second).status == XRFrameStatus::Shutdown);
            REQUIRE(runtime.LoadScript(second, fresh) == XRFrameStatus::Shutdown);
            REQUIRE(runtime.Snapshot().state == XRSessionState::Destroyed);
            REQUIRE(runtime.Activate(Capabilities(3), Plan(Capabilities(3)), {}).HasError());
        }
    }  // namespace
}  // namespace Horo::XR
