#include "Horo/XR/XRSessionErrors.h"
#include "OpenXRSessionEvents.h"
#include "support/OpenXREventScriptTestSupport.h"
#include "support/OpenXRNativeTestSupport.h"

#include <algorithm>
#include <bit>
#include <span>
#include <string>
#include <type_traits>

namespace Horo::Tests::OpenXR {
    namespace {
        class EventResources final : public IXRSessionResources {
        public:
            explicit EventResources(Fixture &native) : native_(native) {}

            Result<void> Prepare(XRSessionPreparation stage, const XRSessionId &candidate, const XRFeaturePlan &) override {
                if (stage != XRSessionPreparation::NativeSessionAndSwapchains)
                    return Result<void>::Success();
                auto request = native_.Request();
                request.candidate = candidate;
                return native_.owner.Create(request);
            }

            void Release(XRSessionPreparation stage, const XRSessionId &) noexcept override {
                if (stage == XRSessionPreparation::NativeSessionAndSwapchains)
                    CHECK(native_.owner.Close().HasValue());
            }

        private:
            Fixture &native_;
        };

        struct EventFixture final {
            Fixture native;
            EventResources resources{native};
            XRSessionLifecycle sessions{resources};
            XRFrameLifecycle frames{sessions};
            EventScript script;
            OpenXRSessionEvents events{native.owner, sessions, frames};
            XRSessionId session;

            explicit EventFixture(const bool quad = false) {
                if (quad) {
                    native.capabilities = Capabilities(16, false, true);
                    const auto &evidence = native.capabilities;
                    const auto plan =
                        NegotiateXRFeatures(evidence, evidence.System(), evidence.Revision(),
                                            {.profile = XRFeatureProfile::FoveatedInsetProjection, .requestedLimits = {4, 2, 8, 1}});
                    REQUIRE(plan.plan);
                    native.plan = *plan.plan;
                    script.expectedViewConfiguration = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO_WITH_FOVEATED_INSET;
                }
                REQUIRE(EventScript::active == nullptr);
                EventScript::active = &script;
                auto created =
                    sessions.Activate(native.capabilities, native.capabilities.System(), native.capabilities.Revision(), native.plan);
                REQUIRE(created.HasValue());
                session = created.Value();
                auto borrowed = native.owner.Borrow(session);
                REQUIRE(borrowed.HasValue());
                script.session = borrowed.Value().session;
                REQUIRE(events.Bind({&EventScript::GetProc}, {}).HasValue());
                const auto views = native.plan.Limits().maximumViews;
                REQUIRE(frames.BindConfiguration({session, {3, 1}}, native.capabilities, {views, views, 1}) == XRFrameStatus::Ok);
            }

            ~EventFixture() {
                EventScript::active = nullptr;
            }
        };

        TEST_CASE("OpenXR native begin uses the admitted quad configuration", "[xr][native][events][quad]") {
            EventFixture fixture{true};
            fixture.script.states[0] = XR_SESSION_STATE_READY;
            fixture.script.count = 1;
            REQUIRE(fixture.events.Poll(true).HasValue());
            CHECK(fixture.script.begins == 1);
            CHECK(fixture.events.Running());
            CHECK(fixture.sessions.Snapshot().admitsFrames);
            fixture.script.states[1] = XR_SESSION_STATE_STOPPING;
            fixture.script.count = 2;
            REQUIRE(fixture.events.Poll(false).HasValue());
            CHECK(fixture.script.ends == 1);
            CHECK_FALSE(fixture.events.Running());
        }

