#include "XrSetupModal.h"

#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/EditorUiModal.h"
#include "Horo/XR/XRErrors.h"
#include "Horo/XR/XRFeatureNegotiation.h"
#include "Horo/XR/XRSessionErrors.h"

#include <array>
#include <format>

namespace Horo::Editor {
    namespace {
        constexpr GuiLocalizationScope TextScope{"workspace.xr_setup"};

        /** @brief Labels the actual published test outcome. */
        const char *TestKey(const EditorXrSetupTestState test) noexcept {
            using enum EditorXrSetupTestState;
            switch (test) {
                case NotRun:
                    return "test_not_run";
                case Queued:
                    return "test_queued";
                case Passed:
                    return "test_passed";
                case Failed:
                    return "test_failed";
                case Cancelled:
                    return "test_cancelled";
            }
            return "test_failed";
        }

        /** @brief Pairs a redacted host result with recovery guidance. */
        const char *IssueKey(const EditorXrSetupIssue issue) noexcept {
            using enum EditorXrSetupIssue;
            switch (issue) {
                case None:
                    return "permissions";
                case Busy:
                    return "busy";
                case Unavailable:
                    return "unavailable";
                case Renderer:
                    return "renderer_incompatible";
                case Unsupported:
                    return "unsupported";
                case Permission:
                    return "permission_denied";
                case Stale:
                    return "stale";
                case Capacity:
                    return "capacity";
                case Invalid:
                    return "invalid";
                case Cleanup:
                    return "cleanup";
            }
            return "unavailable";
        }

        /** @brief Preserves actionable admission errors without displaying provider diagnostics. */
        EditorXrSetupIssue RequestIssue(const Error &error) noexcept {
            using enum EditorXrSetupIssue;
            const auto hasError = [&error](const ErrorCodeDescriptor &descriptor) {
                return ErrorChainContains(error, descriptor.domain, descriptor.code);
            };
            if (hasError(XR::XRSessionErrors::SetupCleanupPending))
                return Cleanup;
            if (hasError(XR::XRErrors::CapabilityStale) || hasError(XR::XRErrors::IdentityStale) ||
                hasError(XR::XRErrors::LoaderPreflightStale))
                return Stale;
            if (hasError(XR::XRErrors::CapacityExceeded))
                return Capacity;
            if (hasError(XR::XRErrors::PermissionDenied))
                return Permission;
            if (hasError(XR::XRErrors::OperationIncompatible))
                return Renderer;
            if (hasError(XR::XRErrors::OperationUnsupported) || hasError(XR::XRErrors::SystemUnsupported))
                return Unsupported;
            if (hasError(XR::XRErrors::OperationInvalid))
                return Invalid;
            return Unavailable;
        }

        /** @brief Keeps preview recovery specific to the current controller, independent of session test guidance. */
        const char *HapticIssueKey(const EditorXrSetupIssue issue) noexcept {
            using enum EditorXrSetupIssue;
            switch (issue) {
                case Unsupported:
                    return "haptic_unsupported";
                case Stale:
                    return "haptic_stale";
                case Capacity:
                    return "haptic_capacity";
                case Invalid:
                    return "haptic_invalid";
                case Unavailable:
                    return "haptic_unavailable";
                default:
                    return "haptic_rejected";
            }
        }

        /** @brief Displays requested project policy without inferring effective capability admission. */
        const char *ProfileKey(XR::XRFeatureProfile profile) noexcept {
            switch (profile) {
                using enum XR::XRFeatureProfile;
                case Projection1_0:
                    return "profile_projection";
                case TrackedInteraction1_0:
                    return "profile_tracked";
                case FoveatedInsetProjection:
                    return "profile_foveated_inset";
                case Count:
                    return "profile_unavailable";
            }
            return "profile_unavailable";
        }
    }  // namespace

    /** @copydoc XrSetupModal::XrSetupModal */
    XrSetupModal::XrSetupModal(const EditorGuiContext &context, IEditorXrSetup *setup)
        : EditorModal(TextScope), context_(context), setup_(setup) {}

