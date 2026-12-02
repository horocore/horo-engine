#include "../EditorWorkspaceScreen.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "../EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/source/SourceWorkspacePresentation.h"
#include "editor/screens/workspace/commands/WorkspaceAiDocumentCommands.h"
#include "editor/screens/workspace/ai/blackboard/BlackboardWorkspaceDocument.h"
#include "editor/screens/workspace/ui_canvas/UiCanvasWorkspaceAction.h"
#include "editor/screens/workspace/ui_canvas/UiCanvasWorkspaceDocument.h"
#include "../docking/WorkspacePathText.h"
#include "SourceDocumentCloseActions.h"
#include "Horo/Editor/BlackboardReferenceEdit.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorModalHost.h"
#include "Horo/Editor/EditorServiceRegistry.h"
#include "Horo/Editor/PartitionedWorldWorkspace.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "Horo/Editor/SourceDocumentService.h"
#include "Horo/Foundation/JobSystem.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "Horo/Foundation/Paths.h"
#include "editor/core/document/SceneDocumentComparison.h"
#include "editor/modals/gameplay_behavior/GameplayBehaviorFilenameModal.h"
#include "editor/modals/packages/PackageModal.h"
#include "editor/modals/play_topology/PlayTopologyModal.h"
#include "editor/modals/prefab_creation/PrefabCreationModal.h"
#include "editor/modals/prefab_review/PrefabReviewModals.h"
#include "editor/modals/save_load/SaveLoadManagerModalFactory.h"
#include "editor/modals/scene_compare/SceneConflictCompareModalFactory.h"
#include "editor/modals/world_layer/CreateWorldLayerModal.h"
#include "editor/screens/workspace/gameplay/GameplayBehaviorDestination.h"
#include "editor/screens/workspace/prefab/assets/PrefabApplyRecovery.h"
#include "editor/screens/workspace/prefab/assets/PrefabCreation.h"

#include <algorithm>
#include <format>
#include <portable-file-dialogs.h>
#include <span>
#include <utility>

namespace Horo::Editor::WorkspaceScreenDetail {
    namespace {
        /** @brief Formats bounded creation diagnostics after the workspace lifetime fence passes. */
        std::string PrefabCreationFailureMessage(const PrefabCreationOutcome *outcome, const ILocalizationService &localization) {
            std::string message = EditorWorkspaceScreen::kTextScope.Text(localization, "prefab.create.failed");
            if (!outcome)
                return message;
            if (outcome->error)
                message += std::format("\n{}", outcome->error->message);
            constexpr std::size_t maximumVisibleBoundaries{32};
            const auto count = (std::min)(outcome->boundaries.size(), maximumVisibleBoundaries);
            for (const auto &boundary : std::span{outcome->boundaries}.first(count)) {
                message += std::format("\n{}: {}", boundary.source.value, boundary.property);
                if (boundary.target)
                    message += std::format(" -> {}", boundary.target->value);
            }
            if (count < outcome->boundaries.size())
                message += std::format("\n{} {}", outcome->boundaries.size() - count,
                                       EditorWorkspaceScreen::kTextScope.Text(localization, "prefab.create.more_diagnostics"));
            for (const auto &receipt : outcome->files)
                if (receipt.recoveryError)
                    message += std::format("\n{}: {}", receipt.path.generic_string(), receipt.recoveryError->message);
            return message;
        }

    }  // namespace

