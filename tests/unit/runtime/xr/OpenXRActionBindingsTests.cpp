#include "OpenXRActionBindings.h"
#include "support/OpenXRActionBindingTestSupport.h"

#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <format>
#include <new>
#include <stdexcept>

namespace {
    using namespace Horo;
    using namespace Horo::XR;
    using namespace Horo::XR::OpenXRInternal;
    using namespace Horo::Tests::OpenXR;

    using namespace Horo::Tests::OpenXRAction;

    struct Neutralizer final : IXRBindingNeutralizer {
        unsigned calls{};

        void Neutralize(const XRSessionId &, std::uint64_t) noexcept override {
            ++calls;
        }
    };

    TEST_CASE("OpenXR action ownership creates suggests attaches synchronizes and retires deterministically", "[xr][openxr][actions]") {
        ActionFixture fixture;
        REQUIRE(fixture.Create().HasValue());
        REQUIRE(fixture.script.liveSets == 1);
        REQUIRE(fixture.script.liveActions == 1);
        REQUIRE(fixture.script.suggestions == 2);
        REQUIRE(fixture.script.attaches == 1);
        REQUIRE(fixture.owner.Sync(fixture.session.Request().candidate).HasValue());
        REQUIRE(fixture.script.syncs == 1);
        REQUIRE(fixture.owner.Close().HasValue());
        REQUIRE(fixture.owner.Close().HasValue());
        REQUIRE(fixture.script.liveSets == 0);
        REQUIRE(fixture.script.liveActions == 0);
        REQUIRE(fixture.owner.Sync(fixture.session.Request().candidate).HasError());
        REQUIRE(fixture.Create().HasError());  // OpenXR permits only one attachment per native session.
    }

    TEST_CASE("OpenXR active profile changes join the Input neutral boundary without exposing native paths", "[xr][openxr][actions]") {
        ActionFixture fixture;
        REQUIRE(fixture.Create().HasValue());
        Neutralizer neutralizer;
        XRActionBindingCoordinator coordinator{fixture.session.Request().candidate, neutralizer};
        fixture.script.currentProfiles[0] = fixture.script.Find("/interaction_profiles/oculus/touch_controller");
        auto profiles = fixture.owner.Profiles(fixture.session.Request().candidate);
        REQUIRE(profiles.HasValue());
        REQUIRE(profiles.Value()[0].profile == XRInteractionProfileId{2});
        REQUIRE(coordinator
                    .Update(fixture.session.Request().candidate, {1, fixture.actions, fixture.suggestions, {}, {1}, fixture.registered},
                            fixture.controls, profiles.Value())
                    .HasValue());
        fixture.script.currentProfiles[0] = 9999;
        profiles = fixture.owner.Profiles(fixture.session.Request().candidate);
        REQUIRE(profiles.Value()[0].profile == XRInteractionProfileId{});
        REQUIRE(coordinator
                    .Update(fixture.session.Request().candidate, {1, fixture.actions, fixture.suggestions, {}, {1}, fixture.registered},
                            fixture.controls, profiles.Value())
                    .HasValue());
        REQUIRE(neutralizer.calls == 1);
        REQUIRE(coordinator.Current()->bindings[0].fallback);
        coordinator.Shutdown();
        REQUIRE(neutralizer.calls == 2);
        REQUIRE(fixture.owner.Close().HasValue());
    }

    TEST_CASE("OpenXR native action preparation rolls back every failed phase before publication", "[xr][openxr][actions]") {
        ActionFixture fixture;
        SECTION("set creation") {
            fixture.session.script.fail = "create-set";
        }
        SECTION("action creation") {
            fixture.session.script.fail = "create-action";
        }
        SECTION("suggestion") {
            fixture.session.script.fail = "suggest";
        }
        SECTION("attachment") {
            fixture.session.script.fail = "attach";
        }
        REQUIRE(fixture.Create().HasError());
        REQUIRE(fixture.script.liveSets == 0);
        REQUIRE(fixture.script.liveActions == 0);
        REQUIRE(fixture.owner.Profiles(fixture.session.Request().candidate).HasError());
        REQUIRE(fixture.owner.Close().HasValue());
    }