        TEST_CASE("OpenXR translates only same-session reference notifications with well-formed evidence", "[xr][native][events][spaces]") {
            EventFixture fixture;
            XrEventDataReferenceSpaceChangePending expected{XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING};
            expected.session = fixture.script.session;
            expected.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_STAGE;
            expected.changeTime = 350;
            expected.poseValid = XR_TRUE;
            expected.poseInPreviousSpace.orientation.w = 1.0F;
            bool observed = true;
            bool malformed = false;
            SECTION("known relative pose") {}
            SECTION("a measured rotation within the calibration tolerance") {
                expected.poseInPreviousSpace.orientation.w = 1.00001F;
            }
            SECTION("undefined relative pose is ignored") {
                expected.poseValid = XR_FALSE;
                expected.poseInPreviousSpace.orientation = {};
            }
            SECTION("foreign native session") {
                expected.session = NativeHandle<XrSession>(77);
                observed = false;
            }
            SECTION("unsupported native space") {
                expected.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_MAX_ENUM;
                observed = false;
            }
            SECTION("invalid native runtime timestamp") {
                expected.changeTime = 0;
                malformed = true;
            }
            SECTION("invalid supposedly known relative pose") {
                expected.poseInPreviousSpace.orientation = {};
                malformed = true;
            }
            SECTION("a scaled quaternion cannot establish a known recenter pose") {
                expected.poseInPreviousSpace.orientation.w = 2.0F;
                malformed = true;
            }
            fixture.script.referenceChange = expected;
            const auto outcome = fixture.events.Poll(false);
            if (malformed) {
                REQUIRE(outcome.HasError());
                CHECK(outcome.ErrorValue().code.Value() == XRErrors::OperationInvalid.code.Value());
                return;
            }
            REQUIRE(outcome.HasValue());
            REQUIRE(outcome.Value().referenceChange.has_value() == observed);
            if (observed) {
                const auto &change = *outcome.Value().referenceChange;
                CHECK(change.session == fixture.session);
                CHECK(change.kind == XRSpaceKind::Stage);
                CHECK(change.effectiveTime.Nanoseconds() == 350);
                CHECK(change.relativePoseKnown == (expected.poseValid == XR_TRUE));
                CHECK(fixture.script.polls == 1);
                CHECK_FALSE(fixture.events.Poll(false).Value().referenceChange.has_value());
            }
        }

        TEST_CASE("OpenXR cannot resume the previous origin after consuming a malformed recenter notice", "[xr][native][events][spaces]") {
            EventFixture f;
            f.script.Push(XR_SESSION_STATE_READY);
            f.script.Push(XR_SESSION_STATE_VISIBLE);
            f.script.Push(XR_SESSION_STATE_FOCUSED);
            REQUIRE(f.events.Poll(true).HasValue());
            REQUIRE(f.sessions.Snapshot().admitsActions);
            REQUIRE(f.frames.ReserveWait(f.session).status == XRFrameStatus::Ok);

            XrEventDataReferenceSpaceChangePending change{XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING};
            change.session = f.script.session;
            change.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
            change.changeTime = 0;
            f.script.referenceChange = change;
            RequireFailureIdentity(f.events.Poll(true), XRErrors::OperationInvalid);
            CHECK(f.sessions.Snapshot().state == XRSessionState::Lost);
            CHECK_FALSE(f.sessions.Snapshot().admitsActions);
            CHECK_FALSE(f.sessions.Snapshot().admitsFrames);
            CHECK(f.frames.Snapshot().phase == XRFramePhase::WaitReserved);

            const auto polls = f.script.polls;
            const auto retry = f.events.Poll(true);
            REQUIRE(retry.HasValue());
            CHECK(retry.Value().loss == NativeSessionEventLoss::EventHistory);
            CHECK(f.script.polls == polls);
            CHECK(f.events.Running());
            CHECK(f.script.ends == 0);
            REQUIRE(f.frames.CancelWait() == XRFrameStatus::Ok);
            CHECK(f.frames.ReserveWait(f.session).status == XRFrameStatus::StaleSession);
        }