    /** @copydoc WorkspaceSourceDocumentCommands::HandleMenuAction */
    bool WorkspaceSourceDocumentCommands::HandleMenuAction(EditorWorkspaceController *controller, const EditorMenuAction action) const {
        if (controller && (action == EditorMenuAction::SaveScene || action == EditorMenuAction::Undo || action == EditorMenuAction::Redo)) {
            const auto &model = controller->ViewModel();
            for (const auto &source : model.Source().documents) {
                if (source.Identity().instance != model.ActiveDocument())
                    continue;
                EditorWorkspaceViewCommandData command;
                if (action == EditorMenuAction::SaveScene) {
                    command.command = EditorWorkspaceViewCommand::SaveSourceDocument;
                    command.sourceSave = SourceSaveRequest{source.Identity().instance, source.Revision(), {}};
                } else {
                    command.command = EditorWorkspaceViewCommand::SourceDocumentInteraction;
                    command.sourceInteraction = SourceHistoryRequest{source.Identity().instance, source.Revision(),
                                                                     action == EditorMenuAction::Undo ? SourceHistoryDirection::Undo
                                                                                                      : SourceHistoryDirection::Redo};
                }
                controller->ProcessCommand(command);
                return true;
            }
            const auto canvas = std::ranges::find_if(model.uiCanvasDocuments, [&](const auto &entry) {
                return entry.identity.instance == model.ActiveDocument();
            });
            if (canvas != model.uiCanvasDocuments.end()) {
                if (action == EditorMenuAction::SaveScene && !canvas->dirty)
                    return true;
                UiCanvasActionKind kind = UiCanvasActionKind::Save;
                if (action == EditorMenuAction::Undo)
                    kind = UiCanvasActionKind::Undo;
                else if (action == EditorMenuAction::Redo)
                    kind = UiCanvasActionKind::Redo;
                const UiCanvasWorkspaceAction canvasAction{.kind = kind, .document = canvas->identity.instance, .state = canvas->state};
                controller->ProcessCommand({.command = EditorWorkspaceViewCommand::UiCanvas}, &canvasAction);
                return true;
            }
            const auto blackboard = std::ranges::find_if(model.blackboardDocuments, [&](const auto &entry) {
                return entry.snapshot.document.instance == model.ActiveDocument();
            });
            if (blackboard != model.blackboardDocuments.end()) {
                const auto &snapshot = blackboard->snapshot;
                BlackboardDocumentOperation operation = BlackboardDocumentOperation::Save;
                if (action == EditorMenuAction::Undo)
                    operation = BlackboardDocumentOperation::Undo;
                if (action == EditorMenuAction::Redo)
                    operation = BlackboardDocumentOperation::Redo;
                controller->ProcessCommand(
                    {.command = EditorWorkspaceViewCommand::BlackboardDocument,
                     .ai = WorkspaceAiAuthoringRequests{
                         .blackboard = BlackboardWorkspaceRequest{.fence = {snapshot.document.instance, snapshot.revision},
                                                                  .operation = operation}}});
                return true;
            }
            const auto query = std::ranges::find_if(model.environmentQueryDocuments, [&](const auto &entry) {
                return entry.identity.instance == model.ActiveDocument();
            });
            if (query != model.environmentQueryDocuments.end()) {
                using enum EnvironmentQueryEditAction;
                if (query->settings || query->perception) {
                    const auto operation = action == EditorMenuAction::Undo ? Undo : action == EditorMenuAction::Redo ? Redo : Save;
                    controller->ProcessCommand(MakeEnvironmentQueryEditCommand(*query, operation));
                }
                return true;
            }
            const auto graph = std::ranges::find_if(model.decisionGraphDocuments, [&](const auto &entry) {
                return entry.identity.instance == model.ActiveDocument();
            });
            if (graph != model.decisionGraphDocuments.end()) {
                if (graph->editable) {
                    auto operation = DecisionHistoryAction::Save;
                    if (action == EditorMenuAction::Undo)
                        operation = DecisionHistoryAction::Undo;
                    if (action == EditorMenuAction::Redo)
                        operation = DecisionHistoryAction::Redo;
                    controller->ProcessCommand(MakeDecisionHistoryCommand(*graph, operation));
                }
                return true;
            }
        }
        return false;
    }

    /** @copydoc EditorWorkspaceScreen::HandleMenuInvocation */
    bool EditorWorkspaceScreen::HandleMenuInvocation(const EditorMenuInvocation &invocation) {
        EditorMenuAction action = invocation.action;
        if (OpenWorkspaceManager(action))
            return true;
        if (sourceCommands_.HandleMenuAction(controller_.get(), action))
            return true;
        action = NormalizeSceneSaveAction(action);
        if (HandlePrimitiveMenu(invocation))
            return true;
        if (const auto persisted = HandleScenePersistenceMenu(action); persisted.has_value())
            return *persisted;
        return HandleDocumentHistoryMenu(action);
    }