    ModalId XrSetupModal::Id() const {
        return ModalId{0x58525345545550ULL};
    }

    ModalPresentation XrSetupModal::Presentation() const {
        return {.size = ModalSizePolicy::Compact};
    }

    ModalClosePolicy XrSetupModal::ClosePolicy() const {
        return {};
    }

    Result<void> XrSetupModal::OnOpen(EditorModalContext &) {
        previewOwner_ = nullptr;
        gazeOwner_ = nullptr;
        previewRequest_ = {};
        previewRequestIssue_ = EditorXrSetupIssue::None;
        gazeRejected_ = false;
        passthroughRejected_ = false;
        testRequestIssue_ = EditorXrSetupIssue::None;
        if (setup_)
            setup_->RequestSetupRefresh();
        return Result<void>::Success();
    }

    CloseDecision XrSetupModal::CanClose(ModalCloseReason) {
        return CloseDecision::Allow;
    }

    void XrSetupModal::OnClose(ModalCloseReason) {
        if (setup_) {
            setup_->CancelSetupTest(request_);
            if (auto *preview = setup_->HapticPreview(); preview && preview == previewOwner_ && previewRequest_.value)
                preview->CancelHapticPreview(previewRequest_);
        }
    }

    const std::string &XrSetupModal::Text(const char *key) const {
        return LocalizedText(context_.localization, key);
    }