        TEST_CASE("OpenXR native event pump begins and ends two epochs on the same session", "[xr][native][events]") {
            EventFixture f;
            for (unsigned cycle = 0; cycle < 2; ++cycle) {
                f.script.Push(XR_SESSION_STATE_READY);
                REQUIRE(f.events.Poll(true).HasValue());
                REQUIRE(f.events.Running());
                REQUIRE(f.script.begins == cycle + 1);
                REQUIRE(f.sessions.Snapshot().session == f.session);
                f.script.Push(XR_SESSION_STATE_VISIBLE);
                f.script.Push(XR_SESSION_STATE_FOCUSED);
                REQUIRE(f.events.Poll(true).HasValue());
                REQUIRE(f.sessions.Admit(f.session, true).HasValue());
                REQUIRE(f.events.Poll(false).HasValue());
                REQUIRE(f.script.exits == cycle + 1);
                REQUIRE(f.events.Poll(false).HasValue());
                REQUIRE(f.script.exits == cycle + 1);
                f.script.Push(XR_SESSION_STATE_STOPPING);
                REQUIRE(f.events.Poll(false).HasValue());
                REQUIRE_FALSE(f.events.Running());
                REQUIRE(f.script.ends == cycle + 1);
                REQUIRE(f.sessions.Snapshot().state == XRSessionState::Inactive);
                REQUIRE_FALSE(f.sessions.AcceptedPlan());
                REQUIRE(f.sessions.Admit(f.session, false).HasError());
            }
            REQUIRE(f.native.script.liveSessions == 1);
            REQUIRE(std::ranges::count(f.native.script.calls, "session") == 1);
        }

        TEST_CASE("OpenXR recovers after an unsuccessful native End without retrying it", "[xr][native][events][end-recovery]") {
            EventFixture f;
            f.script.Push(XR_SESSION_STATE_READY);
            f.script.Push(XR_SESSION_STATE_VISIBLE);
            f.script.Push(XR_SESSION_STATE_FOCUSED);
            REQUIRE(f.events.Poll(true).HasValue());
            REQUIRE(f.events.Running());
            REQUIRE(f.sessions.Snapshot().admitsActions);

            f.script.Push(XR_SESSION_STATE_STOPPING);
            f.script.endResult = XR_ERROR_RUNTIME_FAILURE;
            const auto failed = f.events.Poll(false);
            REQUIRE(failed.HasError());
            CHECK(failed.ErrorValue().code.Value() == XRErrors::OperationUnavailable.code.Value());
            CHECK(failed.ErrorValue().message ==
                  "xrEndSession failed (XrResult " + std::to_string(static_cast<std::int32_t>(XR_ERROR_RUNTIME_FAILURE)) + ")");
            CHECK(f.script.ends == 1);
            CHECK_FALSE(f.script.running);
            REQUIRE_FALSE(f.events.Running());
            CHECK(f.sessions.Snapshot().state == XRSessionState::Stopping);
            CHECK_FALSE(f.sessions.Snapshot().admitsFrames);
            CHECK_FALSE(f.sessions.Snapshot().admitsActions);
            REQUIRE(f.events.Poll(false).HasValue());
            CHECK(f.script.ends == 1);
            CHECK(f.script.exits == 0);

            f.script.Push(XR_SESSION_STATE_IDLE);
            REQUIRE(f.events.Poll(false).HasValue());
            CHECK(f.sessions.Snapshot().state == XRSessionState::Inactive);
            CHECK_FALSE(f.sessions.Snapshot().admitsFrames);
            CHECK_FALSE(f.sessions.Snapshot().admitsActions);
            f.script.Push(XR_SESSION_STATE_READY);
            REQUIRE(f.events.Poll(true).HasValue());
            CHECK(f.events.Running());
            CHECK(f.script.begins == 2);
            CHECK(f.script.ends == 1);
            CHECK(f.script.exits == 0);
            CHECK(f.sessions.Snapshot().session == f.session);
            CHECK_FALSE(f.sessions.Snapshot().admitsActions);
        }