    /** @brief Promotes an untitled document's Save to the existing Save As route without creating any source write authority. */
    EditorMenuAction EditorWorkspaceScreen::NormalizeSceneSaveAction(EditorMenuAction action) const {
        if (controller_ && action == EditorMenuAction::SaveScene && !controller_->HasActivePCGDocument() &&
            !controller_->CurrentScenePath())
            return EditorMenuAction::SaveSceneAs;
        return action;
    }

    /** @brief Preserves exact primitive payload and document selection through the ordinary controller command. */
    bool EditorWorkspaceScreen::HandlePrimitiveMenu(const EditorMenuInvocation &invocation) {
        if (!controller_ || invocation.action != EditorMenuAction::CreatePrimitive || !invocation.primitive)
            return false;
        EditorWorkspaceViewCommandData command;
        command.command = EditorWorkspaceViewCommand::CreatePrimitive;
        command.primitivePayload = invocation.primitive;
        command.objectPayload = controller_->ViewModel().primarySelection;
        controller_->ProcessCommand(command);
        PublishViewportSceneIfChanged();
        return true;
    }

    /** @brief Distinguishes an unrelated action from the real Save As dialog's accepted/cancelled result. */
    std::optional<bool> EditorWorkspaceScreen::HandleScenePersistenceMenu(EditorMenuAction action) {
        if (!controller_ || (action != EditorMenuAction::SaveSceneAs && action != EditorMenuAction::SaveSceneCopyAs))
            return {};
        return SaveSceneAs(action == EditorMenuAction::SaveSceneCopyAs);
    }

    /** @brief Routes ordinary Save/Undo/Redo through existing canonical document history. */
    bool EditorWorkspaceScreen::HandleDocumentHistoryMenu(EditorMenuAction action) {
        using enum EditorMenuAction;
        if (!controller_ || (action != SaveScene && action != Undo && action != Redo))
            return false;
        EditorWorkspaceViewCommandData command;
        if (action == SaveScene)
            command.command = EditorWorkspaceViewCommand::SaveScene;
        else if (action == Undo)
            command.command = EditorWorkspaceViewCommand::UndoScene;
        else
            command.command = EditorWorkspaceViewCommand::RedoScene;
        controller_->ProcessCommand(command);
        PublishViewportSceneIfChanged();
        return true;
    }

    /** @brief Opens the actual workspace manager surface while keeping each feature's authority private to its existing owner. */
    bool EditorWorkspaceScreen::OpenWorkspaceManager(EditorMenuAction action) {
        if (action == EditorMenuAction::ManagePackages) {
            OpenPackagesModal();
            return true;
        }
        if (action != EditorMenuAction::OpenSaveLoadManager)
            return false;
        const auto binding = controller_ ? controller_->PlaySaveBinding() : std::weak_ptr<EditorPlayRuntimeBinding>{};
        if (const auto opened = modalHost_.OpenRoot(MakeSaveLoadManagerModal(context_, binding)); opened.HasError())
            LOG_WARN("editor.play.save", "Manager admission failed: %s", opened.ErrorValue().message.c_str());
        return true;
    }

