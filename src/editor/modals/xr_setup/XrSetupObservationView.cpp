#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/XR/XRFeatureNegotiation.h"
#include "Horo/XR/XRInteraction.h"
#include "Horo/XR/XRSessionLifecycle.h"
#include "Horo/XR/XRTrackingSnapshot.h"
#include "XrSetupModal.h"

#include <algorithm>
#include <array>
#include <format>
#include <functional>
#include <iterator>
#include <numeric>
#include <utility>

namespace Horo::Editor {
    namespace {
        constexpr std::array StatusKeys{"inspect_unavailable", "inspect_idle",    "inspect_waiting", "inspect_unfocused",
                                        "inspect_events",      "inspect_current", "inspect_stale"};
        constexpr std::array SessionKeys{"inspect_session_inactive", "inspect_session_ready",    "inspect_session_running",
                                         "inspect_session_visible",  "inspect_session_focused",  "inspect_session_stopping",
                                         "inspect_session_lost",     "inspect_session_destroyed"};
        constexpr std::array TrackingKeys{"inspect_active", "inspect_tracking_lost", "inspect_tracking_permission", "inspect_session_lost"};
        constexpr std::array CapabilityStateKeys{"inspect_unsupported",         "inspect_not_available", "inspect_available",
                                                 "inspect_permission_required", "inspect_denied",        "inspect_dependency_missing",
                                                 "inspect_incompatible",        "inspect_temporary",     "inspect_session_lost",
                                                 "inspect_policy_disabled"};
        constexpr std::array DecisionKeys{"inspect_not_requested", "inspect_required", "inspect_optional_enabled",
                                          "inspect_optional_disabled", "inspect_projection_fallback"};
        constexpr std::array SpaceKeys{"inspect_view", "inspect_local", "inspect_stage", "inspect_world", "inspect_action_space"};
        constexpr std::array ActionKeys{"inspect_boolean", "inspect_scalar", "inspect_vector"};
        constexpr std::array DeviceRoleKeys{"inspect_source_head",    "inspect_source_left_controller", "inspect_source_right_controller",
                                            "inspect_source_tracker", "inspect_source_left_hand",       "inspect_source_right_hand"};
        static_assert(DeviceRoleKeys.size() == static_cast<std::size_t>(XR::XRTrackedDeviceRole::Count));
        constexpr std::array HandKeys{"inspect_left_hand", "inspect_right_hand"};
        constexpr std::array DeviceKeys{"inspect_tracked", "inspect_tracking_lost", "inspect_disconnected"};

        static_assert(TrackingKeys.size() == static_cast<std::size_t>(XR::XRTrackingState::Count));
        static_assert(CapabilityStateKeys.size() == static_cast<std::size_t>(XR::XRCapabilityState::Count));
        static_assert(SpaceKeys.size() == static_cast<std::size_t>(XR::XRSpaceKind::Count));
        static_assert(DeviceKeys.size() == static_cast<std::size_t>(XR::XRTrackedDeviceState::Count));
        static_assert(ActionKeys.size() == static_cast<std::size_t>(XR::XRTrackedActionKind::Count));

        /** @brief Maps finite typed observations to keys with an explicit unavailable fallback. */
        template <typename Value, std::size_t Size>
        const char *InspectionKey(Value value, const std::array<const char *, Size> &keys) noexcept {
            const auto index = static_cast<std::size_t>(value);
            return index < keys.size() ? keys[index] : "inspect_unavailable";
        }

        /** @brief Names only the capabilities in the inspector's disclosure scope. */
        const char *CapabilityKey(XR::XRCapability capability) noexcept {
            using enum XR::XRCapability;
            switch (capability) {
                case Projection:
                    return "inspect_projection";
                case ViewSpace:
                    return "inspect_view";
                case LocalSpace:
                    return "inspect_local";
                case StageSpace:
                    return "inspect_stage";
                case CanonicalInputProjection:
                    return "inspect_action_projection";
                case HandTracking:
                    return "inspect_hands";
                case EyeGaze:
                    return "inspect_eye_gaze";
                default:
                    return "inspect_unavailable";
            }
        }

