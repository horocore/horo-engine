#pragma once

#include "EditorProviderOperationBudget.h"
#include "Horo/Editor/IWorkspacePanel.h"

#include <functional>
#include <memory>

namespace Horo {
    class JobSystem;
    class DurableFileSystem;
    class IExternalProcessRunner;
}  // namespace Horo

namespace Horo::Editor {
    class EditorCloudModelProfileStore;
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
     * @return Workspace panel and runtime pump that must remain on the editor lane. */
    [[nodiscard]] EditorLocalAgentPanelHost MakeEditorLocalAgentPanel(const JobSystem &jobs, DurableFileSystem &files,
                                                                      std::shared_ptr<EditorCloudModelProfileStore> cloudProfiles = {},
                                                                      IExternalProcessRunner *processes = nullptr,
                                                                      EditorImmersiveListening *listening = nullptr,
                                                                      EditorModelProviderOptions options = {});
}  // namespace Horo::Editor
