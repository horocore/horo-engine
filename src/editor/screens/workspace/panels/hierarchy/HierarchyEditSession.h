#pragma once

#include "Horo/Editor/HierarchyModel.h"
#include "Horo/Scene/SceneObjectId.h"
#include "editor/core/document/EditorDocumentRevision.h"
#include "editor/core/prefab/hierarchy/PrefabHierarchyTarget.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Horo::Input {
    enum class Key : std::uint16_t;
    struct ModifierState;
}

namespace Horo::Runtime {
    struct PrimitiveId;
}

namespace Horo::Editor {
    struct EditorWorkspaceViewCommandData;
    struct EditorWorkspaceViewModel;
    enum class PrefabHierarchyAction : std::uint8_t;
    struct PrefabHierarchyEntry;
    struct PrefabHierarchyProjection;
    struct SceneObject;

    /** @brief Frame data borrowed by the hierarchy; the prefab snapshot is retained with the projected rows. */
    struct HierarchySessionView {
        std::span<const SceneObject> objects;
        DocumentRevision documentRevision;
        std::optional<SceneSource::SceneObjectId> hierarchyRevealObject;
        DocumentRevision hierarchyRevealRevision;
        std::optional<SceneSource::SceneObjectId> primarySelection;
        std::span<const SceneSource::SceneObjectId> selectedObjects;
        const std::shared_ptr<const PrefabHierarchyProjection> &prefabHierarchy;
        const std::optional<PrefabHierarchyTarget> &prefabSelection;
    };

    /**
     * @brief Resolves the deterministic hierarchy presentation type from authored object components.
     * @param object Current read-only scene-object projection.
     * @return Camera, concrete light, audio, mesh, volume, or generic fallback presentation type.
     */
    [[nodiscard]] HierarchyNodeType ResolveHierarchyNodeType(const SceneObject &object) noexcept;

    /** @brief User gesture used to derive one complete hierarchy selection request. */
    enum class HierarchySelectionGesture : std::uint8_t {
        Replace,
        Toggle,
        Range,
    };

    /**
     * @brief Owns Hierarchy projection state and reduces semantic actions.
     *
     * The panel remains responsible for ImGui interaction. This session owns the
     * derived tree and translates semantic actions into typed workspace commands.
     */
    class HierarchyEditSession {
    public:
        /** @brief Reconciles the derived tree, reveal request, and selection. */
        void Synchronize(const HierarchySessionView &viewModel);
        /** @brief Adapts the desktop workspace view to the hierarchy frame data. */
        void Synchronize(const EditorWorkspaceViewModel &viewModel);
        /** @brief Releases all borrowed source cache state at panel detach; later synchronization starts a fresh projection. */
        void Close() noexcept;

        /** @brief Builds and returns visible rows for the supplied search query. */
        [[nodiscard]] const std::vector<HierarchyVisibleRow> &VisibleRows(std::string_view query);

        /** @brief Finds a projected hierarchy node by stable ID. */
        [[nodiscard]] const HierarchyNode *Find(HierarchyNodeId id) const noexcept;

        /** @brief Returns the projected parent of one hierarchy node. */
        [[nodiscard]] std::optional<HierarchyNodeId> ParentId(HierarchyNodeId id) const noexcept;

        /** @brief Returns the selected projected hierarchy node ID. */
        [[nodiscard]] std::optional<HierarchyNodeId> SelectedId() const noexcept;

        /** @brief Reports whether one projected node belongs to the complete selection. */
        [[nodiscard]] bool IsSelected(HierarchyNodeId id) const noexcept;

        /** @brief Selects an existing projected node. */
        void Select(HierarchyNodeId id) noexcept;

        /** @brief Toggles expansion for an existing projected node. */
        void ToggleExpanded(HierarchyNodeId id) noexcept;

        /**
         * @brief Creates a typed complete object-selection command from one hierarchy gesture.
         * @param id Clicked projected object.
         * @param gesture Replace, command-toggle, or visible-row range gesture.
         * @return Typed selection command carrying the complete replacement set.
         */
        [[nodiscard]] EditorWorkspaceViewCommandData SelectCommand(HierarchyNodeId id, HierarchySelectionGesture gesture);