        /** @brief Requires a live session identity before displaying negotiated capability facts. */
        bool HasInspectionPlan(const EditorXrInspectionSnapshot &report) noexcept {
            using enum XR::XRSessionState;
            const auto state = report.session.value_or(Inactive);
            return state >= Ready && state <= Focused && report.status != EditorXrInspectionStatus::Stale &&
                   report.runtimeGeneration != 0 && report.systemGeneration != 0 && report.sessionGeneration != 0 &&
                   report.capabilityRevision != 0;
        }

        /** @brief Rejects a complete validity summary if any of its histograms exceeds the source inventory. */
        bool ValidityWithinLimit(const EditorXrInspectionValidity &validity, const std::uint32_t limit) noexcept {
            const auto admitted = [limit](const auto &bins) {
                return std::accumulate(bins.begin(), bins.end(), std::uint32_t{}) <= limit;
            };
            return admitted(validity.position) && admitted(validity.orientation) && admitted(validity.confidence);
        }

        /** @brief Uses the same evidence gate for the inspector heading and its tracking rows. */
        EditorXrInspectionStatus InspectionStatus(const EditorXrInspectionSnapshot &report, const bool hasPlan) noexcept {
            using enum EditorXrInspectionStatus;
            if (report.status != Current)
                return report.status;
            if (!hasPlan)
                return Stale;
            if (report.session != XR::XRSessionState::Focused || !report.focused)
                return Unfocused;
            using Limits = XR::XRTrackingSnapshotHardLimits;
            if (report.deviceCount > Limits::MaximumDevices || !ValidityWithinLimit(report.poses, Limits::MaximumPoses) ||
                std::accumulate(report.spaces.begin(), report.spaces.end(), std::uint32_t{}) > Limits::MaximumPoses)
                return WaitingForSample;
            const bool hasSample =
                report.tracking && report.trackingRevision != 0 && report.originRevision != 0 && report.sampleNanoseconds > 0;
            return hasSample && report.tracking == XR::XRTrackingState::Active ? Current : WaitingForSample;
        }

        /** @brief A displayed prefix retains the tracking snapshot's strict binding/device order and one generation per slot. */
        bool ValidActionSources(const std::span<const EditorXrInspectionAction> actions, const std::uint16_t deviceCount) noexcept {
            const auto key = [](const EditorXrInspectionAction &action) {
                return std::pair{action.bindingIndex, action.deviceSlot};
            };
            std::size_t devices{};
            for (std::size_t index = 0; index < actions.size(); ++index) {
                const auto &action = actions[index];
                if (action.deviceSlot == Handle<XR::XRDeviceSlotTag>::InvalidIndex || (index > 0 && key(actions[index - 1]) >= key(action)))
                    return false;
                const auto prior = actions.first(index);
                const auto device = std::ranges::find(prior, action.deviceSlot, &EditorXrInspectionAction::deviceSlot);
                if (device == prior.end())
                    ++devices;
                else if (device->deviceGeneration != action.deviceGeneration || device->role != action.role)
                    return false;
            }
            return devices <= deviceCount;
        }

        /** @brief Validates the bounded action summary without discarding independent pose evidence. */
        std::optional<std::span<const EditorXrInspectionAction>> InspectionActions(const EditorXrInspectionSnapshot &report) noexcept {
            using Limits = XR::XRTrackingSnapshotHardLimits;
            if (report.actionCount > Limits::MaximumActions || (report.actionCount && (!report.bindingRevision || !report.deviceCount)))
                return std::nullopt;
            const auto count = std::min<std::size_t>(report.actionCount, report.actions.size());
            if (report.omittedActionCount != report.actionCount - count)
                return std::nullopt;
            const auto actions = std::span{report.actions}.first(count);
            if (!ValidActionSources(actions, report.deviceCount))
                return std::nullopt;
            std::size_t active{};
            for (const auto &action : actions) {
                if (!action.deviceGeneration || action.bindingIndex >= Limits::MaximumActions ||
                    action.kind >= XR::XRTrackedActionKind::Count || (action.role && *action.role >= XR::XRTrackedDeviceRole::Count))
                    return std::nullopt;
                active += action.active;
            }
            if (report.activeActionCount < active || report.activeActionCount > active + report.omittedActionCount)
                return std::nullopt;
            return actions;
        }

