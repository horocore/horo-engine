#pragma once

/** @file HierarchyPanelView.h @brief Hierarchy drawing and transient input state. */

#include "Horo/Editor/Localization/LocalizedGui.h"
#include "Horo/Runtime/Input.h"
#include "editor/screens/workspace/assets/AssetSceneDropRequest.h"
#include "editor/screens/workspace/panels/hierarchy/HierarchyEditSession.h"

#include <array>
#include <functional>
#include <optional>
#include <string_view>
#include <variant>

struct ImDrawList;
struct ImVec2;
using ImU32 = unsigned int;

namespace Horo {
    struct Error;
}

namespace Horo::Editor {
    struct EditorGuiContext;

    /** @brief Workspace data borrowed during a single Hierarchy draw. */
    struct HierarchyPanelFrame {
        HierarchySessionView session;
        const Error *prefabPostCommitError{};
        const Error *prefabHierarchyError{};
        bool prefabHierarchyUnavailable{};
        std::string_view projectName{};
    };

    /** @brief Opens the workspace's prefab creation flow with an authored object selected. */
    struct HierarchyPrefabCreationIntent {
        SceneSource::SceneObjectId object;
    };

    /** @brief Previews or commits asset placement using the actual drag and scene evidence. */
    struct HierarchyAssetPlacementIntent {
        enum class Action : std::uint8_t {
            Preview,
            Instantiate
        };

        Action action{};
        AssetSceneDropRequest drop;
    };

    /** @brief Ordinary scene hierarchy move captured by the panel. */
    struct HierarchyMoveIntent {
        SceneSource::SceneObjectId object;
        std::optional<SceneSource::SceneObjectId> parent;
        DocumentRevision revision;
    };

    /** @brief Workspace-facing outcome of one Hierarchy gesture. */
    using HierarchyPanelIntent =
        std::variant<HierarchyEditIntent, HierarchyMoveIntent, HierarchyPrefabCreationIntent, HierarchyAssetPlacementIntent>;

    /** @brief Synchronous recipient of frame commands, borrowed only while drawing. */
    using HierarchyIntentSink = std::function<void(HierarchyPanelIntent)>;

    /** @brief Owns the drawn Hierarchy and its transient input and projection state. */
    class HierarchyPanelView {
    public:
        /** @brief Catalog scope shared by the workspace adapter and the draw helpers. */
        static constexpr GuiLocalizationScope kTextScope{"workspace"};

        /**
         * @brief Binds the input contexts supplied by the workspace host.
         * @param input Router borrowed until detach.
         * @param workspaceContext Workspace context borrowed until detach.
         */
        void Attach(Input::InputRouter *input, Input::InputContextToken *workspaceContext) noexcept;

        /** @brief Releases the projection and borrowed input contexts. */
        void Detach() noexcept;

        /** @brief Releases this view's rename/search focus and cancels pending focus requests. */
        void ResetTransientInput() noexcept;

        /**
         * @brief Draws the Hierarchy activity icon.
         * @param drawList Activity bar draw list.
         * @param position Icon origin.
         * @param size Available icon area.
         * @param color Resolved activity state color.
         */
        static void DrawIcon(ImDrawList *drawList, const ImVec2 &position, const ImVec2 &size, ImU32 color);

        /**
         * @brief Draws the Hierarchy and captures the resulting user intent without committing editor mutations.
         * @param size Available panel area.
         * @param frame Immutable data borrowed for the frame. The edit session may retain the prefab publication lease.
         * @param emit Nonempty recipient called for each accepted gesture in draw order.
         * @param context Localized GUI services.
         */
        void Draw(const ImVec2 &size, const HierarchyPanelFrame &frame, const HierarchyIntentSink &emit, const EditorGuiContext &context);

    private:
        struct PanelInteractionState;
        struct RowFrame;
        struct RowControls;
        struct RowActionIcon;

        struct RowDrawLayout {
            float listWidth{0.0F};
            float outerPadding{0.0F};
            float uiScale{1.0F};
        };