    TEST_CASE("OpenXR requires confirmed dispatch, paths and scalar action creation before attachment", "[xr][openxr][actions]") {
        ActionFixture fixture;
        fixture.session.script.failureResult = XR_TIMEOUT_EXPIRED;
        SECTION("resolver returns an unconfirmed function pointer") {
            fixture.session.script.malformedDispatch = "xrCreateAction";
        }
        SECTION("creation returns an unconfirmed set handle") {
            fixture.session.script.fail = "create-set";
        }
        SECTION("creation returns an unconfirmed scalar action handle") {
            fixture.session.script.fail = "create-action";
        }
        SECTION("resolution returns an unconfirmed controller route") {
            fixture.script.unconfirmedPath = "/user/hand/left";
        }
        SECTION("resolution returns an unconfirmed interaction profile") {
            fixture.script.unconfirmedPath = fixture.profilePaths.front().path;
        }
        SECTION("resolution returns an unconfirmed scalar component") {
            fixture.script.unconfirmedPath = fixture.controlPaths.front().path;
        }
        const auto refused = fixture.Create();
        REQUIRE(refused.HasError());
        CHECK(refused.ErrorValue().message.ends_with(std::to_string(static_cast<std::int32_t>(XR_TIMEOUT_EXPIRED))));
        CHECK(fixture.script.suggestions == 0);
        CHECK(fixture.script.attaches == 0);
        CHECK(fixture.script.liveActions == 0);
        CHECK(fixture.script.liveSets == 0);
        REQUIRE(fixture.owner.Close().HasValue());
    }