        TEST_CASE("OpenXR retired event bindings cannot report a terminal result for a recycled session handle",
                  "[xr][native][events][replacement]") {
            EventFixture f;
            SECTION("cached session loss") {
                f.script.Push(XR_SESSION_STATE_LOSS_PENDING);
                const auto lost = f.events.Poll(true);
                REQUIRE(lost.HasValue());
                REQUIRE(lost.Value().loss == NativeSessionEventLoss::Session);
            }
            SECTION("cached exit") {
                f.script.Push(XR_SESSION_STATE_EXITING);
                const auto exited = f.events.Poll(false);
                REQUIRE(exited.HasValue());
                REQUIRE(exited.Value().exitRequested);
            }
            const auto polls = f.script.polls;
            auto &owner = f.native.owner;
            REQUIRE(owner.RetireSession().HasValue());
            REQUIRE(owner.PrepareSession({f.native.preflight, f.native.preflight.Attempt()}).HasValue());
            const auto replacement = f.native.Request(f.session.slot.generation + 1);
            REQUIRE(owner.Activate(replacement).HasValue());
            const auto current = owner.Borrow(replacement.candidate);
            REQUIRE(current.HasValue());
            REQUIRE(current.Value().session == f.script.session);

            const auto stale = f.events.Poll(false);
            REQUIRE(stale.HasError());
            CHECK(stale.ErrorValue().code.Value() == XRErrors::IdentityStale.code.Value());
            CHECK(f.script.polls == polls);
            CHECK(owner.Session() == replacement.candidate);
        }

        TEST_CASE("OpenXR terminal exit ignores queued readiness for the same session", "[xr][native][events][terminal-exit]") {
            EventFixture f;
            f.script.Push(XR_SESSION_STATE_READY);
            REQUIRE(f.events.Poll(true).HasValue());
            f.script.Push(XR_SESSION_STATE_STOPPING);
            REQUIRE(f.events.Poll(false).HasValue());
            REQUIRE_FALSE(f.events.Running());

            f.script.Push(XR_SESSION_STATE_EXITING);
            f.script.Push(XR_SESSION_STATE_READY);
            const auto exiting = f.events.Poll(false);
            REQUIRE(exiting.HasValue());
            REQUIRE(exiting.Value().exitRequested);
            const auto polls = f.script.polls;

            const auto repeated = f.events.Poll(true);
            REQUIRE(repeated.HasValue());
            CHECK(repeated.Value().exitRequested);
            CHECK(f.script.polls == polls);
            CHECK(f.script.begins == 1);
            CHECK(f.script.ends == 1);
            CHECK_FALSE(f.events.Running());
            CHECK_FALSE(f.sessions.Snapshot().admitsFrames);
            CHECK_FALSE(f.sessions.Snapshot().admitsActions);
        }

        TEST_CASE("OpenXR preserves action focus interruption when focus returns in the same native poll", "[xr][native][events]") {
            EventFixture f;
            f.script.Push(XR_SESSION_STATE_READY);
            f.script.Push(XR_SESSION_STATE_VISIBLE);
            f.script.Push(XR_SESSION_STATE_FOCUSED);
            const auto started = f.events.Poll(true);
            REQUIRE(started.HasValue());
            CHECK_FALSE(started.Value().actionsInterrupted);
            REQUIRE(f.sessions.Snapshot().admitsActions);

            f.script.Push(XR_SESSION_STATE_VISIBLE);
            f.script.Push(XR_SESSION_STATE_FOCUSED);
            const auto interrupted = f.events.Poll(true);
            REQUIRE(interrupted.HasValue());
            CHECK(interrupted.Value().actionsInterrupted);
            CHECK(f.sessions.Snapshot().admitsActions);

            const auto quiet = f.events.Poll(true);
            REQUIRE(quiet.HasValue());
            CHECK_FALSE(quiet.Value().actionsInterrupted);
        }