        /** @brief Creates a typed primitive-creation command. */
        [[nodiscard]] static EditorWorkspaceViewCommandData CreateCommand(Runtime::PrimitiveId primitive,
                                                                          std::optional<SceneSource::SceneObjectId> parent);

        /** @brief Creates a typed object-duplication command. */
        [[nodiscard]] static EditorWorkspaceViewCommandData DuplicateCommand(HierarchyNodeId id);

        /** @brief Creates a validated typed object-rename command. */
        [[nodiscard]] static EditorWorkspaceViewCommandData RenameCommand(HierarchyNodeId id, std::string_view name);

        /** @brief Creates a typed command toggling one object's local editor visibility. */
        [[nodiscard]] static EditorWorkspaceViewCommandData ToggleVisibilityCommand(const HierarchyNode &node);

        /** @brief Creates a typed command toggling one object's local editor lock. */
        [[nodiscard]] static EditorWorkspaceViewCommandData ToggleLockCommand(const HierarchyNode &node);

        /** @brief Snapshots the complete current selection into one typed batch-deletion command. */
        [[nodiscard]] EditorWorkspaceViewCommandData DeleteSelectionCommand() const;

        /** @brief Looks up prefab provenance for a presentation-only row alias. @return Exact target or null. */
        [[nodiscard]] const PrefabHierarchyTarget *PrefabTarget(HierarchyNodeId id) const noexcept;
        /** @brief Borrows cached ownership/status metadata without per-frame lookup allocation or source access. */
        [[nodiscard]] const PrefabHierarchyEntry *PrefabEntry(HierarchyNodeId id) const noexcept;
        /** @brief Captures a revision-fenced prefab action without granting the panel mutation authority. */
        [[nodiscard]] EditorWorkspaceViewCommandData PrefabCommand(HierarchyNodeId id, PrefabHierarchyAction action) const;

        /** @brief Reports whether a key/modifier pair is a supported hierarchy deletion shortcut. */
        [[nodiscard]] static bool IsDeleteShortcut(Input::Key key, const Input::ModifierState &modifiers) noexcept;

    private:
        /** @brief Returns the same inclusive visible range while excluding source-owned Prefab aliases.
         * @param id Current ordinary target. @return Authored Scene identities in visible order; empty if either endpoint is unavailable.
         */
        [[nodiscard]] std::vector<SceneSource::SceneObjectId> RangeSelection(HierarchyNodeId id) const;
        /** @brief Expands projected ancestors for a new controller reveal request. */
        void RevealObjectAncestors(const HierarchySessionView &viewModel);

        /** @brief Adds cached immutable prefab rows using collision-checked presentation aliases, never SceneObject IDs. */
        void AppendPrefabRows(const HierarchySessionView &viewModel);
        /** @brief Preserves surviving row aliases before assigning collision-free aliases to new source keys. */
        void PreparePrefabAliases(const HierarchySessionView &viewModel);
        /** @brief Reconciles source-qualified selection after a cache refresh. */
        void SynchronizePrefabSelection(const HierarchySessionView &viewModel);
        HierarchyModel m_model;
        std::shared_ptr<const PrefabHierarchyProjection> m_prefabProjection;
        std::map<PrefabHierarchyTarget, HierarchyNodeId> m_prefabNodeByTarget;
        std::unordered_map<HierarchyNodeId, const PrefabHierarchyEntry *> m_prefabEntryByNode;

        std::vector<HierarchyNodeInput> m_inputs;
        std::unordered_map<HierarchyNodeId, std::optional<HierarchyNodeId>> m_parentByNode;
        std::vector<HierarchyVisibleRow> m_visibleRows;
        DocumentRevision m_projectedRevision{};
        DocumentRevision m_handledRevealRevision{};
        bool m_projectionInitialized{false};
        std::vector<SceneSource::SceneObjectId> m_selectedObjects;
        std::optional<HierarchyNodeId> m_selectionAnchor;
    };
}  // namespace Horo::Editor