    /** @copydoc EditorWorkspaceScreen::SaveSceneAs */
    bool EditorWorkspaceScreen::SaveSceneAs(const bool copyOnly) {
        const auto &currentPath = controller_->CurrentScenePath();
        const std::filesystem::path projectRoot{controller_->ProjectRoot()};
        const std::filesystem::path suggestedPath = currentPath.value_or(ProjectLayout::ScenesRoot(projectRoot) / "main.horo");

        auto nativeDialogContext =
            input_.router.PushContext(Input::InputContextId{"editor.native_dialog.scene_save"}, Input::InputContextKind::NativeDialog);
#if defined(__APPLE__)
        // portable-file-dialogs forwards this value to AppleScript's
        // `default name`, where a full path is interpreted as a literal
        // filename and its separators become colons.
        const std::string dialogDefault = WorkspacePathText(suggestedPath.filename());
#else
        const std::string dialogDefault = WorkspacePathText(suggestedPath);
#endif
        pfd::save_file dialog(std::string{context_.localization.Get("editor", copyOnly ? "workspace.scene_save_copy_as.title"
                                                                                       : "workspace.scene_save_as.title")},
                              dialogDefault,
                              {std::string{EditorWorkspaceScreen::kTextScope.Text(context_.localization, "scene_save.file_type")},
                               "*.horo"});
        const std::string selected = dialog.result();
        if (selected.empty()) {
            return true;
        }

        std::filesystem::path destination = WorkspaceNativePath(selected);
        if (destination.extension().empty()) {
            destination += ".horo";
        }
        if (!destination.is_absolute()) {
            LOG_ERROR("editor.scene_document", "Native scene destination dialog returned a non-absolute path '%s'.",
                      WorkspacePathText(destination).c_str());
            return true;
        }
        std::error_code canonicalError;
        const std::filesystem::path normalized = std::filesystem::weakly_canonical(destination, canonicalError);
        if (canonicalError) {
            LOG_ERROR("editor.scene_document", "Scene destination '%s' could not be normalized: %s", WorkspacePathText(destination).c_str(),
                      canonicalError.message().c_str());
            return true;
        }

        EditorWorkspaceViewCommandData command;
        command.command = copyOnly ? EditorWorkspaceViewCommand::SaveSceneCopyAs : EditorWorkspaceViewCommand::SaveSceneAs;
        command.stringPayload = WorkspacePathText(normalized);
        controller_->ProcessCommand(command);
        PublishViewportSceneIfChanged();
        return true;
    }

    /** @copydoc WorkspaceSourceDocumentCommands::OpenCloseModal */
    bool WorkspaceSourceDocumentCommands::OpenCloseModal(EditorWorkspaceController &controller,
                                                         const EditorWorkspaceViewCommandData &command, EditorModalHost &modalHost,
                                                         const EditorGuiContext &context) {
        if (!command.documentInstance)
            return false;
        const auto open = [&](SourceDocumentCloseModal::Close close, const std::string &name) {
            static_cast<void>(modalHost.OpenRoot(
                std::make_unique<SourceDocumentCloseModal>(context, closeLifetime_, std::move(close), name)));
            return true;
        };
        const auto snapshot = controller.SourceDocuments().Snapshot(*command.documentInstance);
        if (snapshot.HasValue() && snapshot.Value().Dirty()) {
            const SourceSaveRequest request{*command.documentInstance, snapshot.Value().Revision(), {}};
            return open(BindSourceDocumentClose(controller, request), snapshot.Value().Identity().key.source.Value());
        }
        const auto &canvases = controller.ViewModel().uiCanvasDocuments;
        const auto canvas = std::ranges::find_if(canvases, [&](const auto &document) {
            return document.identity.instance == *command.documentInstance && document.dirty;
        });
        if (canvas != canvases.end())
            return open(BindSourceDocumentClose(controller, canvas->state), canvas->identity.key.source.Value());
        const auto &queries = controller.ViewModel().environmentQueryDocuments;
        const auto query = std::ranges::find_if(queries, [&](const auto &entry) {
            return entry.identity.instance == *command.documentInstance && entry.dirty;
        });
        if (query != queries.end()) {
            const EnvironmentQueryDocumentFence fence{query->identity.instance, query->revision};
            return open(BindSourceDocumentClose(controller, fence), query->identity.key.source.Value());
        }
        const auto &blackboards = controller.ViewModel().blackboardDocuments;
        const auto blackboard = std::ranges::find_if(blackboards, [&](const auto &document) {
            return document.snapshot.document.instance == *command.documentInstance && document.snapshot.dirty;
        });
        if (blackboard != blackboards.end()) {
            const auto &schema = blackboard->snapshot;
            const BlackboardDocumentFence fence{schema.document.instance, schema.revision};
            return open(BindSourceDocumentClose(controller, fence), schema.document.key.source.Value());
        }
        const auto &graphs = controller.ViewModel().decisionGraphDocuments;
        const auto graph = std::ranges::find_if(graphs, [&](const auto &document) {
            return document.identity.instance == *command.documentInstance && document.dirty;
        });
        if (graph == graphs.end())
            return false;
        const DecisionGraphDocumentFence fence{graph->identity.instance, graph->revision};
        return open(BindSourceDocumentClose(controller, fence), graph->identity.key.source.Value());
    }