        TEST_CASE("OpenXR terminal event loss interrupts focused input exactly once", "[xr][native][events]") {
            EventFixture f;
            f.script.Push(XR_SESSION_STATE_READY);
            f.script.Push(XR_SESSION_STATE_VISIBLE);
            f.script.Push(XR_SESSION_STATE_FOCUSED);
            REQUIRE(f.events.Poll(true).HasValue());
            REQUIRE(f.sessions.Snapshot().admitsActions);
            REQUIRE(f.frames.ReserveWait(f.session).status == XRFrameStatus::Ok);

            auto reason = NativeSessionEventLoss::EventHistory;
            bool wantsPlay = true;
            SECTION("a successful poll leaves the event buffer untouched") {
                f.script.emptySuccess = true;
            }
            SECTION("the runtime loses event history") {
                f.script.loseEvents = true;
            }
            SECTION("the instance is lost") {
                f.script.loseInstance = true;
                reason = NativeSessionEventLoss::Instance;
            }
            SECTION("the native exit request reports pending session loss") {
                f.script.exitResult = XR_SESSION_LOSS_PENDING;
                reason = NativeSessionEventLoss::Session;
                wantsPlay = false;
            }
            f.script.Push(XR_SESSION_STATE_FOCUSED);
            const auto lost = f.events.Poll(wantsPlay);
            REQUIRE(lost.HasValue());
            CHECK(lost.Value().loss == reason);
            CHECK(lost.Value().actionsInterrupted);
            CHECK_FALSE(f.sessions.Snapshot().admitsFrames);
            CHECK_FALSE(f.sessions.Snapshot().admitsActions);
            CHECK(f.events.Running());
            CHECK(f.script.ends == 0);
            const auto polls = f.script.polls;
            const auto retained = f.events.Poll(true);
            REQUIRE(retained.HasValue());
            CHECK(retained.Value().loss == reason);
            CHECK_FALSE(retained.Value().actionsInterrupted);
            CHECK(f.script.polls == polls);
            REQUIRE(f.frames.CancelWait() == XRFrameStatus::Ok);
        }

        TEST_CASE("OpenXR synchronization cannot replace an unconsumed Ready or an outstanding Stop", "[xr][native][events][recovery]") {
            EventFixture f;
            f.script.Push(XR_SESSION_STATE_READY);
            REQUIRE(f.events.Poll(false).HasValue());
            CHECK_FALSE(f.events.Running());
            SECTION("An early synchronized event preserves readiness for a deferred begin") {
                f.script.Push(XR_SESSION_STATE_SYNCHRONIZED);
                RequireFailureIdentity(f.events.Poll(false), XRSessionErrors::TransitionInvalid);
                CHECK(f.sessions.Snapshot().state == XRSessionState::Ready);
                CHECK(f.script.begins == 0);
                REQUIRE(f.events.Poll(true).HasValue());
            }
            SECTION("A late synchronized event cannot strand a stop while frame retirement is pending") {
                REQUIRE(f.events.Poll(true).HasValue());
                REQUIRE(f.frames.ReserveWait(f.session).status == XRFrameStatus::Ok);
                f.script.Push(XR_SESSION_STATE_STOPPING);
                f.script.Push(XR_SESSION_STATE_SYNCHRONIZED);
                RequireFailureIdentity(f.events.Poll(false), XRSessionErrors::TransitionInvalid);
                CHECK(f.sessions.Snapshot().state == XRSessionState::Stopping);
                CHECK_FALSE(f.sessions.Snapshot().admitsFrames);
                CHECK(f.script.ends == 0);
                CHECK(f.script.exits == 0);
                REQUIRE(f.frames.CancelWait() == XRFrameStatus::Ok);
                REQUIRE(f.events.Poll(false).HasValue());
                CHECK(f.script.ends == 1);
                CHECK_FALSE(f.events.Running());
                f.script.Push(XR_SESSION_STATE_IDLE);
                f.script.Push(XR_SESSION_STATE_READY);
                REQUIRE(f.events.Poll(true).HasValue());
            }
            REQUIRE(f.events.Running());
            const auto begins = f.script.begins;
            f.script.Push(XR_SESSION_STATE_SYNCHRONIZED);
            REQUIRE(f.events.Poll(true).HasValue());
            CHECK(f.sessions.Snapshot().admitsFrames);
            CHECK(f.script.begins == begins);
            f.script.Push(XR_SESSION_STATE_STOPPING);
            REQUIRE(f.events.Poll(false).HasValue());
            CHECK(f.script.ends == begins);
        }

