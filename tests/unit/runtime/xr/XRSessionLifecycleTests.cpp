#include "Horo/XR/XRErrors.h"
#include "Horo/XR/XRSessionErrors.h"
#include "Horo/XR/XRSessionLifecycle.h"
#include "XRSessionHostControl.h"
#include "support/AllocationProbe.h"
#include "support/TypedIdentityTestSupport.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cstdint>
#include <functional>
#include <limits>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace Horo::XR {
    namespace {
        using Horo::Tests::RequireFailureIdentity;

        template <typename T> T Generation(const std::uint64_t value) {
            auto result = T::Create(value);
            REQUIRE(result.HasValue());
            return result.Value();
        }

        XRCapabilitySnapshot Capabilities(const std::uint64_t runtime = 1,
                                          const XRCapabilityState projection = XRCapabilityState::Available) {
            XRCapabilityDescriptor descriptor{
                .system = {.runtime = Generation<XRRuntimeGeneration>(runtime), .slot = {.index = 2, .generation = 1}},
                .revision = Generation<XRCapabilityRevision>(runtime),
                .limits = {.maximumViews = 4, .maximumSpaces = 8, .maximumActions = 8, .maximumDevices = 4},
            };
            descriptor.states.fill(XRCapabilityState::Unsupported);
            for (const XRCapability feature :
                 {XRCapability::PrimaryOpaqueStereo, XRCapability::OrientationTracking, XRCapability::PositionTracking,
                  XRCapability::ViewSpace, XRCapability::LocalSpace, XRCapability::BooleanActions, XRCapability::FloatActions,
                  XRCapability::Vector2Actions, XRCapability::PoseActions, XRCapability::PredictedFrames,
                  XRCapability::ExternalColorTargets, XRCapability::SessionLossLifecycle, XRCapability::CanonicalInputProjection})
                descriptor.states[static_cast<std::size_t>(feature)] = XRCapabilityState::Available;
            descriptor.states[static_cast<std::size_t>(XRCapability::Projection)] = projection;
            auto result = XRCapabilitySnapshot::Create(descriptor);
            REQUIRE(result.HasValue());
            return result.Value();
        }

        constexpr XRFeatureNegotiationRequest Projection{.profile = XRFeatureProfile::Projection1_0,
                                                         .requestedLimits = {.maximumViews = 2,
                                                                             .maximumSpaces = 2,
                                                                             .maximumActions = 4,
                                                                             .maximumDevices = 1}};

        class RecordingResources final : public RuntimeInternal::IXRSessionRetirementResources {
        public:
            struct Entry final {
                XRSessionPreparation stage;
                XRSessionId session;
                bool release;
            };

            Result<void> Prepare(const XRSessionPreparation stage, const XRSessionId &candidate, const XRFeaturePlan &plan) override {
                REQUIRE(plan.Profile() == XRFeatureProfile::Projection1_0);
                REQUIRE(plan.System() == candidate.system);
                calls.push_back({stage, candidate, false});
                if (onPrepare)
                    onPrepare(stage);
                if (stage == failAt)
                    return Result<void>::Failure(MakeError(XRErrors::RuntimeUnavailable));
                if (cancellation && stage == cancelAt)
                    cancellation->RequestCancellation();
                return Result<void>::Success();
            }

            void Release(const XRSessionPreparation stage, const XRSessionId &session) noexcept override {
                calls.push_back({stage, session, true});
                if (onRelease)
                    onRelease(stage);
            }

            Result<bool> RetirementComplete(const XRSessionId &session) const override {
                REQUIRE(session == retiring);
                ++observations;
                if (onRetirement) {
                    onRetirement();
                    CHECK(session == retiring);
                }
                if (cleanupFailed)
                    return Result<bool>::Failure(MakeError(XRErrors::RuntimeUnavailable));
                return Result<bool>::Success(drained);
            }

            XRSessionPreparation failAt{XRSessionPreparation::Count};
            XRSessionPreparation cancelAt{XRSessionPreparation::Count};
            CancellationSource *cancellation{};
            std::function<void(XRSessionPreparation)> onPrepare;
            std::function<void(XRSessionPreparation)> onRelease;
            std::function<void()> onRetirement;
            std::vector<Entry> calls;
            XRSessionId retiring;
            bool drained{};
            bool cleanupFailed{};
            mutable std::size_t observations{};
        };

        XRFeaturePlan PlanFor(const XRCapabilitySnapshot &capabilities) {
            const auto outcome = NegotiateXRFeatures(capabilities, capabilities.System(), capabilities.Revision(), Projection);
            REQUIRE(outcome.status == XRFeatureNegotiationStatus::Ok);
            REQUIRE(outcome.plan.has_value());
            return *outcome.plan;
        }

        Result<XRSessionId> TryActivate(XRSessionLifecycle &lifecycle, const XRCapabilitySnapshot &capabilities) {
            const XRFeaturePlan plan = PlanFor(capabilities);
            return lifecycle.Activate(capabilities, capabilities.System(), capabilities.Revision(), plan);
        }

        XRSessionId Activate(XRSessionLifecycle &lifecycle, const XRCapabilitySnapshot &capabilities) {
            auto result = TryActivate(lifecycle, capabilities);
            REQUIRE(result.HasValue());
            return result.Value();
        }

        /** @brief Completes actual fixture cleanup, verifies the next generation, then checks permanent shutdown. */
        void RequireRetiredAndNextGeneration(RecordingResources &resources, XRSessionLifecycle &lifecycle, XRFrameLifecycle &frames,
                                             XRSessionId session, const XRCapabilitySnapshot &capabilities, std::size_t prepared) {
            using RuntimeInternal::XRSessionHostControl;
            resources.drained = true;
            REQUIRE(XRSessionHostControl::Retire(lifecycle, frames, resources, session).HasValue());
            REQUIRE(resources.calls.size() == prepared + 7);
            REQUIRE(lifecycle.Snapshot().state == XRSessionState::Inactive);
            REQUIRE_FALSE(lifecycle.AcceptedPlan());
            RequireFailureIdentity(XRSessionHostControl::Retire(lifecycle, frames, resources, session), XRErrors::IdentityStale);
            const auto next = Activate(lifecycle, capabilities);
            REQUIRE(next.slot.generation > session.slot.generation);
            resources.retiring = next;
            REQUIRE(lifecycle.ApplyEvent(next, XRSessionEvent::Started).HasValue());
            REQUIRE(lifecycle.ApplyEvent(next, XRSessionEvent::Stopping).HasValue());
            REQUIRE(lifecycle.ApplyEvent(next, XRSessionEvent::Idle).HasValue());
            REQUIRE(XRSessionHostControl::Retire(lifecycle, frames, resources, next).HasValue());
            REQUIRE_FALSE(lifecycle.Snapshot().session.IsValid());
            lifecycle.Shutdown();
            REQUIRE(TryActivate(lifecycle, capabilities).HasError());
        }

        TEST_CASE("XR host retirement preserves debt and the sole generation issuer", "[unit][xr][lifecycle][host]") {
            using RuntimeInternal::XRSessionHostControl;
            RecordingResources resources;
            XRSessionLifecycle lifecycle{resources};
            XRFrameLifecycle frames{lifecycle};
            const auto capabilities = Capabilities();
            const auto session = Activate(lifecycle, capabilities);
            resources.retiring = session;
            const auto prepared = resources.calls.size();

            SECTION("foreign gate and resource owner cannot supply completion") {
                RecordingResources foreign;
                XRSessionLifecycle other{foreign};
                XRFrameLifecycle otherFrames{other};
                RequireFailureIdentity(XRSessionHostControl::Retire(lifecycle, otherFrames, resources, session),
                                       XRErrors::OperationIncompatible);
                RequireFailureIdentity(XRSessionHostControl::Retire(lifecycle, frames, foreign, session), XRErrors::OperationIncompatible);
                REQUIRE(resources.observations == 0);
            }
            SECTION("running and outstanding frame debt reject before observing physical completion") {
                REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::Started).HasValue());
                RequireFailureIdentity(XRSessionHostControl::Retire(lifecycle, frames, resources, session),
                                       XRSessionErrors::TransitionInvalid);
                REQUIRE(frames.BindConfiguration({session, {.index = 0, .generation = 1}}, capabilities,
                                                 {.maximumViews = 2, .maximumImages = 2, .maximumLayers = 1}) == XRFrameStatus::Ok);
                REQUIRE(frames.ReserveWait(session).status == XRFrameStatus::Ok);
                REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::Stopping).HasValue());
                RequireFailureIdentity(XRSessionHostControl::Retire(lifecycle, frames, resources, session),
                                       XRSessionErrors::TransitionInvalid);
                REQUIRE(resources.observations == 0);
                REQUIRE(frames.CancelWait() == XRFrameStatus::Ok);  // No native wait was entered in this fixture.
            }
            SECTION("pending and failed cleanup retain exact publication and retry ownership") {
                RequireFailureIdentity(XRSessionHostControl::Retire(lifecycle, frames, resources, session), XRErrors::OperationUnavailable);
                resources.cleanupFailed = true;
                RequireFailureIdentity(XRSessionHostControl::Retire(lifecycle, frames, resources, session), XRErrors::RuntimeUnavailable);
                REQUIRE(lifecycle.Snapshot().session == session);
                REQUIRE(lifecycle.AcceptedPlan());
                REQUIRE(resources.calls.size() == prepared);
                resources.cleanupFailed = false;
            }
            SECTION("reusing the host request cannot change the generation being observed") {
                auto request = session;
                resources.onRetirement = [&] {
                    ++request.slot.generation;
                };
                RequireFailureIdentity(XRSessionHostControl::Retire(lifecycle, frames, resources, request), XRErrors::OperationUnavailable);
                resources.onRetirement = {};
                CHECK(request != session);
                CHECK(lifecycle.Snapshot().session == session);
                RequireFailureIdentity(XRSessionHostControl::Retire(lifecycle, frames, resources, request), XRErrors::IdentityStale);
                CHECK(resources.observations == 1);
            }
            SECTION("a throwing cleanup observer cannot release the old owner before replacement") {
                resources.drained = true;
                resources.onRetirement = [] {
                    throw 1;
                };
                RequireFailureIdentity(XRSessionHostControl::Retire(lifecycle, frames, resources, session), XRErrors::OperationUnavailable);
                CHECK(resources.observations == 1);
                CHECK(resources.calls.size() == prepared);
                CHECK(lifecycle.Snapshot().session == session);
                REQUIRE(lifecycle.AcceptedPlan());
                CHECK(lifecycle.AcceptedPlan()->Revision() == capabilities.Revision());
                resources.onRetirement = {};
            }
            SECTION("lost owner requires cleanup and never revives through Ready") {
                REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::SessionLost).HasValue());
                RequireFailureIdentity(XRSessionHostControl::Retire(lifecycle, frames, resources, session), XRErrors::OperationUnavailable);
                REQUIRE(lifecycle.Snapshot().state == XRSessionState::Lost);
                RequireFailureIdentity(lifecycle.ApplyEvent(session, XRSessionEvent::Ready), XRSessionErrors::TransitionInvalid);
            }

            RequireRetiredAndNextGeneration(resources, lifecycle, frames, session, capabilities, prepared);
        }

        TEST_CASE("XR frame reservations and retirement share the session's outstanding transaction",
                  "[unit][xr][lifecycle][host][reservation]") {
            using RuntimeInternal::XRSessionHostControl;
            RecordingResources resources;
            XRSessionLifecycle lifecycle{resources};
            XRFrameLifecycle gate{lifecycle};
            const auto capabilities = Capabilities();
            const auto session = Activate(lifecycle, capabilities);
            REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::Started).HasValue());
            const XRViewConfigurationId configuration{session, {0, 1}};
            constexpr XRFrameLimits limits{2, 2, 1};
            REQUIRE(gate.BindConfiguration(configuration, capabilities, limits) == XRFrameStatus::Ok);
            const auto reservation = gate.ReserveWait(session);
            REQUIRE(reservation.status == XRFrameStatus::Ok);

            SECTION("An idle gate cannot retire another gate's wait") {
                XRFrameLifecycle other{lifecycle};
                resources.retiring = session;
                resources.drained = true;
                REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::Stopping).HasValue());
                RequireFailureIdentity(XRSessionHostControl::Retire(lifecycle, other, resources, session),
                                       XRSessionErrors::TransitionInvalid);
                CHECK(resources.observations == 0);
                CHECK(lifecycle.Snapshot().session == session);
                REQUIRE(gate.CancelWait() == XRFrameStatus::Ok);
                REQUIRE(XRSessionHostControl::Retire(lifecycle, gate, resources, session).HasValue());
            }
            SECTION("An idle gate cannot clear a pending wait on shutdown") {
                {
                    XRFrameLifecycle other{lifecycle};
                    REQUIRE(other.BindConfiguration(configuration, capabilities, limits) == XRFrameStatus::Ok);
                    CHECK(other.ReserveWait(session).status == XRFrameStatus::Duplicate);
                    other.Shutdown();
                }
                XRFrameLifecycle replacement{lifecycle};
                REQUIRE(replacement.BindConfiguration(configuration, capabilities, limits) == XRFrameStatus::Ok);
                CHECK(replacement.ReserveWait(session).status == XRFrameStatus::Duplicate);
                REQUIRE(gate.CancelWait() == XRFrameStatus::Ok);
                const auto next = replacement.ReserveWait(session);
                REQUIRE(next.status == XRFrameStatus::Ok);
                CHECK(next.frame.sequence > reservation.frame.sequence);
                REQUIRE(replacement.CancelWait() == XRFrameStatus::Ok);
            }
            SECTION("Gate destruction cannot recycle a retired frame identity") {
                REQUIRE(gate.CancelWait() == XRFrameStatus::Ok);
                XRFrameId prior;
                {
                    XRFrameLifecycle temporary{lifecycle};
                    REQUIRE(temporary.BindConfiguration(configuration, capabilities, limits) == XRFrameStatus::Ok);
                    const auto next = temporary.ReserveWait(session);
                    REQUIRE(next.status == XRFrameStatus::Ok);
                    prior = next.frame;
                    REQUIRE(temporary.CancelWait() == XRFrameStatus::Ok);
                }
                XRFrameLifecycle replacement{lifecycle};
                REQUIRE(replacement.BindConfiguration(configuration, capabilities, limits) == XRFrameStatus::Ok);
                const auto next = replacement.ReserveWait(session);
                REQUIRE(next.status == XRFrameStatus::Ok);
                CHECK(next.frame.sequence > prior.sequence);
                CHECK(replacement.ValidateCurrent(prior) == XRFrameStatus::StaleFrame);
                REQUIRE(replacement.CancelWait() == XRFrameStatus::Ok);
            }
            SECTION("A new session cannot bypass the old gate's completed wait") {
                const auto next = Activate(lifecycle, capabilities);
                REQUIRE(lifecycle.ApplyEvent(next, XRSessionEvent::Started).HasValue());
                REQUIRE(gate.RecordWait(XRRenderPredictionTime::Create(100).Value(), false).status == XRFrameStatus::Ok);
                XRFrameLifecycle replacement{lifecycle};
                REQUIRE(replacement.BindConfiguration({next, {0, 1}}, capabilities, limits) == XRFrameStatus::Ok);
                CHECK(replacement.ReserveWait(next).status == XRFrameStatus::Duplicate);
                gate.ResetAfterQuiescence();
                const auto frame = replacement.ReserveWait(next);
                REQUIRE(frame.status == XRFrameStatus::Ok);
                CHECK(frame.frame.sequence > reservation.frame.sequence);
                REQUIRE(replacement.CancelWait() == XRFrameStatus::Ok);
            }
        }

        TEST_CASE("XRRuntime contributes unique actionable session errors", "[unit][xr][lifecycle]") {
            const auto descriptors = XRSessionErrors::Descriptors();
            REQUIRE(descriptors.size() == 5);
            std::set<std::string> codes;
            for (const auto *descriptor : descriptors) {
                REQUIRE(descriptor != nullptr);
                REQUIRE(descriptor->domain.Value() == "horo.xr");
                REQUIRE_FALSE(descriptor->remediationHint.empty());
                REQUIRE(codes.insert(descriptor->code.Value()).second);
            }
        }

        TEST_CASE("XR session rejects off-thread activation, event, admission and retirement", "[unit][xr][lifecycle]") {
            RecordingResources resources;
            XRSessionLifecycle lifecycle{resources};
            XRFrameLifecycle frames{lifecycle};
            const auto capabilities = Capabilities();
            const auto plan = PlanFor(capabilities);
            const auto session = Activate(lifecycle, capabilities);
            const auto prepared = resources.calls.size();
            resources.retiring = session;
            resources.drained = true;
            std::array<std::string, 4> codes;
            XRSessionSnapshot foreignSnapshot;
            bool foreignPlan{};
            const auto failureCode = [](const auto &result) {
                return result.HasError() ? result.ErrorValue().code.Value() : std::string{};
            };
            std::thread other{[&] {
                codes[0] = failureCode(lifecycle.Activate(capabilities, capabilities.System(), capabilities.Revision(), plan));
                codes[1] = failureCode(lifecycle.ApplyEvent(session, XRSessionEvent::Started));
                codes[2] = failureCode(lifecycle.Admit(session, false));
                codes[3] = failureCode(RuntimeInternal::XRSessionHostControl::Retire(lifecycle, frames, resources, session));
                foreignSnapshot = lifecycle.Snapshot();
                foreignPlan = lifecycle.AcceptedPlan().has_value();
                lifecycle.Shutdown();
            }};
            other.join();
            for (const auto &code : codes)
                CHECK(code == XRSessionErrors::WrongThread.code.Value());
            CHECK_FALSE(foreignSnapshot.session.IsValid());
            CHECK_FALSE(foreignPlan);
            CHECK(resources.calls.size() == prepared);
            CHECK(resources.observations == 0);
            CHECK(lifecycle.Snapshot().state == XRSessionState::Ready);
            REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::Started).HasValue());
            CHECK(lifecycle.Admit(session, false).HasValue());
        }

        TEST_CASE("XR resource callbacks cannot replace or resurrect the publishing lifecycle", "[unit][xr][lifecycle]") {
            RecordingResources resources;
            XRSessionLifecycle lifecycle{resources};
            const auto capabilities = Capabilities();
            const auto original = Activate(lifecycle, capabilities);
            REQUIRE(lifecycle.ApplyEvent(original, XRSessionEvent::Started).HasValue());
            const auto next = Capabilities(2);

            SECTION("Nested activation cannot publish a competing generation") {
                bool attempted{};
                resources.onPrepare = [&](XRSessionPreparation) {
                    if (std::exchange(attempted, true))
                        return;
                    CHECK_FALSE(lifecycle.Snapshot().admitsFrames);
                    RequireFailureIdentity(lifecycle.ApplyEvent(original, XRSessionEvent::Stopping), XRErrors::OperationIncompatible);
                    RequireFailureIdentity(TryActivate(lifecycle, next), XRErrors::OperationIncompatible);
                };
                const auto replacement = Activate(lifecycle, next);
                REQUIRE(attempted);
                CHECK(replacement.slot.generation == original.slot.generation + 1);
                CHECK(lifecycle.Snapshot().session == replacement);
            }
            SECTION("Shutdown during preparation rolls back the candidate before retiring the older session") {
                resources.onPrepare = [&](const XRSessionPreparation stage) {
                    if (stage == XRSessionPreparation::InstanceSystem)
                        lifecycle.Shutdown();
                };
                RequireFailureIdentity(TryActivate(lifecycle, next), XRSessionErrors::ActivationCancelled);
                CHECK(lifecycle.Snapshot().state == XRSessionState::Destroyed);
                CHECK_FALSE(lifecycle.Snapshot().session.IsValid());
                CHECK_FALSE(lifecycle.AcceptedPlan());
                REQUIRE(resources.calls.size() == 18);
                CHECK(resources.calls[9].release);
                CHECK(resources.calls[9].session.system == next.System());
                CHECK(resources.calls[11].session == original);
            }
            SECTION("Shutdown during replacement release does not release the old generation twice") {
                resources.onRelease = [&](XRSessionPreparation) {
                    lifecycle.Shutdown();
                };
                RequireFailureIdentity(TryActivate(lifecycle, next), XRSessionErrors::ActivationCancelled);
                CHECK(lifecycle.Snapshot().state == XRSessionState::Destroyed);
                CHECK_FALSE(lifecycle.Snapshot().session.IsValid());
                REQUIRE(resources.calls.size() == 28);
            }
        }

        TEST_CASE("XR resource callbacks cannot rebind the surviving frame configuration", "[unit][xr][lifecycle][frame]") {
            RecordingResources resources;
            XRSessionLifecycle lifecycle{resources};
            XRFrameLifecycle frames{lifecycle};
            const auto capabilities = Capabilities();
            const auto session = Activate(lifecycle, capabilities);
            const XRViewConfigurationId original{session, {1, 1}};
            const XRViewConfigurationId replacement{session, {1, 2}};
            REQUIRE(frames.BindConfiguration(original, capabilities, {2, 1, 1}) == XRFrameStatus::Ok);
            XRFrameStatus nested = XRFrameStatus::InvalidInput;
            const auto rebind = [&] {
                nested = frames.BindConfiguration(replacement, capabilities, {});
            };

            SECTION("cancelled activation") {
                CancellationSource cancellation;
                resources.cancelAt = XRSessionPreparation::InputAndUi;
                resources.cancellation = &cancellation;
                const auto attempt = [&](XRSessionPreparation stage) {
                    if (stage == resources.cancelAt)
                        rebind();
                };
                SECTION("during preparation") {
                    resources.onPrepare = attempt;
                }
                SECTION("during rollback") {
                    resources.onRelease = attempt;
                }
                const auto next = Capabilities(2);
                const auto result = lifecycle.Activate(next, next.System(), next.Revision(), PlanFor(next), cancellation.Token());
                resources.onRelease = {};
                resources.onPrepare = {};
                resources.cancellation = nullptr;
                RequireFailureIdentity(result, XRSessionErrors::ActivationCancelled);
            }
            SECTION("pending retirement") {
                resources.retiring = session;
                resources.onRetirement = rebind;
                RequireFailureIdentity(RuntimeInternal::XRSessionHostControl::Retire(lifecycle, frames, resources, session),
                                       XRErrors::OperationUnavailable);
            }
            CHECK(nested == XRFrameStatus::Unavailable);
            REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::Started).HasValue());
            const auto reserved = frames.ReserveWait(session);
            REQUIRE(reserved.status == XRFrameStatus::Ok);
            CHECK(reserved.frame.configuration == original);
            REQUIRE(frames.CancelWait() == XRFrameStatus::Ok);
            CHECK(frames.BindConfiguration(replacement, capabilities, {}) == XRFrameStatus::Ok);
        }

        TEST_CASE("XR preparation exceptions retire the completed prefix and keep the published session", "[unit][xr][lifecycle]") {
            RecordingResources resources;
            XRSessionLifecycle lifecycle{resources};
            const auto original = Activate(lifecycle, Capabilities());
            REQUIRE(lifecycle.ApplyEvent(original, XRSessionEvent::Started).HasValue());
            resources.calls.clear();
            resources.onPrepare = [](XRSessionPreparation stage) {
                if (stage == XRSessionPreparation::RendererCompatibility)
                    throw 1;
            };

            const auto next = Capabilities(2);
            RequireFailureIdentity(TryActivate(lifecycle, next), XRSessionErrors::ActivationFailed);
            REQUIRE(resources.calls.size() == 5);
            const auto failed = resources.calls.front().session;
            CHECK(resources.calls[3].release);
            CHECK(resources.calls[3].stage == XRSessionPreparation::InstanceSystem);
            CHECK(resources.calls[3].session == failed);
            CHECK(resources.calls[4].release);
            CHECK(resources.calls[4].stage == XRSessionPreparation::PlatformLoader);
            CHECK(resources.calls[4].session == failed);
            CHECK(lifecycle.Snapshot().session == original);
            CHECK(lifecycle.Admit(original, false).HasValue());

            resources.onPrepare = {};
            CHECK(Activate(lifecycle, next).slot.generation > failed.slot.generation);
        }

        TEST_CASE("XR session preparation retains the plan and revision it admitted", "[unit][xr][lifecycle]") {
            RecordingResources resources;
            XRSessionLifecycle lifecycle{resources};
            auto evidence = Capabilities();
            auto plan = PlanFor(evidence);
            const auto admitted = plan;
            const auto replacement = Capabilities(2);
            resources.onPrepare = [&](const XRSessionPreparation stage) {
                if (stage == XRSessionPreparation::PlatformLoader) {
                    evidence = replacement;
                    plan = PlanFor(replacement);
                }
            };
            const auto activated = lifecycle.Activate(evidence, admitted.System(), admitted.Revision(), plan);
            REQUIRE(activated.HasValue());
            CHECK(activated.Value().system == admitted.System());
            CHECK(lifecycle.Snapshot().capabilityRevision == admitted.Revision());
            REQUIRE(lifecycle.AcceptedPlan());
            CHECK(lifecycle.AcceptedPlan()->System() == admitted.System());
            CHECK(lifecycle.AcceptedPlan()->Revision() == admitted.Revision());
        }

        TEST_CASE("XR release callbacks observe a withdrawn generation before replacement or host retirement",
                  "[unit][xr][lifecycle][host]") {
            using RuntimeInternal::XRSessionHostControl;
            RecordingResources resources;
            XRSessionLifecycle lifecycle{resources};
            XRFrameLifecycle frames{lifecycle};
            const auto capabilities = Capabilities();
            const auto outgoing = Activate(lifecycle, capabilities);
            std::size_t releases{};
            resources.onRelease = [&](XRSessionPreparation) {
                ++releases;
                const auto snapshot = lifecycle.Snapshot();
                CHECK(snapshot.state == XRSessionState::Inactive);
                CHECK_FALSE(snapshot.session.IsValid());
                CHECK_FALSE(snapshot.capabilityRevision.IsValid());
                CHECK_FALSE(lifecycle.AcceptedPlan());
                CHECK_FALSE(snapshot.admitsFrames);
                CHECK_FALSE(snapshot.admitsActions);
            };

            SECTION("prepared replacement withdraws the outgoing publication before releasing it") {
                const auto replacement = Activate(lifecycle, Capabilities(2));
                CHECK(lifecycle.Snapshot().session == replacement);
            }
            SECTION("host retirement withdraws the publication after native cleanup is confirmed") {
                resources.retiring = outgoing;
                const auto pending = XRSessionHostControl::Retire(lifecycle, frames, resources, outgoing);
                RequireFailureIdentity(pending, XRErrors::OperationUnavailable);
                CHECK(lifecycle.Snapshot().session == outgoing);
                CHECK(releases == 0);
                resources.drained = true;
                REQUIRE(XRSessionHostControl::Retire(lifecycle, frames, resources, outgoing).HasValue());
                CHECK_FALSE(lifecycle.Snapshot().session.IsValid());
            }
            CHECK(releases == static_cast<std::size_t>(XRSessionPreparation::Count));
            resources.onRelease = {};
        }

        TEST_CASE("XR host retirement checks physical completion only once across callback reentry", "[unit][xr][lifecycle][host]") {
            using RuntimeInternal::XRSessionHostControl;
            RecordingResources resources;
            XRSessionLifecycle lifecycle{resources};
            XRFrameLifecycle frames{lifecycle};
            const auto capabilities = Capabilities();
            const auto session = Activate(lifecycle, capabilities);
            resources.retiring = session;
            resources.drained = true;
            resources.onRetirement = [&] {
                if (resources.observations == 1)
                    RequireFailureIdentity(XRSessionHostControl::Retire(lifecycle, frames, resources, session),
                                           XRErrors::OperationIncompatible);
            };
            REQUIRE(XRSessionHostControl::Retire(lifecycle, frames, resources, session).HasValue());
            CHECK(resources.observations == 1);
            CHECK(resources.calls.size() == 14);
            CHECK_FALSE(lifecycle.Snapshot().session.IsValid());
        }

        TEST_CASE("XR preparation keeps the cancellation scope admitted before callbacks", "[unit][xr][lifecycle]") {
            RecordingResources resources;
            XRSessionLifecycle lifecycle{resources};
            const auto original = Activate(lifecycle, Capabilities());
            const auto next = Capabilities(2);
            const auto plan = PlanFor(next);
            CancellationSource admitted;
            CancellationSource subsequent;
            auto token = admitted.Token();
            resources.calls.clear();
            resources.onPrepare = [&](XRSessionPreparation stage) {
                if (stage == XRSessionPreparation::PlatformLoader)
                    token = subsequent.Token();
            };
            resources.cancelAt = XRSessionPreparation::InputAndUi;
            SECTION("Cancellation of the original request still rolls back the complete candidate") {
                resources.cancellation = &admitted;
                RequireFailureIdentity(lifecycle.Activate(next, next.System(), next.Revision(), plan, token),
                                       XRSessionErrors::ActivationCancelled);
                CHECK(lifecycle.Snapshot().session == original);
                REQUIRE(resources.calls.size() == 2 * static_cast<std::size_t>(XRSessionPreparation::Count));
                const auto candidate = resources.calls.front().session;
                CHECK(resources.calls.back().release);
                CHECK(resources.calls.back().session == candidate);
                RequireFailureIdentity(lifecycle.ApplyEvent(candidate, XRSessionEvent::Started), XRErrors::IdentityStale);
            }
            SECTION("Cancellation of a later request cannot interrupt the current activation") {
                resources.cancellation = &subsequent;
                const auto activated = lifecycle.Activate(next, next.System(), next.Revision(), plan, token);
                REQUIRE(activated.HasValue());
                CHECK(lifecycle.Snapshot().session == activated.Value());
                RequireFailureIdentity(lifecycle.Activate(next, next.System(), next.Revision(), plan, token),
                                       XRSessionErrors::ActivationCancelled);
                CHECK(lifecycle.Snapshot().session == activated.Value());
            }
        }

        TEST_CASE("XR cancellation rolls back only the interrupted preparation and never publishes it", "[unit][xr][lifecycle]") {
            RecordingResources resources;
            XRSessionLifecycle lifecycle{resources};
            const auto original = Activate(lifecycle, Capabilities());
            REQUIRE(lifecycle.ApplyEvent(original, XRSessionEvent::Started).HasValue());
            const auto next = Capabilities(2);
            const auto plan = PlanFor(next);
            std::uint32_t generation = original.slot.generation;
            SECTION("a cancelled request never reaches the resource adapter") {
                resources.calls.clear();
                CancellationSource cancellation;
                std::thread other{[&] {
                    cancellation.RequestCancellation();
                }};
                other.join();
                RequireFailureIdentity(lifecycle.Activate(next, next.System(), next.Revision(), plan, cancellation.Token()),
                                       XRSessionErrors::ActivationCancelled);
                CHECK(resources.calls.empty());
            }
            SECTION("cancellation after any completed stage releases that prefix in reverse order") {
                const bool fromWorker = GENERATE(false, true);
                for (std::uint8_t stage = 0; stage < static_cast<std::uint8_t>(XRSessionPreparation::Count); ++stage) {
                    CancellationSource cancellation;
                    resources.calls.clear();
                    resources.cancelAt = static_cast<XRSessionPreparation>(stage);
                    if (fromWorker) {
                        resources.onPrepare = [&](const XRSessionPreparation current) {
                            if (current == resources.cancelAt) {
                                std::thread worker{[&] {
                                    cancellation.RequestCancellation();
                                }};
                                worker.join();
                            }
                        };
                    } else {
                        resources.cancellation = &cancellation;
                    }
                    RequireFailureIdentity(lifecycle.Activate(next, next.System(), next.Revision(), plan, cancellation.Token()),
                                           XRSessionErrors::ActivationCancelled);
                    const std::size_t prefix = stage + 1;
                    REQUIRE(resources.calls.size() == prefix * 2);
                    const auto cancelled = resources.calls.front().session;
                    CHECK(cancelled.slot.generation > generation);
                    generation = cancelled.slot.generation;
                    for (std::size_t index = 0; index < prefix; ++index) {
                        const auto &prepared = resources.calls[index];
                        const auto &released = resources.calls[resources.calls.size() - 1 - index];
                        CHECK_FALSE(prepared.release);
                        CHECK(released.release);
                        CHECK(prepared.stage == released.stage);
                        CHECK(prepared.session == cancelled);
                        CHECK(released.session == cancelled);
                    }
                    RequireFailureIdentity(lifecycle.ApplyEvent(cancelled, XRSessionEvent::Started), XRErrors::IdentityStale);
                    CHECK(lifecycle.Snapshot().session == original);
                    resources.onPrepare = {};
                    resources.cancellation = nullptr;
                }
            }
            CHECK(lifecycle.Admit(original, false).HasValue());
            const auto recovered = Activate(lifecycle, next);
            CHECK(recovered.slot.generation > generation);
            RequireFailureIdentity(lifecycle.ApplyEvent(original, XRSessionEvent::Stopping), XRErrors::IdentityStale);
        }

        TEST_CASE("XR loss events reject destroyed and unknown session states", "[unit][xr][lifecycle]") {
            const auto event = GENERATE(XRSessionEvent::SessionLost, XRSessionEvent::InstanceLost);
            for (unsigned int value = 0; value <= std::numeric_limits<std::uint8_t>::max(); ++value) {
                CAPTURE(event, value);
                const auto state = static_cast<XRSessionState>(value);
                const auto next = NextXRSessionState(state, event);
                if (state <= XRSessionState::Lost)
                    CHECK(next == XRSessionState::Lost);
                else
                    CHECK_FALSE(next.has_value());
            }
        }

        TEST_CASE("XR session events gate frames and focused actions", "[unit][xr][lifecycle]") {
            RecordingResources resources;
            XRSessionLifecycle lifecycle{resources};
            const auto session = Activate(lifecycle, Capabilities());
            REQUIRE(lifecycle.AcceptedPlan().has_value());
            REQUIRE(lifecycle.AcceptedPlan()->Profile() == XRFeatureProfile::Projection1_0);
            REQUIRE(lifecycle.Snapshot().state == XRSessionState::Ready);
            RequireFailureIdentity(lifecycle.Admit(session, false), XRErrors::OperationUnavailable);
            RequireFailureIdentity(lifecycle.ApplyEvent(session, XRSessionEvent::BecameFocused), XRSessionErrors::TransitionInvalid);

            REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::Started).HasValue());
            REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::Started).HasValue());
            const auto allocations = Horo::Tests::AllocationProbe::Count();
            const auto admitted = lifecycle.Admit(session, false);
            const auto after = Horo::Tests::AllocationProbe::Count();
            REQUIRE(admitted.HasValue());
            REQUIRE(after == allocations);
            RequireFailureIdentity(lifecycle.Admit(session, true), XRErrors::OperationUnavailable);
            REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::BecameVisible).HasValue());
            REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::BecameFocused).HasValue());
            REQUIRE(lifecycle.Admit(session, true).HasValue());
            REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::VisibilityLost).HasValue());
            REQUIRE(lifecycle.Snapshot().state == XRSessionState::Running);
            RequireFailureIdentity(lifecycle.Admit(session, true), XRErrors::OperationUnavailable);
            REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::Stopping).HasValue());
            REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::Idle).HasValue());
            REQUIRE_FALSE(lifecycle.Snapshot().session.IsValid());
            REQUIRE_FALSE(lifecycle.AcceptedPlan().has_value());
            RequireFailureIdentity(lifecycle.Admit(session, false), XRErrors::IdentityStale);
        }

        TEST_CASE("XR native Ready restarts the same retained owner across two complete cycles", "[unit][xr][lifecycle]") {
            RecordingResources resources;
            XRSessionLifecycle lifecycle{resources};
            const auto capabilities = Capabilities();
            const auto session = Activate(lifecycle, capabilities);
            const auto preparedCalls = resources.calls.size();
            for (int cycle = 0; cycle < 2; ++cycle) {
                REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::Ready).HasValue());
                REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::Ready).HasValue());
                REQUIRE(lifecycle.Snapshot().session == session);
                REQUIRE(lifecycle.Snapshot().capabilityRevision == capabilities.Revision());
                REQUIRE(lifecycle.AcceptedPlan()->Revision() == capabilities.Revision());
                REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::Started).HasValue());
                REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::BecameVisible).HasValue());
                REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::BecameFocused).HasValue());
                REQUIRE(lifecycle.Admit(session, true).HasValue());
                RequireFailureIdentity(lifecycle.ApplyEvent(session, XRSessionEvent::Ready), XRSessionErrors::TransitionInvalid);
                REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::Stopping).HasValue());
                REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::Idle).HasValue());
                REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::Idle).HasValue());
                REQUIRE_FALSE(lifecycle.Snapshot().session.IsValid());
                REQUIRE_FALSE(lifecycle.Snapshot().capabilityRevision.IsValid());
                REQUIRE_FALSE(lifecycle.AcceptedPlan());
                REQUIRE(lifecycle.Admit(session, false).HasError());
                REQUIRE(lifecycle.Admit(session, true).HasError());
                REQUIRE(resources.calls.size() == preparedCalls);
            }
        }

        TEST_CASE("XR Ready cannot revive loss replacement shutdown or an unprepared owner", "[unit][xr][lifecycle]") {
            RecordingResources resources;
            XRSessionLifecycle lifecycle{resources};
            RequireFailureIdentity(lifecycle.ApplyEvent({}, XRSessionEvent::Ready), XRErrors::OperationInvalid);
            const auto session = Activate(lifecycle, Capabilities());
            auto forged = session;
            ++forged.slot.generation;
            RequireFailureIdentity(lifecycle.ApplyEvent(forged, XRSessionEvent::Ready), XRErrors::IdentityStale);
            REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::Stopping).HasValue());
            REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::Idle).HasValue());
            SECTION("loss while inactive revokes the private retained plan") {
                REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::SessionLost).HasValue());
                RequireFailureIdentity(lifecycle.ApplyEvent(session, XRSessionEvent::Ready), XRSessionErrors::TransitionInvalid);
                REQUIRE_FALSE(lifecycle.AcceptedPlan());
            }
            SECTION("failed replacement preserves the retained owner") {
                resources.failAt = XRSessionPreparation::RendererTargets;
                REQUIRE(TryActivate(lifecycle, Capabilities(2)).HasError());
                REQUIRE(lifecycle.Snapshot().state == XRSessionState::Inactive);
                REQUIRE_FALSE(lifecycle.AcceptedPlan());
                REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::Ready).HasValue());
                REQUIRE(lifecycle.Snapshot().session == session);
                REQUIRE(lifecycle.AcceptedPlan()->Revision() == Capabilities().Revision());
            }
            SECTION("successful replacement fences the prior native event") {
                const auto replacement = Activate(lifecycle, Capabilities(2));
                RequireFailureIdentity(lifecycle.ApplyEvent(session, XRSessionEvent::Ready), XRErrors::IdentityStale);
                REQUIRE(lifecycle.Snapshot().session == replacement);
            }
            SECTION("shutdown cannot republish retained resources") {
                lifecycle.Shutdown();
                RequireFailureIdentity(lifecycle.ApplyEvent(session, XRSessionEvent::Ready), XRErrors::IdentityStale);
                REQUIRE(lifecycle.Snapshot().state == XRSessionState::Destroyed);
            }
        }

        TEST_CASE("XR activation rolls each failed candidate back in reverse order", "[unit][xr][lifecycle]") {
            for (std::uint8_t failed = 0; failed < static_cast<std::uint8_t>(XRSessionPreparation::Count); ++failed) {
                RecordingResources resources;
                resources.failAt = static_cast<XRSessionPreparation>(failed);
                XRSessionLifecycle lifecycle{resources};
                auto result = TryActivate(lifecycle, Capabilities());
                RequireFailureIdentity(result, XRSessionErrors::ActivationFailed);
                REQUIRE(ErrorChainContains(result.ErrorValue(), XRErrors::RuntimeUnavailable.domain, XRErrors::RuntimeUnavailable.code));
                REQUIRE(result.ErrorValue().message.find("failed at ") != std::string::npos);
                REQUIRE(lifecycle.Snapshot().state == XRSessionState::Inactive);
                REQUIRE(resources.calls.size() == static_cast<std::size_t>(failed) * 2 + 1);
                for (std::size_t index = 0; index < failed; ++index) {
                    REQUIRE_FALSE(resources.calls[index].release);
                    REQUIRE(resources.calls[failed + 1 + index].release);
                    REQUIRE(resources.calls[failed + 1 + index].stage == resources.calls[failed - index - 1].stage);
                }
            }
        }

        TEST_CASE("XR replacement retains old publication on failure then fences every old owner", "[unit][xr][lifecycle]") {
            RecordingResources resources;
            XRSessionLifecycle lifecycle{resources};
            const auto original = Activate(lifecycle, Capabilities());
            REQUIRE(lifecycle.ApplyEvent(original, XRSessionEvent::Started).HasValue());
            resources.failAt = XRSessionPreparation::RendererTargets;
            RequireFailureIdentity(TryActivate(lifecycle, Capabilities(2)), XRSessionErrors::ActivationFailed);
            REQUIRE(lifecycle.Snapshot().session == original);
            REQUIRE(lifecycle.AcceptedPlan()->System() == original.system);
            REQUIRE(lifecycle.Admit(original, false).HasValue());

            resources.failAt = XRSessionPreparation::Count;
            const auto replacement = Activate(lifecycle, Capabilities(2));
            REQUIRE(replacement.system.runtime.Value() == 2);
            REQUIRE(replacement != original);
            REQUIRE(replacement.slot.generation > original.slot.generation + 1);
            REQUIRE(lifecycle.Snapshot().state == XRSessionState::Ready);
            REQUIRE(lifecycle.AcceptedPlan()->System() == replacement.system);
            RequireFailureIdentity(lifecycle.ApplyEvent(original, XRSessionEvent::Stopping), XRErrors::IdentityStale);
            RequireFailureIdentity(lifecycle.Admit(original, false), XRErrors::IdentityStale);
            const XRSpaceId oldSpace{original, {.index = 0, .generation = 1}};
            RequireFailureIdentity(ValidateXRSessionObject(oldSpace, lifecycle.Snapshot().session), XRErrors::IdentityStale);
            REQUIRE(resources.calls.back().release);
            REQUIRE(resources.calls.back().session == original);
            REQUIRE(resources.calls.back().stage == XRSessionPreparation::PlatformLoader);
        }

        TEST_CASE("XR loss and shutdown invalidate admission and retire exact resources once", "[unit][xr][lifecycle]") {
            RecordingResources resources;
            XRSessionLifecycle lifecycle{resources};
            const auto old = Activate(lifecycle, Capabilities());
            REQUIRE(lifecycle.ApplyEvent(old, XRSessionEvent::InstanceLost).HasValue());
            REQUIRE(lifecycle.ApplyEvent(old, XRSessionEvent::InstanceLost).HasValue());
            REQUIRE_FALSE(lifecycle.Snapshot().session.IsValid());
            REQUIRE_FALSE(lifecycle.AcceptedPlan().has_value());
            RequireFailureIdentity(lifecycle.Admit(old, false), XRErrors::IdentityStale);
            const auto recovered = Activate(lifecycle, Capabilities());
            REQUIRE(recovered.slot.generation > old.slot.generation);
            lifecycle.Shutdown();
            const auto count = resources.calls.size();
            lifecycle.Shutdown();
            REQUIRE(resources.calls.size() == count);
            REQUIRE(lifecycle.Snapshot().state == XRSessionState::Destroyed);
            REQUIRE_FALSE(lifecycle.AcceptedPlan().has_value());
            RequireFailureIdentity(lifecycle.Admit(recovered, false), XRErrors::IdentityStale);
            RequireFailureIdentity(TryActivate(lifecycle, Capabilities()), XRErrors::OperationUnavailable);
        }

        TEST_CASE("XR admission rejects unsupported invalid and excessive requests before preparation", "[unit][xr][lifecycle]") {
            RecordingResources resources;
            XRSessionLifecycle lifecycle{resources};
            const auto current = Capabilities();
            const XRFeaturePlan plan = PlanFor(current);
            RequireFailureIdentity(lifecycle.Activate(current, Capabilities(2).System(), current.Revision(), plan),
                                   XRErrors::IdentityStale);
            RequireFailureIdentity(lifecycle.Activate(current, current.System(), Generation<XRCapabilityRevision>(99), plan),
                                   XRErrors::CapabilityStale);
            const auto missing = Capabilities(1, XRCapabilityState::Unsupported);
            REQUIRE(NegotiateXRFeatures(missing, missing.System(), missing.Revision(), Projection).status ==
                    XRFeatureNegotiationStatus::RequiredUnsupported);
            auto tooMany = Projection;
            tooMany.requestedLimits.maximumActions = 9;
            REQUIRE(NegotiateXRFeatures(current, current.System(), current.Revision(), tooMany).status ==
                    XRFeatureNegotiationStatus::CapacityExceeded);
            auto invalid = Projection;
            invalid.profile = XRFeatureProfile::Count;
            REQUIRE(NegotiateXRFeatures(current, current.System(), current.Revision(), invalid).status ==
                    XRFeatureNegotiationStatus::InvalidRequest);
            REQUIRE(resources.calls.empty());
        }
    }  // namespace
}  // namespace Horo::XR