    /** @copydoc EditorWorkspaceScreen::OpenPackagesModal */
    void EditorWorkspaceScreen::OpenPackagesModal() {
        if (!controller_ || !packages_.acquire)
            return;
        const auto acquire = packages_.acquire;
        const std::filesystem::path root{controller_->ProjectRoot()};
        const auto opened = modalHost_.OpenRoot(std::make_unique<PackageModal>(context_, [acquire, root] {
            return acquire(root);
        }, packages_.gameplayModuleOwner, [this, root] {
            if (!controller_ || root != std::filesystem::path{controller_->ProjectRoot()} || HasDirtyDocuments())
                return false;
            const auto play = controller_->ViewModel().playState;
            return play == EditorPlayState::Idle || play == EditorPlayState::Failed;
        }, packages_.importerModuleOwner));
        if (opened.HasError())
            LOG_WARN("editor.packages", "Package modal admission failed: %s", opened.ErrorValue().code.Value().c_str());
    }

    /** @copydoc EditorWorkspaceScreen::OpenPlayTopologyProfilesModal */
    void EditorWorkspaceScreen::OpenPlayTopologyProfilesModal() {
        if (!controller_ || !projectServices_.durableFiles)
            return;
        if (const auto &model = controller_->ViewModel();
            model.playState != EditorPlayState::Idle && model.playState != EditorPlayState::Failed)
            return;
        const std::filesystem::path root{controller_->ProjectRoot()};
        auto store =
            std::make_unique<Application::PlayTopologyStore>(*projectServices_.durableFiles, root / "config" / "play_topologies.json",
                                                             root / ".horo" / "local" / "play_topology_overrides.json");
        const auto opened = modalHost_.OpenRoot(std::make_unique<PlayTopologyModal>(context_, std::move(store)));
        if (opened.HasError())
            LOG_WARN("editor.play_topology", "Profile modal admission failed: %s", opened.ErrorValue().message.c_str());
    }

    /** @copydoc EditorWorkspaceScreen::OpenSceneComparison */
    void EditorWorkspaceScreen::OpenSceneComparison() {
        Result<SceneDocumentComparisonRequest> captured = controller_->CaptureExternalSceneComparison();
        if (captured.HasError()) {
            LOG_ERROR("editor.scene_document", "External scene comparison failed: %s", captured.ErrorValue().message.c_str());
            return;
        }
        std::string displayPath = WorkspacePathText(captured.Value().absoluteScenePath);
        auto load = [request = std::move(captured).Value()](const CancellationToken &) -> Result<SceneConflictComparisonProjection> {
            auto loaded = LoadSceneDocumentComparison(request);
            if (loaded.HasError())
                return Result<SceneConflictComparisonProjection>::Failure(loaded.ErrorValue());

            auto comparison = std::move(loaded).Value();
            const bool hasDifferences = comparison.HasDifferences();
            return Result<SceneConflictComparisonProjection>::Success({
                .objects = std::move(comparison.objects),
                .addedOnDisk = comparison.addedOnDisk,
                .removedFromDisk = comparison.removedFromDisk,
                .modified = comparison.modified,
                .hasDifferences = hasDifferences,
            });
        };
        const auto opened = modalHost_.OpenRoot(
            MakeSceneConflictCompareModal(context_, services_.Get<JobSystem>(), std::move(displayPath), std::move(load)));
        if (opened.HasError()) {
            LOG_WARN("editor.scene_document", "External scene comparison modal could not open: %s", opened.ErrorValue().message.c_str());
        }
    }

    /** @copydoc EditorWorkspaceScreen::OpenPrefabApplyRecovery */
    void EditorWorkspaceScreen::OpenPrefabApplyRecovery(const std::shared_ptr<const PrefabApplyRecoveryCandidate> &candidate) {
        if (!candidate || !controller_ || candidate != controller_->ViewModel().prefabApplyRecovery)
            return;
        const auto &root = controller_->ProjectRoot();
        std::array paths{WorkspacePortablePathText(candidate->prefab.path.lexically_relative(root)),
                         WorkspacePortablePathText(candidate->scene.path.lexically_relative(root))};
        auto confirm = [this, candidate, lifetime = std::weak_ptr<const void>{workspaceControllerLifetime_}] {
            if (lifetime.expired() || candidate != controller_->ViewModel().prefabApplyRecovery)
                return PrefabApplyRecoveryNotice::Failed;
            controller_->ProcessCommand(
                {.command = EditorWorkspaceViewCommand::RestorePrefabApplyRecovery, .prefabApplyRecovery = candidate});
            return controller_->ViewModel().prefabApplyRecoveryNotice;
        };
        const auto opened = modalHost_.OpenRoot(
            MakePrefabApplyRecoveryModal(context_, std::move(paths), candidate->action, std::move(confirm)));
        if (opened.HasError())
            LOG_WARN("editor.prefab", "Paired Prefab recovery review could not open: %s", opened.ErrorValue().message.c_str());
    }

