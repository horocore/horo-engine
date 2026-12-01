#pragma once

#include "Horo/Editor/ActivityBarLayout.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/WorkspacePanelDropKind.h"
#include "Horo/Editor/WorkspacePanelRegistry.h"
#include "Horo/Prefab/PrefabLimits.h"
#include "ai/blackboard/BlackboardDocumentView.h"
#include "ai/decisions/panels/DecisionTaskPaletteTypes.h"
#include "ai/queries/EnvironmentQueryAuthoringView.h"
#include "editor/screens/workspace/ai/decisions/graph/DecisionGraphCanvas.h"
#include "editor/screens/workspace/ai/decisions/panels/DecisionGraphAuthoringView.h"
#include "editor/screens/workspace/prefab/document/PrefabDocumentPresentation.h"
#include "editor/source_editor/SourceEditorSession.h"
#include "editor/source_editor/SourceEditorWidget.h"
#include "extensions/ExtensionRecoveryView.h"
#include "extensions/activity/ExtensionActivityView.h"
#include "layout/WorkspaceSplitterInteraction.h"
#include "ui_canvas/UiCanvasDocumentView.h"

#include <array>
#include <cstdint>
#include <imgui.h>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Horo::Assets {
    struct AssetRegistryRevision;
}

namespace Horo::Editor {
    struct ActiveNavigationDocument;
    struct ActivePrefabDocument;
    struct BlackboardWorkspaceDocument;
    struct DecisionGraphWorkspaceDocument;
    struct EditorWorkspaceViewCommandData;
    struct EditorWorkspaceViewModel;
    struct GuiContentRegion;
    struct SequenceWorkspaceDocument;
    struct SourceDocumentViewFrame;
    struct UiCanvasWorkspaceDocument;

    class EditorWorkspaceView final : public Input::IInputCaptureOwner {
    public:
        struct WorkspaceLayoutGeometry {
            ImVec2 display{};
            float curY{0.0F};
            float leftActivityW{0.0F};
            float rightActivityW{0.0F};
            float hierarchyW{0.0F};
            float inspectorW{0.0F};
            float centerW{0.0F};
            float bottomDockW{0.0F};
            float availableDockW{0.0F};
            float mainH{0.0F};
            float contentH{0.0F};
            float activityBarH{0.0F};
        };

        struct ActivityBarOptions {
            WorkspaceDockArea area;
            bool indicatorOnRight;
            bool allowDragSources;
        };

        struct ActivityBarGeometry {
            float cellX;
            float contentY;
            float cellWidth;
            float cellHeight;
            float cellGap;
            ImDrawList *drawList;
        };

        struct ActivityBarGroupParams {
            std::size_t groupIndex{0};
            const ActivityBarGroup &group;
            float groupTop{0.0F};
            float groupBottom{0.0F};
            ImVec2 pos{};
            ImVec2 size{};
            const ActivityBarGeometry &geometry;
            const ActivityBarOptions &options;
            bool draggingActivityItem{false};
        };

        EditorWorkspaceView(const EditorGuiContext &context, const WorkspacePanelRegistry &panelRegistry, std::uintptr_t logoTexture,
                            Input::InputRouter &inputRouter, Input::InputContextToken &workspaceInputContext,
                            Extensions::EditorActivityHost *activityHost = nullptr, IEditorGuiRenderer *renderer = nullptr);

        /** @brief Releases transient inspector state before the workspace composition is destroyed. */
        ~EditorWorkspaceView();

        void Draw(const EditorWorkspaceViewModel &viewModel, EditorWorkspaceViewCommandData &outCommand,
                  const GuiContentRegion &contentRegion);

        [[nodiscard]] std::optional<Extensions::EditorActivitySide> UpdateExtensionActivities() {
            m_extensions.SetInputAdmitted(m_inputRouter.IsContextActive(m_workspaceInputContext));
            m_extensions.Update();
            m_extensionRecovery.Update();
            return m_extensions.TakeNativePanelClear();
        }

