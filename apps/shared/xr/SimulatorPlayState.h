#pragma once
#include "EditorXrSceneGeometry.h"
#include "EditorXrTrackingRoot.h"
#include "Horo/Runtime/FrameScheduler.h"
#include "Horo/XR/XRInputProjection.h"
#include "SimulatorPlayHost.h"
#include "XRSimulatorHostComposition.h"

#include <array>
#include <thread>

namespace Horo::Application::Internal {
    struct SimulatorPlayHost::Impl final : XR::IXRSessionResources, XR::IXRBindingNeutralizer {
        static constexpr std::array AimRoles{XR::XRTrackedDeviceRole::LeftController, XR::XRTrackedDeviceRole::RightController};

        struct BoundInput final {
            XR::XRSessionId session;
            std::unique_ptr<XR::XRActionBindingCoordinator> coordinator;
            std::optional<XR::XRInputProjection> projection;
            Input::FrameNumber lastUnfocusedInputFrame{};
            std::array<Input::FrameNumber, AimRoles.size()> lastUnavailableAimInputFrames{};
        };

        struct SceneState final {
            Runtime::SceneRuntimeId identity;
            std::unique_ptr<Editor::PreparedEditorXrGeometry> geometry;
            Math::Transform root;
            Runtime::RuntimeSceneView geometryView; /**< Non-owning witness for the last successful geometry update. */
            std::uint64_t trackingRootRevision{1};
            bool published{};
        };

        /** @brief Owner-lane Aim pose borrow paired with its exact committed input and Scene facts. */
        struct ActiveAim final {
            SimulatorAimSample publication;
            const XR::XRPoseSample *pose;
        };

        /** @brief Validated Aim pose and its exact device borrowed from one tracking publication. */
        struct TrackedAim final {
            XR::XRDeviceId device;
            const XR::XRPoseSample *pose;
        };
        class Participant;
        class Candidate;
        SimulatorPlayHostComposition composition;
        std::optional<Input::InputActionCollection> input;
        std::optional<Editor::EditorXrSceneSourcePort> source;
        std::shared_ptr<SceneState> scene;
        Runtime::SceneRuntimeId retired;
        std::unique_ptr<XR::XRSimulatorRuntime> runtime;
        std::unique_ptr<BoundInput> candidateInput;
        std::unique_ptr<BoundInput> activeInput;
        std::optional<Editor::EditorPlayXrPreview> preview;
        XR::XRSessionId previewSession;
        std::uint64_t previewTime{};
        Input::FrameNumber committedInputFrame{};
        Editor::EditorPlayState play{Editor::EditorPlayState::Idle};
        bool admitted{};
        bool pendingStep{};
        bool busy{};
        const std::thread::id lane{std::this_thread::get_id()};

        explicit Impl(SimulatorPlayHostComposition value) : composition(std::move(value)) {}

        [[nodiscard]] Result<void> Lane() const;
        [[nodiscard]] bool Readable() const noexcept;
        [[nodiscard]] Result<void> Current(const XR::XRSessionId &session) const;
        [[nodiscard]] Result<void> Prepare(XR::XRSessionPreparation stage, const XR::XRSessionId &candidate,
                                           const XR::XRFeaturePlan &plan) override;
        void Release(XR::XRSessionPreparation stage, const XR::XRSessionId &session) noexcept override;
        void Neutralize(const XR::XRSessionId &session, std::uint64_t revision) noexcept override;
        [[nodiscard]] const XR::XRActionBindingCoordinator *Coordinator() const noexcept;
        void Adopt() noexcept;
        void Revoke() noexcept;
        void Retire(Runtime::SceneRuntimeId identity) noexcept;
        [[nodiscard]] bool PreparationAvailable(const Runtime::RuntimeSceneDefinition &definition,
                                                const Runtime::RuntimeSceneView &view) const noexcept;
        [[nodiscard]] bool HasConsumedView(const XR::XRSimulatorAdvance &advanced) const noexcept;
        [[nodiscard]] Result<void> Validate(const std::shared_ptr<SceneState> &state) const;
        /** @brief Validates the selected role's complete Aim pose in the supplied focus and tracking publication. */
        [[nodiscard]] static std::optional<TrackedAim> FindTrackedAim(const XR::XRTrackingSnapshot &tracking,
                                                                      XR::XRTrackedDeviceRole role) noexcept;
        /** @brief Borrows only the selected controller's current, focused Aim pose until the next host mutation. */
        [[nodiscard]] std::optional<ActiveAim> CurrentAim(XR::XRTrackedDeviceRole role) const noexcept;
        [[nodiscard]] Result<std::shared_ptr<SceneState>> PrepareScene(const Runtime::RuntimeSceneDefinition &definition,
                                                                       const Runtime::RuntimeSceneView &view);
        [[nodiscard]] Result<XR::XRSimulatorCutoff> Cutoff(const Runtime::FrameContext &context) const;
        [[nodiscard]] Result<void> Append(const Runtime::FrameContext &context, const Input::InputCollectionFrame &frame);
        void ObserveView(const XR::XRSimulatorAdvance &advanced) noexcept;
        [[nodiscard]] Result<void> ResetInteractive();
        [[nodiscard]] Result<void> QueueStep();
        [[nodiscard]] Result<void> ResumeAdmission();
        [[nodiscard]] Result<void> Apply(const Editor::XRSimulatorCommand &command);

        struct Operation final {
            Impl &owner;

            explicit Operation(Impl &value) : owner(value) {
                owner.busy = true;
            }

            Operation(const Operation &) = delete;
            Operation &operator=(const Operation &) = delete;

            ~Operation() {
                owner.busy = false;
            }
        };
    };
}  // namespace Horo::Application::Internal
