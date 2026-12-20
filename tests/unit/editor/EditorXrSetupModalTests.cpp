#include "../../helpers/editor_ui/HeadlessEditorGuiFixture.h"
#include "Horo/XR/XRErrors.h"
#include "Horo/XR/XRFeatureNegotiation.h"
#include "Horo/XR/XRInteraction.h"
#include "Horo/XR/XRSessionErrors.h"
#include "Horo/XR/XRSessionLifecycle.h"
#include "Horo/XR/XRTrackingSnapshot.h"
#include "editor/modals/xr_setup/XrSetupModal.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <format>
#include <imgui_internal.h>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;

    /** @brief Supplies independent session and storage consent states without a physical runtime. */
    struct AnchorConsent final : IEditorXrSpatialAnchorPreview, IEditorXrAnchorStorageConsent {
        EditorXrSpatialAnchorState spatial{};
        EditorXrAnchorStorageState storage{};

        EditorXrSpatialAnchorState ReadSpatialAnchorState() const override {
            return spatial;
        }

        EditorXrAnchorStorageState ReadAnchorStorageState() const override {
            return storage;
        }

        Result<void> ArmSpatialAnchor() override {
            spatial = EditorXrSpatialAnchorState::Armed;
            return Result<void>::Success();
        }

        Result<void> ArmAnchorStorage() override {
            storage = EditorXrAnchorStorageState::Armed;
            return Result<void>::Success();
        }

        void RevokeSpatialAnchor() noexcept override {
            spatial = EditorXrSpatialAnchorState::Ready;
        }

        void RevokeAnchorStorage() noexcept override {
            storage = EditorXrAnchorStorageState::Ready;
        }
    };

    /** @brief Simulates a controller route changing between the availability check and preview admission. */
    struct HapticPort final : IEditorXrHapticPreview {
        const ErrorCodeDescriptor *rejection{};
        std::optional<EditorXrHapticPreviewId> cancelled;
        std::uint64_t requests{};

        bool CanPreviewHaptic(EditorXrHapticHand hand) const noexcept override {
            return hand == EditorXrHapticHand::Right;
        }

        Result<EditorXrHapticPreviewId> QueueHapticPreview(EditorXrHapticIntent intent) override {
            REQUIRE(intent.hand == EditorXrHapticHand::Right);
            if (rejection)
                return Result<EditorXrHapticPreviewId>::Failure(MakeError(*rejection, "private controller detail"));
            return Result<EditorXrHapticPreviewId>::Success({++requests});
        }

        EditorXrHapticPreviewState ReadHapticPreview(EditorXrHapticPreviewId receipt) const noexcept override {
            return receipt.value && receipt.value == requests ? EditorXrHapticPreviewState::Queued : EditorXrHapticPreviewState::Unknown;
        }

        void CancelHapticPreview(EditorXrHapticPreviewId receipt) noexcept override {
            cancelled = receipt;
        }
    };

    /** @brief Simulates a redacted consent state without sampling a device. */
    struct GazePort final : IEditorXrEyeGazePreview {
        EditorXrEyeGazeState state{EditorXrEyeGazeState::Ready};
        bool reject{true};
        bool offerRendering{};
        bool renderingArmed{};

        EditorXrEyeGazeState ReadEyeGazeState() const noexcept override {
            return state;
        }

        Result<void> ArmEyeGaze() override {
            if (reject)
                return Result<void>::Failure(MakeError(XR::XRErrors::PermissionDenied, "private gaze detail"));
            state = EditorXrEyeGazeState::Armed;
            return Result<void>::Success();
        }

        bool CanArmEyeGazeRendering() const noexcept override {
            return offerRendering;
        }

        bool ArmEyeGazeRendering() override {
            if (!offerRendering || reject)
                return false;
            renderingArmed = true;
            state = EditorXrEyeGazeState::Armed;
            return true;
        }

        void RevokeEyeGaze() noexcept override {
            renderingArmed = false;
            state = EditorXrEyeGazeState::Ready;
        }
    };

    /** @brief Records the cold commands submitted through the production modal's setup port. */
    struct SetupPort final : IEditorXrSetup {
        EditorXrSetupReport report;
        EditorXrInspectionSnapshot inspection;
        EditorXrSetupTestId cancelled;
        const ErrorCodeDescriptor *rejection{};
        unsigned refreshes{};
        unsigned requests{};

        AnchorConsent anchors;
        HapticPort *haptics{};
        GazePort *gaze{};

        IEditorXrEyeGazePreview *EyeGazePreview() noexcept override {
            return gaze;
        }

        IEditorXrHapticPreview *HapticPreview() noexcept override {
            return haptics;
        }

        IEditorXrSpatialAnchorPreview *SpatialAnchorPreview() noexcept override {
            return &anchors;
        }

        IEditorXrAnchorStorageConsent *AnchorStorageConsent() noexcept override {
            return &anchors;
        }

        EditorXrSetupReport ReadSetup() const noexcept override {
            return report;
        }

        EditorXrInspectionSnapshot ReadInspection() const noexcept override {
            return inspection;
        }

        Result<EditorXrSetupTestId> RequestSetupTest() override {
            ++requests;
            if (rejection)
                return Result<EditorXrSetupTestId>::Failure(MakeError(*rejection, "private XR provider detail"));
            report.mayRequestTest = false;
            report.test = EditorXrSetupTestState::Queued;
            return Result<EditorXrSetupTestId>::Success({requests});
        }

        void CancelSetupTest(EditorXrSetupTestId request) noexcept override {
            cancelled = request;
        }

        void RequestSetupRefresh() noexcept override {
            ++refreshes;
        }
    };

    /** @brief Drives the production modal and modal host without any native XR or renderer. */
    struct SetupFixture final {
        Tests::EditorGuiContextFixture gui{{560.0F, 520.0F}};
        SetupPort setup;
        EditorModalHost host{gui.editorEvents, gui.input};
        ModalId modalId{0};

        SetupFixture() {
            const auto catalog = std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor/en-US.json";
            REQUIRE(gui.localization.LoadCatalogFile(catalog));
            auto modal = std::make_unique<XrSetupModal>(gui.context, &setup);
            modalId = modal->Id();
            REQUIRE(host.OpenRoot(std::move(modal)).HasValue());
        }

        [[nodiscard]] std::string Draw() {
            gui.imgui.BeginFrame();
            ImGui::LogToBuffer();
            host.Draw();
            const std::string text{ImGui::GetCurrentContext()->LogBuffer.c_str()};
            ImGui::LogFinish();
            gui.imgui.EndFrame();
            return text;
        }

        [[nodiscard]] const std::string &Label(const std::string_view key) const {
            return gui.localization.Get("editor", std::string{"workspace.xr_setup."}.append(key));
        }

        void QueueControl(const std::string_view child, const std::string_view label) {
            const auto *modal = ImGui::FindWindowByName("XrSetup");
            REQUIRE(modal);
            const auto &windows = ImGui::GetCurrentContext()->Windows;
            const auto window = std::ranges::find_if(windows, [modal, child](const ImGuiWindow *candidate) {
                return candidate->ParentWindow == modal && std::string_view{candidate->Name}.find(child) != std::string_view::npos;
            });
            REQUIRE(window != windows.end());
            const void *preview{};
            if (label.starts_with("gaze_"))
                preview = setup.gaze;
            else if (label.starts_with("haptic_"))
                preview = setup.haptics;
            const auto &text = Label(label);
            auto seed = preview ? (*window)->GetID(preview) : (*window)->IDStack.back();
            if (label.starts_with("haptic_")) {
                const auto &inspection = setup.inspection;
                const auto scope = std::format("{}/{}/{}/{}", inspection.runtimeGeneration, inspection.systemGeneration,
                                               inspection.sessionGeneration, inspection.bindingRevision);
                seed = ImHashStr(scope.c_str(), scope.size(), seed);
            }
            ImGui::ActivateItemByID(ImHashStr(text.c_str(), 0, seed));
        }

        void PressControl(const std::string_view child, const std::string_view label) {
            QueueControl(child, label);
            static_cast<void>(Draw());
        }

        void PressSessionTest() {
            PressControl("##ModalFooter", "run_test");
        }
    };

    TEST_CASE("XR Setup retains the consent scope on retry and follows current eye tracking after rejection", "[editor][xr][gaze]") {
        GazePort preview;
        SetupFixture fixture;
        fixture.setup.gaze = &preview;
        static_cast<void>(fixture.Draw());
        fixture.PressControl("##XrSetupBody", "gaze_allow");
        const auto rejected = fixture.Draw();
        REQUIRE(rejected.find(fixture.Label("gaze_rejected")) != std::string::npos);
        CHECK(rejected.find(fixture.Label("gaze_scope")) != std::string::npos);
        CHECK(rejected.find("private gaze detail") == std::string::npos);

        const auto revoke = [&] {
            fixture.PressControl("##XrSetupBody", "gaze_revoke");
            CHECK(preview.state == EditorXrEyeGazeState::Ready);
            CHECK(fixture.Draw().find(fixture.Label("gaze_rejected")) == std::string::npos);
        };
        SECTION("A replacement preview does not inherit the rejection") {
            fixture.setup.gaze = nullptr;
            static_cast<void>(fixture.Draw());
            fixture.setup.gaze = &preview;
            const auto restored = fixture.Draw();
            CHECK(restored.find(fixture.Label("gaze_scope")) != std::string::npos);
            CHECK(restored.find(fixture.Label("gaze_rejected")) == std::string::npos);
        }
        SECTION("A new grant replaces the failure") {
            preview.reject = false;
            fixture.PressControl("##XrSetupBody", "gaze_allow");
            CHECK(fixture.Draw().find(fixture.Label("gaze_armed")) != std::string::npos);
            revoke();
        }
        SECTION("The host reports a current sample after a separate grant") {
            preview.state = EditorXrEyeGazeState::Tracking;
            const auto tracking = fixture.Draw();
            CHECK(tracking.find(fixture.Label("gaze_tracking")) != std::string::npos);
            CHECK(tracking.find(fixture.Label("gaze_rejected")) == std::string::npos);
            revoke();
        }
    }

    TEST_CASE("XR Setup cannot transfer pending gaze approval or rejection to another preview", "[editor][xr][gaze]") {
        GazePort first;
        GazePort replacement;
        first.offerRendering = replacement.offerRendering = true;
        replacement.reject = false;
        SetupFixture fixture;
        fixture.setup.gaze = &first;
        static_cast<void>(fixture.Draw());
        fixture.PressControl("##XrSetupBody", "gaze_allow");
        REQUIRE(fixture.Draw().find(fixture.Label("gaze_rejected")) != std::string::npos);

        SECTION("a pending eye pointing request") {
            fixture.QueueControl("##XrSetupBody", "gaze_allow");
        }
        SECTION("a pending combined rendering request") {
            fixture.QueueControl("##XrSetupBody", "gaze_render_allow");
        }
        fixture.setup.gaze = &replacement;
        const auto text = fixture.Draw();
        CHECK(text.find(fixture.Label("gaze_rejected")) == std::string::npos);
        CHECK(replacement.state == EditorXrEyeGazeState::Ready);
        CHECK_FALSE(replacement.renderingArmed);

        fixture.PressControl("##XrSetupBody", "gaze_allow");
        CHECK(replacement.state == EditorXrEyeGazeState::Armed);
        CHECK_FALSE(replacement.renderingArmed);
    }

    TEST_CASE("XR Setup offers separate gaze rendering consent and withdraws both uses together", "[editor][xr][gaze]") {
        GazePort preview;
        SetupFixture fixture;
        fixture.setup.gaze = &preview;
        CHECK(fixture.Draw().find(fixture.Label("gaze_render_scope")) == std::string::npos);
        preview.offerRendering = true;
        REQUIRE(fixture.Draw().find(fixture.Label("gaze_render_scope")) != std::string::npos);
        fixture.PressControl("##XrSetupBody", "gaze_render_allow");
        const auto rejected = fixture.Draw();
        CHECK(rejected.find(fixture.Label("gaze_rejected")) != std::string::npos);
        CHECK(rejected.find(fixture.Label("gaze_render_scope")) != std::string::npos);
        CHECK_FALSE(preview.renderingArmed);
        preview.reject = false;
        fixture.PressControl("##XrSetupBody", "gaze_render_allow");
        REQUIRE(preview.renderingArmed);
        const auto armed = fixture.Draw();
        CHECK(armed.find(fixture.Label("gaze_rejected")) == std::string::npos);
        CHECK(armed.find(fixture.Label("gaze_revoke_scope")) != std::string::npos);
        fixture.PressControl("##XrSetupBody", "gaze_revoke");
        CHECK_FALSE(preview.renderingArmed);
        CHECK(preview.state == EditorXrEyeGazeState::Ready);
    }

    /** @brief Provides a current focused setup report with stable session identity. */
    void SetCurrentInspection(EditorXrInspectionSnapshot &inspection) {
        inspection.session = XR::XRSessionState::Focused;
        inspection.status = EditorXrInspectionStatus::Current;
        inspection.tracking = XR::XRTrackingState::Active;
        inspection.runtimeGeneration = 1;
        inspection.systemGeneration = 2;
        inspection.sessionGeneration = 3;
        inspection.capabilityRevision = 4;
        inspection.trackingRevision = 5;
        inspection.originRevision = 6;
        inspection.sampleNanoseconds = 1'000'000;
        inspection.focused = true;
        inspection.deviceCount = 2;
    }

    TEST_CASE("XR Setup keeps pending vibration activation with the displayed session on a shared preview port",
              "[editor][xr][setup][haptics]") {
        HapticPort preview;
        SetupFixture fixture;
        fixture.setup.haptics = &preview;
        auto &inspection = fixture.setup.inspection;
        SetCurrentInspection(inspection);
        inspection.bindingRevision = 7;
        static_cast<void>(fixture.Draw());
        fixture.QueueControl("##XrSetupBody", "haptic_right");

        SECTION("The session is replaced") {
            ++inspection.sessionGeneration;
        }
        SECTION("The runtime is replaced with the same local session generation") {
            ++inspection.runtimeGeneration;
        }
        SECTION("The system is replaced with the same local session generation") {
            ++inspection.systemGeneration;
        }
        SECTION("The controller bindings are replaced") {
            ++inspection.bindingRevision;
        }
        static_cast<void>(fixture.Draw());
        CHECK(preview.requests == 0);

        fixture.QueueControl("##XrSetupBody", "haptic_right");
        ++inspection.trackingRevision;
        ++inspection.sampleNanoseconds;
        static_cast<void>(fixture.Draw());
        CHECK(preview.requests == 1);
        REQUIRE(fixture.host.RequestClose(fixture.modalId, ModalCloseReason::Completed).HasValue());
        fixture.host.OnUpdate(0.0F);
        CHECK(preview.cancelled == EditorXrHapticPreviewId{1});
    }

    TEST_CASE("XR Setup ignores a pending vibration activation after a preview port change", "[editor][xr][setup][haptics]") {
        HapticPort first;
        HapticPort replacement;
        SetupFixture fixture;
        fixture.setup.haptics = &first;
        static_cast<void>(fixture.Draw());
        fixture.QueueControl("##XrSetupBody", "haptic_right");

        fixture.setup.haptics = &replacement;
        const auto text = fixture.Draw();
        CHECK(first.requests == 0);
        CHECK(replacement.requests == 0);
        CHECK(text.find(fixture.Label("haptic_queued")) == std::string::npos);

        fixture.PressControl("##XrSetupBody", "haptic_right");
        CHECK(replacement.requests == 1);
        REQUIRE(fixture.host.RequestClose(fixture.modalId, ModalCloseReason::Completed).HasValue());
        fixture.host.OnUpdate(0.0F);
        CHECK_FALSE(first.cancelled);
        CHECK(replacement.cancelled == EditorXrHapticPreviewId{1});
    }

    TEST_CASE("XR Setup never reads or cancels an equal vibration receipt from another port", "[editor][xr][setup][haptics]") {
        HapticPort first;
        HapticPort replacement;
        SetupFixture fixture;
        fixture.setup.haptics = &first;
        static_cast<void>(fixture.Draw());
        fixture.PressControl("##XrSetupBody", "haptic_right");
        REQUIRE(first.requests == 1);
        replacement.requests = first.requests;  // The replacement already owns an unrelated request with the same local ID.
        fixture.setup.haptics = &replacement;
        SECTION("Close before another frame") {}
        SECTION("Drawing the replacement does not adopt its existing preview") {
            CHECK(fixture.Draw().find(fixture.Label("haptic_queued")) == std::string::npos);
        }
        SECTION("A new explicit request belongs to the replacement") {
            fixture.PressControl("##XrSetupBody", "haptic_right");
            REQUIRE(replacement.requests == 2);
            CHECK(fixture.Draw().find(fixture.Label("haptic_queued")) != std::string::npos);
        }
        REQUIRE(fixture.host.RequestClose(fixture.modalId, ModalCloseReason::Completed).HasValue());
        fixture.host.OnUpdate(0.0F);
        if (replacement.requests == 2)
            CHECK(replacement.cancelled == EditorXrHapticPreviewId{2});
        else
            CHECK_FALSE(replacement.cancelled);
    }

    TEST_CASE("XR Setup does not cancel vibration without a receipt", "[editor][xr][setup][haptics]") {
        HapticPort preview;
        SetupFixture fixture;
        fixture.setup.haptics = &preview;
        preview.rejection = &XR::XRErrors::OperationUnsupported;
        static_cast<void>(fixture.Draw());
        fixture.PressControl("##XrSetupBody", "haptic_right");
        REQUIRE(fixture.Draw().find(fixture.Label("haptic_unsupported")) != std::string::npos);
        REQUIRE(fixture.host.RequestClose(fixture.modalId, ModalCloseReason::Completed).HasValue());
        fixture.host.OnUpdate(0.0F);
        CHECK_FALSE(preview.cancelled);
    }

    TEST_CASE("XR Setup distinguishes vibration admission failures and retains only accepted receipts", "[editor][xr][setup][haptics]") {
        HapticPort preview;
        SetupFixture fixture;
        fixture.setup.haptics = &preview;
        REQUIRE(fixture.gui.localization.Prepare(LocaleTag{"en-US"}));
        REQUIRE(fixture.gui.localization.ActivatePrepared());
        static_cast<void>(fixture.Draw());
        const auto press = [&] {
            fixture.PressControl("##XrSetupBody", "haptic_right");
        };
        press();
        REQUIRE(preview.requests == 1);
        REQUIRE(fixture.Draw().find(fixture.Label("haptic_queued")) != std::string::npos);

        const auto reject = [&](const ErrorCodeDescriptor &error, const char *key) {
            preview.rejection = &error;
            press();
            const auto text = fixture.Draw();
            INFO(text);
            CHECK(text.find(fixture.Label(key)) != std::string::npos);
            CHECK(text.find(fixture.Label("haptic_queued")) == std::string::npos);
            CHECK(text.find("private controller detail") == std::string::npos);
        };
        reject(XR::XRErrors::OperationUnsupported, "haptic_unsupported");
        reject(XR::XRErrors::IdentityStale, "haptic_stale");
        reject(XR::XRErrors::OperationUnavailable, "haptic_unavailable");
        reject(XR::XRErrors::OperationInvalid, "haptic_invalid");
        reject(XR::XRErrors::CapacityExceeded, "haptic_capacity");
        SECTION("Closing after rejection still revokes the last accepted preview") {}
        SECTION("Retry clears guidance and replaces the exact receipt") {
            preview.rejection = nullptr;
            press();
            REQUIRE(preview.requests == 2);
            const auto retried = fixture.Draw();
            CHECK(retried.find(fixture.Label("haptic_queued")) != std::string::npos);
            CHECK(retried.find(fixture.Label("haptic_capacity")) == std::string::npos);
        }
        REQUIRE(fixture.host.RequestClose(fixture.modalId, ModalCloseReason::Completed).HasValue());
        fixture.host.OnUpdate(0.0F);
        CHECK(preview.cancelled == EditorXrHapticPreviewId{preview.requests});
    }

    TEST_CASE("XR Setup withholds anchor controls until the host supplies valid permission states", "[editor][xr][setup]") {
        SetupFixture fixture;
        auto &anchors = fixture.setup.anchors;
        anchors.spatial = static_cast<EditorXrSpatialAnchorState>(255);
        anchors.storage = static_cast<EditorXrAnchorStorageState>(255);
        const auto invalid = fixture.Draw();
        CHECK(invalid.find(fixture.Label("anchor_rejected")) != std::string::npos);
        CHECK(invalid.find(fixture.Label("anchor_storage_rejected")) != std::string::npos);
        for (const auto *key : {"anchor_allow", "anchor_revoke", "anchor_storage_allow", "anchor_storage_revoke"})
            CHECK(invalid.find(fixture.Label(key)) == std::string::npos);

        anchors.spatial = EditorXrSpatialAnchorState::Ready;
        anchors.storage = EditorXrAnchorStorageState::Granted;
        const auto current = fixture.Draw();
        CHECK(current.find(fixture.Label("anchor_rejected")) == std::string::npos);
        CHECK(current.find(fixture.Label("anchor_storage_rejected")) == std::string::npos);
        CHECK(current.find(fixture.Label("anchor_allow")) != std::string::npos);
        CHECK(current.find(fixture.Label("anchor_storage_revoke")) != std::string::npos);
    }

    TEST_CASE("XR Setup queues and cancels only its exact session test", "[editor][xr][setup]") {
        SetupFixture fixture;
        fixture.setup.report.requestedProfile = XR::XRFeatureProfile::FoveatedInsetProjection;
        const auto first = fixture.Draw();
        CHECK(fixture.setup.refreshes == 1);
        CHECK(first.find(fixture.Label("test_not_run")) != std::string::npos);
        CHECK(first.find(fixture.Label("profile_foveated_inset")) != std::string::npos);
        fixture.PressSessionTest();
        CHECK(fixture.setup.requests == 0);

        fixture.setup.report.mayRequestTest = true;
        static_cast<void>(fixture.Draw());
        fixture.PressSessionTest();
        REQUIRE(fixture.setup.requests == 1);
        CHECK(fixture.Draw().find(fixture.Label("test_queued")) != std::string::npos);
        REQUIRE(fixture.host.RequestClose(fixture.modalId, ModalCloseReason::Completed).HasValue());
        fixture.host.OnUpdate(0.0F);
        CHECK(fixture.setup.cancelled == EditorXrSetupTestId{1});
        CHECK_FALSE(fixture.host.HasOpenModal());
    }

    TEST_CASE("XR Setup shows configured locomotion comfort while the runtime is unavailable", "[editor][xr][setup][comfort]") {
        SetupFixture fixture;
        REQUIRE(fixture.gui.localization.Prepare(LocaleTag{"en-US"}));
        REQUIRE(fixture.gui.localization.ActivatePrepared());
        CHECK(fixture.Draw().find(fixture.Label("comfort_reduced_motion")) == std::string::npos);

        fixture.setup.report.comfort = EditorXrComfortObservation{.locomotion = EditorXrLocomotionMode::ArmSwing,
                                                                  .teleportAlternative = EditorXrTeleportAlternative::Selected,
                                                                  .reducedMotion = true,
                                                                  .maximumVignetteOpacity = 0.4F,
                                                                  .artificialSpeedCapMetersPerSecond = 2.5F,
                                                                  .snapTurnAngleDegrees = 30.0F};
        const auto configured = fixture.Draw();
        INFO(configured);
        for (const std::string_view text : {"No selected XR runtime", "Reduced motion", "Enabled", "Arm swing",
                                            "Artificial movement speed cap", "2.50 m/s", "30.0°", "Maximum vignette opacity", "40%"})
            CHECK(configured.find(text) != std::string::npos);
        const auto teleport = configured.find("Reduced-motion teleport");
        REQUIRE(teleport != std::string::npos);
        const auto afterTeleport = configured.find("Snap-turn angle", teleport);
        REQUIRE(afterTeleport != std::string::npos);
        CHECK(configured.substr(teleport, afterTeleport - teleport).find("Selected") != std::string::npos);

        fixture.setup.report.comfort = EditorXrComfortObservation{};
        const auto unavailable = fixture.Draw();
        for (const auto *key : {"comfort_disabled", "comfort_movement_none", "comfort_teleport_unavailable", "comfort_use_authored"})
            CHECK(unavailable.find(fixture.Label(key)) != std::string::npos);
        CHECK(unavailable.find(fixture.Label("comfort_teleport_selected")) == std::string::npos);
    }

    TEST_CASE("XR Setup shows Stage boundary advice only for current focused tracking", "[editor][xr][setup][comfort]") {
        using enum EditorXrInspectionStatus;
        SetupFixture fixture;
        REQUIRE(fixture.gui.localization.Prepare(LocaleTag{"en-US"}));
        REQUIRE(fixture.gui.localization.ActivatePrepared());
        auto &inspection = fixture.setup.inspection;
        inspection.session = XR::XRSessionState::Focused;
        inspection.status = Current;
        inspection.tracking = XR::XRTrackingState::Active;
        inspection.runtimeGeneration = 1;
        inspection.systemGeneration = 1;
        inspection.sessionGeneration = 1;
        inspection.capabilityRevision = 1;
        inspection.trackingRevision = 1;
        inspection.originRevision = 1;
        inspection.sampleNanoseconds = 1'000'000;
        inspection.focused = true;
        inspection.stageBoundary = XR::XRStageBoundaryProximity::Near;

        const auto current = fixture.Draw();
        INFO(current);
        CHECK(current.find("Stage boundary") != std::string::npos);
        CHECK(current.find("Near the play-area edge") != std::string::npos);

        SECTION("visible session loses focus while the copied sample is still marked current") {
            inspection.session = XR::XRSessionState::Visible;
            inspection.focused = false;
        }
        SECTION("the exact tracking revision is withdrawn") {
            inspection.trackingRevision = 0;
        }
        SECTION("tracking loss withdraws advice despite a retained revision") {
            inspection.tracking = XR::XRTrackingState::TrackingLost;
        }
        SECTION("native events are pending") {
            inspection.status = EventsPending;
        }
        SECTION("the session observation becomes stale") {
            inspection.status = Stale;
        }
        const auto withdrawn = fixture.Draw();
        INFO(withdrawn);
        CHECK(withdrawn.find("Stage boundary") == std::string::npos);
        CHECK(withdrawn.find("Near the play-area edge") == std::string::npos);
    }

    TEST_CASE("XR Setup refuses oversized tracking summaries and accepts a fresh bounded sample", "[editor][xr][setup][inspection]") {
        using Limits = XR::XRTrackingSnapshotHardLimits;
        SetupFixture fixture;
        auto &inspection = fixture.setup.inspection;
        SetCurrentInspection(inspection);
        inspection.deviceCount = Limits::MaximumDevices;
        inspection.poses.position[2] = Limits::MaximumPoses;
        inspection.poses.orientation[2] = Limits::MaximumPoses;
        inspection.poses.confidence[2] = Limits::MaximumPoses;
        inspection.spaces[0] = Limits::MaximumPoses;
        const auto valid = inspection;
        REQUIRE(fixture.Draw().find(fixture.Label("inspect_poses")) != std::string::npos);
        SECTION("device inventory") {
            ++inspection.deviceCount;
        }
        SECTION("combined pose bins") {
            inspection.poses.orientation[1] = 1;
        }
        SECTION("combined space references") {
            inspection.spaces[1] = 1;
        }
        const auto refused = fixture.Draw();
        CHECK(refused.find(fixture.Label("inspect_waiting")) != std::string::npos);
        CHECK(refused.find(fixture.Label("inspect_devices")) == std::string::npos);
        CHECK(refused.find(fixture.Label("inspect_poses")) == std::string::npos);
        CHECK(refused.find(fixture.Label("inspect_capability_revision")) != std::string::npos);
        inspection = valid;
        ++inspection.trackingRevision;
        CHECK(fixture.Draw().find(fixture.Label("inspect_poses")) != std::string::npos);
    }

    TEST_CASE("XR Setup hides retained tracking observations outside the current inspection", "[editor][xr][setup][inspection]") {
        SetupFixture fixture;
        auto &inspection = fixture.setup.inspection;
        SetCurrentInspection(inspection);
        const auto current = fixture.Draw();
        CHECK(current.find(fixture.Label("inspect_current")) != std::string::npos);
        CHECK(current.find(fixture.Label("inspect_devices")) != std::string::npos);

        using enum EditorXrInspectionStatus;
        SECTION("only a tracked hand with a live generation can expose joint validity") {
            using State = XR::XRTrackedDeviceState;
            auto &hand = inspection.hands.front();
            hand.state = State::Tracked;
            hand.generation = 8;
            hand.validity.position[2] = 23;
            REQUIRE(fixture.Draw().find("23 / 0 / 0") != std::string::npos);
            for (const auto state : {State::TrackingLost, State::Disconnected, State::Count}) {
                hand.state = state;
                const auto text = fixture.Draw();
                CHECK(text.find("23 / 0 / 0") == std::string::npos);
                CHECK(text.find(fixture.Label("inspect_devices")) != std::string::npos);
                CHECK((text.find(fixture.Label("inspect_hand_generation")) != std::string::npos) == (state != State::Count));
            }
            hand.state = State::Tracked;
            hand.generation = 0;
            CHECK(fixture.Draw().find("23 / 0 / 0") == std::string::npos);
            hand.generation = 9;
            CHECK(fixture.Draw().find("23 / 0 / 0") != std::string::npos);
        }
        SECTION("an oversized joint histogram withdraws only that hand's validity") {
            auto &hand = inspection.hands.front();
            hand.state = XR::XRTrackedDeviceState::Tracked;
            hand.generation = 8;
            hand.validity.position[2] = 23;
            hand.validity.confidence[2] = XR::XRHandTrackingHardLimits::JointsPerHand;
            REQUIRE(fixture.Draw().find("23 / 0 / 0") != std::string::npos);
            hand.validity.confidence[1] = 1;
            const auto refused = fixture.Draw();
            CHECK(refused.find("23 / 0 / 0") == std::string::npos);
            CHECK(refused.find(fixture.Label("inspect_poses")) != std::string::npos);
            CHECK(refused.find(fixture.Label("inspect_hand_generation")) != std::string::npos);
            hand.validity.confidence[1] = 0;
            CHECK(fixture.Draw().find("23 / 0 / 0") != std::string::npos);
        }
        SECTION("invalid action evidence is withdrawn independently of current tracking") {
            inspection.bindingRevision = 7;
            inspection.actionCount = 3;
            inspection.activeActionCount = 1;
            inspection.actions.front() = {.deviceGeneration = 2,
                                          .role = XR::XRTrackedDeviceRole::LeftController,
                                          .kind = XR::XRTrackedActionKind::Boolean,
                                          .active = true};
            inspection.actions[1] = {.deviceSlot = 1,
                                     .deviceGeneration = 3,
                                     .role = XR::XRTrackedDeviceRole::RightController,
                                     .kind = XR::XRTrackedActionKind::Boolean};
            inspection.actions[2] = inspection.actions.front();
            inspection.actions[2].bindingIndex = 1;
            inspection.actions[2].active = false;
            const auto valid = inspection;
            REQUIRE(fixture.Draw().find(fixture.Label("inspect_boolean")) != std::string::npos);
            SECTION("binding revision withdrawn") {
                inspection.bindingRevision = 0;
            }
            SECTION("device generation withdrawn") {
                inspection.actions.front().deviceGeneration = 0;
            }
            SECTION("the same source reports contradictory activity for one binding") {
                inspection.actions[1] = inspection.actions.front();
                inspection.actions[1].active = false;
            }
            SECTION("devices within a binding are out of order") {
                std::ranges::swap(inspection.actions[0], inspection.actions[1]);
            }
            SECTION("a later binding uses a replaced device generation") {
                ++inspection.actions[2].deviceGeneration;
            }
            SECTION("a later binding changes the device role") {
                inspection.actions[2].role = XR::XRTrackedDeviceRole::GenericTracker;
            }
            SECTION("the displayed sources exceed the current device inventory") {
                inspection.deviceCount = 1;
            }
            SECTION("a device uses the invalid slot sentinel") {
                inspection.actions[1].deviceSlot = Handle<XR::XRDeviceSlotTag>::InvalidIndex;
            }
            SECTION("active count contradicts the displayed sample") {
                inspection.activeActionCount = 0;
            }
            SECTION("more samples than the display can hold without an omission count") {
                inspection.actionCount = EditorXrInspectionSnapshot::MaximumDisplayedActions + 1;
            }
            const auto text = fixture.Draw();
            CHECK(text.find(fixture.Label("inspect_devices")) != std::string::npos);
            CHECK(text.find(fixture.Label("inspect_action_count")) != std::string::npos);
            CHECK(text.find(fixture.Label("inspect_boolean")) == std::string::npos);
            inspection = valid;
            CHECK(fixture.Draw().find(fixture.Label("inspect_boolean")) != std::string::npos);
        }
        SECTION("loss reports its cause without exposing retained devices or actions") {
            using State = XR::XRTrackingState;
            for (const auto state : {State::PermissionLost, State::TrackingLost, State::SessionLost, State::Count}) {
                inspection.tracking = state;
                const auto text = fixture.Draw();
                CHECK(text.find(fixture.Label("inspect_waiting")) != std::string::npos);
                CHECK(text.find(fixture.Label("inspect_current")) == std::string::npos);
                CHECK(text.find(fixture.Label("inspect_devices")) == std::string::npos);
                CHECK(text.find(fixture.Label("inspect_action_count")) == std::string::npos);
                if (state == State::PermissionLost)
                    CHECK(text.find(fixture.Label("inspect_tracking_permission")) != std::string::npos);
            }
            inspection.tracking = State::Active;
            CHECK(fixture.Draw().find(fixture.Label("inspect_devices")) != std::string::npos);
        }
        SECTION("a live session without current tracking keeps only the admitted plan visible") {
            for (const auto status : {Unfocused, EventsPending, WaitingForSample}) {
                inspection.status = status;
                const auto text = fixture.Draw();
                CHECK(text.find(fixture.Label("inspect_capability_revision")) != std::string::npos);
                CHECK(text.find(fixture.Label("inspect_devices")) == std::string::npos);
                if (status == Unfocused)
                    CHECK(text.find(fixture.Label("inspect_yes")) == std::string::npos);
            }
        }
        SECTION("retired or unavailable states hide both capability and tracking evidence") {
            for (const auto status : {Stale, Unavailable, Idle, static_cast<EditorXrInspectionStatus>(255)}) {
                inspection.status = status;
                const auto text = fixture.Draw();
                CHECK(text.find(fixture.Label("inspect_capability_revision")) == std::string::npos);
                CHECK(text.find(fixture.Label("inspect_devices")) == std::string::npos);
            }
        }
        SECTION("a current label cannot expose retained data without a session generation") {
            inspection.sessionGeneration = 0;
            const auto text = fixture.Draw();
            CHECK(text.find(fixture.Label("inspect_capability_revision")) == std::string::npos);
            CHECK(text.find(fixture.Label("inspect_devices")) == std::string::npos);
        }
        SECTION("an invalidated tracking revision cannot expose the previous sample") {
            inspection.trackingRevision = 0;
            const auto text = fixture.Draw();
            CHECK(text.find(fixture.Label("inspect_waiting")) != std::string::npos);
            CHECK(text.find(fixture.Label("inspect_current")) == std::string::npos);
            CHECK(text.find(fixture.Label("inspect_devices")) == std::string::npos);
        }
        SECTION("focus loss hides a sample even if its status was copied as current") {
            inspection.session = XR::XRSessionState::Visible;
            inspection.focused = false;
            const auto text = fixture.Draw();
            CHECK(text.find(fixture.Label("inspect_unfocused")) != std::string::npos);
            CHECK(text.find(fixture.Label("inspect_current")) == std::string::npos);
            CHECK(text.find(fixture.Label("inspect_devices")) == std::string::npos);
        }
        SECTION("a retired session cannot expose retained negotiation or tracking facts") {
            for (const auto state : {XR::XRSessionState::Stopping, XR::XRSessionState::Lost, XR::XRSessionState::Destroyed}) {
                inspection.session = state;
                const auto text = fixture.Draw();
                CHECK(text.find(fixture.Label("inspect_stale")) != std::string::npos);
                CHECK(text.find(fixture.Label("inspect_capability_revision")) == std::string::npos);
                CHECK(text.find(fixture.Label("inspect_devices")) == std::string::npos);
            }
        }
    }

    TEST_CASE("XR Setup distinguishes available eye-gaze preview from a capability not requested by the profile",
              "[editor][xr][setup][inspection]") {
        using Capability = XR::XRCapability;
        using State = XR::XRCapabilityState;
        using Decision = XR::XRFeatureDecisionState;
        SetupFixture fixture;
        REQUIRE(fixture.gui.localization.Prepare(LocaleTag{"en-US"}));
        REQUIRE(fixture.gui.localization.ActivatePrepared());
        auto &inspection = fixture.setup.inspection;
        inspection.session = XR::XRSessionState::Focused;
        inspection.status = EditorXrInspectionStatus::WaitingForSample;
        inspection.runtimeGeneration = 1;
        inspection.systemGeneration = 2;
        inspection.sessionGeneration = 3;
        inspection.capabilityRevision = 4;
        inspection.focused = true;
        inspection.capabilities = {{{Capability::Projection, State::Available, Decision::Required},
                                    {Capability::ViewSpace, State::Available, Decision::Required},
                                    {Capability::LocalSpace, State::Available, Decision::Required},
                                    {Capability::StageSpace, State::Available, Decision::NotRequested},
                                    {Capability::CanonicalInputProjection, State::Available, Decision::Required},
                                    {Capability::HandTracking, State::Unsupported, Decision::NotRequested},
                                    {Capability::EyeGaze, State::Available, Decision::NotRequested}}};

        const auto text = fixture.Draw();
        const auto stage = text.find(fixture.Label("inspect_stage"));
        const auto afterStage = text.find(fixture.Label("inspect_action_projection"), stage);
        REQUIRE(stage != std::string::npos);
        REQUIRE(afterStage != std::string::npos);
        CHECK(text.substr(stage, afterStage - stage).find(fixture.Label("inspect_not_requested")) != std::string::npos);
        const auto gaze = text.find(fixture.Label("inspect_eye_gaze"));
        REQUIRE(gaze != std::string::npos);
        const auto gazeRow = text.substr(gaze);
        INFO("English gaze row:\n" << gazeRow);
        CHECK(gazeRow.find(fixture.Label("inspect_available")) != std::string::npos);
        CHECK(gazeRow.find("Outside negotiated profile") != std::string::npos);
        CHECK(gazeRow.find(fixture.Label("inspect_not_requested")) == std::string::npos);
        CHECK(text.find(fixture.Label("inspect_redacted")) != std::string::npos);
        CHECK(text.find(fixture.Label("inspect_capture_ms")) == std::string::npos);
        CHECK(text.find(fixture.Label("inspect_poses")) == std::string::npos);

        const auto catalog = std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor/tr-TR.json";
        REQUIRE(fixture.gui.localization.LoadCatalogFile(catalog));
        REQUIRE(fixture.gui.localization.Prepare(LocaleTag{"tr-TR"}));
        REQUIRE(fixture.gui.localization.ActivatePrepared());
        const auto translated = fixture.Draw();
        CHECK(translated.find("Kabul edilen profilin dışında") != std::string::npos);
        CHECK(translated.find("Outside negotiated profile") == std::string::npos);
    }

    TEST_CASE("XR Setup reports a redacted request rejection without replacing retained qualification", "[editor][xr][setup]") {
        SetupFixture fixture;
        fixture.setup.report.mayRequestTest = true;
        fixture.setup.report.test = EditorXrSetupTestState::Passed;
        fixture.setup.report.issue = EditorXrSetupIssue::None;
        static_cast<void>(fixture.Draw());
        const char *guidance = "request_capacity";
        fixture.setup.rejection = &XR::XRErrors::CapacityExceeded;
        SECTION("request serial capacity is exhausted") {}
        SECTION("a runtime capability becomes stale before queuing") {
            guidance = "stale";
            fixture.setup.rejection = &XR::XRErrors::CapabilityStale;
        }
        SECTION("preflight evidence is stale") {
            guidance = "stale";
            fixture.setup.rejection = &XR::XRErrors::LoaderPreflightStale;
        }
        SECTION("the renderer is incompatible with the selected runtime") {
            guidance = "renderer_incompatible";
            fixture.setup.rejection = &XR::XRErrors::OperationIncompatible;
        }
        SECTION("a previous probe still needs cleanup") {
            guidance = "cleanup";
            fixture.setup.rejection = &XR::XRSessionErrors::SetupCleanupPending;
        }
        SECTION("the runtime refuses permission") {
            guidance = "permission_denied";
            fixture.setup.rejection = &XR::XRErrors::PermissionDenied;
        }
        SECTION("the runtime cannot support the selected profile") {
            guidance = "unsupported";
            fixture.setup.rejection = &XR::XRErrors::SystemUnsupported;
        }
        SECTION("the project configuration is invalid") {
            guidance = "invalid";
            fixture.setup.rejection = &XR::XRErrors::OperationInvalid;
        }
        fixture.PressSessionTest();
        const auto rejected = fixture.Draw();
        CHECK(rejected.find(fixture.Label(guidance)) != std::string::npos);
        CHECK(rejected.find(fixture.Label("test_passed")) != std::string::npos);
        CHECK(rejected.find("private XR provider detail") == std::string::npos);

        fixture.setup.rejection = nullptr;
        fixture.PressSessionTest();
        const auto queued = fixture.Draw();
        CHECK(queued.find(fixture.Label("test_queued")) != std::string::npos);
        CHECK(queued.find(fixture.Label(guidance)) == std::string::npos);
    }

    TEST_CASE("XR Setup displays only complete runtime display observations", "[editor][xr][setup]") {
        SetupFixture fixture;
        fixture.setup.report.test = EditorXrSetupTestState::Passed;
        fixture.setup.report.display = EditorXrDisplayObservation{.refreshRateState = XR::XRCapabilityState::Available,
                                                                  .refreshMilliHertz = {72'000, 90'000},
                                                                  .refreshRateCount = 2,
                                                                  .viewExtents = {{{1024, 768}, {1100, 800}}},
                                                                  .viewCount = 2};
        const auto valid = fixture.Draw();
        CHECK(valid.find("72.000 90.000") != std::string::npos);
        const auto firstView = valid.find("1024×768");
        const auto secondView = valid.find("1100×800");
        REQUIRE(firstView != std::string::npos);
        REQUIRE(secondView != std::string::npos);
        CHECK(firstView < secondView);

        auto &display = *fixture.setup.report.display;
        bool refreshInvalid = true;
        SECTION("an oversized refresh inventory is not cropped") {
            display.refreshRateCount = static_cast<std::uint32_t>(display.refreshMilliHertz.size() + 1);
        }
        SECTION("a runtime without refresh admission cannot display retained values") {
            display.refreshRateState = XR::XRCapabilityState::Unsupported;
        }
        SECTION("unordered refresh data is not presented as measured") {
            std::swap(display.refreshMilliHertz[0], display.refreshMilliHertz[1]);
        }
        SECTION("duplicate refresh rates are incomplete evidence") {
            display.refreshMilliHertz[1] = display.refreshMilliHertz[0];
        }
        SECTION("a refresh rate outside the runtime evidence range is not shown") {
            display.refreshMilliHertz[1] = 1'000'001;
        }
        SECTION("a partial stereo measurement cannot stand in for the session") {
            refreshInvalid = false;
            display.viewCount = 1;
        }
        SECTION("a partial quad inventory is withdrawn even with three valid extents") {
            refreshInvalid = false;
            display.viewCount = 3;
            display.viewExtents[2] = {512, 512};
        }
        SECTION("an extent outside the packaged preflight range is unavailable") {
            refreshInvalid = false;
            display.viewExtents[1].width = 65'537;
        }
        SECTION("a view inventory exceeding its capacity is rejected as a whole") {
            refreshInvalid = false;
            display.viewCount = static_cast<std::uint32_t>(display.viewExtents.size() + 1);
        }
        SECTION("an invalid extent withdraws every view in its observation") {
            refreshInvalid = false;
            display.viewExtents[1].height = 0;
        }
        const auto invalid = fixture.Draw();
        CHECK((invalid.find(fixture.Label("display_refresh_unavailable")) != std::string::npos) == refreshInvalid);
        CHECK((invalid.find(fixture.Label("display_views_unavailable")) != std::string::npos) == !refreshInvalid);
        CHECK((invalid.find("72.000") == std::string::npos) == refreshInvalid);
        CHECK((invalid.find("1024×768") != std::string::npos) == refreshInvalid);
    }

    TEST_CASE("XR Setup recovers a complete quad measurement without a refresh inventory", "[editor][xr][setup]") {
        SetupFixture fixture;
        fixture.setup.report.test = EditorXrSetupTestState::Passed;
        fixture.setup.report.display =
            EditorXrDisplayObservation{.viewExtents = {{{1024, 768}, {1100, 800}, {512, 512}, {640, 0}}}, .viewCount = 4};
        CHECK(fixture.Draw().find("1024×768") == std::string::npos);
        fixture.setup.report.display->viewExtents[3].height = 65'536;
        const auto recovered = fixture.Draw();
        CHECK(recovered.find("1024×768 1100×800 512×512 640×65536") != std::string::npos);
        CHECK(recovered.find(fixture.Label("display_refresh_unavailable")) != std::string::npos);
    }

    TEST_CASE("XR Setup shows both the completed failure and the next request rejection", "[editor][xr][setup]") {
        SetupFixture fixture;
        fixture.setup.report.mayRequestTest = true;
        fixture.setup.report.test = EditorXrSetupTestState::Failed;
        fixture.setup.report.issue = EditorXrSetupIssue::Permission;
        fixture.setup.rejection = &XR::XRErrors::CapabilityStale;
        static_cast<void>(fixture.Draw());
        fixture.PressSessionTest();
        const auto text = fixture.Draw();
        CHECK(text.find(fixture.Label("test_failed")) != std::string::npos);
        CHECK(text.find(fixture.Label("permission_denied")) != std::string::npos);
        CHECK(text.find(fixture.Label("stale")) != std::string::npos);
        CHECK(text.find("private XR provider detail") == std::string::npos);
    }
}  // namespace
