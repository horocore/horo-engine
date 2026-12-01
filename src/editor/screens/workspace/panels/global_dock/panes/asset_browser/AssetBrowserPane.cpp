#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/AssetBrowserPane.h"

#include "editor/screens/workspace/ai/blackboard/BlackboardWorkspaceDocument.h"
#include "editor/screens/workspace/ai/decisions/panels/DecisionTaskPaletteTypes.h"
#include "AssetBrowserView.h"
#include "AssetBrowserWorkspaceCommand.h"
#include "Horo/Editor/GuiLiveReload.h"
#include "Horo/Prefab/PrefabErrors.h"
#include "commands/AssetBrowserDialogs.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserGrid.h"

#include <functional>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Borrows only the projected fields used by the Asset Browser. */
        [[nodiscard]] AssetBrowserView ProjectAssetBrowser(const EditorWorkspaceViewModel &model) {
            const bool isAssetRoot = model.contentBrowser.rootKind == ContentBrowserRootKind::Assets;
            const bool canCreateBlackboard = isAssetRoot && model.blackboardCreationAvailable;
            const bool canCreateStateMachine = canCreateBlackboard && !model.decisionSchemaChoices.empty();
            return {.directory = model.contentBrowser,
                    .clipboard = model.contentBrowserClipboard,
                    .dropFence = model.assetDropFence,
                    .migrationRequired = GuiLive::HostSymbol<&Prefab::PrefabErrors::MigrationRequired>(),
                    .recentAiAssets = model.recentAiAssets,
                    .operationError = model.contentBrowserOperationError,
                    .taskCatalogRevision = model.availableBehaviorsRevision,
                    .canNavigateBack = model.contentBrowserCanNavigateBack,
                    .canNavigateForward = model.contentBrowserCanNavigateForward,
                    .canCreateQuery = isAssetRoot && model.environmentQueryCreationAvailable,
                    .canCreateBlackboard = canCreateBlackboard,
                    .canCreateStateMachine = canCreateStateMachine,
                    .canCreateTask = canCreateStateMachine && !model.decisionTaskChoices.empty()};
        }
    }  // namespace

    /** @copydoc AssetBrowserPane::Attach */
    void AssetBrowserPane::Attach(IEditorUiTextures *textures) noexcept {
        m_cardRenderer.Attach(textures);
    }

    /** @copydoc AssetBrowserPane::Detach */
    void AssetBrowserPane::Detach() noexcept {
        m_cardRenderer.Detach();
    }

    /** @copydoc AssetBrowserPane::Reveal */
    void AssetBrowserPane::Reveal(const std::string_view absolutePath) {
        m_interactionSession.State().browse.RevealSelection(absolutePath);
    }

    /** @copydoc AssetBrowserPane::Draw */
    void AssetBrowserPane::Draw(const ImVec2 &contentOrigin, const float contentWidth, const EditorWorkspaceViewModel &viewModel,
                                EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) {
        bool textInputOwned = command.sourceTextInputOwned;
        const auto enqueue = [&command](AssetBrowserCommand request) {
            ApplyAssetBrowserCommand(std::move(request), command);
        };
        const AssetBrowserCommandSink sink = std::cref(enqueue);
        DrawAssetBrowserGrid(contentOrigin, contentWidth, ProjectAssetBrowser(viewModel), sink, context, m_interactionSession,
                             m_cardRenderer);
        const AssetBrowserDialogsView dialogs{.currentDirectory = viewModel.contentBrowser.absoluteCurrentPath,
                                               .decisionSchemas = viewModel.decisionSchemaChoices,
                                               .taskChoices = viewModel.decisionTaskPaletteChoices,
                                               .blackboards = viewModel.blackboardDocuments,
                                               .providers = viewModel.decisionProviderMetadata.get(),
                                               .taskCatalogRevision = viewModel.availableBehaviorsRevision,
                                               .packageTrustRequired = viewModel.decisionPackageActivationTrustRequired};
        DrawAssetBrowserDialogs(m_interactionSession.State(), dialogs, sink, context, textInputOwned);
        command.sourceTextInputOwned = command.sourceTextInputOwned || textInputOwned;
    }
}  // namespace Horo::Editor
