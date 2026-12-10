#include "Horo/Editor/Localization/LocalizationService.h"
#include "Horo/Editor/Localization/LocalizedGui.h"
#include "Horo/XR/XRSimulatorScenario.h"
#include "editor/xr/EditorXRSimulatorControlsView.h"

#include <catch2/catch_test_macros.hpp>
#include <imgui.h>
#include <memory>

TEST_CASE("XR simulator controls keep passive poses and enable bounded tracked hands", "[editor][xr][simulator]") {
    using namespace Horo;
    using namespace Horo::Editor;

    const std::unique_ptr<ImGuiContext, decltype(&ImGui::DestroyContext)> imgui(ImGui::CreateContext(), ImGui::DestroyContext);
    auto &io = ImGui::GetIO();
    io.DisplaySize = {640, 480};
    io.DeltaTime = 1.0F / 60.0F;
    io.Fonts->AddFontDefault();
    REQUIRE(io.Fonts->Build());

    LocalizationService localization{LocaleTag{"en-US"}};
    constexpr GuiLocalizationScope scope{"workspace.xr.simulator"};
    XR::XRSimulatorStep draft;
    draft.sourceCount = 4;
    draft.viewCount = 2;
    draft.actionCount = 1;
    draft.sources.front().pose.position = {0, 1, 2};
    draft.sources[1] = {XR::XRTrackedDeviceRole::LeftController, XR::XRTrackedPoseKind::Grip, XR::XRTrackedDeviceState::Tracked, {}};
    draft.sources[2] = {XR::XRTrackedDeviceRole::LeftController, XR::XRTrackedPoseKind::Aim, XR::XRTrackedDeviceState::Tracked, {}};
    draft.sources[3] = {XR::XRTrackedDeviceRole::RightController, XR::XRTrackedPoseKind::Grip, XR::XRTrackedDeviceState::Tracked, {}};
    draft.views[1].position = {0.1F, 1, 2};
    draft.actions.front().x = 0.25F;
    int joint = static_cast<int>(XR::XRHandTrackingHardLimits::MaximumJoints);

    ImGui::NewFrame();
    ImGui::SetNextWindowSize({540, 420});
    ImGui::Begin("XR Simulator");
    CHECK_FALSE(DrawXRSimulatorSource(draft, 0, scope, localization));
    CHECK_FALSE(DrawXRSimulatorMovement(draft, scope, localization));
    CHECK_FALSE(DrawXRSimulatorHands(draft, joint, false, scope, localization));
    REQUIRE(DrawXRSimulatorHands(draft, joint, true, scope, localization));
    CHECK_FALSE(DrawXRSimulatorHands(draft, joint, false, scope, localization));
    ImGui::End();
    ImGui::Render();

    CHECK(draft.sources.front().pose.position == Math::Vec3{0, 1, 2});
    CHECK(draft.views[1].position == Math::Vec3{0.1F, 1, 2});
    CHECK(draft.actions.front().x == 0.25F);
    REQUIRE(draft.sourceCount == 6);
    CHECK(draft.sources[2].kind == XR::XRTrackedPoseKind::Aim);
    CHECK(draft.sources[3].role == XR::XRTrackedDeviceRole::RightController);
    CHECK(draft.sources[4].role == XR::XRTrackedDeviceRole::LeftHand);
    CHECK(draft.sources[5].role == XR::XRTrackedDeviceRole::RightHand);
    CHECK(draft.sources[4].state == XR::XRTrackedDeviceState::Tracked);
    CHECK(draft.sources[5].state == XR::XRTrackedDeviceState::Tracked);
    CHECK(draft.jointCount == XR::XRHandTrackingHardLimits::MaximumJoints);
    CHECK(joint == static_cast<int>(draft.jointCount) - 1);
}

TEST_CASE("XR simulator seeds hands only when no authored joints remain", "[editor][xr][simulator][hands]") {
    using namespace Horo;
    using namespace Horo::Editor;
    using namespace Horo::XR;

    LocalizationService localization{LocaleTag{"en-US"}};
    constexpr GuiLocalizationScope scope{"workspace.xr.simulator"};
    XRSimulatorStep draft;
    draft.viewCount = 1;
    draft.sourceCount = 2;
    draft.sources[1] = {XRTrackedDeviceRole::LeftHand, XRTrackedPoseKind::Palm, XRTrackedDeviceState::Tracked, {.position = {-1, 2, 3}}};
    draft.jointCount = 1;
    draft.joints[0] = {XRHandedness::Left, XRHandJoint::IndexTip, {.position = {-1, 3, 3}}, 0.012F};
    REQUIRE(ValidateXRSimulatorStep(draft).HasValue());
    int selectedJoint = 0;

    CHECK_FALSE(DrawXRSimulatorHands(draft, selectedJoint, true, scope, localization));
    REQUIRE(draft.sourceCount == 2);
    CHECK(draft.sources[1].pose.position == Math::Vec3{-1, 2, 3});
    REQUIRE(draft.jointCount == 1);
    CHECK(draft.joints[0].joint == XRHandJoint::IndexTip);
    CHECK(draft.joints[0].pose.position == Math::Vec3{-1, 3, 3});
    CHECK(draft.joints[0].radiusMeters == 0.012F);

    auto &leftHand = draft.sources[1];
    leftHand.state = XRTrackedDeviceState::TrackingLost;
    leftHand.pose.positionValid = false;
    leftHand.pose.orientationValid = false;
    draft.jointCount = 0;
    REQUIRE(DrawXRSimulatorHands(draft, selectedJoint, true, scope, localization));
    CHECK(leftHand.state == XRTrackedDeviceState::Tracked);
    CHECK(draft.jointCount == XRHandTrackingHardLimits::MaximumJoints);
    CHECK(ValidateXRSimulatorStep(draft).HasValue());
    CHECK_FALSE(DrawXRSimulatorHands(draft, selectedJoint, true, scope, localization));
}
