#include "AssetBrowserWorkspaceCommand.h"

#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/commands/WorkspaceAiAuthoringRequests.h"

#include <utility>

namespace Horo::Editor {
    namespace {
        using Command = EditorWorkspaceViewCommand;

        /** @brief Selects the workspace route for an operation using one path. */
        [[nodiscard]] Command PathRoute(const AssetBrowserPathRequest::Action action) {
            using enum AssetBrowserPathRequest::Action;
            switch (action) {
                case Navigate:
                    return Command::NavigateContentBrowser;
                case Delete:
                    return Command::DeleteContentBrowserEntry;
                case Duplicate:
                    return Command::DuplicateContentBrowserAsset;
                case Copy:
                    return Command::CopyContentBrowserAsset;
                case Cut:
                    return Command::CutContentBrowserAsset;
                case Paste:
                    return Command::PasteContentBrowserAsset;
                case Reimport:
                    return Command::ReimportContentBrowserAsset;
                case Reveal:
                    return Command::RevealContentBrowserEntry;
                case CreateLuaBehavior:
                    return Command::CreateLuaBehavior;
                case CreateNativeBehavior:
                    return Command::CreateNativeBehavior;
            }
            return Command::None;
        }

        /** @brief Selects the workspace route for a directory or clipboard action. */
        [[nodiscard]] Command DirectoryRoute(const AssetBrowserAction action) {
            using enum AssetBrowserAction;
            switch (action) {
                case Back:
                    return Command::NavigateContentBrowserBack;
                case Forward:
                    return Command::NavigateContentBrowserForward;
                case Parent:
                    return Command::NavigateContentBrowserUp;
                case Refresh:
                    return Command::RefreshContentBrowser;
                case CancelClipboard:
                    return Command::CancelContentBrowserClipboard;
            }
            return Command::None;
        }

        /** @brief Maps typed requests at the workspace boundary, keeping payload validation with the existing owners. */
        struct WorkspaceRoutes final {
            EditorWorkspaceViewCommandData operator()(std::monostate) const {
                return {};
            }

            EditorWorkspaceViewCommandData operator()(const AssetBrowserAction action) const {
                return {.command = DirectoryRoute(action)};
            }

            EditorWorkspaceViewCommandData operator()(AssetBrowserPathRequest &&request) const {
                return {.command = PathRoute(request.action), .stringPayload = std::move(request.path)};
            }

            EditorWorkspaceViewCommandData operator()(AssetBrowserNameRequest &&request) const {
                auto route = Command::RenameContentBrowserEntry;
                if (request.action == AssetBrowserNameRequest::Action::CreateFolder)
                    route = Command::CreateContentBrowserFolder;
                else if (request.action == AssetBrowserNameRequest::Action::CreateSequence)
                    route = Command::CreateSequenceAsset;
                return {.command = route, .stringPayload = std::move(request.path), .secondaryStringPayload = std::move(request.name)};
            }

            EditorWorkspaceViewCommandData operator()(ContentBrowserAssetTransferRequest &&request) const {
                return {.command = Command::TransferContentBrowserAsset, .contentBrowserTransfer = std::move(request)};
            }

            EditorWorkspaceViewCommandData operator()(AssetBrowserImportRequest &&request) const {
                return {.menuInvocation = EditorMenuInvocation{.action = EditorMenuAction::ImportAssets,
                                                               .assetDestination = std::move(request.destination)}};
            }

            EditorWorkspaceViewCommandData operator()(const AssetBrowserRecentRequest request) const {
                return {.command = Command::OpenRecentAiAsset, .recentAiAsset = request.asset};
            }

            EditorWorkspaceViewCommandData operator()(SourceOpenRequest &&request) const {
                return {.command = Command::OpenSourceFile, .sourceOpenRequest = std::move(request)};
            }

            EditorWorkspaceViewCommandData operator()(BlackboardCreationRequest &&request) const {
                return {.command = Command::CreateBlackboardSchema,
                        .ai = WorkspaceAiAuthoringRequests{.newBlackboard = std::move(request)}};
            }

            EditorWorkspaceViewCommandData operator()(StateMachineCreationRequest &&request) const {
                return {.command = Command::CreateStateMachine, .ai = WorkspaceAiAuthoringRequests{.newStateMachine = std::move(request)}};
            }

            EditorWorkspaceViewCommandData operator()(TaskDecisionCreationRequest &&request) const {
                return {.command = Command::CreateTaskDecision, .ai = WorkspaceAiAuthoringRequests{.newTaskDecision = std::move(request)}};
            }

            EditorWorkspaceViewCommandData operator()(InitialTreeQueryReviewRequest &&request) const {
                return {.command = Command::ReviewInitialTreeQuery,
                        .ai = WorkspaceAiAuthoringRequests{.initialTreeQueryReview = std::move(request)}};
            }

            EditorWorkspaceViewCommandData operator()(EnvironmentQueryCreationRequest &&request) const {
                return {.command = Command::CreateEnvironmentQuery,
                        .ai = WorkspaceAiAuthoringRequests{.newEnvironmentQuery = std::move(request)}};
            }
        };
    }  // namespace

    /** @copydoc ToWorkspaceCommand */
    EditorWorkspaceViewCommandData ToWorkspaceCommand(AssetBrowserCommand command) {
        return std::visit(WorkspaceRoutes{}, std::move(command));
    }

    /** @copydoc ApplyAssetBrowserCommand */
    void ApplyAssetBrowserCommand(AssetBrowserCommand command, EditorWorkspaceViewCommandData &workspace) {
        auto routed = ToWorkspaceCommand(std::move(command));
        switch (routed.command) {
            case Command::OpenSourceFile:
                workspace.command = routed.command;
                workspace.sourceOpenRequest = std::move(routed.sourceOpenRequest);
                return;
            case Command::CreateLuaBehavior:
            case Command::CreateNativeBehavior:
                workspace.command = routed.command;
                workspace.stringPayload = std::move(routed.stringPayload);
                return;
            default:
                workspace = std::move(routed);
        }
    }
}  // namespace Horo::Editor