        TEST_CASE("OpenXR native end waits for the canonical frame obligation and rejects reentry", "[xr][native][events]") {
            EventFixture f;
            f.script.Push(XR_SESSION_STATE_READY);
            REQUIRE(f.events.Poll(true).HasValue());
            REQUIRE(f.frames.ReserveWait(f.session).status == XRFrameStatus::Ok);
            f.script.Push(XR_SESSION_STATE_STOPPING);
            f.script.reenter = &f.events;
            REQUIRE(f.events.Poll(false).HasValue());
            REQUIRE(f.script.reentryRejected);
            REQUIRE(f.script.ends == 0);
            REQUIRE(f.events.Running());
            REQUIRE_FALSE(f.sessions.Snapshot().admitsFrames);
            SECTION("the runtime sends no additional event") {}
            SECTION("an out-of-order Ready cannot overwrite pending retirement") {
                f.script.Push(XR_SESSION_STATE_READY);
                const auto rejected = f.events.Poll(false);
                REQUIRE(rejected.HasError());
                CHECK(f.sessions.Snapshot().state == XRSessionState::Stopping);
                CHECK(f.script.ends == 0);
            }
            // This fixture's wait never entered native dispatch: cancellation retires that exact reservation.
            REQUIRE(f.frames.CancelWait() == XRFrameStatus::Ok);
            REQUIRE(f.events.Poll(false).HasValue());
            REQUIRE(f.script.ends == 1);
            REQUIRE_FALSE(f.events.Running());
        }

        TEST_CASE("OpenXR unusable event history revokes admission without retiring native frame debt", "[xr][native][events]") {
            EventFixture f;
            f.script.Push(XR_SESSION_STATE_READY);
            REQUIRE(f.events.Poll(true).HasValue());
            REQUIRE(f.frames.ReserveWait(f.session).status == XRFrameStatus::Ok);
            SECTION("the runtime reports lost events") {
                f.script.loseEvents = true;
            }
            SECTION("a session state change is missing its owner") {
                f.script.session = XR_NULL_HANDLE;
                f.script.Push(XR_SESSION_STATE_STOPPING);
            }
            SECTION("an interaction profile change is missing its owner") {
                f.script.session = XR_NULL_HANDLE;
                f.script.interactionProfileChanged = true;
            }
            SECTION("a reference space change is missing its owner") {
                XrEventDataReferenceSpaceChangePending change{XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING};
                change.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
                change.changeTime = 350;
                f.script.referenceChange = change;
            }
            SECTION("the runtime reports an unknown state for the current session") {
                f.script.Push(XR_SESSION_STATE_UNKNOWN);
            }
            SECTION("the runtime reports an unrecognized state for the current session") {
                f.script.Push(XR_SESSION_STATE_MAX_ENUM);
            }
            f.script.Push(XR_SESSION_STATE_READY);
            const auto observed = f.events.Poll(true);
            REQUIRE(observed.HasValue());
            CHECK(observed.Value().loss == NativeSessionEventLoss::EventHistory);
            REQUIRE(f.sessions.Snapshot().state == XRSessionState::Lost);
            REQUIRE_FALSE(f.sessions.Snapshot().admitsFrames);
            REQUIRE_FALSE(f.sessions.Snapshot().admitsActions);
            REQUIRE_FALSE(f.sessions.AcceptedPlan());
            REQUIRE(f.sessions.ApplyEvent(f.session, XRSessionEvent::Ready).HasError());
            CHECK(f.script.cursor < f.script.count);
            const auto polls = f.script.polls;
            const auto retained = f.events.Poll(true);
            REQUIRE(retained.HasValue());
            CHECK(retained.Value().loss == NativeSessionEventLoss::EventHistory);
            CHECK(f.script.polls == polls);
            REQUIRE(f.events.Running());
            REQUIRE(f.script.ends == 0);
            REQUIRE(f.native.script.liveSessions == 1);
            REQUIRE(f.frames.Snapshot().phase != XRFramePhase::Idle);
            REQUIRE(f.frames.CancelWait() == XRFrameStatus::Ok);
        }

