#pragma once
/** @file SimulatorPlayHost.h @brief Shared CPU-only canonical Scene/Play/Input composition for explicit simulator development. */
#include "EditorPlayXrHost.h"
#include "Horo/Editor/XRSimulatorModel.h"
#include "Horo/Runtime/RuntimeDispatchEvidence.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"
#include "Horo/XR/XRInteraction.h"

namespace Horo::Runtime {
    struct FrameContext;
}

namespace Horo::Application::Internal {
    struct SimulatorPlayHostComposition final {
        Input::InputRouter &router;
        Runtime::RuntimeDispatchSource dispatch;
        Duration fixedStep;
        Runtime::SceneObjectId trackingRoot;
        bool workspaceSelectable{}; /**< Defer root selection until the workspace explicitly binds input. */
    };

    /** @brief Exact committed simulator Aim and Scene evidence, without retaining a pose or ray. */
    struct SimulatorAimSample final {
        XR::XRTrackedDeviceRole role;
        XR::XRDeviceId device;
        XR::XRInteractionCutoff cutoff;
        Runtime::SceneRuntimeId scene;
        std::uint64_t structuralRevision{};
        std::uint64_t trackingRootRevision{};
        Input::FrameNumber inputFrame{};
        Input::FrameNumber lastUnfocusedInputFrame{};      /**< Consumed action-ineligible frame in this simulator session. */
        Input::FrameNumber lastUnavailableAimInputFrame{}; /**< Most recent committed tracking frame without this role's valid Aim. */
        std::optional<std::uint64_t> playerAssignment;

        constexpr bool operator==(const SimulatorAimSample &) const noexcept = default;

        /** @brief Checks whether a later committed sample still belongs to the source of a displayed review. */
        [[nodiscard]] constexpr bool SharesSource(const SimulatorAimSample &other) const noexcept {
            return role == other.role && device == other.device && cutoff.session == other.cutoff.session &&
                   cutoff.origin == other.cutoff.origin && cutoff.bindingRevision == other.cutoff.bindingRevision && scene == other.scene &&
                   structuralRevision == other.structuralRevision && trackingRootRevision == other.trackingRootRevision &&
                   lastUnfocusedInputFrame == other.lastUnfocusedInputFrame &&
                   lastUnavailableAimInputFrame == other.lastUnavailableAimInputFrame && playerAssignment == other.playerAssignment;
        }
    };

    /** @brief Application retains this owner through workspace/factory/participant retirement; no native provider is used. */
    class SimulatorPlayHost final : public Editor::IEditorPlayXrHost, public Editor::IXRSimulatorControl {
    public:
        /** @param composition Existing real Input/scheduler parents and explicit authored tracking root.
         * @return Cold adapter; fake runtime is deferred until actual Scene participant preparation. */
        [[nodiscard]] static Result<std::shared_ptr<SimulatorPlayHost>> Create(SimulatorPlayHostComposition composition);
        /** @brief Selects a valid root while detached. @param root Authored object. @return Host or admission failure. */
        [[nodiscard]] Result<Editor::IEditorPlayXrHost *> BindTrackingRoot(Runtime::SceneObjectId root);
        ~SimulatorPlayHost() override;
        [[nodiscard]] Result<void> AttachInput(const Input::InputActionCollection &input,
                                               const Editor::EditorXrSceneSourcePort &geometry) override;
        [[nodiscard]] Result<void> UpdateScene(const Runtime::RuntimeSceneView &scene) override;
        [[nodiscard]] Result<void> SetPlayState(Editor::EditorPlayState state) override;
        [[nodiscard]] Result<void> DetachInput() override;
        [[nodiscard]] std::unique_ptr<Runtime::SceneActivationParticipant> MakeSceneParticipant(
            Editor::EditorMountedXrGeometryCapture mounted = {}) override;
        void RevokeInput() noexcept override;
        /** @brief Revoke and sever every Input/Scene source borrow before the application router is destroyed. */
        void ReleaseInputOwner() noexcept;
        [[nodiscard]] Editor::EditorPlayViewSource ViewSource() const noexcept override;
        [[nodiscard]] std::optional<Editor::EditorPlayXrPreview> Preview() const noexcept override;
        /** @brief Reads the explicitly selected controller's Aim after the corresponding input commit.
         * @param role LeftController or RightController.
         * @return The current receipt for that role, or no receipt when its Aim is unavailable.
         */
        [[nodiscard]] std::optional<SimulatorAimSample> ReadSimulatorAim(XR::XRTrackedDeviceRole role) const noexcept;
        /** @brief Reads complete Scene hits for the exact published Aim sample.
         * @param expected Receipt copied from the current input and Scene presentation.
         * @param output Caller-owned storage for complete authored object identities in hit order.
         * @return The exact number of hits or a typed denial. If the count exceeds capacity or the query fails,
         * output is unchanged.
         */
        [[nodiscard]] Result<std::size_t> QuerySimulatorAim(const SimulatorAimSample &expected,
                                                            std::span<Runtime::SceneObjectId> output) const;
        /** @param context Exact same scheduler BuildInputSnapshot callback. @param raw Same platform committed raw input.
         * @return One canonical Input commit with synthetic contribution, or original typed error after neutralization. */
        [[nodiscard]] Result<void> BuildInputSnapshot(const Runtime::FrameContext &context, const Input::RawInputSnapshot &raw);
        [[nodiscard]] Editor::XRSimulatorView QuerySimulator() const noexcept override;
        [[nodiscard]] Result<void> ApplySimulator(const Editor::XRSimulatorCommand &command) override;
        [[nodiscard]] Result<void> LoadSimulator(const XR::XRSessionId &session, const XR::XRSimulatorScenario &scenario) override;
        [[nodiscard]] Result<XR::XRSimulatorScenario> CaptureSimulator(const XR::XRSessionId &session) const override;

    private:
        struct Impl;
        explicit SimulatorPlayHost(std::unique_ptr<Impl> impl) noexcept;
        std::unique_ptr<Impl> impl_;
    };
}  // namespace Horo::Application::Internal