    /** @copydoc EditorWorkspaceScreen::OpenPrefabExternalComparison */
    void EditorWorkspaceScreen::OpenPrefabExternalComparison(const PrefabDocumentFence &fence) {
        const auto &model = controller_->ViewModel();
        const auto found = std::ranges::find_if(model.prefabDocuments, [&](const auto &source) {
            return source.fence.owner == fence.owner && source.fence.instance == fence.instance && source.fence.revision == fence.revision;
        });
        if (found == model.prefabDocuments.end() || !found->externalConflict || !found->externalComparison)
            return;
        const auto comparison = found->externalComparison;
        auto keep = [this, fence, comparison, lifetime = std::weak_ptr<const void>{workspaceControllerLifetime_}] {
            if (lifetime.expired())
                return;
            controller_->ProcessCommand({.command = EditorWorkspaceViewCommand::PrefabDocument,
                                         .prefabFence = fence,
                                         .prefabExternalComparison = comparison,
                                         .prefabAction = PrefabDocumentAction::KeepExternalDraft});
        };
        const std::shared_ptr<const PrefabExternalDifferences> differences{comparison, &comparison->differences};
        const auto opened = modalHost_.OpenRoot(MakePrefabExternalComparisonModal(context_, differences, std::move(keep)));
        if (opened.HasError())
            LOG_WARN("editor.prefab", "External prefab comparison could not open: %s", opened.ErrorValue().message.c_str());
    }

    /** @copydoc EditorWorkspaceScreen::SavePrefabAs */
    void EditorWorkspaceScreen::SavePrefabAs(const PrefabDocumentFence &fence) {
        auto context =
            input_.router.PushContext(Input::InputContextId{"editor.native_dialog.prefab_save"}, Input::InputContextKind::NativeDialog);
        const auto filename = context_.localization.Get("editor", "workspace.prefab_document.save_as_filename");
#if defined(__APPLE__)
        const std::string suggestion = filename;
#else
        const auto suggestion = WorkspacePathText(ProjectLayout::AssetRoot(controller_->ProjectRoot()) / WorkspaceNativePath(filename));
#endif
        const auto selected = pfd::save_file(context_.localization.Get("editor", "workspace.prefab_document.save_as"), suggestion,
                                             {context_.localization.Get("editor", "workspace.prefab_document.file_type"), "*.prefab"})
                                  .result();
        if (selected.empty())
            return;
        auto destination = WorkspaceNativePath(selected);
        if (destination.extension().empty())
            destination += ".prefab";
        controller_->ProcessCommand({.command = EditorWorkspaceViewCommand::PrefabDocument,
                                     .prefabFence = fence,
                                     .prefabSaveDestination = destination.lexically_normal(),
                                     .prefabAction = PrefabDocumentAction::SaveAs});
    }

    /** @copydoc EditorWorkspaceScreen::OpenWorldLayerCreation */
    void EditorWorkspaceScreen::OpenWorldLayerCreation(const WorldDocumentFence &expected) {
        const auto opened = modalHost_.OpenRoot(
            std::make_unique<CreateWorldLayerModal>(context_, expected, [this](std::string name, const WorldDocumentFence &fence) {
            if (!controller_)
                return Result<PartitionedWorldSnapshotLease>::Failure(MakeError(WorldDocumentErrors::Lifecycle));
            return controller_->WorldDocuments().CreateLayer(std::move(name), fence);
        }));
        if (opened.HasError() && controller_)
            controller_->Notifications().Publish("world_layers", NotificationSeverity::Error,
                                                 EditorWorkspaceScreen::kTextScope.Text(context_.localization, "world_layers.rejected"));
    }

