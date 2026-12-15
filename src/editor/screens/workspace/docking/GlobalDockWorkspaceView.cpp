#include "GlobalDockWorkspaceView.h"

#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/GuiLiveReload.h"
#include "Horo/Editor/IGlobalDockPane.h"
#include "Horo/Prefab/PrefabErrors.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/ai/WorkspaceAiPresentation.h"
#include "editor/screens/workspace/assets/AssetSceneDropFence.h"
#include "editor/screens/workspace/assets/browser/ContentBrowserWorkspacePresentation.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/AssetBrowserPane.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/AssetBrowserView.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/AssetBrowserWorkspaceCommand.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/commands/AssetBrowserDialogs.h"

#include <algorithm>
#include <functional>
#include <limits>
#include <utility>
#include <variant>

namespace Horo::Editor {
    namespace {
        /** @brief Borrows only the projected fields used by the Asset Browser grid and toolbar. */
        [[nodiscard]] AssetBrowserView ProjectAssetBrowser(const EditorWorkspaceViewModel &model) {
            const auto &browser = model.ContentBrowser();
            const bool isAssetRoot = browser.directory.rootKind == ContentBrowserRootKind::Assets;
            const bool canCreateBlackboard = isAssetRoot && model.Ai().blackboardCreationAvailable;
            const bool canCreateStateMachine = canCreateBlackboard && !model.Ai().decisionSchemaChoices.empty();
            const bool canCreateQueryTree = canCreateStateMachine && !model.Ai().behaviorTreeQueryChoices.empty() &&
                                            std::ranges::any_of(model.Ai().behaviorTreeTaskChoices, [](const auto &choice) {
                return choice.queryOutput && choice.version <= std::numeric_limits<std::uint16_t>::max();
            });
            return {.directory = browser.directory,
                    .clipboard = browser.clipboard,
                    .dropFence = model.AssetDropFence(),
                    .migrationRequired = Prefab::PrefabErrors::MigrationRequired,
                    .recentAiAssets = browser.recentAiAssets,
                    .operationError = model.contentBrowserOperationError,
                    .taskCatalogRevision = model.availableBehaviorsRevision,
                    .canNavigateBack = browser.canNavigateBack,
                    .canNavigateForward = browser.canNavigateForward,
                    .canCreateQuery = isAssetRoot && model.Ai().environmentQueryCreationAvailable,
                    .canCreateBlackboard = canCreateBlackboard,
                    .canCreateSequence = isAssetRoot && browser.canCreateSequence,
                    .canCreateStateMachine = canCreateStateMachine,
                    .canCreateTask = canCreateStateMachine && !model.Ai().decisionTaskChoices.empty(),
                    .canCreateQueryTree = canCreateQueryTree};
        }
    }  // namespace

    /** @copydoc DrawWorkspaceAssetBrowser */
    void DrawWorkspaceAssetBrowser(AssetBrowserPane &pane, const GlobalDockPaneDrawContext &context) {
        const auto &model = context.viewModel;
        const auto view = ProjectAssetBrowser(model);
        const AssetBrowserDialogsView dialogs{.currentDirectory = view.directory.absoluteCurrentPath,
                                              .decisionSchemas = model.Ai().decisionSchemaChoices,
                                              .taskChoices = model.Ai().decisionTaskPaletteChoices,
                                              .blackboards = model.Ai().blackboardDocuments,
                                              .providers = model.Ai().decisionProviderMetadata.get(),
                                              .taskCatalogRevision = model.availableBehaviorsRevision,
                                              .packageTrustRequired = model.Ai().decisionPackageActivationTrustRequired,
                                              .queries = model.Ai().behaviorTreeQueryChoices,
                                              .initialTreeQueryReview = model.Ai().initialTreeQueryReview.get()};
        const auto enqueue = [&command = context.command](AssetBrowserCommand request) {
            ApplyAssetBrowserCommand(std::move(request), command);
        };
        const AssetBrowserCommandSink sink = std::cref(enqueue);
        // Routing an interaction can replace the frame command, so keep keyboard ownership through the draw.
        bool textInputOwned = context.command.sourceTextInputOwned;
        GuiLive::Invoke<&AssetBrowserPane::Draw>(context.gui.theme.liveReload, pane, context.contentOrigin, context.contentWidth, view,
                                                 dialogs, sink, context.gui, textInputOwned);
        context.command.sourceTextInputOwned = context.command.sourceTextInputOwned || textInputOwned;
    }

    /** @copydoc ApplyBuildOutputNavigation */
    void ApplyBuildOutputNavigation(BuildOutputNavigation &&navigation, EditorWorkspaceViewCommandData &command) {
        if (const auto *decision = std::get_if<BuildOutputPlayDecisionLink>(&navigation)) {
            command.command = EditorWorkspaceViewCommand::NavigatePlayDecisionDiagnostic;
            command.playDecisionDiagnosticSequence = decision->sequence;
        } else if (auto *source = std::get_if<DiagnosticSourceRequest>(&navigation)) {
            command.command = EditorWorkspaceViewCommand::OpenDiagnosticSource;
            command.diagnosticSource = std::move(*source);
        }
    }
}  // namespace Horo::Editor