        void OnInputCaptureCancelled(Input::CaptureCancellationReason reason) noexcept override;
        /** @brief Tears down source presentations when their project document owner leaves or is replaced. */
        void ResetSourceSession() noexcept;

        /** @brief Queues a review for its exact source tab on the next draw. */
        [[nodiscard]] bool StageSourceReview(std::shared_ptr<const SourceReviewOverlay> overlay) {
            return m_sourceSession.StageReview(std::move(overlay));
        }

        /** @brief Reads the exact selected range from the active source's existing presentation. */
        [[nodiscard]] std::optional<SourceContextRange> ReadSourceSelection(const SourceDocumentSnapshot &snapshot) const {
            return m_sourceSession.ReadSelection(snapshot);
        }

    private:
        ExtensionActivityView m_extensions;
        ExtensionRecoveryView m_extensionRecovery;
        const EditorGuiContext &m_context;
        UiCanvasDocumentView m_uiCanvasView;
        const WorkspacePanelRegistry &m_panelRegistry;
        std::uintptr_t m_logoTexture;
        Input::InputRouter &m_inputRouter;
        Input::InputContextToken &m_workspaceInputContext;
        mutable WorkspaceSplitterInteraction m_splitterInteraction;
        mutable Input::InputContextToken m_panelDragContext;
        mutable Input::PointerCaptureToken m_panelDragCapture;
        std::string m_panelDragCandidateId;

        [[nodiscard]] bool EnsurePanelDragCapture();
        [[nodiscard]] bool PanelDragEligible() const noexcept;

        /**
         * @brief Draws the shared activity/document panel drag source payload.
         * @param panelId Stable workspace panel identifier used as the payload.
         * @param panel Panel supplying the drag-preview label.
         */
        void DrawActivityPanelDragSource(const std::string &panelId, const std::shared_ptr<IWorkspacePanel> &panel);

        void DrawMenuBar(const ImVec2 &display, const EditorWorkspaceViewModel &viewModel,
                         EditorWorkspaceViewCommandData &outCommand) const;

        /** @brief Draws project identity and transport below the application menus. */
        void DrawWorkspaceToolbar(const ImVec2 &position, const ImVec2 &size, const EditorWorkspaceViewModel &viewModel,
                                  EditorWorkspaceViewCommandData &outCommand) const;

        /** @brief Draws one startup recovery indication and emits its read-only review or authoring action. */
        void DrawRecoveryBar(const ImVec2 &pos, const ImVec2 &size, const EditorWorkspaceViewModel &viewModel, bool paired,
                             EditorWorkspaceViewCommandData &outCommand) const;

        void DrawExternalConflictBar(const ImVec2 &pos, const ImVec2 &size, EditorWorkspaceViewCommandData &outCommand) const;

        void DrawDockArea(WorkspaceDockArea area, const char *windowId, const ImVec2 &pos, const ImVec2 &size,
                          std::string_view activePanelId, const EditorWorkspaceViewModel &viewModel,
                          EditorWorkspaceViewCommandData &outCommand);
        /** @brief Draws one persistent document tab and emits its select or close command. */
        void DrawDocumentTab(const std::string &panelId, EditorWorkspaceViewCommandData &outCommand, bool active);
        bool DrawNavigationDocument(const ActiveNavigationDocument &document) const;
        /** @brief Draws the host's ordered instance tabs using shared controls and typed lifecycle commands. */
        void DrawWorkspaceDocumentTabs(const EditorWorkspaceViewModel &viewModel, EditorWorkspaceViewCommandData &outCommand);
        /** @brief Resolves the Source publication in document tab order and retires closed input sessions. */
        bool DrawFocusedSourceDocument(const EditorWorkspaceViewModel &viewModel, EditorWorkspaceViewCommandData &outCommand) const;
        /** @brief Presents the focused Source frame or its unavailable state, and clears focus on departure. */
        bool DrawSourceDocument(bool active, const SourceDocumentViewFrame *frame, EditorWorkspaceViewCommandData &outCommand) const;
        std::optional<DocumentInstanceId> m_lastPresentedDocument;