        /** @brief Borrows the complete ordered refresh inventory or rejects malformed and unavailable observations. */
        std::span<const std::uint32_t> DisplayRates(const EditorXrDisplayObservation &display) noexcept {
            if (display.refreshRateState != XR::XRCapabilityState::Available || display.refreshRateCount > display.refreshMilliHertz.size())
                return {};
            const auto rates = std::span{display.refreshMilliHertz}.first(display.refreshRateCount);
            if (rates.empty() || rates.front() == 0 || rates.back() > 1'000'000 ||
                std::ranges::adjacent_find(rates, std::greater_equal{}) != rates.end())
                return {};
            return rates;
        }

        /** @brief Preserves runtime view order and rejects an incomplete or invalid set as a whole. */
        std::span<const EditorXrDisplayObservation::ViewExtent> DisplayViews(const EditorXrDisplayObservation &display) noexcept {
            // The packaged preflight reports complete stereo or quad inventories only.
            if (display.viewCount != 2 && display.viewCount != 4)
                return {};
            const auto views = std::span{display.viewExtents}.first(display.viewCount);
            if (std::ranges::any_of(views, [](const auto &extent) {
                constexpr std::uint32_t maximumDimension = 65'536;
                return !extent.width || !extent.height || extent.width > maximumDimension || extent.height > maximumDimension;
            }))
                return {};
            return views;
        }

        /** @brief Wraps both columns and formats only bounded numbers into stack storage. */
        class InspectionRows final {
        public:
            explicit InspectionRows(const EditorGuiContext &context) : context_(context) {}

            void Begin(std::string_view label) const {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                Cell(label);
                ImGui::TableSetColumnIndex(1);
            }

            void Cell(std::string_view value) const {
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, value, Theme::Text(), context_.theme.fonts);
            }

            void Text(std::string_view label, std::string_view value) const {
                Begin(label);
                Cell(value);
            }

            template <typename... Values> void Numbers(std::format_string<Values...> format, Values &&...values) const {
                std::array<char, 96> buffer{};
                const auto result = std::format_to_n(buffer.data(), buffer.size(), format, std::forward<Values>(values)...);
                Cell({buffer.data(), static_cast<std::size_t>(result.out - buffer.data())});
            }

