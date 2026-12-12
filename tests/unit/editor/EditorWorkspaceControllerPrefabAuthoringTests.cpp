#include "Horo/Assets/AssetSourcePublication.h"
#include "Horo/Editor/DocumentRecoveryService.h"
#include "Horo/Editor/GuiScreen.h"
#include "Horo/Foundation/JobSystem.h"
#include "Horo/Runtime/RuntimeHost.h"
#include "PrefabWorkspaceTestSupport.h"
#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/document/EditorViewportSceneSnapshot.h"
#include "editor/screens/workspace/EditorWorkspaceView.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/assets/AssetSceneDropFence.h"
#include "editor/screens/workspace/commands/EditorInspectionCommandEndpoint.h"
#include "editor/screens/workspace/panels/viewport/ViewportPanel.h"
#include "editor/screens/workspace/panels/viewport/ViewportSceneReview.h"
#include "editor/screens/workspace/prefab/assets/PrefabCreation.h"
#include "editor_ui/HeadlessEditorGuiFixture.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <imgui_internal.h>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Horo::Editor {
    using namespace PrefabWorkspaceTestSupport;

    namespace {
        /** @brief Detects any attempted Scene command escape from the read-only authoring viewport. */
        class PanelProbe final : public IWorkspacePanel {
        public:
            explicit PanelProbe(std::string id, WorkspaceDockArea area)
                : IWorkspacePanel("test.PanelProbe"), id_(std::move(id)), area_(area) {}

            std::size_t draws{};

            std::string GetId() const override {
                return id_;
            }

            std::string GetDisplayName() const override {
                return id_;
            }

            WorkspaceDockArea GetDefaultDockArea() const override {
                return area_;
            }

            std::vector<std::string> GetObservedEventTypes() const override {
                return {};
            }

            void OnAttach(PanelContext &) override {}

            void OnDetach() override {}

            void DrawIcon(ImDrawList *, const ImVec2 &, const ImVec2 &, ImU32) override {}

            void DrawPanel(const ImVec2 &, const ImVec2 &, const EditorWorkspaceViewModel &, EditorWorkspaceViewCommandData &command,
                           const EditorGuiContext &) override {
                ++draws;
                command.command = EditorWorkspaceViewCommand::DeleteSelectedObjects;
            }

        private:
            std::string id_;
            WorkspaceDockArea area_;
        };

    }  // namespace

    TEST_CASE("Prefab source edits and focus retirement preserve the Scene authority", "[editor][prefab][native]") {
        Workspace workspace;
        auto &owner = *workspace.controller;
        const auto scene = owner.ViewModel().documentRevision;
        owner.ProcessCommand(
            Intent(owner.ViewModel(), owner.ViewModel().prefabHierarchy->entries.front().target, PrefabHierarchyAction::OpenSource));
        REQUIRE(owner.ViewModel().prefabDocuments.size() == 1);
        const auto initial = owner.ViewModel().prefabDocuments.front();
        owner.ProcessCommand(MakePrefabDocumentCommand({.fence = initial.fence, .edit = RenamePrefabObject{{0}, "Source edit"}}));
        REQUIRE(owner.ViewModel().prefabDocuments.front().dirty);
        CHECK(owner.ViewModel().prefabDocuments.front().stageActive);
        CHECK(owner.ViewModel().documentRevision == scene);
        CHECK_FALSE(owner.ViewModel().isDirty);
        owner.ProcessCommand(
            {.command = EditorWorkspaceViewCommand::CloseWorkspaceDocument, .documentInstance = initial.identity.instance});
        REQUIRE(owner.ViewModel().prefabDocuments.size() == 1);
        CHECK(owner.ViewModel().prefabDocuments.front().dirty);
        owner.ProcessCommand({.command = EditorWorkspaceViewCommand::UndoScene});
        CHECK_FALSE(owner.ViewModel().prefabDocuments.front().dirty);
        CHECK(owner.ViewModel().documentRevision == scene);
        owner.ProcessCommand(
            {.command = EditorWorkspaceViewCommand::CloseWorkspaceDocument, .documentInstance = initial.identity.instance});
        CHECK(owner.ViewModel().prefabDocuments.empty());
        CHECK(initial.source->Data().objects.front().name == "Source root");
    }

    TEST_CASE("Prefab periodic recovery joins the workspace I/O lane and fences source close", "[editor][prefab][native][recovery]") {
        JobSystem jobs{JobSystemConfig{.workerCount = 1, .ioWorkerCount = 1}};
        Workspace workspace{"hierarchy", false, &jobs};
        workspace.OpenPrefab();
        const auto initial = workspace.controller->ViewModel().prefabDocuments.front();
        workspace.Rename("Draft from I/O recovery");
        const auto dirty = workspace.controller->ViewModel().prefabDocuments.front();
        REQUIRE(dirty.dirty);
        workspace.controller->UpdatePrefabAutosave(60.0F, 1);
        DocumentRecoveryService recovery(workspace.project.directory.path, workspace.project.mutations, workspace.project.files);

        SECTION("Completion acknowledges the exact detached capture") {
            CHECK(workspace.controller->ViewModel().prefabDocuments.front().recoveryRevision == 0);
            jobs.Shutdown(ShutdownPolicy::Drain);
            workspace.controller->UpdatePrefabAutosave(0.0F, 1);
            CHECK(workspace.controller->ViewModel().prefabDocuments.front().recoveryRevision == dirty.fence.revision);
            const auto persisted = recovery.Inspect(initial.source->Data().assetId, initial.identity.key);
            REQUIRE(persisted.HasValue());
            REQUIRE(persisted.Value().has_value());
            CHECK(persisted.Value()->revision == dirty.fence.revision);
        }
        SECTION("Discard and close cancels or consumes the old recovery before reopening") {
            workspace.Action(PrefabDocumentAction::DiscardAndClose);
            REQUIRE(workspace.controller->ViewModel().prefabDocuments.empty());
            jobs.Shutdown(ShutdownPolicy::Drain);
            const auto persisted = recovery.Inspect(initial.source->Data().assetId, initial.identity.key);
            REQUIRE(persisted.HasValue());
            CHECK_FALSE(persisted.Value().has_value());
            workspace.OpenPrefab();
            CHECK_FALSE(workspace.controller->ViewModel().prefabDocuments.front().dirty);
        }
        const auto canonical = Assets::CaptureAssetSource(workspace.project.directory.path, workspace.project.source,
                                                          Prefab::PrefabHardLimits::SourceDocumentBytes);
        REQUIRE(canonical.HasValue());
        CHECK(canonical.Value().identity == initial.acceptedSource);
    }

    TEST_CASE("Prefab external watch publishes a fenced comparison and Keep preserves the current draft",
              "[editor][prefab][native][conflict]") {
        JobSystem jobs{JobSystemConfig{.workerCount = 1, .ioWorkerCount = 1}};
        Workspace workspace{"hierarchy", false, &jobs};
        workspace.OpenPrefab();
        workspace.Rename("Draft in workspace");
        auto &owner = *workspace.controller;
        const auto draft = owner.ViewModel().prefabDocuments.front();
        workspace.project.WriteSource("Other editor");
        owner.UpdateExternalSceneWatch(1.0F);
        CHECK_FALSE(owner.ViewModel().prefabDocuments.front().externalConflict);
        jobs.Shutdown(ShutdownPolicy::Drain);
        owner.UpdateExternalSceneWatch(0.0F);
        const auto conflict = owner.ViewModel().prefabDocuments.front();
        REQUIRE(conflict.externalConflict);
        REQUIRE(conflict.externalComparison);
        REQUIRE(conflict.externalComparison->differences.members.size() == 1);
        CHECK(conflict.externalComparison->differences.members.front().diskName == "Other editor");
        owner.ProcessCommand(MakePrefabDocumentCommand({.fence = conflict.fence,
                                                        .action = PrefabDocumentAction::KeepExternalDraft,
                                                        .externalComparison = conflict.externalComparison}));
        const auto kept = owner.ViewModel().prefabDocuments.front();
        CHECK(kept.keepExternalDraft);
        CHECK(kept.source == draft.source);
        CHECK(kept.acceptedSource == draft.acceptedSource);
        CHECK(kept.dirty);
        const auto disk = Assets::CaptureAssetSource(workspace.project.directory.path, workspace.project.source,
                                                     Prefab::PrefabHardLimits::SourceDocumentBytes);
        REQUIRE(disk.HasValue());
        CHECK(disk.Value().identity == conflict.externalComparison->observed);
    }

    TEST_CASE("Prefab Save As opens a new registered copy and retains the original conflicted draft",
              "[editor][prefab][native][conflict]") {
        JobSystem jobs{JobSystemConfig{.workerCount = 1, .ioWorkerCount = 1}};
        Workspace workspace{"hierarchy", false, &jobs, true};
        workspace.OpenPrefab();
        workspace.Rename("To save as a new prefab");
        workspace.project.WriteSource("External source to preserve");
        workspace.Action(PrefabDocumentAction::Save);
        auto &owner = *workspace.controller;
        const auto conflict = owner.ViewModel().prefabDocuments.front();
        REQUIRE(conflict.externalConflict);
        const auto before = Assets::CaptureAssetSource(workspace.project.directory.path, workspace.project.source,
                                                       Prefab::PrefabHardLimits::SourceDocumentBytes);
        REQUIRE(before.HasValue());
        const auto destination = workspace.project.source.parent_path() / "copy.prefab";
        owner.ProcessCommand(MakePrefabDocumentCommand(
            {.fence = conflict.fence, .action = PrefabDocumentAction::SaveAs, .saveDestination = destination}));
        REQUIRE(owner.ViewModel().prefabCreationOutcome);
        REQUIRE(owner.ViewModel().prefabCreationOutcome->committed);
        REQUIRE(owner.ViewModel().prefabDocuments.size() == 2);
        CHECK(owner.ViewModel().prefabDocuments.front().externalConflict);
        CHECK(owner.ViewModel().prefabDocuments.front().dirty);
        CHECK(owner.ViewModel().prefabDocuments.back().source->Data().objects.front().name == "To save as a new prefab");
        CHECK(owner.ViewModel().prefabDocuments.back().source->Data().assetId != conflict.source->Data().assetId);
        const auto original = Assets::CaptureAssetSource(workspace.project.directory.path, workspace.project.source,
                                                         Prefab::PrefabHardLimits::SourceDocumentBytes);
        REQUIRE(original.HasValue());
        CHECK(original.Value().identity == before.Value().identity);

        // The fork owns the active tab. The still-dirty original must continue receiving disk observations.
        CHECK(owner.ViewModel().ActiveDocument() == owner.ViewModel().prefabDocuments.back().identity.instance);
        workspace.project.WriteSource("A second external revision");
        owner.UpdateExternalSceneWatch(1.0F);
        jobs.Shutdown(ShutdownPolicy::Drain);
        owner.UpdateExternalSceneWatch(0.0F);
        const auto inactive = owner.ViewModel().prefabDocuments.front();
        REQUIRE(inactive.externalComparison);
        REQUIRE(inactive.externalComparison->differences.members.size() == 1);
        CHECK(inactive.externalComparison->differences.members.front().diskName == "A second external revision");
        CHECK(owner.ViewModel().prefabHierarchyUnavailable);
        CHECK_FALSE(owner.ViewModel().prefabDocuments.back().externalConflict);
    }

    TEST_CASE("Typed prefab asset activation focuses its persistent document and preserves dirty history",
              "[editor][prefab][assets][native]") {
        Workspace workspace("prefab asset ü");
        auto &owner = *workspace.controller;
        const auto sceneRevision = owner.ViewModel().documentRevision;
        EditorWorkspaceViewCommandData open;
        open.command = EditorWorkspaceViewCommand::OpenSourceFile;
        open.sourceOpenRequest = SourceOpenRequest{.path = workspace.project.source,
                                                   .origin = SourceOpenOrigin::AssetActivation,
                                                   .mode = SourceOpenMode::EmbeddedOnly};
        owner.ProcessCommand(open);
        REQUIRE(owner.ViewModel().prefabDocuments.size() == 1);
        const auto initial = owner.ViewModel().prefabDocuments.front();
        CHECK(initial.identity.key.kind == DocumentKind::Prefab);
        CHECK_FALSE(workspace.navigated.has_value());
        owner.ProcessCommand(
            MakePrefabDocumentCommand({.fence = initial.fence, .edit = RenamePrefabObject{{0}, "Browser source edit"}}));
        REQUIRE(owner.ViewModel().prefabDocuments.front().dirty);
        owner.ProcessCommand(open);
        REQUIRE(owner.ViewModel().prefabDocuments.size() == 1);
        CHECK(owner.ViewModel().prefabDocuments.front().identity.instance == initial.identity.instance);
        CHECK(owner.ViewModel().prefabDocuments.front().dirty);
        owner.ProcessCommand(MakePrefabDocumentCommand({.fence = owner.ViewModel().prefabDocuments.front().fence}));
        CHECK_FALSE(owner.ViewModel().prefabDocuments.front().dirty);
        CHECK(owner.ViewModel().prefabDocuments.front().source->Data().objects.front().name == "Browser source edit");
        owner.ProcessCommand(
            {.command = EditorWorkspaceViewCommand::CloseWorkspaceDocument, .documentInstance = initial.identity.instance});
        REQUIRE(owner.ViewModel().prefabDocuments.empty());
        CHECK_FALSE(owner.ViewModel().ActiveDocument().has_value());
        owner.ProcessCommand(open);
        REQUIRE(owner.ViewModel().prefabDocuments.size() == 1);
        CHECK(owner.ViewModel().prefabDocuments.front().identity.instance != initial.identity.instance);
        CHECK_FALSE(owner.ViewModel().prefabDocuments.front().dirty);
        CHECK(owner.ViewModel().prefabDocuments.front().source->Data().objects.front().name == "Browser source edit");
        CHECK(owner.ViewModel().documentRevision == sceneRevision);
        CHECK_FALSE(owner.ViewModel().isDirty);
    }

    TEST_CASE("Switching prefab documents retires preview without losing source history or granting Scene edits",
              "[editor][prefab][native]") {
        Workspace workspace;
        auto &owner = *workspace.controller;
        const auto scene = owner.ViewModel().documentRevision;
        owner.ProcessCommand(
            Intent(owner.ViewModel(), owner.ViewModel().prefabHierarchy->entries.front().target, PrefabHierarchyAction::OpenSource));
        REQUIRE(owner.ViewModel().prefabDocuments.size() == 1);
        const auto initial = owner.ViewModel().prefabDocuments.front();
        owner.ProcessCommand(MakePrefabDocumentCommand({.fence = initial.fence, .edit = RenamePrefabObject{{0}, "Retained source"}}));
        REQUIRE(owner.ViewModel().prefabDocuments.front().dirty);
        owner.ProcessCommand(
            Intent(owner.ViewModel(), owner.ViewModel().prefabHierarchy->entries.front().target, PrefabHierarchyAction::DeleteInstance));
        CHECK(owner.ViewModel().documentRevision == scene);
        REQUIRE(owner.ViewModel().prefabHierarchy->entries.size() == 3);
        const auto preview = owner.ViewModel().prefabDocuments.front().previewRevision;
        const auto code = workspace.project.directory.path / "note.cpp";
        std::ofstream(code) << "int value;\n";
        owner.ProcessCommand({.command = EditorWorkspaceViewCommand::OpenSourceFile, .sourceOpenRequest = SourceOpenRequest{.path = code}});
        CHECK_FALSE(owner.ViewModel().prefabDocuments.front().stageActive);
        CHECK(owner.ViewModel().prefabDocuments.front().dirty);
        owner.ProcessCommand(
            {.command = EditorWorkspaceViewCommand::FocusWorkspaceDocument, .documentInstance = initial.identity.instance});
        CHECK(owner.ViewModel().prefabDocuments.front().stageActive);
        CHECK(owner.ViewModel().prefabDocuments.front().previewRevision > preview);
        CHECK(owner.ViewModel().prefabDocuments.front().dirty);
        CHECK(owner.ViewModel().prefabDocuments.front().canUndo);
        CHECK(owner.ViewModel().documentRevision == scene);
    }

    TEST_CASE("Prefab workspace routes save undo redo and explicit reload to source authority", "[editor][prefab][native]") {
        Workspace workspace;
        workspace.OpenPrefab();
        auto &owner = *workspace.controller;
        const auto &model = owner.ViewModel();
        const auto scene = model.documentRevision;
        workspace.Rename("Saved source");
        REQUIRE(owner.HasDirtyPrefabDocuments());
        owner.ProcessCommand({.command = EditorWorkspaceViewCommand::UndoScene});
        CHECK_FALSE(owner.HasDirtyPrefabDocuments());
        owner.ProcessCommand({.command = EditorWorkspaceViewCommand::RedoScene});
        REQUIRE(owner.HasDirtyPrefabDocuments());
        owner.ProcessCommand({.command = EditorWorkspaceViewCommand::SaveScene});
        REQUIRE_FALSE(model.prefabDocumentError);
        CHECK_FALSE(owner.HasDirtyPrefabDocuments());
        workspace.Action(PrefabDocumentAction::Reload);
        REQUIRE_FALSE(model.prefabDocumentError);
        CHECK(model.prefabDocuments.front().source->Data().objects.front().name == "Saved source");
        workspace.Rename("Discarded intent");
        workspace.Action(PrefabDocumentAction::Reload);
        CHECK(model.prefabDocumentError.has_value());
        workspace.Action(PrefabDocumentAction::DiscardAndReload);
        REQUIRE_FALSE(model.prefabDocumentError);
        CHECK(model.prefabDocuments.front().source->Data().objects.front().name == "Saved source");
        workspace.Rename("Batch save");
        REQUIRE(owner.SavePrefabDocuments().HasValue());
        REQUIRE(owner.SavePrefabDocuments().HasValue());
        CHECK_FALSE(owner.HasDirtyPrefabDocuments());
        CHECK(model.documentRevision == scene);
        CHECK_FALSE(model.isDirty);
        REQUIRE(owner.ShutdownPrefabDocuments().HasValue());
        CHECK(model.prefabDocuments.empty());
    }

    TEST_CASE("Prefab workspace recovery survives shutdown and exact candidate decisions retain local intent", "[editor][prefab][native]") {
        JobSystem jobs{JobSystemConfig{.workerCount = 1, .ioWorkerCount = 1}};
        Workspace workspace{"hierarchy", false, &jobs};
        workspace.OpenPrefab();
        workspace.Rename("Durable recovery");
        auto &first = *workspace.controller;
        first.UpdatePrefabAutosave(-1, 1);
        first.UpdatePrefabAutosave(1, 1);
        CHECK(first.ViewModel().prefabDocuments.front().recoveryRevision == 0);
        first.UpdatePrefabAutosave(59, 1);
        jobs.Shutdown(ShutdownPolicy::Drain);
        first.UpdatePrefabAutosave(0, 1);
        REQUIRE(first.ViewModel().prefabRecovery);
        CHECK(first.ViewModel().prefabDocuments.front().recoveryRevision != 0);
        REQUIRE(first.ShutdownPrefabDocuments().HasValue());
        workspace.Open(PrefabAsset(10).Asset());
        workspace.OpenPrefab();
        const auto candidate = workspace.controller->ViewModel().prefabRecovery;
        REQUIRE(candidate);
        workspace.Action(PrefabDocumentAction::Recover, candidate);
        REQUIRE_FALSE(workspace.controller->ViewModel().prefabDocumentError);
        CHECK(workspace.controller->ViewModel().prefabDocuments.front().dirty);
        CHECK(workspace.controller->ViewModel().prefabDocuments.front().source->Data().objects.front().name == "Durable recovery");
        workspace.controller->FlushPrefabAutosave();
        REQUIRE(workspace.controller->ViewModel().prefabRecovery);
        const auto replacement = workspace.controller->ViewModel().prefabRecovery;
        workspace.Action(PrefabDocumentAction::DiscardRecovery, candidate);
        CHECK(workspace.controller->ViewModel().prefabDocumentError.has_value());
        workspace.Action(PrefabDocumentAction::DiscardRecovery, replacement);
        REQUIRE_FALSE(workspace.controller->ViewModel().prefabDocumentError);
        CHECK_FALSE(workspace.controller->ViewModel().prefabRecoveryAvailable);
        CHECK(workspace.controller->ViewModel().prefabDocuments.front().dirty);
        workspace.Action(PrefabDocumentAction::DiscardAndClose);
        CHECK(workspace.controller->ViewModel().prefabDocuments.empty());
    }

    TEST_CASE("Prefab workspace rejects stale commands and preserves source under external refresh", "[editor][prefab][native]") {
        Workspace workspace;
        workspace.OpenPrefab();
        auto &owner = *workspace.controller;
        const auto &model = owner.ViewModel();
        const auto original = model.prefabDocuments.front();
        owner.ProcessCommand({.command = EditorWorkspaceViewCommand::PrefabDocument});
        workspace.Rename("Local source");
        owner.ProcessCommand(MakePrefabDocumentCommand({.fence = original.fence, .action = PrefabDocumentAction::Undo}));
        CHECK(model.prefabDocumentError.has_value());
        CHECK(model.prefabDocuments.front().dirty);
        workspace.project.WriteSource("External source");
        owner.RefreshAssets(workspace.project.registry.Snapshot());
        const bool unchangedPublicationIgnored = !model.prefabDocuments.front().externalConflict;
        const auto publication = workspace.project.registry.Publish({workspace.project.record});
        owner.RefreshAssets(workspace.project.registry.Snapshot());
        CHECK((unchangedPublicationIgnored && publication.status == Assets::AssetRegistryBuildStatus::Complete &&
               model.prefabDocuments.front().externalConflict));
        workspace.Action(PrefabDocumentAction::Save);
        CHECK(model.prefabDocumentError.has_value());
        workspace.Action(PrefabDocumentAction::DiscardAndReload);
        REQUIRE_FALSE(model.prefabDocumentError);
        CHECK(model.prefabDocuments.front().source->Data().objects.front().name == "External source");
        workspace.Action(PrefabDocumentAction::Recover);
        CHECK(model.prefabDocumentError.has_value());
        workspace.Rename("Explicit discard");
        owner.FlushPrefabAutosave();
        REQUIRE(owner.ShutdownPrefabDocuments(true).HasValue());
        CHECK(model.prefabDocuments.empty());
        CHECK(original.source->Data().objects.front().name == "Source root");
    }

    TEST_CASE("Missing prefab persistence capabilities fail closed without losing editable source", "[editor][prefab][native]") {
        Workspace workspace;
        workspace.persistenceAvailable = false;
        workspace.Open(PrefabAsset(10).Asset());
        workspace.OpenPrefab();
        workspace.Rename("Retained without writer");
        auto &owner = *workspace.controller;
        workspace.Action(PrefabDocumentAction::Save);
        REQUIRE(owner.ViewModel().prefabDocumentError);
        CHECK(owner.ViewModel().prefabDocumentError->code.Value() == Assets::AssetSourceErrors::Authority.code.Value());
        REQUIRE(owner.SavePrefabDocuments().HasError());
        REQUIRE(owner.ShutdownPrefabDocuments().HasError());
        owner.FlushPrefabAutosave();
        workspace.Action(PrefabDocumentAction::Recover);
        REQUIRE(owner.ViewModel().prefabDocumentError);
        CHECK(owner.ViewModel().prefabDocumentError->code.Value() == Assets::AssetSourceErrors::Authority.code.Value());
        CHECK(owner.ViewModel().prefabDocuments.front().dirty);
        CHECK(owner.ViewModel().prefabDocuments.front().source->Data().objects.front().name == "Retained without writer");
        REQUIRE(owner.ShutdownPrefabDocuments(true).HasValue());
    }

    TEST_CASE("Prefab workspace view renders immutable source controls and fences read-only viewport commands",
              "[editor][prefab][native][gui]") {
        Workspace workspace;
        workspace.OpenPrefab();
        Tests::EditorGuiContextFixture gui{{1280, 1100}};
        ImGui::GetIO().IniFilename = nullptr;
        gui.settings.settings = DefaultEditorSettings();
        Theme::ApplyCurrentTheme();
        WorkspacePanelRegistry panels;
        auto viewport = std::make_shared<PanelProbe>("horo.viewport", WorkspaceDockArea::Document);
        auto hierarchy = std::make_shared<PanelProbe>("horo.hierarchy", WorkspaceDockArea::Left);
        auto inspector = std::make_shared<PanelProbe>("horo.inspector", WorkspaceDockArea::Right);
        panels.RegisterPanel(viewport);
        panels.RegisterPanel(hierarchy);
        panels.RegisterPanel(inspector);
        auto input = gui.input.PushContext(Input::InputContextId{"prefab-view"}, Input::InputContextKind::EditorWorkspace);
        EditorWorkspaceView view{gui.context, panels, 0, gui.input, input};
        auto model = workspace.controller->ViewModel();
        const auto original = model.prefabDocuments.front();
        for (int frame = 0; frame < 4; ++frame) {
            if (frame == 2) {
                model.prefabDocuments.front().stageActive = false;
                model.prefabDocuments.front().externalConflict = true;
                model.prefabDocumentError = MakeError(Assets::AssetSourceErrors::Conflict);
            }
            gui.imgui.BeginFrame();
            EditorWorkspaceViewCommandData command;
            view.Draw(model, command, {.width = 1280, .height = 1100});
            gui.imgui.EndFrame();
            CHECK(command.command == EditorWorkspaceViewCommand::None);
            REQUIRE(ImGui::GetDrawData());
            CHECK(ImGui::GetDrawData()->TotalVtxCount > 0);
        }
        CHECK(viewport->draws >= 1);
        CHECK(hierarchy->draws == 0);
        CHECK(inspector->draws == 0);
        CHECK(model.prefabDocuments.front().source == original.source);
        CHECK(model.prefabDocuments.front().fence.revision == original.fence.revision);
        CHECK_FALSE(workspace.controller->HasDirtyPrefabDocuments());
    }

    TEST_CASE("The staged Scene review is visible only in its authored viewport across Prefab focus",
              "[editor][prefab][native][gui][scene-review]") {
        Workspace workspace;
        CancellationSource runtimeLifetime;
        REQUIRE(workspace.runtime.Startup(runtimeLifetime.Token()).HasValue());
        auto &owner = *workspace.controller;
        const Runtime::FrameContext frame{.frameNumber = 1, .cancellation = runtimeLifetime.Token()};
        REQUIRE(workspace.runtime.OnPhase(Runtime::RuntimePhase::CommitDeferredLifecycleChanges, frame).HasValue());
        owner.SynchronizeRuntimeScenePreview();
        const auto &model = owner.ViewModel();
        REQUIRE_FALSE(model.objects.empty());
        const auto before = model.objects.front();
        const auto sourceFence = model.AssetDropFence();
        const InspectionSceneRevision scene{sourceFence.replacementEpoch, sourceFence.revision.value};
        const auto scenePath = workspace.project.directory.path / "assets/scenes/main.horo";
        const auto disk = [&] {
            std::ifstream input{scenePath, std::ios::binary};
            REQUIRE(input.good());
            return std::string(std::istreambuf_iterator<char>{input}, {});
        };
        const auto originalDisk = disk();
        const std::string proposedName = "Proposed source title";
        const std::array renames{AgentSceneObjectRename{before.id.value, proposedName}};
        const auto staged = owner.PreviewAgentSceneEdits(scene, {}, renames, runtimeLifetime.Token());
        REQUIRE(staged.HasValue());
        REQUIRE(model.SceneReview());
        CHECK(model.SceneReview()->id == staged.Value());

        Tests::EditorGuiContextFixture gui{{1280, 1100}};
        ImGui::GetIO().IniFilename = nullptr;
        gui.settings.settings = DefaultEditorSettings();
        Theme::ApplyCurrentTheme();
        const auto catalog = std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor/en-US.json";
        REQUIRE(gui.localization.LoadCatalogFile(catalog));
        REQUIRE(gui.localization.Prepare(LocaleTag{"en-US"}));
        REQUIRE(gui.localization.ActivatePrepared());
        WorkspacePanelRegistry panels;
        panels.RegisterPanel(std::make_shared<ViewportPanel>());
        auto input = gui.input.PushContext(Input::InputContextId{"prefab-scene-review"}, Input::InputContextKind::EditorWorkspace);
        EditorWorkspaceView view{gui.context, panels, 0, gui.input, input};
        const auto draw = [&] {
            gui.imgui.BeginFrame();
            EditorWorkspaceViewCommandData command;
            ImGui::LogToBuffer();
            view.Draw(model, command, {.width = 1280, .height = 1100});
            const std::string log{ImGui::GetCurrentContext()->LogBuffer.c_str()};
            ImGui::LogFinish();
            gui.imgui.EndFrame();
            CHECK(command.command == EditorWorkspaceViewCommand::None);
            CHECK_FALSE(command.agentSceneReviewDecision);
            return log;
        };
        const auto &apply = gui.localization.Get("editor", "workspace.viewport.agent_review.apply");
        const auto &discard = gui.localization.Get("editor", "workspace.viewport.agent_review.discard");
        const auto withoutLayoutWhitespace = [](std::string value) {
            std::erase_if(value, [](const char byte) {
                return byte == ' ' || byte == '\n' || byte == '\r';
            });
            return value;
        };
        const auto hasAction = [&](const std::string_view log, const std::string &label) {
            const auto letters = withoutLayoutWhitespace(label);
            for (auto begin = log.find('['); begin != std::string_view::npos; begin = log.find('[', begin + 1)) {
                const auto end = log.find(']', begin + 1);
                REQUIRE(end != std::string_view::npos);
                if (withoutLayoutWhitespace(std::string{log.substr(begin + 1, end - begin - 1)}) == letters)
                    return true;
            }
            return false;
        };
        const auto reviewVisible = [&](const std::string &log) {
            CAPTURE(log);
            CHECK(log.find(proposedName) != std::string::npos);
            CHECK(hasAction(log, apply));
            CHECK(hasAction(log, discard));
        };
        static_cast<void>(draw());
        reviewVisible(draw());

        workspace.OpenPrefab();
        REQUIRE(model.prefabDocuments.size() == 1);
        REQUIRE(model.ActiveDocument() == model.prefabDocuments.front().identity.instance);
        REQUIRE(model.prefabDocuments.front().stageActive);
        REQUIRE(model.SceneReview());
        CHECK(model.SceneReview()->id == staged.Value());
        static_cast<void>(draw());
        const auto prefab = draw();
        CHECK(prefab.find(proposedName) == std::string::npos);
        CHECK_FALSE(hasAction(prefab, apply));
        CHECK_FALSE(hasAction(prefab, discard));

        const auto prefabDocument = model.prefabDocuments.front().identity.instance;
        owner.ProcessCommand({.command = EditorWorkspaceViewCommand::CloseWorkspaceDocument, .documentInstance = prefabDocument});
        REQUIRE_FALSE(model.ActiveDocument());
        REQUIRE(model.SceneReview());
        CHECK(model.SceneReview()->id == staged.Value());
        static_cast<void>(draw());
        reviewVisible(draw());
        CHECK(model.documentRevision == sourceFence.revision);
        CHECK(model.objects.front().name == before.name);
        CHECK_FALSE(model.isDirty);
        CHECK(disk() == originalDisk);
    }

    TEST_CASE("An isolated Prefab viewport cannot stage a new authored Scene review", "[editor][prefab][native][scene-review]") {
        Workspace workspace;
        CancellationSource runtimeLifetime;
        REQUIRE(workspace.runtime.Startup(runtimeLifetime.Token()).HasValue());
        auto &owner = *workspace.controller;
        const Runtime::FrameContext frame{.frameNumber = 1, .cancellation = runtimeLifetime.Token()};
        REQUIRE(workspace.runtime.OnPhase(Runtime::RuntimePhase::CommitDeferredLifecycleChanges, frame).HasValue());
        owner.SynchronizeRuntimeScenePreview();
        const auto &model = owner.ViewModel();
        const auto fence = model.AssetDropFence();
        const InspectionSceneRevision scene{fence.replacementEpoch, fence.revision.value};
        const auto endpoint = owner.BindSceneInspection("prefab-viewport-review", 1).lock();
        REQUIRE(endpoint);
        const auto objectCount = model.objects.size();
        const auto &authoredViewport = owner.ViewportScene();
        const auto authoredGeometryCount = authoredViewport.instances.size();
        const auto canUndo = model.canUndo;
        const std::array creations{AgentSceneObjectCreation{"Scene marker", std::string{"primitive.mesh.sphere"}, {}}};
        const auto stage = [&] {
            return endpoint->proposeEdits(scene, {}, {}, {}, {}, creations, [] {
                return true;
            });
        };

        workspace.OpenPrefab();
        REQUIRE(model.prefabDocuments.size() == 1);
        const auto prefab = model.prefabDocuments.front().identity.instance;
        REQUIRE(model.ActiveDocument() == prefab);
        REQUIRE(model.prefabDocuments.front().stageActive);
        const auto prefabGeometryCount = owner.ViewportScene().instances.size();
        const auto read = endpoint->readScene({.expected = scene});
        REQUIRE(read.HasValue());
        CHECK(read.Value().scene == scene);
        CHECK(stage().HasError());
        CHECK_FALSE(model.SceneReview());
        CHECK(authoredViewport.instances.size() == authoredGeometryCount);
        CHECK(owner.ViewportScene().instances.size() == prefabGeometryCount);
        CHECK(model.documentRevision == fence.revision);
        CHECK(model.objects.size() == objectCount);
        CHECK(model.canUndo == canUndo);
        CHECK_FALSE(model.isDirty);

        owner.ProcessCommand({.command = EditorWorkspaceViewCommand::CloseWorkspaceDocument, .documentInstance = prefab});
        REQUIRE_FALSE(model.ActiveDocument());
        const auto staged = stage();
        REQUIRE(staged.HasValue());
        REQUIRE(model.SceneReview());
        CHECK(model.SceneReview()->id == staged.Value());
        CHECK(model.SceneReview()->hasSpatialPreview);
        CHECK(authoredViewport.instances.size() == authoredGeometryCount + 1);
        CHECK(owner.CancelAgentSceneReview(staged.Value()));
        CHECK_FALSE(model.SceneReview());
        CHECK(authoredViewport.instances.size() == authoredGeometryCount);
        CHECK(model.documentRevision == fence.revision);
        CHECK(model.objects.size() == objectCount);
        CHECK(model.canUndo == canUndo);
        CHECK_FALSE(model.isDirty);
    }

    TEST_CASE("The staged Scene creation review exposes its effective local pose and mesh", "[editor][native][gui][scene-review]") {
        bool turkish = false;
        SECTION("English") {}
        SECTION("Turkish") {
            turkish = true;
        }
        Workspace workspace;
        CancellationSource runtimeLifetime;
        REQUIRE(workspace.runtime.Startup(runtimeLifetime.Token()).HasValue());
        auto &owner = *workspace.controller;
        const Runtime::FrameContext frame{.frameNumber = 1, .cancellation = runtimeLifetime.Token()};
        REQUIRE(workspace.runtime.OnPhase(Runtime::RuntimePhase::CommitDeferredLifecycleChanges, frame).HasValue());
        owner.SynchronizeRuntimeScenePreview();
        const auto &model = owner.ViewModel();
        REQUIRE_FALSE(model.objects.empty());
        const auto count = model.objects.size();
        const auto before = model.objects.front();
        const auto canUndo = model.canUndo;
        const auto initialGeometry = owner.ViewportScene().instances.size();
        const auto sourceFence = model.AssetDropFence();
        const InspectionSceneRevision scene{sourceFence.replacementEpoch, sourceFence.revision.value};
        const auto scenePath = workspace.project.directory.path / "assets/scenes/main.horo";
        const auto disk = [&] {
            std::ifstream input{scenePath, std::ios::binary};
            REQUIRE(input.good());
            return std::string(std::istreambuf_iterator<char>{input}, {});
        };
        const auto originalDisk = disk();
        const auto endpoint = owner.BindSceneInspection("viewport-created-pose", 1).lock();
        REQUIRE(endpoint);

        const Math::Transform pose{.translation = {4, -5, 6}, .rotation = {0.8F, 0, 0, 0.6F}, .scale = {1.5F, 0.5F, 2}};
        const std::array creations{AgentSceneObjectCreation{"Canvas marker", std::string{"primitive.mesh.sphere"}, pose},
                                   AgentSceneObjectCreation{"Empty marker", std::nullopt, {}}};
        const auto authorize = [] {
            return true;
        };
        auto obsolete = scene;
        ++obsolete.revision;
        CHECK(endpoint->proposeEdits(obsolete, {}, {}, {}, {}, creations, authorize).HasError());
        CHECK_FALSE(model.SceneReview());
        const auto staged = endpoint->proposeEdits(scene, {}, {}, {}, {}, creations, authorize);
        REQUIRE(staged.HasValue());
        REQUIRE(model.SceneReview());
        REQUIRE(model.SceneReview()->creations.size() == creations.size());
        CHECK(model.SceneReview()->id == staged.Value());
        CHECK(model.SceneReview()->hasSpatialPreview);
        REQUIRE(owner.ViewportScene().instances.size() == initialGeometry + 1);
        CHECK(Math::TransformPoint(owner.ViewportScene().instances.back().localToWorld, {}) == pose.translation);

        Tests::EditorGuiContextFixture gui{{1280, 1100}};
        ImGui::GetIO().IniFilename = nullptr;
        gui.settings.settings = DefaultEditorSettings();
        Theme::ApplyCurrentTheme();
        const auto *locale = turkish ? "tr-TR" : "en-US";
        const auto catalog =
            std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor" / (std::string{locale} + ".json");
        REQUIRE(gui.localization.LoadCatalogFile(catalog));
        REQUIRE(gui.localization.Prepare(LocaleTag{locale}));
        REQUIRE(gui.localization.ActivatePrepared());
        WorkspacePanelRegistry panels;
        panels.RegisterPanel(std::make_shared<ViewportPanel>());
        auto input = gui.input.PushContext(Input::InputContextId{"scene-created-pose"}, Input::InputContextKind::EditorWorkspace);
        EditorWorkspaceView view{gui.context, panels, 0, gui.input, input};
        const auto draw = [&] {
            gui.imgui.BeginFrame();
            EditorWorkspaceViewCommandData command;
            ImGui::LogToBuffer();
            view.Draw(model, command, {.width = 1280, .height = 1100});
            std::string log{ImGui::GetCurrentContext()->LogBuffer.c_str()};
            ImGui::LogFinish();
            gui.imgui.EndFrame();
            CHECK(command.command == EditorWorkspaceViewCommand::None);
            CHECK_FALSE(command.agentSceneReviewDecision);
            std::erase_if(log, [](const char byte) {
                return byte == ' ' || byte == '\n' || byte == '\r';
            });
            return log;
        };
        const auto authoredUnchanged = [&] {
            CHECK(model.documentRevision == sourceFence.revision);
            REQUIRE(model.objects.size() == count);
            CHECK(model.objects.front().name == before.name);
            CHECK(model.objects.front().localTransform == before.localTransform);
            CHECK(model.canUndo == canUndo);
            CHECK_FALSE(model.isDirty);
            CHECK(disk() == originalDisk);
        };
        static_cast<void>(draw());
        const auto shown = draw();
        const auto *rotation = turkish ? "YereldönüşXYZW(0.8,0,0,0.6)" : "LocalrotationXYZW(0.8,0,0,0.6)";
        const auto *scale = turkish ? "Yerelölçek(1.5,0.5,2)" : "Localscale(1.5,0.5,2)";
        CHECK(shown.find("Canvasmarker") != std::string::npos);
        CHECK(shown.find("Emptymarker") != std::string::npos);
        CHECK(shown.find("(4,-5,6)") != std::string::npos);
        CHECK(shown.find(turkish ? ",boşnesne)" : ",emptyobject)") != std::string::npos);
        CHECK(shown.find(turkish ? ",Küre)" : ",Sphere)") != std::string::npos);
        CHECK(shown.find("primitive.mesh.sphere") == std::string::npos);
        CHECK(shown.find(rotation) != std::string::npos);
        CHECK(shown.find(scale) != std::string::npos);
        authoredUnchanged();

        REQUIRE(owner.CancelAgentSceneReview(staged.Value()));
        CHECK_FALSE(model.SceneReview());
        CHECK(owner.ViewportScene().instances.size() == initialGeometry);
        const auto cancelled = draw();
        CHECK(cancelled.find("Canvasmarker") == std::string::npos);
        CHECK(cancelled.find("Emptymarker") == std::string::npos);
        CHECK(cancelled.find(rotation) == std::string::npos);
        CHECK(cancelled.find(scale) == std::string::npos);
        authoredUnchanged();
    }

}  // namespace Horo::Editor
