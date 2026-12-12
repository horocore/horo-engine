#pragma once

#include "EditorProviderOperationBudget.h"
#include "Horo/Editor/AgentSceneSelectionSnapshot.h"
#include "Horo/Editor/IWorkspacePanel.h"
#include "Horo/XR/XRIdentity.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <variant>

namespace Horo {
    class JobSystem;
    class DurableFileSystem;
    class IExternalProcessRunner;
}  // namespace Horo

namespace Horo::XR {
    enum class XRTrackedDeviceRole : std::uint8_t;
}

namespace Horo::Editor {
    class EditorCloudModelProfileStore;
    class EditorCommandMcpSession;
    class EditorImmersiveListening;
    class WorkspacePanelRegistry;

    /** @brief Presents chat through the workspace without consuming its document view model. */
    class EditorLocalAgentPanel : public IWorkspacePanel {
    public:
        using IWorkspacePanel::IWorkspacePanel;

        /** @brief Draws the chat in the allotted workspace bounds.
         * @param size Available panel size.
         * @param command Workspace command output for this frame.
         * @param context Current editor presentation services.
         */
        virtual void DrawChat(const ImVec2 &size, EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) = 0;

        /** @copydoc IWorkspacePanel::DrawPanel */
        void DrawPanel(const ImVec2 &, const ImVec2 &size, const EditorWorkspaceViewModel &, EditorWorkspaceViewCommandData &command,
                       const EditorGuiContext &context) final {
            DrawChat(size, command, context);
        }
    };

    /** @brief Selects which model-provider residences the editor host can expose. */
    enum class EditorModelProviderPolicy {
        AllowCloud,
        LocalOnly
    };

    /** @brief Provider policy and operation limits fixed at editor startup. */
    struct EditorModelProviderOptions final {
        EditorProviderOperationLimits limits;
        EditorModelProviderPolicy policy{EditorModelProviderPolicy::AllowCloud};
    };

    /** @brief Bounded read-only evidence issued by the current Scene-routed XR pointing source. */
    struct EditorLocalAgentXrPointingEvidence final {
        std::uint64_t worldGeneration{};
        std::uint64_t structuralRevision{};
        std::array<std::uint64_t, AgentSceneSelectionSnapshot::MaximumObjects> objects{};
        std::size_t count{};
        bool mounted{};
    };

    /** @brief Owner-lane access to a complete pointing query and its revocable source generation. */
    struct EditorLocalAgentXrPointingPort final {
        /** @brief Synchronous inspection of only the simulator controller explicitly chosen by the user. */
        struct SimulatorAimAccess final {
            std::function<bool(XR::XRTrackedDeviceRole)> available;
            std::function<std::optional<std::uint64_t>(XR::XRTrackedDeviceRole, CancellationToken)> start;
        };

        /** @brief The complete query has more distinct candidates than the review can show. */
        struct RequiresNarrowerTarget final {
            std::uint64_t worldGeneration;
            std::uint64_t structuralRevision;
            bool mounted;
        };

        /** @brief Waiting for the first Scene press, complete evidence, or explicit clarification. */
        using Capture = std::variant<std::monostate, EditorLocalAgentXrPointingEvidence, RequiresNarrowerTarget>;

        /** @brief Accumulates distinct hit identities and atomically withdraws the list on overflow.
         * @param capture Owner-local result being assembled from one complete hit query.
         * @param object Authored object identified by the query.
         * @return True while the full candidate set can still be presented.
         */
        [[nodiscard]] static bool AppendCandidate(Capture &capture, std::uint64_t object) noexcept;

        std::function<bool()> available;
        std::function<std::optional<std::uint64_t>(CancellationToken)> start;
        std::function<std::optional<Capture>(std::uint64_t)> read;
        std::function<void(std::uint64_t)> cancel;
        SimulatorAimAccess simulatorAim{};
    };

    /** @brief Exact active native XR Edit publication. A retired source cancels its lifetime. */
    struct EditorImmersiveEditSource final {
        XR::XRSessionId session;
        XR::XRSpaceId world;
        XR::XRCapabilityRevision capabilities;
        CancellationToken lifetime;

        bool operator==(const EditorImmersiveEditSource &) const noexcept = default;
    };

    /** @brief Editor owner borrows used only while capturing or checking a local Edit plan. */
    struct EditorImmersiveEditPlanningPort final {
        std::function<std::optional<EditorImmersiveEditSource>()> readSource;
        std::function<const EditorCommandMcpSession *()> planningSession;
    };

    /** @brief Editor ownership of model work and panel publication, including while the dock is hidden. */
    struct EditorLocalAgentPanelHost final {
        std::shared_ptr<EditorLocalAgentPanel> panel;
        std::function<void()> poll;

        /** @brief Registers the configured panel on the editor lane, if present.
         * @param registry Workspace owner for the panel registration.
         */
        void RegisterWith(WorkspacePanelRegistry &registry) const;

        /** @brief Advances configured agent work on the editor lane even while the dock is hidden. */
        void Poll() const {
            if (poll)
                poll();
        }
    };

    /** @brief Creates the opt-in model panel without performing I/O.
     * @param jobs Existing editor worker owner. @param files Borrowed durable project filesystem.
     * @param cloudProfiles Optional host-owned user-profile and credential authority.
     * @param processes Optional host process authority for an isolated C++ diagnostic preview. Outlives the panel.
     * @param listening Optional host-owned immersive listening composition.
     * @param options Provider eligibility and optional model and speech operation ceilings for this editor session.
     * @param pointing Optional Scene-routed XR input port. Its owner outlives the panel.
     * @param editPlanning Optional live native Edit and authenticated command authorities, borrowed on the editor lane.
     * @param historyArchiveIdleDays User idle age for local history archiving, or zero to disable it.
     * @return Workspace panel and runtime pump that must remain on the editor lane. */
    [[nodiscard]] EditorLocalAgentPanelHost MakeEditorLocalAgentPanel(
        const JobSystem &jobs, DurableFileSystem &files, std::shared_ptr<EditorCloudModelProfileStore> cloudProfiles = {},
        IExternalProcessRunner *processes = nullptr, EditorImmersiveListening *listening = nullptr, EditorModelProviderOptions options = {},
        EditorLocalAgentXrPointingPort pointing = {}, EditorImmersiveEditPlanningPort editPlanning = {},
        std::uint32_t historyArchiveIdleDays = 0);
}  // namespace Horo::Editor
