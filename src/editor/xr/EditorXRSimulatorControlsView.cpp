#include "EditorXRSimulatorControlsView.h"

#include "Horo/Editor/Localization/LocalizedGui.h"
#include "Horo/XR/XRSimulatorScenario.h"

#include <algorithm>
#include <array>
#include <imgui.h>
#include <numbers>

namespace Horo::Editor {
    namespace {
        /** @brief Carries a head pose delta to every synthetic view without changing eye offsets. */
        void MoveView(XR::XRSimulatorStep &controls, const XR::XRSimulatorSource &source, const Math::Vec3 before,
                      const Math::Quaternion prior) {
            const auto rotation = source.pose.orientation * prior.Inverse();
            for (std::size_t view = 0; view < controls.viewCount; ++view) {
                controls.views[view].position = source.pose.position + rotation.Rotate(controls.views[view].position - before);
                controls.views[view].orientation = rotation * controls.views[view].orientation;
            }
        }

        /** @brief Seeds synthetic palms and the bounded joint table for both hands. */
        void EnableHands(XR::XRSimulatorStep &controls) {
            controls.sourceCount = 5;
            controls.jointCount = XR::XRHandTrackingHardLimits::MaximumJoints;
            for (std::size_t hand = 0; hand < 2; ++hand) {
                const Math::Vec3 palm{hand == 0 ? -0.25F : 0.25F, 1.2F, 2.6F};
                const auto role = hand == 0 ? XR::XRTrackedDeviceRole::LeftHand : XR::XRTrackedDeviceRole::RightHand;
                controls.sources[3 + hand] = {role, XR::XRTrackedPoseKind::Palm, XR::XRTrackedDeviceState::Tracked, {}};
                controls.sources[3 + hand].pose.position = palm;
                for (std::size_t joint = 0; joint < XR::XRHandTrackingHardLimits::JointsPerHand; ++joint) {
                    auto &value = controls.joints[hand * XR::XRHandTrackingHardLimits::JointsPerHand + joint];
                    value = {static_cast<XR::XRHandedness>(hand), static_cast<XR::XRHandJoint>(joint), {}, 0.008F};
                    value.pose.position =
                        palm + Math::Vec3{static_cast<float>(joint / 5) * 0.015F, static_cast<float>(joint % 5) * 0.015F, 0};
                }
            }
        }
    }  // namespace

    /** @copydoc DrawXRSimulatorSource */
    bool DrawXRSimulatorSource(XR::XRSimulatorStep &controls, const std::size_t index, const GuiLocalizationScope &scope,
                               const ILocalizationService &localization) {
        auto &source = controls.sources[index];
        const auto before = source.pose.position;
        const auto prior = source.pose.orientation;
        auto euler = prior.ToEulerRadians();
        ImGui::PushID(static_cast<int>(index));
        constexpr std::array roles{"head", "left_controller", "right_controller", "source", "left_hand", "right_hand"};
        if (const auto role = static_cast<std::size_t>(source.role); role < roles.size())
            ImGui::TextWrapped("%s", scope.Text(localization, roles[role]).c_str());
        bool changed = ImGui::DragFloat3(scope.Text(localization, "position").c_str(), &source.pose.position.x, 0.01F, -100, 100);
        changed |= ImGui::DragFloat3(scope.Text(localization, "rotation").c_str(), &euler.x, 0.01F, -std::numbers::pi_v<float>,
                                     std::numbers::pi_v<float>);
        ImGui::PopID();
        if (!changed)
            return false;
        source.pose.orientation = Math::Quaternion::FromEulerRadians(euler);
        source.pose.positionValid = true;
        source.pose.orientationValid = true;
        source.state = XR::XRTrackedDeviceState::Tracked;
        if (source.role == XR::XRTrackedDeviceRole::Head)
            MoveView(controls, source, before, prior);
        return true;
    }

    /** @copydoc DrawXRSimulatorMovement */
    bool DrawXRSimulatorMovement(XR::XRSimulatorStep &controls, const GuiLocalizationScope &scope,
                                 const ILocalizationService &localization) {
        return controls.actionCount && ImGui::SliderFloat2(scope.Text(localization, "move").c_str(), &controls.actions[0].x, -1, 1);
    }

    /** @copydoc DrawXRSimulatorHands */
    bool DrawXRSimulatorHands(XR::XRSimulatorStep &controls, int &selectedJoint, const bool enableHands, const GuiLocalizationScope &scope,
                              const ILocalizationService &localization) {
        if (enableHands) {
            EnableHands(controls);
            return true;
        }
        if (controls.jointCount == 0)
            return false;
        const auto maximumJoint = static_cast<int>(controls.jointCount) - 1;
        selectedJoint = std::min(selectedJoint, maximumJoint);
        ImGui::SliderInt(scope.Text(localization, "joint").c_str(), &selectedJoint, 0, maximumJoint);
        auto &joint = controls.joints[static_cast<std::size_t>(selectedJoint)];
        return ImGui::DragFloat3(scope.Text(localization, "joint_position").c_str(), &joint.pose.position.x, 0.005F, -100, 100);
    }
}  // namespace Horo::Editor
