#pragma once

/** @file EditorWorkspaceActiveDocument.h @brief Borrowed projections for the workspace's focused document surfaces. */

#include "Horo/Assets/AssetId.h"

#include <memory>

namespace Horo {
    struct Error;
}

namespace Horo::Editor {
    struct BlackboardWorkspaceDocument;
    struct DecisionGraphWorkspaceDocument;
    struct DocumentRecoveryRecord;
    struct EditorWorkspaceViewModel;
    struct EnvironmentQueryWorkspaceDocument;
    struct NavigationDefinitionEditorState;
    struct PCGEditorCatalog;
    struct PCGWorkspaceDocument;
    struct PrefabDocumentSnapshot;
    struct SequenceWorkspaceDocument;
    class SourceDocumentSnapshot;
    class TerrainDocumentHost;
    struct UiCanvasWorkspaceDocument;

    /** @brief Navigation tab's editable presentation state and registered asset. */
    struct ActiveNavigationDocument final {
        NavigationDefinitionEditorState *editor{};
        Assets::AssetId asset;
    };

    /** @brief Current graph and immutable catalog borrowed for one PCG panel draw. */
    struct ActivePCGDocument final {
        const PCGWorkspaceDocument *document{};
        const PCGEditorCatalog *catalog{};
    };

    /** @brief Active Prefab source and its current recovery/presentation evidence. */
    struct ActivePrefabDocument final {
        const PrefabDocumentSnapshot *document{};
        const std::shared_ptr<const DocumentRecoveryRecord> &recovery;
        const Error *documentError{};
        bool postCommitError{};
        bool recoveryAvailable{};
    };

    /** @brief Borrows the Blackboard publication for the focused instance, if present. */
    [[nodiscard]] const BlackboardWorkspaceDocument *FindActiveBlackboardDocument(const EditorWorkspaceViewModel &view);
    /** @brief Borrows the Decision graph publication for the focused instance, if present. */
    [[nodiscard]] const DecisionGraphWorkspaceDocument *FindActiveDecisionGraphDocument(const EditorWorkspaceViewModel &view);
    /** @brief Borrows the Environment Query publication for the focused instance, if present. */
    [[nodiscard]] const EnvironmentQueryWorkspaceDocument *FindActiveEnvironmentQueryDocument(const EditorWorkspaceViewModel &view);
    /** @brief Borrows the Navigation editor for the focused instance, if present. */
    [[nodiscard]] ActiveNavigationDocument FindActiveNavigationDocument(const EditorWorkspaceViewModel &view);
    /** @brief Borrows the PCG publication and catalog for the focused instance. */
    [[nodiscard]] ActivePCGDocument FindActivePCGDocument(const EditorWorkspaceViewModel &view);
    /** @brief Borrows active Prefab presentation and recovery evidence. */
    [[nodiscard]] ActivePrefabDocument FindActivePrefabDocument(const EditorWorkspaceViewModel &view);
    /** @brief Borrows the Sequence publication for the focused instance, if present. */
    [[nodiscard]] const SequenceWorkspaceDocument *FindActiveSequenceDocument(const EditorWorkspaceViewModel &view);
    /** @brief Borrows the source publication for the focused instance, if present. */
    [[nodiscard]] const SourceDocumentSnapshot *FindActiveSourceDocument(const EditorWorkspaceViewModel &view);
    /** @brief Borrows the Terrain host for the focused instance, if present. */
    [[nodiscard]] const TerrainDocumentHost *FindActiveTerrainDocument(const EditorWorkspaceViewModel &view);
    /** @brief Borrows the Canvas publication for the focused instance, if present. */
    [[nodiscard]] const UiCanvasWorkspaceDocument *FindActiveUiCanvasDocument(const EditorWorkspaceViewModel &view);
}  // namespace Horo::Editor