        mutable SourceEditorSession m_sourceSession;
        /** @brief Resolves theme-sized document chrome, including its overflow affordance. */
        [[nodiscard]] float DocumentTabHeight(WorkspaceDockArea area) const;
        /** @brief Draws either the active document or its explicitly focused native panel. */
        void DrawDockContent(WorkspaceDockArea area, const std::shared_ptr<IWorkspacePanel> &panel,
                             const EditorWorkspaceViewModel &viewModel, EditorWorkspaceViewCommandData &outCommand) const;
        /** @brief Draws the active registered PCG document using immutable source and workspace-only state. */
        bool DrawPCGDocument(const EditorWorkspaceViewModel &viewModel, EditorWorkspaceViewCommandData &outCommand) const;
        /** @brief Projects the active Blackboard schema and emits revision-fenced source commands. */
        bool DrawBlackboardDocument(const BlackboardWorkspaceDocument *document, Assets::AssetRegistryRevision registry,
                                    EditorWorkspaceViewCommandData &outCommand) const;

        /** @brief Renders an already admitted immutable Environment Query source. */
        bool DrawEnvironmentQueryDocument(const EditorWorkspaceViewModel &viewModel, EditorWorkspaceViewCommandData &outCommand) const;

        mutable EnvironmentQueryAuthoringView m_environmentQueryAuthoring{m_context.localization, m_context.theme.fonts};

        /** @brief Presents the admitted semantic source without retaining a runtime plan. */
        bool DrawDecisionGraphDocument(const EditorWorkspaceViewModel &viewModel, EditorWorkspaceViewCommandData &outCommand) const;

        mutable BlackboardDocumentDraft m_blackboardDraft;

        /** @brief Uncommitted signed priority tied to one transition and document revision. */
        struct StateMachinePriorityDraft final {
            AI::DecisionNodeId transition;
            std::uint64_t revision{};
            std::int32_t value{};
            std::string widgetId;
        };

        /** @brief Transient selection by semantic identity, scoped to one open graph instance. */
        struct StateMachineSelection final {
            DocumentInstanceId instance;
            AI::DecisionNodeId state;
            AI::DecisionNodeId target;
            AI::DecisionNodeId transition;
            std::optional<StateMachinePriorityDraft> priority{};
        };

        mutable StateMachineSelection m_stateMachineSelection;
        mutable DecisionGraphCanvas m_decisionGraphCanvas;
        mutable DecisionGraphAuthoringView m_decisionGraphAuthoring{m_context.localization, m_context.theme.fonts};
        mutable std::uint64_t m_playDecisionGraphFocusSeen{};
        /** @brief Routes neutral canvas selection and link gestures to the ordinary document owner and controls. */
        void ApplyDecisionCanvasInteraction(const DecisionGraphWorkspaceDocument &document, const DecisionCanvasInteraction &interaction,
                                            EditorWorkspaceViewCommandData &outCommand) const;

        /** @brief Bounded numeric text drafts and stable selection for a Utility document. */
        struct UtilityGraphSelection final {
            DocumentInstanceId instance;
            std::uint64_t revision{};
            AI::DecisionNodeId option;
            DecisionTaskPaletteDraft palette;
            std::optional<std::size_t> row;
            AI::UtilityConsideration score;
            std::array<std::string, 6> fields;
        };