    /** @copydoc EditorWorkspaceScreen::OpenPrefabCreationModal */
    void EditorWorkspaceScreen::OpenPrefabCreationModal(const SceneObjectId root) {
        const auto captured = controller_->CapturePrefabCreationIntent(root);
        if (captured.HasError())
            return;
        auto opened = modalHost_.OpenRoot(
            std::make_unique<PrefabCreationModal>(context_, captured.Value(), controller_->ProjectRoot(),
                                                  [controller = controller_.get(), localization = &context_.localization,
                                                   lifetime = std::weak_ptr<const void>{workspaceControllerLifetime_},
                                                   expired = EditorWorkspaceScreen::kTextScope.Text(context_.localization,
                                                                                                    "prefab.create.expired")](
                                                      PrefabCreationIntent intent) -> std::optional<std::string> {
            if (lifetime.expired())
                return expired;
            if (const auto admission = controller->CapturePrefabCreationIntent(intent.root);
                admission.HasError() || admission.Value().documentRevision != intent.documentRevision ||
                admission.Value().replacementEpoch != intent.replacementEpoch)
                return expired;
            EditorWorkspaceViewCommandData command;
            command.command = EditorWorkspaceViewCommand::CreatePrefabFromSelection;
            command.prefabCreation = std::move(intent);
            controller->ProcessCommand(command);
            const auto &outcome = controller->ViewModel().prefabCreationOutcome;
            if (outcome && outcome->committed)
                return {};
            return PrefabCreationFailureMessage(outcome.get(), *localization);
        }));
        if (opened.HasError())
            LOG_WARN("editor.prefab", "Creation modal could not open: %s", opened.ErrorValue().message.c_str());
    }

    /** @copydoc EditorWorkspaceScreen::OpenGameplayBehaviorModal */
    void EditorWorkspaceScreen::OpenGameplayBehaviorModal(const GameplayBehaviorKind kind, const std::string &requestedDirectory) {
        if (!controller_) {
            return;
        }
        const std::optional<std::filesystem::path> destination =
            ResolveGameplayBehaviorDestination(controller_->ProjectRoot(), kind, WorkspaceNativePath(requestedDirectory));
        if (!destination.has_value()) {
            EditorWorkspaceViewCommandData fallback;
            fallback.command = kind == GameplayBehaviorKind::Native ? EditorWorkspaceViewCommand::CreateNativeBehavior
                                                                    : EditorWorkspaceViewCommand::CreateLuaBehavior;
            fallback.stringPayload = requestedDirectory;
            controller_->ProcessCommand(fallback);
            return;
        }

        const std::string baseName = SuggestGameplayBehaviorBaseName(*destination, kind);
        const auto browse = [this](const std::string_view title, const std::filesystem::path &initialDirectory) {
            auto dialogContext = input_.router.PushContext(Input::InputContextId{"editor.native_dialog.behavior_destination"},
                                                           Input::InputContextKind::NativeDialog);
            const std::string selected = pfd::select_folder(std::string{title}, WorkspacePathText(initialDirectory)).result();
            return selected.empty() ? std::nullopt : std::optional{WorkspaceNativePath(selected)};
        };
        Result<void> opened =
            modalHost_.OpenRoot(std::make_unique<GameplayBehaviorFilenameModal>(context_, kind, WorkspacePathText(*destination), baseName,
                                                                                controller_->ProjectRoot(), browse,
                                                                                [this](CreateGameplayBehaviorRequest request) {
            if (!controller_) {
                return;
            }
            EditorWorkspaceViewCommandData create;
            create.command = request.kind == GameplayBehaviorKind::Native ? EditorWorkspaceViewCommand::CreateNativeBehavior
                                                                          : EditorWorkspaceViewCommand::CreateLuaBehavior;
            create.gameplayBehaviorRequest = std::move(request);
            controller_->ProcessCommand(create);
            PublishViewportSceneIfChanged();
        }));
        if (opened.HasError()) {
            LOG_WARN("editor.asset_actions", "Gameplay behavior filename modal could not open: %s", opened.ErrorValue().message.c_str());
        }
    }

}  // namespace Horo::Editor::WorkspaceScreenDetail