        TEST_CASE("OpenXR unexpected IDLE revokes admission while preserving a running epoch's debt", "[xr][native][events]") {
            EventFixture f;
            f.script.Push(XR_SESSION_STATE_READY);
            f.script.Push(XR_SESSION_STATE_VISIBLE);
            f.script.Push(XR_SESSION_STATE_FOCUSED);
            REQUIRE(f.events.Poll(true).HasValue());
            REQUIRE(f.sessions.Snapshot().admitsActions);
            REQUIRE(f.frames.ReserveWait(f.session).status == XRFrameStatus::Ok);

            SECTION("the runtime skips STOPPING") {}
            SECTION("the runtime leaves STOPPING before the host can end") {
                f.script.Push(XR_SESSION_STATE_STOPPING);
                REQUIRE(f.events.Poll(true).HasValue());
                REQUIRE(f.sessions.Snapshot().state == XRSessionState::Stopping);
            }
            f.script.Push(XR_SESSION_STATE_IDLE);
            const auto observed = f.events.Poll(true);
            REQUIRE(observed.HasValue());
            CHECK(observed.Value().loss == NativeSessionEventLoss::EventHistory);
            CHECK(f.sessions.Snapshot().state == XRSessionState::Lost);
            CHECK_FALSE(f.sessions.Snapshot().admitsFrames);
            CHECK_FALSE(f.sessions.Snapshot().admitsActions);
            CHECK(f.events.Running());
            CHECK(f.script.ends == 0);
            CHECK(f.frames.Snapshot().phase != XRFramePhase::Idle);
            REQUIRE(f.frames.CancelWait() == XRFrameStatus::Ok);
        }

        TEST_CASE("OpenXR focus and visibility remain independent of running frame admission", "[xr][native][events]") {
            EventFixture f;
            f.script.Push(XR_SESSION_STATE_READY);
            f.script.Push(XR_SESSION_STATE_VISIBLE);
            f.script.Push(XR_SESSION_STATE_FOCUSED);
            REQUIRE(f.events.Poll(true).HasValue());
            REQUIRE(f.sessions.Admit(f.session, true).HasValue());

            f.script.Push(XR_SESSION_STATE_VISIBLE);
            REQUIRE(f.events.Poll(true).HasValue());
            CHECK(f.sessions.Snapshot().state == XRSessionState::Visible);
            CHECK(f.sessions.Admit(f.session, true).HasError());
            CHECK(f.sessions.Admit(f.session, false).HasValue());

            f.script.Push(XR_SESSION_STATE_SYNCHRONIZED);
            REQUIRE(f.events.Poll(true).HasValue());
            CHECK(f.sessions.Snapshot().state == XRSessionState::Running);
            CHECK(f.sessions.Admit(f.session, true).HasError());
            CHECK(f.sessions.Admit(f.session, false).HasValue());
            CHECK(f.script.begins == 1);
            CHECK(f.script.ends == 0);
        }