        mutable UtilityGraphSelection m_utilityGraphSelection;
        /** @brief Projects saved Blackboard score inputs and emits typed Utility authoring commands. */
        void DrawUtilityGraph(const EditorWorkspaceViewModel &viewModel, const DecisionGraphWorkspaceDocument &document,
                              EditorWorkspaceViewCommandData &outCommand) const;
        /** @brief Draws the active Sequence document and routes its timeline intent.
         * @param document Focused immutable Sequence, or null when another surface is active.
         * @param outCommand Frame command to update on interaction.
         * @return True when the active document is a Sequence. */
        bool DrawSequenceDocument(const SequenceWorkspaceDocument *document, EditorWorkspaceViewCommandData &outCommand) const;
        /** @brief Routes the active Canvas projection and its selected action. */
        bool DrawUiCanvasDocument(const UiCanvasWorkspaceDocument *document, EditorWorkspaceViewCommandData &outCommand) const;
        /** @brief Draws source-only controls and the isolated stage using shared themed components. */
        bool DrawPrefabDocument(const ActivePrefabDocument &document, const EditorWorkspaceViewModel &viewportModel,
                                EditorWorkspaceViewCommandData &outCommand) const;
        /** @brief Draw the active real terrain asset through the existing viewport panel. */
        bool DrawTerrainDocument(const EditorWorkspaceViewModel &viewModel, EditorWorkspaceViewCommandData &outCommand) const;
        /** @brief Refreshes transient widget drafts only when their immutable source publication changes. */
        void RefreshPrefabNameDrafts(const PrefabDocumentSnapshot &source) const;
        /** @brief Emits source-local edits from persistent bounded widget buffers. */
        void DrawPrefabSourceFields(const PrefabDocumentSnapshot &source, EditorWorkspaceViewCommandData &outCommand) const;
        mutable std::optional<PrefabDocumentFence> m_prefabNameFence;
        mutable std::string m_prefabNameScope;
        mutable std::vector<std::array<char, Prefab::PrefabHardLimits::ObjectNameBytes + 1>> m_prefabNameDrafts;
        void DrawDocumentTabs(const EditorWorkspaceViewModel &viewModel, EditorWorkspaceViewCommandData &outCommand);
        /** @brief Calculates clamped dock geometry from native and extension visibility without mutating layout or submitting UI. */
        [[nodiscard]] WorkspaceLayoutGeometry CalculateWorkspaceGeometry(const EditorWorkspaceViewModel &viewModel, const ImVec2 &display,
                                                                         float activityBarH, float curY) const;
        void DrawMiddleAndBottomDocks(const WorkspaceLayoutGeometry &geo, const EditorWorkspaceViewModel &viewModel,
                                      EditorWorkspaceViewCommandData &outCommand);
        /** @brief Draws the bottom extension drawer or native full/split dock, preserving command publication order. */
        void DrawBottomDock(const WorkspaceLayoutGeometry &geo, const EditorWorkspaceViewModel &viewModel,
                            EditorWorkspaceViewCommandData &outCommand);
        void DrawWorkspaceDropTarget(const char *targetNodeId, const char *id, const ImVec2 &position, const ImVec2 &size,
                                     WorkspacePanelDropKind kind, EditorWorkspaceViewCommandData &outCommand) const;

        void DrawActivityBar(const ImVec2 &pos, const ImVec2 &size, const WorkspacePanelRegistry &registry,
                             const EditorWorkspaceViewModel &viewModel, EditorWorkspaceViewCommandData &outCommand,
                             ActivityBarOptions options);
        void DrawActivityBarGroup(const ActivityBarGroupParams &params, const EditorWorkspaceViewModel &viewModel,
                                  EditorWorkspaceViewCommandData &outCommand);
        /** @brief Draws native items followed by extension items in one clipped rail group and publishes any native-panel clear command. */
        void DrawCombinedActivityBarGroup(const ActivityBarGroupParams &params, const EditorWorkspaceViewModel &viewModel,
                                          EditorWorkspaceViewCommandData &outCommand);
        bool DrawActivityDropSlot(ActivityBarSlot slot, float y, bool draggingActivityItem, const ActivityBarGeometry &geometry,
                                  EditorWorkspaceViewCommandData &outCommand) const;
        float DrawActivityItem(const std::string &panelId, float y, const ActivityBarGeometry &geometry,
                               const EditorWorkspaceViewModel &viewModel, EditorWorkspaceViewCommandData &outCommand,
                               ActivityBarOptions options, const std::shared_ptr<IWorkspacePanel> &panel);
    };
}  // namespace Horo::Editor