        void BeginRename(HierarchyNodeId id);
        [[nodiscard]] PanelInteractionState DrawSearch(float panelWidth, float uiScale, const EditorGuiContext &context);
        void UpdateFocusedInputContext(bool searchActive);
        void HandleRenameShortcut(const PanelInteractionState &interaction);
        [[nodiscard]] bool AcceptRowAssetDrop(HierarchyNodeId nodeId, float normalizedRowY, const ImVec2 &rowMin, const ImVec2 &rowMax,
                                              DocumentRevision revision, const HierarchyIntentSink &emit, ImDrawList &drawList) const;
        [[nodiscard]] bool DrawRows(const std::vector<HierarchyVisibleRow> &rows, const RowDrawLayout &layout,
                                    const HierarchyPanelFrame &view, const HierarchyIntentSink &emit, const EditorGuiContext &context);
        [[nodiscard]] RowFrame BuildRowFrame(const HierarchyVisibleRow &row, const RowDrawLayout &layout, DocumentRevision revision,
                                             const HierarchyIntentSink &emit, ImDrawList &drawList, const EditorGuiContext &context);
        /** @brief Accept a hierarchy move on the current row, including a fast release without a prior preview. */
        void AcceptObjectDrop(std::optional<SceneSource::SceneObjectId> parent, const HierarchyIntentSink &emit);
        /** @brief Show the prospective parent and child next to the pointer without changing the tree. */
        void DrawMovePreview(const HierarchyPanelFrame &view, const EditorGuiContext &context) const;
        std::optional<HierarchyMoveIntent> dragSource_;
        bool dropAllowed_{};
        float targetHighlight_{};
        /** @brief Captures a root drag and accepts only ordinary scene parents through typed workspace intent. */
        void DrawPrefabDragDrop(HierarchyNodeId id, const HierarchyIntentSink &emit, const EditorGuiContext &context) const;
        /** @brief Accepts a root placement move to the containing scene root. */
        void AcceptPrefabRootDrop(const HierarchyIntentSink &emit) const;
        /** @brief Draws source-owned actions with explicit protected member boundaries. */
        void DrawPrefabContext(HierarchyNodeId id, bool eligible, const HierarchyIntentSink &emit, const EditorGuiContext &context) const;
        void DrawRowContextMenu(const RowFrame &frame, bool workspaceEligible, bool &pendingDelete, const HierarchyIntentSink &emit,
                                const EditorGuiContext &context);
        [[nodiscard]] RowControls DrawRowControls(const RowFrame &frame, bool workspaceEligible, const EditorGuiContext &context);
        static void DrawRowPresentation(const RowFrame &frame, const RowControls &controls, const EditorGuiContext &context);
        /** @brief Displays cached source failures and placement override status in the reserved row action strip. */
        void DrawPrefabStatus(const RowFrame &frame, const EditorGuiContext &context) const;
        static void DrawRowBackground(const RowFrame &frame, bool hovered);
        static void DrawRowTree(const RowFrame &frame, const RowControls &controls, float centerY);
        static void DrawRowTypeIcon(const RowFrame &frame, const EditorGuiContext &context, float centerY);
        static void DrawRowActionIcon(const RowFrame &frame, float iconSize, const RowActionIcon &action);
        static void DrawRowActions(const RowFrame &frame, const RowControls &controls);
        void ApplyRowInteraction(const RowFrame &frame, const RowControls &controls, bool workspaceEligible,
                                 const HierarchyIntentSink &emit);
        void DrawRowLabel(const RowFrame &frame, const HierarchyIntentSink &emit);

        /** @brief Draws the presentation-only root without adding a scene object or changing selection. */
        [[nodiscard]] bool DrawProjectRoot(const HierarchyIntentSink &emit, const RowDrawLayout &layout, const HierarchyPanelFrame &view,
                                           const EditorGuiContext &context);

        HierarchyEditSession editSession_;
        bool rootExpanded_{true};
        DocumentRevision lastReveal_{};
        std::array<char, 128> searchBuffer_{};
        std::array<char, 129> renameBuffer_{};
        std::optional<HierarchyNodeId> renamingId_;
        bool requestSearchFocus_{false};
        bool requestRenameFocus_{false};
        Input::InputRouter *inputRouter_{nullptr};
        Input::InputContextToken *workspaceInputContext_{nullptr};
        Input::InputContextToken focusedWidgetContext_;
    };
}  // namespace Horo::Editor