    /** @copydoc XrSetupModal::DrawHapticPreview */
    void XrSetupModal::DrawHapticPreview(IEditorXrHapticPreview &preview) {
        using enum EditorXrHapticHand;
        using enum EditorXrHapticPreviewState;
        const auto &fonts = context_.theme.fonts;
        constexpr float PreviewAmplitude = 0.3F;
        constexpr auto PreviewDuration = Duration::FromMilliseconds(150);
        for (const auto hand : {Left, Right}) {
            if (!Ui::Button({.label = Text(hand == Left ? "haptic_left" : "haptic_right").c_str(),
                             .variant = Ui::ButtonVariant::Secondary,
                             .enabled = preview.CanPreviewHaptic(hand),
                             .font = fonts.sans,
                             .style = {.width = Ui::StyleWidth::FillAvailable}}))
                continue;
            const auto result = preview.QueueHapticPreview({hand, PreviewAmplitude, PreviewDuration});
            if (result.HasValue()) {
                previewRequest_ = result.Value();
                previewRequestIssue_ = EditorXrSetupIssue::None;
            } else {
                previewRequestIssue_ = RequestIssue(result.ErrorValue());
            }
        }

        if (previewRequestIssue_ != EditorXrSetupIssue::None) {
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, Text(HapticIssueKey(previewRequestIssue_)), Theme::Muted(), fonts);
            return;
        }
        if (!previewRequest_.value)
            return;
        constexpr std::array keys{"", "haptic_queued", "haptic_submitted", "haptic_unsupported", "haptic_rejected", "haptic_cancelled"};
        const auto state = preview.ReadHapticPreview(previewRequest_);
        const auto index = static_cast<std::size_t>(state);
        if (state != Unknown && index < keys.size())
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, Text(keys[index]), Theme::Muted(), fonts);
    }

    /** @copydoc XrSetupModal::DrawEyeGazePreview */
    void XrSetupModal::DrawEyeGazePreview(IEditorXrEyeGazePreview &preview) {
        using enum EditorXrEyeGazeState;
        const auto state = preview.ReadEyeGazeState();
        if (state == Unavailable && !gazeRejected_)
            return;
        const auto &fonts = context_.theme.fonts;
        constexpr std::array keys{"gaze_rejected", "gaze_scope", "gaze_armed", "gaze_waiting", "gaze_tracking"};
        const auto index = static_cast<std::size_t>(state);
        if (index >= keys.size())
            return;
        const bool canArm = state == Ready;
        const bool offerRendering = canArm && preview.CanArmEyeGazeRendering();
        if (!canArm)
            gazeRejected_ = false;
        Ui::WrappedText(ImGui::GetContentRegionAvail().x, Text(keys[index]), Theme::Muted(), fonts);
        if (offerRendering)
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, Text("gaze_render_scope"), Theme::Muted(), fonts);
        if (!canArm && state != Unavailable)
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, Text("gaze_revoke_scope"), Theme::Muted(), fonts);
        if (gazeRejected_)
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, Text("gaze_rejected"), Theme::Muted(), fonts);
        if (state != Unavailable && Ui::Button({.label = Text(canArm ? "gaze_allow" : "gaze_revoke").c_str(),
                                                .variant = Ui::ButtonVariant::Secondary,
                                                .font = fonts.sans,
                                                .style = {.width = Ui::StyleWidth::FillAvailable}})) {
            if (canArm)
                gazeRejected_ = preview.ArmEyeGaze().HasError();
            else {
                preview.RevokeEyeGaze();
                gazeRejected_ = false;
            }
        }
        if (offerRendering && Ui::Button({.label = Text("gaze_render_allow").c_str(),
                                          .variant = Ui::ButtonVariant::Secondary,
                                          .font = fonts.sans,
                                          .style = {.width = Ui::StyleWidth::FillAvailable}}))
            gazeRejected_ = !preview.ArmEyeGazeRendering();
    }

    /** @copydoc XrSetupModal::DrawPlaneCapturePreview */
    void XrSetupModal::DrawPlaneCapturePreview(IEditorXrPlaneCapturePreview &preview) {
        using enum EditorXrPlaneCaptureState;
        const auto state = preview.ReadPlaneCaptureState();
        if (state == Unavailable && !planesRejected_)
            return;
        const auto &fonts = context_.theme.fonts;
        constexpr std::array keys{"planes_rejected", "planes_scope", "planes_armed", "planes_waiting", "planes_tracking"};
        const auto index = static_cast<std::size_t>(state);
        if (index >= keys.size())
            return;
        Ui::WrappedText(ImGui::GetContentRegionAvail().x, Text(planesRejected_ ? "planes_rejected" : keys[index]), Theme::Muted(), fonts);
        const bool canArm = state == Ready;
        if (state != Unavailable && Ui::Button({.label = Text(canArm ? "planes_allow" : "planes_revoke").c_str(),
                                                .variant = Ui::ButtonVariant::Secondary,
                                                .font = fonts.sans,
                                                .style = {.width = Ui::StyleWidth::FillAvailable}})) {
            if (canArm)
                planesRejected_ = preview.ArmPlaneCapture().HasError();
            else {
                preview.RevokePlaneCapture();
                planesRejected_ = false;
            }
        }
    }

    void XrSetupModal::DrawSpatialAnchorPreview(IEditorXrSpatialAnchorPreview &preview) {
        using enum EditorXrSpatialAnchorState;
        const auto state = preview.ReadSpatialAnchorState();
        if (state == Unavailable && !spatialAnchorRejected_)
            return;
        const auto &fonts = context_.theme.fonts;
        constexpr std::array keys{"anchor_rejected", "anchor_scope", "anchor_armed", "anchor_locating", "anchor_localized"};
        const auto index = static_cast<std::size_t>(state);
        const bool invalid = index >= keys.size();
        const auto key = invalid || spatialAnchorRejected_ ? keys.front() : keys[index];
        Ui::WrappedText(ImGui::GetContentRegionAvail().x, Text(key), Theme::Muted(), fonts);
        const bool canArm = state == Ready;
        if (invalid || state == Unavailable ||
            !Ui::Button({.label = Text(canArm ? "anchor_allow" : "anchor_revoke").c_str(),
                         .variant = Ui::ButtonVariant::Secondary,
                         .font = fonts.sans,
                         .style = {.width = Ui::StyleWidth::FillAvailable}}))
            return;
        if (canArm)
            spatialAnchorRejected_ = preview.ArmSpatialAnchor().HasError();
        else {
            preview.RevokeSpatialAnchor();
            spatialAnchorRejected_ = false;
        }
    }

    void XrSetupModal::DrawAnchorStorageConsent(IEditorXrAnchorStorageConsent &consent) {
        using enum EditorXrAnchorStorageState;
        const auto state = consent.ReadAnchorStorageState();
        if (state == Unavailable && !anchorStorageRejected_)
            return;
        const auto &fonts = context_.theme.fonts;
        constexpr std::array keys{"anchor_storage_rejected", "anchor_storage_scope", "anchor_storage_armed", "anchor_storage_granted"};
        const auto index = static_cast<std::size_t>(state);
        const bool invalid = index >= keys.size();
        const auto key = invalid || anchorStorageRejected_ ? keys.front() : keys[index];
        Ui::WrappedText(ImGui::GetContentRegionAvail().x, Text(key), Theme::Muted(), fonts);
        const bool canArm = state == Ready;
        if (invalid || state == Unavailable ||
            !Ui::Button({.label = Text(canArm ? "anchor_storage_allow" : "anchor_storage_revoke").c_str(),
                         .variant = Ui::ButtonVariant::Secondary,
                         .font = fonts.sans,
                         .style = {.width = Ui::StyleWidth::FillAvailable}}))
            return;
        if (canArm)
            anchorStorageRejected_ = consent.ArmAnchorStorage().HasError();
        else {
            consent.RevokeAnchorStorage();
            anchorStorageRejected_ = false;
        }
    }

    /** @copydoc XrSetupModal::DrawPassthroughPreview */
    void XrSetupModal::DrawPassthroughPreview(IEditorXrPassthroughPreview &preview) {
        using enum EditorXrPassthroughState;
        const auto state = preview.ReadPassthroughPreviewState();
        if (state == Unavailable && !passthroughRejected_)
            return;
        const auto &fonts = context_.theme.fonts;
        constexpr std::array keys{"passthrough_rejected", "passthrough_scope",  "passthrough_armed",
                                  "passthrough_pending",  "passthrough_active", "passthrough_denied"};
        const auto index = static_cast<std::size_t>(state);
        if (index >= keys.size())
            return;
        Ui::WrappedText(ImGui::GetContentRegionAvail().x, Text(passthroughRejected_ ? "passthrough_rejected" : keys[index]), Theme::Muted(),
                        fonts);
        const bool canArm = state == Ready;
        const bool canRevoke = state == Armed || state == Pending || state == Active;
        if ((canArm || canRevoke) && Ui::Button({.label = Text(canArm ? "passthrough_allow" : "passthrough_revoke").c_str(),
                                                 .variant = Ui::ButtonVariant::Secondary,
                                                 .font = fonts.sans,
                                                 .style = {.width = Ui::StyleWidth::FillAvailable}})) {
            if (canArm)
                passthroughRejected_ = preview.ArmPassthrough().HasError();
            else {
                preview.RevokePassthrough();
                passthroughRejected_ = false;
            }
        }
    }

    ModalFrameResult XrSetupModal::Draw() {
        const auto &fonts = context_.theme.fonts;
        Ui::ScopedModalShell shell({.id = "XrSetup",
                                    .title = Text("title").c_str(),
                                    .requestedSize = {600, 480},
                                    .minimumWidth = 260,
                                    .minimumHeight = 260,
                                    .footerHeight = 108},
                                   fonts);
        const auto report = setup_ ? setup_->ReadSetup() : EditorXrSetupReport{};
        ImGui::BeginChild("##XrSetupBody", {0, shell.BodyHeight()}, false, ImGuiWindowFlags_AlwaysVerticalScrollbar);
        const float width = ImGui::GetContentRegionAvail().x;
        Ui::WrappedText(width, Text(report.loaderMajor ? "runtime_discovered" : "runtime_missing"), Theme::Text(), fonts);
        if (report.loaderMajor) {
            std::array<char, 17> version{};
            const auto display =
                std::format_to_n(version.data(), version.size(), "{}.{}.{}", report.loaderMajor, report.loaderMinor, report.loaderPatch);
            Ui::WrappedText(width, {version.data(), static_cast<std::size_t>(display.out - version.data())}, Theme::Text(), fonts);
        }
        Ui::WrappedText(width, Text(report.rendererReady ? "renderer_ready" : "renderer_missing"), Theme::Text(), fonts);
        if (report.requestedProfile)
            Ui::WrappedText(width, Text(ProfileKey(*report.requestedProfile)), Theme::Text(), fonts);
        Ui::WrappedText(width, Text(TestKey(report.test)), Theme::Text(), fonts);
        if (report.display)
            DrawDisplayObservation(*report.display, width);
        using enum EditorXrSetupIssue;
        if (testRequestIssue_ == None || (report.issue != None && report.issue != testRequestIssue_))
            Ui::WrappedText(width, Text(IssueKey(report.issue)), Theme::Muted(), fonts);
        if (testRequestIssue_ != None) {
            const auto *guidance = testRequestIssue_ == Capacity ? "request_capacity" : IssueKey(testRequestIssue_);
            Ui::WrappedText(width, Text(guidance), Theme::Muted(), fonts);
        }
        if (report.comfort)
            DrawComfortObservation(*report.comfort);
        const auto inspection = setup_ ? setup_->ReadInspection() : EditorXrInspectionSnapshot{};
        DrawInspection(inspection);
        auto *haptics = setup_ ? setup_->HapticPreview() : nullptr;
        if (previewOwner_ != haptics) {
            previewOwner_ = haptics;
            previewRequest_ = {};
            previewRequestIssue_ = EditorXrSetupIssue::None;
        }
        if (haptics) {
            // Scope UI activation to the displayed session, independent of advancing sample times.
            // Only the preview port admits the actual target and owns its receipt.
            std::array<char, 64> scope{};
            const auto key = std::format_to_n(scope.data(), scope.size(), "{}/{}/{}/{}", inspection.runtimeGeneration,
                                              inspection.systemGeneration, inspection.sessionGeneration, inspection.bindingRevision);
            ImGui::PushID(haptics);
            ImGui::PushID(scope.data(), key.out);
            DrawHapticPreview(*haptics);
            ImGui::PopID();
            ImGui::PopID();
        }
        if (auto *preview = setup_ ? setup_->PlaneCapturePreview() : nullptr)
            DrawPlaneCapturePreview(*preview);
        if (auto *preview = setup_ ? setup_->SpatialAnchorPreview() : nullptr)
            DrawSpatialAnchorPreview(*preview);
        if (auto *consent = setup_ ? setup_->AnchorStorageConsent() : nullptr)
            DrawAnchorStorageConsent(*consent);
        auto *gaze = setup_ ? setup_->EyeGazePreview() : nullptr;
        if (gazeOwner_ != gaze) {
            gazeOwner_ = gaze;
            gazeRejected_ = false;
        }
        if (gaze) {
            // A queued activation belongs to the preview that displayed the consent control.
            ImGui::PushID(gaze);
            DrawEyeGazePreview(*gaze);
            ImGui::PopID();
        }
        if (auto *preview = setup_ ? setup_->PassthroughPreview() : nullptr)
            DrawPassthroughPreview(*preview);
        ImGui::EndChild();

        shell.BeginFooter({16, 12});
        if (Ui::Button({.label = Text("run_test").c_str(),
                        .variant = Ui::ButtonVariant::Primary,
                        .enabled = report.mayRequestTest,
                        .font = fonts.sans,
                        .style = {.width = Ui::StyleWidth::FillAvailable}})) {
            const auto queued = setup_->RequestSetupTest();
            if (queued.HasValue()) {
                request_ = queued.Value();
                testRequestIssue_ = EditorXrSetupIssue::None;
            } else {
                testRequestIssue_ = RequestIssue(queued.ErrorValue());
            }
        }
        const bool close = Ui::Button({.label = Text("close").c_str(),
                                       .variant = Ui::ButtonVariant::Secondary,
                                       .font = fonts.sans,
                                       .style = {.width = Ui::StyleWidth::FillAvailable}});
        shell.EndFooter();
        return close || shell.CloseRequested() ? ModalFrameResult::RequestClose(ModalCloseReason::Completed) : ModalFrameResult::None();
    }
}  // namespace Horo::Editor