        private:
            const EditorGuiContext &context_;
        };
    }  // namespace

    /** @copydoc XrSetupModal::DrawComfortObservation */
    void XrSetupModal::DrawComfortObservation(const EditorXrComfortObservation &comfort) const {
        if (!ImGui::BeginTable("##XrComfort", 2, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_RowBg))
            return;
        constexpr std::array movementKeys{"comfort_movement_none", "comfort_stick", "comfort_arm_swing", "comfort_room_scale",
                                          "comfort_teleport"};
        constexpr std::array alternativeKeys{"comfort_teleport_unavailable", "comfort_teleport_available", "comfort_teleport_selected"};
        const InspectionRows rows{context_};
        rows.Text(Text("comfort_reduced_motion"), Text(comfort.reducedMotion ? "comfort_enabled" : "comfort_disabled"));
        rows.Text(Text("comfort_movement"), Text(InspectionKey(comfort.locomotion, movementKeys)));
        rows.Text(Text("comfort_teleport_alternative"), Text(InspectionKey(comfort.teleportAlternative, alternativeKeys)));
        rows.Begin(Text("comfort_snap_turn"));
        if (const auto angle = comfort.snapTurnAngleDegrees)
            rows.Numbers("{:.1f}°", *angle);
        else
            rows.Cell(Text("inspect_not_available"));
        rows.Begin(Text("comfort_speed_cap"));
        if (const auto cap = comfort.artificialSpeedCapMetersPerSecond)
            rows.Numbers("{:.2f} m/s", *cap);
        else
            rows.Cell(Text("comfort_use_authored"));
        rows.Begin(Text("comfort_vignette"));
        rows.Numbers("{:.0f}%", comfort.maximumVignetteOpacity * 100.0F);
        ImGui::EndTable();
    }

    /** @copydoc XrSetupModal::DrawInspection */
    void XrSetupModal::DrawInspection(const EditorXrInspectionSnapshot &report) const {
        using enum EditorXrInspectionStatus;
        const auto &fonts = context_.theme.fonts;
        const float width = ImGui::GetContentRegionAvail().x;
        Ui::WrappedText(width, Text("inspect_title"), Theme::Text(), fonts);
        const bool hasPlan = HasInspectionPlan(report);
        const auto status = InspectionStatus(report, hasPlan);
        Ui::WrappedText(width, Text(InspectionKey(status, StatusKeys)), Theme::Muted(), fonts);
        if (report.privacy == EditorXrInspectionPrivacy::Redacted)
            Ui::WrappedText(width, Text("inspect_redacted"), Theme::Muted(), fonts);
        if (!report.session || status == Unavailable || status == Idle || static_cast<std::size_t>(status) >= StatusKeys.size() ||
            !ImGui::BeginTable("##XrInspection", 2, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_RowBg))
            return;
        const InspectionRows rows{context_};
        rows.Text(Text("inspect_session"), Text(InspectionKey(*report.session, SessionKeys)));
        if (hasPlan)
            DrawInspectionPlan(report, status);
        // A retained sample may outlive its tracking permission. Show the loss without exposing the old observations.
        if (hasPlan && status == WaitingForSample && report.tracking && report.tracking != XR::XRTrackingState::Active)
            rows.Text(Text("inspect_tracking"), Text(InspectionKey(*report.tracking, TrackingKeys)));
        if (status == Current) {
            DrawInspectionTracking(report);
            DrawInspectionActions(report);
        }
        ImGui::EndTable();
    }

    /** @copydoc XrSetupModal::DrawInspectionPlan */
    void XrSetupModal::DrawInspectionPlan(const EditorXrInspectionSnapshot &report, const EditorXrInspectionStatus status) const {
        const InspectionRows rows{context_};
        rows.Begin(Text("inspect_generations"));
        rows.Numbers("{} / {} / {}", report.runtimeGeneration, report.systemGeneration, report.sessionGeneration);
        const bool focused = status != EditorXrInspectionStatus::Unfocused && report.focused;
        const auto focus =
            status == EditorXrInspectionStatus::EventsPending ? "inspect_not_available" : (focused ? "inspect_yes" : "inspect_no");
        rows.Text(Text("inspect_focus"), Text(focus));
        rows.Begin(Text("inspect_capability_revision"));
        rows.Numbers("{}", report.capabilityRevision);
        for (const auto &entry : report.capabilities) {
            rows.Begin(Text(CapabilityKey(entry.kind)));
            rows.Cell(Text(InspectionKey(entry.observed, CapabilityStateKeys)));
            const auto *decision = entry.kind == XR::XRCapability::EyeGaze && entry.decision == XR::XRFeatureDecisionState::NotRequested
                                       ? "inspect_outside_profile"
                                       : InspectionKey(entry.decision, DecisionKeys);
            rows.Cell(Text(decision));
        }
    }

    /** @copydoc XrSetupModal::DrawInspectionTracking */
    void XrSetupModal::DrawInspectionTracking(const EditorXrInspectionSnapshot &report) const {
        const InspectionRows rows{context_};
        rows.Text(Text("inspect_tracking"), Text(InspectionKey(*report.tracking, TrackingKeys)));
        constexpr std::array boundaryKeys{"inspect_stage_inside", "inspect_stage_near", "inspect_stage_outside"};
        if (report.stageBoundary)
            rows.Text(Text("inspect_stage_boundary"), Text(InspectionKey(*report.stageBoundary, boundaryKeys)));
        rows.Begin(Text("inspect_tracking_revisions"));
        rows.Numbers("{} / {} / {}", report.trackingRevision, report.originRevision, report.bindingRevision);
        rows.Begin(Text("inspect_capture_ms"));
        rows.Numbers("{}", report.sampleNanoseconds / 1'000'000);
        rows.Begin(Text("inspect_devices"));
        rows.Numbers("{}", report.deviceCount);
        const auto validity = [&](const EditorXrInspectionValidity &evidence) {
            rows.Cell(Text("inspect_position_validity"));
            rows.Numbers("{} / {} / {}", evidence.position[2], evidence.position[1], evidence.position[0]);
            rows.Cell(Text("inspect_orientation_validity"));
            rows.Numbers("{} / {} / {}", evidence.orientation[2], evidence.orientation[1], evidence.orientation[0]);
            rows.Cell(Text("inspect_confidence"));
            rows.Numbers("{} / {} / {}", evidence.confidence[2], evidence.confidence[1], evidence.confidence[0]);
        };
        rows.Begin(Text("inspect_poses"));
        validity(report.poses);
        for (std::size_t index = 0; index < report.hands.size(); ++index) {
            const auto &hand = report.hands[index];
            rows.Begin(Text(HandKeys[index]));
            if (!hand.state || *hand.state >= XR::XRTrackedDeviceState::Count || !hand.generation) {
                rows.Cell(Text("inspect_not_available"));
                continue;
            }
            rows.Cell(Text(InspectionKey(*hand.state, DeviceKeys)));
            rows.Cell(Text("inspect_hand_generation"));
            rows.Numbers("{}", hand.generation);
            if (*hand.state == XR::XRTrackedDeviceState::Tracked) {
                if (ValidityWithinLimit(hand.validity, XR::XRHandTrackingHardLimits::JointsPerHand))
                    validity(hand.validity);
                else
                    rows.Cell(Text("inspect_not_available"));
            }
        }
        for (std::size_t index = 0; index < report.spaces.size(); ++index) {
            if (report.spaces[index] == 0)
                continue;
            rows.Begin(Text(SpaceKeys[index]));
            rows.Cell(Text("inspect_space_references"));
            rows.Numbers("{}", report.spaces[index]);
        }
    }

    /** @copydoc XrSetupModal::DrawInspectionActions */
    void XrSetupModal::DrawInspectionActions(const EditorXrInspectionSnapshot &report) const {
        const InspectionRows rows{context_};
        const auto actions = InspectionActions(report);
        if (!actions) {
            rows.Text(Text("inspect_action_count"), Text("inspect_not_available"));
            return;
        }
        rows.Begin(Text("inspect_action_count"));
        rows.Numbers("{} / {}", report.activeActionCount, report.actionCount);
        for (const auto &action : *actions) {
            rows.Begin(Text(InspectionKey(action.kind, ActionKeys)));
            rows.Cell(Text(action.role ? InspectionKey(*action.role, DeviceRoleKeys) : "inspect_not_available"));
            rows.Cell(Text("inspect_binding_source"));
            rows.Numbers("{} / {} / {}", action.bindingIndex, action.deviceSlot, action.deviceGeneration);
            rows.Cell(Text(action.active ? "inspect_active" : "inspect_session_inactive"));
        }
        if (report.omittedActionCount) {
            rows.Begin(Text("inspect_omitted_actions"));
            rows.Numbers("{}", report.omittedActionCount);
        }
    }

    /** @copydoc XrSetupModal::DrawDisplayObservation */
    void XrSetupModal::DrawDisplayObservation(const EditorXrDisplayObservation &display, const float width) const {
        const auto &fonts = context_.theme.fonts;
        if (const auto rates = DisplayRates(display); !rates.empty()) {
            std::string text = Text("display_refresh_rates");
            for (const auto rate : rates)
                std::format_to(std::back_inserter(text), " {:.3f}", static_cast<double>(rate) / 1000.0);
            Ui::WrappedText(width, text, Theme::Text(), fonts);
        } else {
            Ui::WrappedText(width, Text("display_refresh_unavailable"), Theme::Muted(), fonts);
        }

        if (const auto views = DisplayViews(display); !views.empty()) {
            std::string text = Text("display_view_extents");
            for (const auto &extent : views)
                std::format_to(std::back_inserter(text), " {}×{}", extent.width, extent.height);
            Ui::WrappedText(width, text, Theme::Text(), fonts);
        } else {
            Ui::WrappedText(width, Text("display_views_unavailable"), Theme::Muted(), fonts);
        }
    }

}  // namespace Horo::Editor
