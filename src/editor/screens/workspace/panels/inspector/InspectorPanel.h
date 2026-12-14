#pragma once
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/IWorkspacePanel.h"
#include "Horo/Runtime/Input.h"
#include "add_component/AddComponentRegistry.h"
#include "editor/screens/workspace/panels/inspector/edits/InspectorEditSession.h"
#include "editor/screens/workspace/panels/inspector/physics/editing/PhysicsInspectorSession.h"
#include "navigation/NavigationInspectorSession.h"

#include <imgui.h>
#include <memory>
#include <optional>

namespace Horo::Editor {
    class InspectorContributionView;
    struct PrefabHierarchyEntry;

    class InspectorPanel final : public IWorkspacePanel {
    public:
        /** @brief Catalog scope shared by this surface and its view helpers. */
        static constexpr GuiLocalizationScope kTextScope{"workspace"};

        /** @brief Creates an unattached panel; contribution authority is borrowed only on attachment. */
        InspectorPanel();
        /** @brief Releases all cached restricted projections before attached host teardown. */
        ~InspectorPanel() override;

        [[nodiscard]] std::string GetId() const override {
            return "horo.inspector";
        }

        [[nodiscard]] std::string GetDisplayName() const override {
            return "workspace.panel.inspector";
        }

        [[nodiscard]] WorkspaceDockArea GetDefaultDockArea() const override {
            return WorkspaceDockArea::Right;
        }

        [[nodiscard]] std::vector<std::string> GetObservedEventTypes() const override {
            return {"SceneDocumentChangedEvent", "SelectionChangedEvent"};
        }

        void OnAttach(PanelContext &ctx) override;
        void OnDetach() override;
        /** @brief Releases hidden name-field focus while preserving persistent property drafts.
         * @param command Current frame intent, preserved without publishing a name edit.
         */
        void OnPresentationHidden(EditorWorkspaceViewCommandData &command) override;

        void DrawIcon(ImDrawList *dl, const ImVec2 &pos, const ImVec2 &size, ImU32 color) override;

        void DrawPanel(const ImVec2 &pos, const ImVec2 &size, const EditorWorkspaceViewModel &vm, EditorWorkspaceViewCommandData &cmd,
                       const EditorGuiContext &ctx) override;

        /** @brief Consumes the exact Navigation gesture emitted by the current panel draw.
         * @return The owned request if this frame emitted one that has not been consumed.
         */
        [[nodiscard]] std::optional<NavigationInspectorRequest> TakeNavigationInspectorRequest();

    private:
        void DrawSelection(const EditorWorkspaceViewModel &viewModel, std::span<const SceneSource::SceneObjectId> selectedObjects,
                           EditorWorkspaceViewCommandData &command, const EditorGuiContext &context);
        void DrawComponentEditors(const SceneObject &object, const EditorWorkspaceViewModel &viewModel,
                                  EditorWorkspaceViewCommandData &command, const EditorGuiContext &context);
        void DrawAddComponent(const SceneObject &object, const EditorWorkspaceViewModel &viewModel, EditorWorkspaceViewCommandData &command,
                              const EditorGuiContext &context);
        /** @brief Draw cached portable Physics drafts and submit only explicit complete gestures to the host. */
        void DrawPhysicsInspector(const SceneObject &object, const EditorWorkspaceViewModel &viewModel,
                                  EditorWorkspaceViewCommandData &command, const EditorGuiContext &context);
        /** @brief Projects current navigation authoring state and routes the detached Apply request. */
        void DrawNavigationInspector(const EditorWorkspaceViewModel &view, EditorWorkspaceViewCommandData &command,
                                     const EditorGuiContext &context);

        [[nodiscard]] InspectorNameEdit DrawObjectTitleWidgets(const SceneObject &object, EditorWorkspaceViewCommandData &command,
                                                               const EditorGuiContext &context);
        [[nodiscard]] InspectorTransformEdit DrawTransformWidgets(const EditorGuiContext &context);
        /** @brief Projects Audio Source preview admission and routes the selected intent with current revision evidence. */
        void DrawAudioPreview(const SceneObject &object, const EditorWorkspaceViewModel &viewModel, EditorWorkspaceViewCommandData &command,
                              const EditorGuiContext &context);
        void DrawBehaviors(const SceneObject &object, const EditorWorkspaceViewModel &viewModel, EditorWorkspaceViewCommandData &command,
                           const EditorGuiContext &context) const;

        void ApplyNameEdit(const InspectorNameEdit &edit, const SceneObject &object, EditorWorkspaceViewCommandData &command);
        void ApplyTransformEdit(const InspectorTransformEdit &edit, EditorWorkspaceViewCommandData &command);

        void ApplyCameraEdit(const InspectorCameraEdit &edit, const SceneObject &object, EditorWorkspaceViewCommandData &command);

        void ApplyLightEdit(const InspectorLightEdit &edit, const SceneObject &object, EditorWorkspaceViewCommandData &command);
        void ApplyTriggerVolumeEdit(const InspectorTriggerVolumeEdit &edit, const SceneObject &object,
                                    EditorWorkspaceViewCommandData &command);

        void ApplyAudioSourceEdit(const InspectorAudioSourceEdit &edit, const SceneObject &object, EditorWorkspaceViewCommandData &command);
        void ApplyAudioListenerEdit(const InspectorAudioListenerEdit &edit, const SceneObject &object,
                                    EditorWorkspaceViewCommandData &command);

        /** @brief Presents source ownership and typed navigation for a cached prefab selection without ordinary object editing. */
        void DrawPrefabSelection(const EditorWorkspaceViewModel &viewModel, EditorWorkspaceViewCommandData &command,
                                 const EditorGuiContext &context);
        void DrawEmptyState(EditorWorkspaceViewCommandData &command, const EditorGuiContext &context);
        /** @brief Translates the first emitted edit action to the frame's workspace command. */
        static void AdoptEditAction(EditorWorkspaceViewCommandData &destination, InspectorEditAction action);

        AddComponentRegistry m_addComponents;
        std::unique_ptr<InspectorContributionView> m_contributions;
        Input::InputRouter *m_inputRouter{nullptr};
        Input::InputContextToken *m_workspaceInputContext{}; /**< Borrowed only for this attachment. */
        Input::InputContextToken m_nameInputContext;
        InspectorEditSession m_editSession;
        std::shared_ptr<const PrefabHierarchyProjection> m_prefabPresentation;
        std::optional<PrefabHierarchyTarget> m_prefabPresentedTarget;
        const PrefabHierarchyEntry *m_prefabEntry{}; /**< Borrowed only while m_prefabPresentation pins this exact cache. */
        NavigationInspectorSession m_navigationSession;

        /** @brief Keeps a losing command from carrying a staged request into another frame or context. */
        struct StagedNavigationRequest final {
            ImGuiContext *context;
            int frame;
            NavigationInspectorRequest request;
        };

        std::optional<StagedNavigationRequest> m_navigationRequest;
        PhysicsInspectorSession m_physicsSession;
        bool m_physicsInputError{};
        int m_activeTab{0};
    };
}  // namespace Horo::Editor