        TEST_CASE("OpenXR event polls bound backlog work and resume from the exact unread event", "[xr][native][events]") {
            EventFixture f;
            f.script.Push(XR_SESSION_STATE_READY);
            f.script.Push(XR_SESSION_STATE_VISIBLE);
            f.script.Push(XR_SESSION_STATE_FOCUSED);
            REQUIRE(f.events.Poll(true).HasValue());
            const auto polled = f.script.polls;
            for (std::uint32_t index = 0; index < OpenXRSessionEvents::MaximumEventsPerPoll; ++index)
                f.script.Push(XR_SESSION_STATE_FOCUSED);
            f.script.Push(XR_SESSION_STATE_VISIBLE);
            const auto first = f.events.Poll(true);
            REQUIRE(first.HasValue());
            CHECK(first.Value().morePending);
            CHECK(f.script.polls - polled == OpenXRSessionEvents::MaximumEventsPerPoll);
            CHECK(f.sessions.Snapshot().admitsActions);
            const auto second = f.events.Poll(true);
            REQUIRE(second.HasValue());
            CHECK_FALSE(second.Value().morePending);
            CHECK_FALSE(f.sessions.Snapshot().admitsActions);
        }

        TEST_CASE("OpenXR instance loss stops event dispatch and preserves debt even after a stopping event", "[xr][native][events]") {
            EventFixture f;
            f.script.Push(XR_SESSION_STATE_READY);
            REQUIRE(f.events.Poll(true).HasValue());
            REQUIRE(f.frames.ReserveWait(f.session).status == XRFrameStatus::Ok);
            f.script.Push(XR_SESSION_STATE_STOPPING);
            REQUIRE(f.events.Poll(false).HasValue());
            REQUIRE(f.script.ends == 0);
            REQUIRE(f.frames.CancelWait() == XRFrameStatus::Ok);

            f.script.loseInstance = true;
            f.script.Push(XR_SESSION_STATE_READY);
            const auto observed = f.events.Poll(false);
            REQUIRE(observed.HasValue());
            CHECK(observed.Value().loss == NativeSessionEventLoss::Instance);
            CHECK(f.sessions.Snapshot().state == XRSessionState::Lost);
            CHECK(f.events.Running());
            CHECK(f.script.ends == 0);
            CHECK(f.script.cursor < f.script.count);
            const auto polled = f.script.polls;
            const auto retained = f.events.Poll(false);
            REQUIRE(retained.HasValue());
            CHECK(retained.Value().loss == NativeSessionEventLoss::Instance);
            CHECK(f.script.polls == polled);
        }

        TEST_CASE("OpenXR native loss results become terminal observations without reporting native progress", "[xr][native][events]") {
            EventFixture f;
            f.script.Push(XR_SESSION_STATE_READY);
            bool wantsPlay = true;
            auto reason = NativeSessionEventLoss::Session;
            SECTION("poll reports instance loss") {
                f.script.pollResult = XR_ERROR_INSTANCE_LOST;
                reason = NativeSessionEventLoss::Instance;
            }
            SECTION("begin reports a pending session loss") {
                f.script.beginResult = XR_SESSION_LOSS_PENDING;
            }
            SECTION("request exit reports session loss") {
                REQUIRE(f.events.Poll(true).HasValue());
                f.script.exitResult = XR_ERROR_SESSION_LOST;
                wantsPlay = false;
            }
            SECTION("end reports a pending session loss") {
                REQUIRE(f.events.Poll(true).HasValue());
                f.script.Push(XR_SESSION_STATE_STOPPING);
                f.script.endResult = XR_SESSION_LOSS_PENDING;
            }
            const auto observed = f.events.Poll(wantsPlay);
            REQUIRE(observed.HasValue());
            CHECK(observed.Value().loss == reason);
            CHECK(f.sessions.Snapshot().state == XRSessionState::Lost);
            CHECK_FALSE(f.sessions.Snapshot().admitsFrames);
            CHECK_FALSE(f.sessions.Snapshot().admitsActions);
            CHECK(f.events.Running() == f.script.running);
            CHECK(f.native.script.liveSessions == 1);
        }
    }  // namespace
}  // namespace Horo::Tests::OpenXR
