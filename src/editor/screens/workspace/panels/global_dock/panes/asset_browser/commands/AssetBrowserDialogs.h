#pragma once

/** @file AssetBrowserDialogs.h @brief Transient asset actions and AI authoring dialogs. */

#include "../AssetBrowserCommand.h"
#include "editor/screens/workspace/ai/blackboard/BlackboardWorkspaceDocument.h"
#include "editor/screens/workspace/ai/decisions/panels/DecisionTaskPaletteTypes.h"

#include <cstdint>
#include <span>
#include <string_view>

namespace Horo::AI {
    class DecisionBlackboardProviderMetadata;
}  // namespace Horo::AI

namespace Horo::Editor {
    struct EditorGuiContext;
    struct AssetBrowserInteractionState;

    /** @brief Current directory and borrowed authoring evidence for one modal pass. */
    struct AssetBrowserDialogsView final {
        std::string_view currentDirectory;
        std::span<const DecisionSchemaChoice> decisionSchemas;
        std::span<const DecisionTaskChoice> taskChoices;
        std::span<const BlackboardWorkspaceDocument> blackboards;
        const AI::DecisionBlackboardProviderMetadata *providers{};
        std::uint64_t taskCatalogRevision{};
        bool packageTrustRequired{};
        std::span<const DecisionSchemaChoice> queries;
        const InitialTreeQueryReview *initialTreeQueryReview{};
    };

    /**
     * @brief Draws every modal workflow owned by the Asset Browser pane.
     * @param state Cross-frame popup state and edit buffers.
     * @param view Current directory, registered schema choices and provider evidence.
     * @param emit Synchronous command sink for confirmed operations.
     * @param context Editor GUI services and theme.
     * @param textInputOwned Set when a shared field owns keyboard input. Earlier ownership is retained.
     */
    void DrawAssetBrowserDialogs(AssetBrowserInteractionState &state, const AssetBrowserDialogsView &view,
                                 const AssetBrowserCommandSink &emit, const EditorGuiContext &context, bool &textInputOwned);
}  // namespace Horo::Editor