    TEST_CASE("OpenXR rejects aliased controller and profile paths before suggesting bindings", "[xr][openxr][actions]") {
        ActionFixture fixture;
        auto &paths = fixture.script.paths;
        SECTION("both controllers resolve to one path") {
            paths.emplace_back("/user/hand/left", 91);
            paths.emplace_back("/user/hand/right", 91);
        }
        SECTION("two interaction profiles resolve to one path") {
            paths.emplace_back(fixture.profilePaths[0].path, 91);
            paths.emplace_back(fixture.profilePaths[1].path, 91);
        }
        SECTION("a profile resolves to a controller path") {
            paths.emplace_back("/user/hand/right", 91);
            paths.emplace_back(fixture.profilePaths[1].path, 91);
        }
        const auto rejected = fixture.Create();
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == XRErrors::OperationIncompatible.code.Value());
        CHECK(fixture.script.suggestions == 0);
        CHECK(fixture.script.attaches == 0);
        CHECK(fixture.script.liveActions == 0);
        CHECK(fixture.script.liveSets == 0);
        paths.clear();
        REQUIRE(fixture.Create().HasValue());
        CHECK(fixture.script.attaches == 1);
        REQUIRE(fixture.owner.Close().HasValue());
    }

    TEST_CASE("OpenXR does not attach action sets after an unconfirmed binding suggestion", "[xr][openxr][actions]") {
        ActionFixture fixture;
        fixture.session.script.fail = "suggest";
        fixture.session.script.failureResult = XR_TIMEOUT_EXPIRED;
        CHECK(fixture.Create().HasError());
        CHECK(fixture.script.suggestions == 1);
        CHECK(fixture.script.attaches == 0);
        CHECK(fixture.script.liveSets == 0);
        CHECK(fixture.script.liveActions == 0);
        CHECK(fixture.owner.Profiles(fixture.session.Request().candidate).HasError());
        REQUIRE(fixture.owner.Close().HasValue());
    }

    TEST_CASE("OpenXR rejects invalid paths missing dispatch stale generations and unfocused synchronization", "[xr][openxr][actions]") {
        ActionFixture fixture;
        SECTION("wrong-hand component path") {
            fixture.controlPaths[0].path = "/user/hand/right/input/select/click";
            REQUIRE(fixture.Create().HasError());
            REQUIRE(fixture.script.liveSets == 0);
        }
        SECTION("missing destroy dispatch") {
            fixture.session.script.absent = "xrDestroyAction";
            REQUIRE(fixture.Create().HasError());
            REQUIRE(fixture.script.liveSets == 0);
        }
        SECTION("stale generation") {
            REQUIRE(fixture.Create().HasValue());
            auto stale = fixture.session.Request().candidate;
            ++stale.slot.generation;
            REQUIRE(fixture.owner.Sync(stale).HasError());
            REQUIRE(fixture.script.syncs == 0);
        }
        SECTION("focus loss is unavailable, never success") {
            REQUIRE(fixture.Create().HasValue());
            fixture.session.script.fail = "sync";
            fixture.session.script.failureResult = XR_SESSION_NOT_FOCUSED;
            REQUIRE(fixture.owner.Sync(fixture.session.Request().candidate).HasError());
        }
    }

    TEST_CASE("OpenXR action callback exceptions roll back acquired ownership before returning or propagating", "[xr][native][lifecycle]") {
        ActionFixture fixture;
        SECTION("supported format errors become typed preparation failure") {
            fixture.script.throwFormat = true;
            const auto result = fixture.Create();
            REQUIRE(result.HasError());
            REQUIRE(result.ErrorValue().code.Value() == "xr.operation.unavailable");
        }
        SECTION("supported allocation errors become typed preparation failure") {
            fixture.script.throwAllocation = true;
            const auto result = fixture.Create();
            REQUIRE(result.HasError());
            REQUIRE(result.ErrorValue().code.Value() == "xr.operation.unavailable");
        }
        SECTION("unrelated runtime exceptions preserve type and message") {
            fixture.script.throwRuntime = true;
            REQUIRE_THROWS_MATCHES(fixture.Create(), std::runtime_error,
                                   Catch::Matchers::Message("unsupported scripted runtime exception"));
        }
        SECTION("unsupported standard exceptions preserve type and message") {
            fixture.script.throwUnsupportedStandard = true;
            REQUIRE_THROWS_MATCHES(fixture.Create(), std::logic_error,
                                   Catch::Matchers::Message("unsupported scripted preparation exception"));
        }
        SECTION("foreign callback exceptions preserve their original identity") {
            fixture.script.throwForeign = true;
            REQUIRE_THROWS_AS(fixture.Create(), std::uint32_t);
        }
        REQUIRE(fixture.script.liveActions == 0);
        REQUIRE(fixture.script.liveSets == 0);
        REQUIRE(fixture.script.attaches == 0);
        const auto sync = fixture.owner.Sync(fixture.session.Request().candidate);
        REQUIRE(sync.HasError());
        REQUIRE(sync.ErrorValue().code.Value() == "xr.operation.unavailable");
    }

    TEST_CASE("OpenXR failed action retirement closes admission and retains handles for explicit retry", "[xr][openxr][actions]") {
        ActionFixture fixture;
        REQUIRE(fixture.Create().HasValue());
        fixture.session.script.failureResult = GENERATE(XR_ERROR_RUNTIME_FAILURE, XR_TIMEOUT_EXPIRED);
        SECTION("An action failure retains the action and its parent") {
            fixture.session.script.fail = "destroy-action";
            REQUIRE(fixture.owner.Close().HasError());
            REQUIRE(fixture.script.liveActions == 1);
            REQUIRE(fixture.script.liveSets == 1);
        }
        SECTION("A set failure does not resurrect its already retired action") {
            fixture.session.script.fail = "destroy-set";
            REQUIRE(fixture.owner.Close().HasError());
            REQUIRE(fixture.script.liveActions == 0);
            REQUIRE(fixture.script.liveSets == 1);
        }
        REQUIRE(fixture.owner.Sync(fixture.session.Request().candidate).HasError());
        fixture.session.script.fail = {};
        REQUIRE(fixture.owner.Close().HasValue());
        REQUIRE(fixture.script.liveActions == 0);
        REQUIRE(fixture.script.liveSets == 0);
    }

    TEST_CASE("OpenXR foreign preparation exceptions preserve retryable retirement failure", "[xr][native][lifecycle]") {
        ActionFixture fixture;
        fixture.script.throwForeign = true;
        fixture.session.script.fail = "destroy-action";
        REQUIRE_THROWS_AS(fixture.Create(), std::uint32_t);
        REQUIRE(fixture.script.liveActions == 1);
        REQUIRE(fixture.script.liveSets == 1);
        REQUIRE(fixture.script.attaches == 0);
        REQUIRE(fixture.owner.Sync(fixture.session.Request().candidate).HasError());
        fixture.session.script.fail = {};
        REQUIRE(fixture.owner.Close().HasValue());
        REQUIRE(fixture.script.liveActions == 0);
        REQUIRE(fixture.script.liveSets == 0);
    }

    constexpr NativeHapticActionPath LeftVibration{{1},
                                                   {1},
                                                   XRTrackedDeviceRole::LeftController,
                                                   "/user/hand/left/output/haptic",
                                                   "Vibration"};
    constexpr NativeHapticVibration Pulse{0.5F, Duration::FromNanoseconds(40'000'000)};

    TEST_CASE("OpenXR validates localized UTF-8 before creating action sets or actions", "[xr][openxr][actions][haptics]") {
        ActionFixture fixture;
        constexpr std::string_view truncated{"Se\xC3"};
        std::array labels{NativeActionLabel{Input::ActionId{"select"}, "Select"}};
        std::array sets{NativeActionSetLabel{{1}, "Gameplay"}};
        std::array haptics{LeftVibration};
        const std::array poses{NativePoseActionPath{{1},
                                                    {1},
                                                    XRTrackedDeviceRole::LeftController,
                                                    XRTrackedPoseKind::Grip,
                                                    "/user/hand/left/input/grip/pose",
                                                    truncated}};
        const XRActionBindingSchema schema{1, fixture.actions, fixture.suggestions, {}, {1}, fixture.registered};
        NativeActionBindingRequest request{&ActionScript::GetProc, schema,        fixture.controls, {}, fixture.profilePaths,
                                           fixture.controlPaths,   {labels, sets}};
        SECTION("scalar action") {
            labels.front().label = truncated;
        }
        SECTION("action set") {
            sets.front().label = truncated;
        }
        SECTION("vibration output") {
            haptics.front().label = truncated;
            request.hapticPaths = haptics;
        }
        SECTION("tracked pose") {
            request.tracking = NativeTrackingSpaceRequest{.origin = XRWorldOriginRevision::Create(1).Value()};
            request.posePaths = poses;
        }
        const auto session = fixture.session.Request().candidate;
        const auto rejected = fixture.owner.Create(session, request);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == XRErrors::OperationInvalid.code.Value());
        CHECK(fixture.script.paths.empty());
        CHECK(fixture.script.actionNames.empty());
        CHECK(fixture.script.attaches == 0);

        request.posePaths = {};
        request.tracking.reset();
        request.hapticPaths = {};
        sets.front().label = "Gameplay";
        fixture.script.firstScalarLabel = "Se\xC3\xA7";
        labels.front().label = fixture.script.firstScalarLabel;
        REQUIRE(fixture.owner.Create(session, request).HasValue());
        CHECK(fixture.script.attaches == 1);
        REQUIRE(fixture.owner.Close().HasValue());
    }

    TEST_CASE("OpenXR resolves SteamVR controller input and haptics through the active profile", "[xr][openxr][actions][haptics]") {
        ActionFixture fixture;
        SECTION("Valve Index controller") {
            fixture.profilePaths[1].path = "/interaction_profiles/valve/index_controller";
            fixture.controlPaths[1].path = "/user/hand/left/input/a/click";
        }
        SECTION("Vive controller") {
            fixture.profilePaths[1].path = "/interaction_profiles/htc/vive_controller";
            fixture.controlPaths[1].path = "/user/hand/left/input/trackpad/click";
        }
        auto vibration = LeftVibration;
        vibration.profile = XRInteractionProfileId{2};
        const std::array catalog{vibration};
        REQUIRE(fixture.Create(catalog).HasValue());
        const auto session = fixture.session.Request().candidate;
        const auto profile = fixture.script.Find(fixture.profilePaths[1].path);
        fixture.script.currentProfiles[0] = profile;
        const auto profiles = fixture.owner.Profiles(session);
        REQUIRE(profiles.HasValue());
        REQUIRE(profiles.Value()[0].profile == vibration.profile);
        const auto plan = ResolveXRActionBindings({1, fixture.actions, fixture.suggestions, {}, {1}, fixture.registered}, fixture.controls,
                                                  profiles.Value());
        REQUIRE(plan.HasValue());
        REQUIRE(plan.Value().bindings.size() == 1);
        CHECK_FALSE(plan.Value().bindings[0].fallback);

        auto &native = fixture.script.haptic;
        CHECK(native.suggestedProfile == profile);
        native.boundCount = 1;
        REQUIRE(fixture.owner.ApplyHaptic(session, vibration.role, Pulse).HasValue());
        CHECK(native.applies == 1);
        REQUIRE(fixture.owner.Close().HasValue());
    }

    TEST_CASE("OpenXR submits a bounded baseline pulse through the exact bound controller action", "[xr][openxr][haptics]") {
        ActionFixture fixture;
        const std::array catalog{LeftVibration};
        REQUIRE(fixture.Create(catalog).HasValue());
        auto &native = fixture.script.haptic;
        CHECK(fixture.script.liveActions == 2);
        CHECK(fixture.script.attaches == 1);
        CHECK(native.routes[0].hand == fixture.script.Find("/user/hand/left"));
        CHECK(native.routes[0].source == fixture.script.Find("/user/hand/left/output/haptic"));
        CHECK(native.suggestedProfile == fixture.script.Find("/interaction_profiles/khr/simple_controller"));
        fixture.script.currentProfiles[0] = native.suggestedProfile;
        native.boundCount = 1;
        const auto session = fixture.session.Request().candidate;
        REQUIRE(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasValue());
        CHECK(native.applies == 1);
        CHECK(native.vibration.duration == Pulse.duration.ToNanoseconds());
        CHECK(native.vibration.amplitude == Pulse.amplitude);
        CHECK(native.vibration.frequency == XR_FREQUENCY_UNSPECIFIED);

        // Cancellation targets the original native action even after the profile is removed.
        fixture.script.currentProfiles[0] = XR_NULL_PATH;
        REQUIRE(fixture.owner.StopHaptic(session, LeftVibration.role).HasValue());
        REQUIRE(fixture.owner.StopHaptic(session, LeftVibration.role).HasValue());
        CHECK(native.stops == 1);
        REQUIRE(fixture.owner.Close().HasValue());
        CHECK(fixture.script.liveActions == 0);
        CHECK(fixture.script.liveSets == 0);
    }

    TEST_CASE("OpenXR refuses malformed stale or unsupported vibration without submitting", "[xr][openxr][haptics]") {
        ActionFixture fixture;
        auto &native = fixture.script.haptic;
        const auto session = fixture.session.Request().candidate;
        auto route = LeftVibration;
        SECTION("malformed native output route") {
            route.path = "/user/hand/right/output/haptic";
            CHECK(fixture.Create(std::span{&route, 1}).HasError());
            CHECK(fixture.script.liveActions == 0);
            CHECK(fixture.script.attaches == 0);
        }
        SECTION("missing optional dispatch changes neither action sets nor baseline installation") {
            fixture.session.script.absent = "xrStopHapticFeedback";
            CHECK(fixture.Create(std::span{&route, 1}).HasError());
            CHECK(fixture.script.liveActions == 0);
            REQUIRE(fixture.Create().HasValue());
            const auto unsupported = fixture.owner.ApplyHaptic(session, route.role, Pulse);
            REQUIRE(unsupported.HasError());
            CHECK(unsupported.ErrorValue().code.Value() == XRErrors::OperationUnsupported.code.Value());
        }
        SECTION("a valid catalog rejects foreign sessions profiles sources and amplitudes") {
            REQUIRE(fixture.Create(std::span{&route, 1}).HasValue());
            const auto expected = [&](const auto &result, const auto &error) {
                REQUIRE(result.HasError());
                CHECK(result.ErrorValue().code.Value() == error.code.Value());
            };
            auto stale = session;
            ++stale.slot.generation;
            expected(fixture.owner.ApplyHaptic(stale, route.role, Pulse), XRErrors::IdentityStale);
            expected(fixture.owner.ApplyHaptic(session, route.role, {std::numeric_limits<float>::quiet_NaN(), Pulse.duration}),
                     XRErrors::OperationInvalid);
            expected(fixture.owner.ApplyHaptic(session, route.role, {1.0F, Duration{}}), XRErrors::OperationInvalid);
            fixture.script.currentProfiles[0] = fixture.script.Find("/interaction_profiles/oculus/touch_controller");
            expected(fixture.owner.ApplyHaptic(session, route.role, Pulse), XRErrors::OperationUnsupported);
            fixture.script.currentProfiles[0] = native.suggestedProfile;
            expected(fixture.owner.ApplyHaptic(session, route.role, Pulse), XRErrors::OperationUnsupported);
            native.boundCount = 2;
            expected(fixture.owner.ApplyHaptic(session, route.role, Pulse), XRErrors::CapacityExceeded);
        }
        SECTION("a malformed profile observation cannot authorize native output") {
            REQUIRE(fixture.Create(std::span{&route, 1}).HasValue());
            fixture.script.currentProfiles[0] = native.suggestedProfile;
            native.boundCount = 1;
            fixture.script.profileStateType = XR_TYPE_UNKNOWN;
            const auto rejected = fixture.owner.ApplyHaptic(session, route.role, Pulse);
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == XRErrors::OperationInvalid.code.Value());
        }
        CHECK(native.applies == 0);
        REQUIRE(fixture.owner.Close().HasValue());
    }

    TEST_CASE("OpenXR distinguishes focus refusal and retires a submitted output before native action destruction",
              "[xr][openxr][haptics]") {
        ActionFixture fixture;
        const std::array catalog{LeftVibration};
        REQUIRE(fixture.Create(catalog).HasValue());
        auto &native = fixture.script.haptic;
        fixture.script.currentProfiles[0] = native.suggestedProfile;
        native.boundCount = 1;
        const auto session = fixture.session.Request().candidate;
        native.applyResult = XR_SESSION_NOT_FOCUSED;
        CHECK(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasError());
        REQUIRE(fixture.owner.StopHaptic(session, LeftVibration.role).HasValue());
        CHECK(native.stops == 0);
        native.applyResult = XR_SUCCESS;
        REQUIRE(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasValue());
        native.stopResult = XR_SESSION_NOT_FOCUSED;
        CHECK(fixture.owner.StopHaptic(session, LeftVibration.role).HasError());
        CHECK(native.stops == 1);
        native.stopResult = XR_ERROR_RUNTIME_FAILURE;
        CHECK(fixture.owner.Close().HasError());
        CHECK(native.stops == 2);
        CHECK(fixture.script.liveActions == 2);
        CHECK(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasError());
        native.stopResult = XR_SUCCESS;
        fixture.session.script.fail = "destroy-action";
        fixture.session.script.failureResult = XR_TIMEOUT_EXPIRED;
        CHECK(fixture.owner.Close().HasError());
        CHECK(native.stops == 3);
        CHECK(fixture.script.liveActions == 2);
        fixture.session.script.fail = {};
        REQUIRE(fixture.owner.Close().HasValue());
        CHECK(native.stops == 3);
        CHECK(fixture.script.liveActions == 0);
        const auto &calls = fixture.session.script.calls;
        CHECK(std::ranges::find(calls, "stop-vibration") < std::ranges::find(calls, "destroy-action"));
    }

    TEST_CASE("OpenXR cancellation retries when focus returns and does not admit replacement output before stop", "[xr][openxr][haptics]") {
        ActionFixture fixture;
        const std::array catalog{LeftVibration};
        REQUIRE(fixture.Create(catalog).HasValue());
        auto &native = fixture.script.haptic;
        fixture.script.currentProfiles[0] = native.suggestedProfile;
        native.boundCount = 1;
        const auto session = fixture.session.Request().candidate;
        REQUIRE(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasValue());

        fixture.owner.RequestHapticCancellation(XRTrackedDeviceRole::RightController);
        REQUIRE(fixture.owner.ProgressHapticCancellation(session).HasValue());
        CHECK(native.stops == 0);

        fixture.owner.RequestHapticCancellation(LeftVibration.role);
        CHECK(native.stops == 0);
        native.stopResult = XR_SESSION_NOT_FOCUSED;
        REQUIRE(fixture.owner.ProgressHapticCancellation(session).HasValue());
        CHECK(native.stops == 1);
        CHECK(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasError());
        CHECK(native.applies == 1);

        native.stopResult = XR_SUCCESS;
        REQUIRE(fixture.owner.ProgressHapticCancellation(session).HasValue());
        CHECK(native.stops == 2);
        REQUIRE(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasValue());
        REQUIRE(fixture.owner.Close().HasValue());
        CHECK(native.stops == 3);
    }

    TEST_CASE("OpenXR attempts to stop both hands when one vibration route fails", "[xr][openxr][haptics]") {
        ActionFixture fixture;
        auto right = LeftVibration;
        right.role = XRTrackedDeviceRole::RightController;
        right.path = "/user/hand/right/output/haptic";
        const std::array catalog{LeftVibration, right};
        REQUIRE(fixture.Create(catalog).HasValue());
        auto &native = fixture.script.haptic;
        fixture.script.currentProfiles.fill(native.suggestedProfile);
        native.boundCount = 1;
        const auto session = fixture.session.Request().candidate;
        REQUIRE(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasValue());
        REQUIRE(fixture.owner.ApplyHaptic(session, right.role, Pulse).HasValue());

        std::vector<XrPath> attempts;
        const auto leftHand = native.routes[0].hand;
        const auto rightHand = native.routes[1].hand;
        native.onStop = [&](const XrPath hand) {
            attempts.push_back(hand);
            return hand == leftHand ? XR_ERROR_RUNTIME_FAILURE : XR_SUCCESS;
        };
        SECTION("focus cancellation leaves only the failed hand pending") {
            fixture.owner.RequestHapticCancellation();
            CHECK(fixture.owner.ProgressHapticCancellation(session).HasError());
            CHECK(attempts == std::vector{leftHand, rightHand});
            CHECK(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasError());
        }
        SECTION("shutdown attempts both stops before preserving the unresolved actions") {
            CHECK(fixture.owner.Close().HasError());
            CHECK(attempts == std::vector{leftHand, rightHand});
            CHECK(fixture.script.liveActions == 3);
        }
        native.onStop = {};
        REQUIRE(fixture.owner.Close().HasValue());
        CHECK(native.stops == 3);
        CHECK(fixture.script.liveActions == 0);
    }

    TEST_CASE("OpenXR retires an active pulse when its controller binding disappears", "[xr][openxr][haptics]") {
        ActionFixture fixture;
        auto right = LeftVibration;
        right.role = XRTrackedDeviceRole::RightController;
        right.path = "/user/hand/right/output/haptic";
        const std::array catalog{LeftVibration, right};
        REQUIRE(fixture.Create(catalog).HasValue());
        auto &native = fixture.script.haptic;
        fixture.script.currentProfiles.fill(native.suggestedProfile);
        native.boundCount = 1;
        const auto session = fixture.session.Request().candidate;
        REQUIRE(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasValue());
        REQUIRE(fixture.owner.ApplyHaptic(session, right.role, Pulse).HasValue());

        auto expectedApplies = native.applies;
        SECTION("controller profile removed") {
            fixture.script.currentProfiles[0] = XR_NULL_PATH;
        }
        SECTION("controller output unbound") {
            native.boundCount = 0;
        }
        SECTION("the route disappears after enumeration at native submission") {
            native.applyResult = XR_ERROR_PATH_UNSUPPORTED;
            ++expectedApplies;
        }
        const auto lost = fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse);
        REQUIRE(lost.HasError());
        CHECK(lost.ErrorValue().code.Value() == XRErrors::OperationUnsupported.code.Value());
        fixture.script.currentProfiles[0] = native.suggestedProfile;
        native.boundCount = 1;
        native.applyResult = XR_SUCCESS;
        CHECK(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasError());
        CHECK(native.applies == expectedApplies);
        REQUIRE(fixture.owner.ApplyHaptic(session, right.role, Pulse).HasValue());
        REQUIRE(fixture.owner.ProgressHapticCancellation(session).HasValue());
        CHECK(native.stops == 1);
        REQUIRE(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasValue());
        REQUIRE(fixture.owner.Close().HasValue());
    }

    TEST_CASE("OpenXR native haptic focus refusal fences both pending effects before the lifecycle event", "[xr][openxr][haptics]") {
        std::vector<XrPath> attempted;
        ActionFixture fixture;
        auto right = LeftVibration;
        right.role = XRTrackedDeviceRole::RightController;
        right.path = "/user/hand/right/output/haptic";
        const std::array catalog{LeftVibration, right};
        REQUIRE(fixture.Create(catalog).HasValue());
        auto &native = fixture.script.haptic;
        fixture.script.currentProfiles.fill(native.suggestedProfile);
        native.boundCount = 1;
        const auto session = fixture.session.Request().candidate;
        REQUIRE(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasValue());
        REQUIRE(fixture.owner.ApplyHaptic(session, right.role, Pulse).HasValue());

        const auto checkFocusRefusal = [](const Result<void> &refused) {
            REQUIRE(refused.HasError());
            CHECK(refused.ErrorValue().code.Value() == XRErrors::OperationUnavailable.code.Value());
            CHECK(refused.ErrorValue().message.find(std::to_string(XR_SESSION_NOT_FOCUSED)) != std::string::npos);
        };
        SECTION("Apply detects lost focus while both previous effects are owned") {
            native.applyResult = XR_SESSION_NOT_FOCUSED;
            checkFocusRefusal(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse));
            native.applyResult = XR_SUCCESS;
        }
        SECTION("Stop detects lost focus while the other effect is also owned") {
            native.stopResult = XR_SESSION_NOT_FOCUSED;
            checkFocusRefusal(fixture.owner.StopHaptic(session, LeftVibration.role));
            native.stopResult = XR_SUCCESS;
        }
        const auto priorApplies = native.applies;
        CHECK(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasError());
        CHECK(fixture.owner.ApplyHaptic(session, right.role, Pulse).HasError());
        CHECK(native.applies == priorApplies);

        native.onStop = [&attempted](XrPath hand) {
            attempted.push_back(hand);
            return XR_SESSION_NOT_FOCUSED;
        };
        REQUIRE(fixture.owner.ProgressHapticCancellation(session).HasValue());
        const std::vector expected{native.routes[0].hand, native.routes[1].hand};
        CHECK(attempted == expected);
        CHECK(fixture.owner.ApplyHaptic(session, right.role, Pulse).HasError());
        CHECK(native.applies == priorApplies);

        attempted.clear();
        native.onStop = [&attempted](XrPath hand) {
            attempted.push_back(hand);
            return XR_SUCCESS;
        };
        REQUIRE(fixture.owner.ProgressHapticCancellation(session).HasValue());
        CHECK(attempted == expected);
        REQUIRE(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasValue());
        REQUIRE(fixture.owner.ApplyHaptic(session, right.role, Pulse).HasValue());
        REQUIRE(fixture.owner.Close().HasValue());
    }

    TEST_CASE("OpenXR native refusal does not invent a stop for an unsubmitted effect", "[xr][openxr][haptics]") {
        std::vector<XrPath> stopped;
        ActionFixture fixture;
        auto right = LeftVibration;
        right.role = XRTrackedDeviceRole::RightController;
        right.path = "/user/hand/right/output/haptic";
        const std::array catalog{LeftVibration, right};
        REQUIRE(fixture.Create(catalog).HasValue());
        auto &native = fixture.script.haptic;
        fixture.script.currentProfiles.fill(native.suggestedProfile);
        native.boundCount = 1;
        const auto session = fixture.session.Request().candidate;
        const auto otherEffect = GENERATE(false, true);
        if (otherEffect)
            REQUIRE(fixture.owner.ApplyHaptic(session, right.role, Pulse).HasValue());

        const auto refusal = GENERATE(XR_SESSION_NOT_FOCUSED, XR_ERROR_PATH_UNSUPPORTED);
        native.applyResult = refusal;
        REQUIRE(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasError());
        native.applyResult = XR_SUCCESS;
        // The rejected pulse owns nothing, so this hand can use its real route without waiting for a synthetic stop.
        REQUIRE(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasValue());
        native.onStop = [&stopped](XrPath hand) {
            stopped.push_back(hand);
            return XR_SUCCESS;
        };
        REQUIRE(fixture.owner.ProgressHapticCancellation(session).HasValue());
        const bool stopOther = otherEffect && refusal == XR_SESSION_NOT_FOCUSED;
        CHECK(stopped == (stopOther ? std::vector{native.routes[1].hand} : std::vector<XrPath>{}));
        REQUIRE(fixture.owner.Close().HasValue());
    }

    TEST_CASE("OpenXR haptic session loss fences output before the lifecycle event arrives", "[xr][openxr][haptics]") {
        ActionFixture fixture;
        const std::array catalog{LeftVibration};
        REQUIRE(fixture.Create(catalog).HasValue());
        auto &native = fixture.script.haptic;
        fixture.script.currentProfiles[0] = native.suggestedProfile;
        native.boundCount = 1;
        const auto session = fixture.session.Request().candidate;
        unsigned expectedApplies{};
        SECTION("bound source discovery reports session loss") {
            native.boundResult = XR_SESSION_LOSS_PENDING;
            CHECK(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasError());
            native.boundResult = XR_SUCCESS;
        }
        SECTION("an uncertain submission may need a native stop") {
            native.applyResult = XR_SESSION_LOSS_PENDING;
            CHECK(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasError());
            native.applyResult = XR_SUCCESS;
            expectedApplies = 1;
            REQUIRE(fixture.owner.ProgressHapticCancellation(session).HasValue());
            CHECK(native.stops == 1);
        }
        SECTION("a lost session cannot resume after a retried stop") {
            REQUIRE(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasValue());
            expectedApplies = 1;
            native.stopResult = XR_ERROR_SESSION_LOST;
            CHECK(fixture.owner.StopHaptic(session, LeftVibration.role).HasError());
            native.stopResult = XR_SUCCESS;
            REQUIRE(fixture.owner.ProgressHapticCancellation(session).HasValue());
            CHECK(native.stops == 2);
        }
        CHECK(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasError());
        CHECK(native.applies == expectedApplies);
        REQUIRE(fixture.owner.Close().HasValue());
    }

    TEST_CASE("OpenXR haptic admission observes cancellation throughout host validation", "[xr][openxr][haptics]") {
        ActionFixture fixture;
        const std::array catalog{LeftVibration};
        REQUIRE(fixture.Create(catalog).HasValue());
        auto &native = fixture.script.haptic;
        fixture.script.currentProfiles[0] = native.suggestedProfile;
        native.boundCount = 1;
        const auto session = fixture.session.Request().candidate;
        unsigned expectedApplies = 1;
        SECTION("cancellation during the initial session check prevents submission") {
            expectedApplies = 0;
            fixture.session.fence.onValidate = [&] {
                fixture.owner.RequestHapticCancellation(LeftVibration.role);
            };
        }
        SECTION("cancellation during final validation prevents acknowledgement") {
            fixture.session.fence.onValidate = [&] {
                if (native.applies)
                    fixture.owner.RequestHapticCancellation(LeftVibration.role);
            };
        }
        SECTION("stale owner after submission leaves a stop obligation") {
            native.onApply = [&] {
                fixture.session.script.stale = true;
            };
        }
        CHECK(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasError());
        CHECK(native.applies == expectedApplies);
        fixture.session.fence.onValidate = {};
        fixture.session.script.stale = false;
        native.onApply = {};
        if (expectedApplies)
            CHECK(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasError());
        CHECK(native.applies == expectedApplies);
        REQUIRE(fixture.owner.ProgressHapticCancellation(session).HasValue());
        CHECK(native.stops == expectedApplies);
        REQUIRE(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasValue());
        REQUIRE(fixture.owner.Close().HasValue());
        CHECK(native.stops == expectedApplies + 1);
    }

    TEST_CASE("OpenXR revocation inside native output cannot acknowledge an expired owner", "[xr][openxr][haptics]") {
        ActionFixture fixture;
        const std::array catalog{LeftVibration};
        REQUIRE(fixture.Create(catalog).HasValue());
        auto &native = fixture.script.haptic;
        fixture.script.currentProfiles[0] = native.suggestedProfile;
        native.boundCount = 1;
        native.revokeOnApply = &fixture.owner;
        const auto session = fixture.session.Request().candidate;
        CHECK(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasError());
        CHECK(native.applies == 1);
        CHECK(native.stops == 0);
        REQUIRE(fixture.owner.ProgressHapticCancellation(session).HasValue());
        CHECK(native.stops == 1);
        REQUIRE(fixture.owner.Close().HasValue());
        CHECK(native.stops == 1);
    }

    TEST_CASE("OpenXR retains a stop obligation for an unconfirmed positive vibration result", "[xr][openxr][haptics]") {
        ActionFixture fixture;
        const std::array catalog{LeftVibration};
        REQUIRE(fixture.Create(catalog).HasValue());
        auto &native = fixture.script.haptic;
        fixture.script.currentProfiles[0] = native.suggestedProfile;
        native.boundCount = 1;
        const auto session = fixture.session.Request().candidate;
        native.applyResult = XR_TIMEOUT_EXPIRED;
        const auto unconfirmed = fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse);
        REQUIRE(unconfirmed.HasError());
        CHECK(unconfirmed.ErrorValue().code.Value() == XRErrors::OperationUnavailable.code.Value());

        native.applyResult = XR_SUCCESS;
        CHECK(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasError());
        CHECK(native.applies == 1);
        native.stopResult = XR_TIMEOUT_EXPIRED;
        CHECK(fixture.owner.ProgressHapticCancellation(session).HasError());
        CHECK(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasError());
        CHECK(native.applies == 1);

        native.stopResult = XR_SUCCESS;
        REQUIRE(fixture.owner.ProgressHapticCancellation(session).HasValue());
        CHECK(native.stops == 2);
        REQUIRE(fixture.owner.ApplyHaptic(session, LeftVibration.role, Pulse).HasValue());
        REQUIRE(fixture.owner.Close().HasValue());
        CHECK(native.stops == 3);
    }
}  // namespace
