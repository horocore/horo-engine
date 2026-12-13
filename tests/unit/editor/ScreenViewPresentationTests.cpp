#include "../../support/OwnedTestDirectory.h"
#include "Horo/AI/EnvironmentQuerySchema.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/EditorUiLayout.h"
#include "Horo/Editor/GuiScreen.h"
#include "Horo/Editor/SourceDocumentService.h"
#include "editor/language/LanguageResult.h"
#include "editor/widgets/accessibility/EditorControlMetadata.h"
#include "editor/menu/EditorMenuPlatform.h"
#include "editor/screens/workspace/EditorWorkspaceView.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/core/workspace/WorkspaceDockLayoutState.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/ai/WorkspaceAiPresentation.h"
#include "editor/screens/workspace/ai/decisions/DecisionGraphDocument.h"
#include "editor/screens/workspace/ai/decisions/graph/DecisionGraphLayout.h"
#include "editor/screens/workspace/commands/WorkspaceAiAuthoringRequests.h"
#include "editor/screens/workspace/gameplay/PlayWorkspaceInspection.h"
#include "editor/screens/workspace/terrain/TerrainWorkspacePresentation.h"
#include "EditorPlayState.h"
#include "Horo/Editor/WorkspaceDocumentTab.h"
#include "editor/screens/workspace/source/SourceWorkspacePresentation.h"
#include "Horo/Editor/WorkspacePanelHost.h"
#include "editor/screens/workspace/ai/queries/EnvironmentQueryChannelChoice.h"
#include "editor/screens/workspace/ai/queries/EnvironmentQueryWorkspaceDocument.h"
#include "helpers/editor_ui/HeadlessEditorGuiFixture.h"
#include "support/DecisionGraphCompilerTestSupport.h"

#include <algorithm>
#include <array>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <fstream>
#include <imgui_internal.h>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {
    class RecordingWorkspacePanel final : public Horo::Editor::IWorkspacePanel {
    public:
        RecordingWorkspacePanel(std::string id, const Horo::Editor::WorkspaceDockArea area)
            : IWorkspacePanel("test.RecordingWorkspacePanel"), id_{std::move(id)}, area_{area} {}

        [[nodiscard]] std::string GetId() const override {
            return id_;
        }

        [[nodiscard]] std::string GetDisplayName() const override {
            return id_ + ".title";
        }

        [[nodiscard]] Horo::Editor::WorkspaceDockArea GetDefaultDockArea() const override {
            return area_;
        }

        [[nodiscard]] std::vector<std::string> GetObservedEventTypes() const override {
            return {};
        }

        void OnAttach(Horo::Editor::PanelContext &) override {}

        void OnDetach() override {}

        void DrawIcon(ImDrawList *drawList, const ImVec2 &position, const ImVec2 &size, const ImU32 color) override {
            drawList->AddRect(position, {position.x + size.x, position.y + size.y}, color);
        }

        void DrawPanel(const ImVec2 &, const ImVec2 &size, const Horo::Editor::EditorWorkspaceViewModel &,
                       Horo::Editor::EditorWorkspaceViewCommandData &, const Horo::Editor::EditorGuiContext &) override {
            ++drawCount;
            lastSize = size;
        }

        int drawCount{};
        ImVec2 lastSize{};

    private:
        std::string id_;
        Horo::Editor::WorkspaceDockArea area_;
    };

    /** @brief Drives the rendered Save action and unavailable-owner presentation using the same workspace view. */
    void CheckSourceSaveAndUnavailable(Horo::Editor::Tests::EditorGuiContextFixture &fixture, Horo::Editor::EditorWorkspaceView &view,
                                       Horo::Editor::EditorWorkspaceViewModel &model, Horo::Editor::WorkspacePanelHost &host,
                                       const Horo::Editor::SourceDocumentSnapshot &source, const float width) {
        using namespace Horo::Editor;
        ImGuiID saveId{};
        for (auto *const window : ImGui::GetCurrentContext()->Windows) {
            const std::string_view name{window->Name};
            constexpr std::string_view content{"##DockDocument/##DockContent"};
            const auto position = name.find(content);
            // Descendant widget windows inherit this prefix but own a different ID stack.
            if (position != std::string_view::npos && name.find('/', position + content.size()) == std::string_view::npos) {
                REQUIRE(saveId == 0);
                saveId = window->GetID(fixture.localization.Get("editor", "workspace.documents.save").c_str());
            }
        }
        REQUIRE(saveId != 0);
        ImGui::ActivateItemByID(saveId);
        EditorWorkspaceViewCommandData save;
        fixture.imgui.BeginFrame();
        view.Draw(model, save, GuiContentRegion{0, 0, width, 600});
        fixture.imgui.EndFrame();
        REQUIRE(save.command == EditorWorkspaceViewCommand::SaveSourceDocument);
        REQUIRE(save.sourceSave);
        CHECK(save.sourceSave->instance == source.Identity().instance);
        CHECK(save.sourceSave->expectedRevision == source.Revision());
        // A surviving host identity must show an unavailable owner rather than another tab's cached text.
        REQUIRE(host.FocusDocument(host.DocumentTabs()[1].identity.instance).HasValue());
        EditorWorkspaceViewCommandData unavailable;
        fixture.imgui.BeginFrame();
        view.Draw(model, unavailable, GuiContentRegion{0, 0, width, 600});
        fixture.imgui.EndFrame();
        CHECK(unavailable.command == EditorWorkspaceViewCommand::None);
    }
}  // namespace

TEST_CASE("Workspace AI and Terrain copies have independent publication storage", "[unit][editor][workspace]") {
    using namespace Horo::Editor;
    EditorWorkspaceViewModel model;
    model.Ai().environmentQueryCreationAvailable = true;
    model.Terrain().terrainCookEpoch = 5;

    EditorWorkspaceViewModel copy = model;
    model.Ai().environmentQueryCreationAvailable = false;
    model.Terrain().terrainCookEpoch = 6;

    CHECK(copy.Ai().environmentQueryCreationAvailable);
    const auto idleTerrain = ProjectTerrainWorkspace(copy);
    CHECK(idleTerrain.terrain.terrainCookEpoch == 5);
    CHECK(&idleTerrain.camera == &copy.viewportCamera);
    CHECK(idleTerrain.editingAllowed);
    copy.playState = EditorPlayState::Paused;
    CHECK_FALSE(ProjectTerrainWorkspace(copy).editingAllowed);
}

TEST_CASE("Workspace presentation renders lifecycle and recovery states without panels", "[unit][editor][gui][workspace]") {
    using namespace Horo;
    using namespace Horo::Editor;

    Horo::Editor::Tests::EditorGuiContextFixture fixture;
    WorkspacePanelRegistry panels;
    auto workspaceInput = fixture.input.PushContext(Input::InputContextId{"editor.workspace"}, Input::InputContextKind::EditorWorkspace);
    EditorWorkspaceView view{fixture.context, panels, 0, fixture.input, workspaceInput};
    EditorWorkspaceViewModel model;
    model.projectRoot = "/projects/example";
    model.projectName = "Very long localized project name — Uzun Proje Adı";
    model.fps = 60.0F;
    model.canUndo = true;
    model.canRedo = true;
    const GuiContentRegion content{0.0F, 0.0F, 1280.0F, 800.0F};

    static constexpr std::array playStates{
        EditorPlayState::Idle,   EditorPlayState::Starting, EditorPlayState::Playing,
        EditorPlayState::Paused, EditorPlayState::Stopping, EditorPlayState::Failed,
    };
    for (const EditorPlayState playState : playStates) {
        model.playState = playState;
        model.playError = playState == EditorPlayState::Failed ? "Runtime launch failed" : "";
        model.recoveryAvailable = playState == EditorPlayState::Starting;
        model.sceneExternalConflict = playState == EditorPlayState::Paused;
        EditorWorkspaceViewCommandData command;

        fixture.imgui.BeginFrame();
        view.Draw(model, command, content);
        fixture.imgui.EndFrame();

        REQUIRE(command.command == EditorWorkspaceViewCommand::None);
    }
}

TEST_CASE("Workspace presentation routes registered panels through every dock area", "[unit][editor][gui][workspace]") {
    using namespace Horo;
    using namespace Horo::Editor;

    Horo::Editor::Tests::EditorGuiContextFixture fixture;
    WorkspacePanelRegistry panels;
    const auto left = std::make_shared<RecordingWorkspacePanel>("test.left", WorkspaceDockArea::Left);
    const auto right = std::make_shared<RecordingWorkspacePanel>("test.right", WorkspaceDockArea::Right);
    const auto bottom = std::make_shared<RecordingWorkspacePanel>("test.bottom", WorkspaceDockArea::Bottom);
    const auto document = std::make_shared<RecordingWorkspacePanel>("test.document", WorkspaceDockArea::Document);
    panels.RegisterPanel(left);
    panels.RegisterPanel(right);
    panels.RegisterPanel(bottom);
    panels.RegisterPanel(document);

    auto workspaceInput = fixture.input.PushContext(Input::InputContextId{"editor.workspace"}, Input::InputContextKind::EditorWorkspace);
    EditorWorkspaceView view{fixture.context, panels, 0, fixture.input, workspaceInput};
    EditorWorkspaceViewModel model;
    model.DockLayout().left.full = left->GetId();
    model.DockLayout().right.full = right->GetId();
    model.DockLayout().bottom.full = bottom->GetId();
    model.DockLayout().activeDocumentPanelId = document->GetId();
    REQUIRE(model.DockLayout().activityBarLayout.Insert(left->GetId(), {ActivityBarRail::Left, 0, 0}).Succeeded());
    REQUIRE(model.DockLayout().activityBarLayout.Insert(right->GetId(), {ActivityBarRail::Right, 0, 0}).Succeeded());
    REQUIRE(model.DockLayout().activityBarLayout.Insert(bottom->GetId(), {ActivityBarRail::Bottom, 0, 0}).Succeeded());
    REQUIRE(model.DockLayout().activityBarLayout.Insert(document->GetId(), {ActivityBarRail::DocumentTop, 0, 0}).Succeeded());

    EditorWorkspaceViewCommandData command;
    fixture.imgui.BeginFrame();
    view.Draw(model, command, GuiContentRegion{0.0F, 0.0F, 1280.0F, 800.0F});
    fixture.imgui.EndFrame();

    REQUIRE(command.command == EditorWorkspaceViewCommand::None);
    REQUIRE(left->drawCount == 1);
    REQUIRE(right->drawCount == 1);
    REQUIRE(bottom->drawCount == 1);
    REQUIRE(document->drawCount == 1);
}

TEST_CASE("Workspace presentation clamps oversized docks at narrow bounds", "[unit][editor][gui][workspace]") {
    using namespace Horo;
    using namespace Horo::Editor;
    Horo::Editor::Tests::EditorGuiContextFixture fixture;
    WorkspacePanelRegistry panels;
    const auto left = std::make_shared<RecordingWorkspacePanel>("test.left", WorkspaceDockArea::Left);
    const auto right = std::make_shared<RecordingWorkspacePanel>("test.right", WorkspaceDockArea::Right);
    const auto bottom = std::make_shared<RecordingWorkspacePanel>("test.bottom", WorkspaceDockArea::Bottom);
    panels.RegisterPanel(left);
    panels.RegisterPanel(right);
    panels.RegisterPanel(bottom);
    auto input = fixture.input.PushContext(Input::InputContextId{"editor.workspace"}, Input::InputContextKind::EditorWorkspace);
    EditorWorkspaceView view{fixture.context, panels, 0, fixture.input, input};
    EditorWorkspaceViewModel model;
    model.DockLayout().left.full = model.DockLayout().left.first = model.DockLayout().left.second = left->GetId();
    model.DockLayout().right.full = model.DockLayout().right.first = model.DockLayout().right.second = right->GetId();
    model.DockLayout().bottom.full = model.DockLayout().bottom.first = model.DockLayout().bottom.second = bottom->GetId();
    model.DockLayout().leftPanelWidth = model.DockLayout().rightPanelWidth = model.DockLayout().bottomPanelHeight = 10000.0F;
    model.DockLayout().left.mode = model.DockLayout().right.mode = GENERATE(WorkspaceDockMode::Full, WorkspaceDockMode::Split);
    model.DockLayout().bottom.mode = GENERATE(WorkspaceDockMode::Full, WorkspaceDockMode::Split);
    const float width = GENERATE(1280.0F, 320.0F, 80.0F);
    EditorWorkspaceViewCommandData command;
    fixture.imgui.BeginFrame();
    view.Draw(model, command, GuiContentRegion{0, 0, width, 480});
    fixture.imgui.EndFrame();
    CHECK(command.command == EditorWorkspaceViewCommand::None);
    for (const auto &panel : {left, right, bottom}) {
        CHECK(panel->lastSize.x >= 0.0F);
        CHECK(panel->lastSize.x <= width);
        CHECK(panel->lastSize.y >= 0.0F);
        CHECK(panel->lastSize.y <= 480.0F);
    }
}

TEST_CASE("Workspace document strip retains long source identities and exposes narrow overflow",
          "[unit][editor][gui][workspace][documents]") {
    using namespace Horo;
    using namespace Horo::Editor;
    Horo::Editor::Tests::EditorGuiContextFixture fixture;
    WorkspacePanelRegistry panels;
    auto input = fixture.input.PushContext(Input::InputContextId{"editor.workspace"}, Input::InputContextKind::EditorWorkspace);
    EditorWorkspaceView view{fixture.context, panels, 0, fixture.input, input};
    EditorWorkspaceViewModel model;
    DocumentIdentityRegistry identities;
    WorkspacePanelHost host{model.PanelPresentation(), identities};
    const Horo::Tests::OwnedTestDirectory directory{"workspace-source-presentation"};
    REQUIRE(fixture.localization.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor/en-US.json"));
    REQUIRE(fixture.localization.Prepare(LocaleTag{"en-US"}));
    REQUIRE(fixture.localization.ActivatePrepared());
    {
        std::ofstream source(directory.Path() / "preview.horo_script");
        source << std::string(65'535, 'a') << "\xC3\xBC";
    }
    SourceDocumentService documents{directory.Path()};
    const auto preview = host.OpenDocument({DocumentKind::Source, SourceDocumentId::Parse("preview.horo_script").Value()});
    REQUIRE(preview.HasValue());
    const auto source = documents.Open(preview.Value().identity, directory.Path() / "preview.horo_script");
    REQUIRE(source.HasValue());
    model.Source().documents.push_back(source.Value());
    model.Source().diagnostics.emplace(preview.Value().identity.instance, std::make_shared<const Language::LanguageResult>(
        Language::LanguageResult{.context = {.source = source.Value()}, .payload = Language::LanguageDiagnostics{
            {{.span = {0, 1}, .severity = Language::LanguageSeverity::Error, .message = "Example script diagnostic"}}}}));
    for (int index = 0; index < 8; ++index) {
        const auto path = "source/" + std::to_string(index) + "/LongLocalizedSourceDocumentName.cpp";
        REQUIRE(host.OpenDocument({DocumentKind::Source, SourceDocumentId::Parse(path).Value()}).HasValue());
    }
    REQUIRE(host.FocusDocument(preview.Value().identity.instance).HasValue());
    REQUIRE(host.SetDocumentDirty(preview.Value().identity.instance, true).HasValue());
    const float width = GENERATE(1280.0F, 320.0F);
    Detail::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(ImGui::GetCurrentContext()));
    for (int frame = 0; frame < 2; ++frame) {
        EditorWorkspaceViewCommandData command;
        fixture.imgui.BeginFrame();
        view.Draw(model, command, GuiContentRegion{0, 0, width, 600});
        fixture.imgui.EndFrame();
        CHECK(command.command == EditorWorkspaceViewCommand::None);
    }
    bool overflow = false;
    for (const auto *window : ImGui::GetCurrentContext()->Windows)
        if (std::string_view{window->Name}.find("DocumentTabStrip") != std::string_view::npos)
            overflow = window->ScrollMax.x > 0;
    CHECK(overflow);
    CHECK(model.DocumentTabs().size() == 9);
    CHECK(model.ActiveDocument() == preview.Value().identity.instance);
    CHECK(source.Value().Text().size() == 65'537);
    const auto metadata = capture.Frame();
    REQUIRE(metadata.status == Detail::EditorControlMetadataStatus::Complete);
    const auto bounds = [&](const char *key) {
        const auto &label = fixture.localization.Get("editor", key);
        const auto control = std::ranges::find_if(metadata.controls, [&](const auto &entry) { return metadata.Text(entry.name) == label; });
        REQUIRE(control != metadata.controls.end());
        return control->bounds;
    };
    const auto save = bounds("workspace.documents.save");
    const auto diagnostics = bounds("workspace.source_language.script_diagnostics");
    const auto undo = bounds("workspace.source_edit.undo");
    const auto goTo = bounds("workspace.source_edit.go_to");
    if (width == 1280.0F) {
        CHECK(save[1] == diagnostics[1]);
        CHECK(diagnostics[1] == undo[1]);
        CHECK(undo[1] == goTo[1]);
        CHECK(save[2] < diagnostics[0]);
        CHECK(diagnostics[2] < undo[0]);
        CHECK(goTo[0] > width * 0.5F);
    } else {
        CHECK(diagnostics[1] >= save[1]);
        CHECK(undo[1] >= diagnostics[3]);
    }
    CheckSourceSaveAndUnavailable(fixture, view, model, host, source.Value(), width);
}

TEST_CASE("Environment Query channel picker exposes its name and preserves a retired channel", "[editor][gui][workspace][eqs]") {
    using namespace Horo;
    using namespace Horo::Editor;
    Horo::Editor::Tests::EditorGuiContextFixture fixture;
    REQUIRE(fixture.localization.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor/en-US.json"));
    REQUIRE(fixture.localization.Prepare(LocaleTag{"en-US"}));
    REQUIRE(fixture.localization.ActivatePrepared());
    WorkspacePanelRegistry panels;
    auto input = fixture.input.PushContext(Input::InputContextId{"editor.workspace"}, Input::InputContextKind::EditorWorkspace);
    EditorWorkspaceView view{fixture.context, panels, 0, fixture.input, input};
    EditorWorkspaceViewModel model;
    DocumentIdentityRegistry identities;
    WorkspacePanelHost host{model.PanelPresentation(), identities};
    const auto asset = Assets::AssetId::FromBytes({1});
    const auto source = SourceDocumentId::Parse("assets/line_of_sight.horo_eqs");
    REQUIRE(source.HasValue());
    const auto opened = host.OpenDocument({DocumentKind::EnvironmentQuery, source.Value()});
    REQUIRE(opened.HasValue());
    const auto retired = Physics::PhysicsQueryChannelId::FromBytes({2});
    const auto available = Physics::PhysicsQueryChannelId::FromBytes({3});
    model.physicsQueryChannels.emplace_back(available, "Line of sight");
    const AI::QueryPointLattice lattice{.stepMillimeters = 750, .outerSteps = 2};
    const auto visibility = AI::QueryStageId::Create(12).Value();
    const auto query = AI::EnvironmentQueryAsset::Capture({.id = AI::QueryId::Create(9).Value(),
                                                           .displayName = "Local points",
                                                           .result = {.id = AI::QueryResultSchemaId::Create(11).Value(),
                                                                      .itemType = AI::QueryItemTypeId::Create(4).Value()},
                                                           .stages = {{.id = visibility,
                                                                       .kind = AI::QueryStageKind::Unknown,
                                                                       .displayName = "Visibility",
                                                                       .unknownTypeId = 13}}});
    REQUIRE(query.HasValue());
    AI::BuiltinPointQuerySettings settings{.lattice = lattice, .maximumResults = 25};
    settings.visibility.emplace(visibility, retired.Bytes());
    model.Ai().environmentQueryDocuments.push_back({.identity = opened.Value().identity,
                                               .asset = asset,
                                               .query = std::make_shared<const AI::EnvironmentQueryAsset>(query.Value()),
                                               .settings = settings});
    Horo::Editor::Detail::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(ImGui::GetCurrentContext()));
    const auto draw = [&] {
        EditorWorkspaceViewCommandData command;
        fixture.imgui.BeginFrame();
        view.Draw(model, command, GuiContentRegion{0, 0, 1280, 800});
        fixture.imgui.EndFrame();
        CHECK(command.command == EditorWorkspaceViewCommand::None);
    };
    const auto control = [&](const std::string_view name) {
        const auto frame = capture.Frame();
        REQUIRE(frame.status == Horo::Editor::Detail::EditorControlMetadataStatus::Complete);
        const auto item = std::ranges::find_if(frame.controls, [&](const auto &entry) { return frame.Text(entry.name) == name; });
        REQUIRE(item != frame.controls.end());
        return *item;
    };
    draw();
    const auto picker = control("Collision Query Channel");
    CHECK(picker.role == Runtime::Ui::UiAccessibilityRole::List);
    CHECK(picker.value.kind == Runtime::Ui::UiAccessibilityValueKind::Integer);
    CHECK(picker.value.integer == 1);
    ImGui::ActivateItemByID(picker.item);
    draw();
    draw();
    const auto candidate = control("Line of sight");
    CHECK(control(retired.ToString()).state.Has(Runtime::Ui::UiAccessibilityStateFlag::Disabled));
    model.physicsQueryChannels.insert(model.physicsQueryChannels.begin(), {Physics::PhysicsQueryChannelId::FromBytes({4}), "New channel"});
    draw();
    CHECK(control("Line of sight").item == candidate.item);
}

TEST_CASE("Decision graph conflict actions require the displayed external review", "[editor][gui][workspace][decision]") {
    using namespace Horo;
    using namespace Horo::Editor;
    Horo::Editor::Tests::EditorGuiContextFixture fixture;
    REQUIRE(fixture.localization.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor/en-US.json"));
    REQUIRE(fixture.localization.Prepare(LocaleTag{"en-US"}));
    REQUIRE(fixture.localization.ActivatePrepared());
    WorkspacePanelRegistry panels;
    auto input = fixture.input.PushContext(Input::InputContextId{"editor.workspace"}, Input::InputContextKind::EditorWorkspace);
    EditorWorkspaceView view{fixture.context, panels, 0, fixture.input, input};
    EditorWorkspaceViewModel model;
    DocumentIdentityRegistry identities;
    WorkspacePanelHost host{model.PanelPresentation(), identities};
    const auto source = SourceDocumentId::Parse("assets/guard.horo_sm");
    REQUIRE(source.HasValue());
    const auto opened = host.OpenDocument({DocumentKind::DecisionGraph, source.Value()});
    REQUIRE(opened.HasValue());
    model.Ai().decisionGraphDocuments.push_back(
        {.identity = opened.Value().identity,
         .asset = Assets::AssetId::FromBytes({1}),
         .graph = std::make_shared<const AI::DecisionGraphSource>(AI::DecisionGraphTestSupport::TerminalMachine(1)),
         .revision = 2,
         .editable = true,
         .layout = std::make_shared<const DecisionGraphLayout>(),
         .dirty = true,
         .canUndo = true,
         .conflict = true});
    auto &document = model.Ai().decisionGraphDocuments.front();
    Detail::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(ImGui::GetCurrentContext()));
    const auto draw = [&] {
        EditorWorkspaceViewCommandData command;
        fixture.imgui.BeginFrame();
        view.Draw(model, command, GuiContentRegion{0, 0, 1280, 800});
        fixture.imgui.EndFrame();
        return command;
    };
    const auto control = [&](const std::string_view key) {
        const auto frame = capture.Frame();
        const auto &label = fixture.localization.Get("editor", key);
        const auto item = std::ranges::find_if(frame.controls, [&](const auto &entry) {
            return frame.Text(entry.name) == label;
        });
        return item == frame.controls.end() ? ImGuiID{} : item->item;
    };
    const auto activate = [&](const std::string_view key) {
        const auto item = control(key);
        REQUIRE(item != 0);
        ImGui::ActivateItemByID(item);
        return draw();
    };
    const auto checkRequest = [&](const EditorWorkspaceViewCommandData &command, DecisionExternalAction action) {
        REQUIRE(command.command == EditorWorkspaceViewCommand::ResolveDecisionExternalChange);
        const auto *requests = command.ai.Values();
        REQUIRE(requests);
        REQUIRE(requests->decisionExternal);
        const auto &request = *requests->decisionExternal;
        CHECK(request.action == action);
        CHECK(request.fence.instance == document.identity.instance);
        CHECK(request.fence.revision == document.revision);
        CHECK(request.reviewed == document.externalReview);
    };
    const auto review = "workspace.decision_graph.external_review";
    const auto reload = "workspace.decision_graph.external_reload";
    const auto directReload = "workspace.decision_graph.reload_external";
    const auto acceptPair = "workspace.decision_graph.external_accept_pair";

    CHECK(draw().command == EditorWorkspaceViewCommand::None);
    CHECK(control(directReload) == 0);
    CHECK(control("workspace.decision_graph.merge_external") == 0);
    CHECK(control("workspace.decision_graph.keep_local") == 0);
    CHECK(control(reload) == 0);
    checkRequest(activate(review), DecisionExternalAction::Review);

    document.externalReview = DecisionExternalReview{.source = {true, 20, {{1}}}, .revision = document.revision, .graphChanged = true};
    CHECK(draw().command == EditorWorkspaceViewCommand::None);
    CHECK(control(directReload) == 0);
    checkRequest(activate(reload), DecisionExternalAction::Reload);
    const auto prior = control(reload);
    REQUIRE(prior != 0);
    ImGui::ActivateItemByID(prior);
    document.externalReview->source.digest.bytes.front() = 2;
    CHECK(draw().command == EditorWorkspaceViewCommand::None);
    checkRequest(activate(reload), DecisionExternalAction::Reload);
    checkRequest(activate("workspace.decision_graph.external_merge"), DecisionExternalAction::Merge);
    checkRequest(activate("workspace.decision_graph.external_keep"), DecisionExternalAction::KeepDraft);

    document.interruptedSave = Assets::AssetSourceIdentity{true, 9, {{3}}};
    document.externalReview->interruptedSave = document.interruptedSave;
    CHECK(draw().command == EditorWorkspaceViewCommand::None);
    CHECK(control(directReload) == 0);
    CHECK(control(reload) == 0);
    checkRequest(activate(acceptPair), DecisionExternalAction::AcceptDiskPair);

    document.interruptedSave.reset();
    document.externalReview.reset();
    document.dirty = false;
    for (const bool editable : {true, false}) {
        document.editable = editable;
        CHECK(draw().command == EditorWorkspaceViewCommand::None);
        CHECK(activate(directReload).command == EditorWorkspaceViewCommand::ReloadExternalDecisionGraph);
    }
}

TEST_CASE("State Machine Connect uses only the displayed graph and endpoints", "[editor][gui][workspace][decision]") {
    using namespace Horo;
    using namespace Horo::Editor;
    using namespace AI::DecisionGraphTestSupport;
    Horo::Editor::Tests::EditorGuiContextFixture fixture{{1280, 1100}};
    REQUIRE(fixture.localization.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor/en-US.json"));
    REQUIRE(fixture.localization.Prepare(LocaleTag{"en-US"}));
    REQUIRE(fixture.localization.ActivatePrepared());
    WorkspacePanelRegistry panels;
    auto input = fixture.input.PushContext(Input::InputContextId{"editor.workspace"}, Input::InputContextKind::EditorWorkspace);
    EditorWorkspaceView view{fixture.context, panels, 0, fixture.input, input};
    EditorWorkspaceViewModel model;
    DocumentIdentityRegistry identities;
    WorkspacePanelHost host{model.PanelPresentation(), identities};
    const auto open = [&](const char *path, const std::uint64_t id) {
        const auto source = SourceDocumentId::Parse(path);
        REQUIRE(source.HasValue());
        const auto opened = host.OpenDocument({DocumentKind::DecisionGraph, source.Value()});
        REQUIRE(opened.HasValue());
        auto graph = TerminalMachine(id, AI::DecisionStateTerminal::None);
        auto &machine = std::get<AI::StateMachineAssetDescriptor>(graph.body);
        machine.initial = Node(id);
        machine.states.front().id = machine.initial;
        machine.states.push_back({.id = Node(id + 1)});
        machine.transitions.push_back({.id = Node(id + 2), .source = machine.initial, .target = Node(id + 1)});
        model.Ai().decisionGraphDocuments.push_back({.identity = opened.Value().identity,
                                                     .asset = Assets::AssetId::FromBytes({static_cast<std::uint8_t>(id)}),
                                                     .graph = std::make_shared<const AI::DecisionGraphSource>(std::move(graph)),
                                                     .revision = 7,
                                                     .editable = true,
                                                     .layout = std::make_shared<const DecisionGraphLayout>()});
        return opened.Value().identity.instance;
    };
    const auto first = open("assets/first.horo_sm", 11);
    const auto second = open("assets/second.horo_sm", 22);
    Detail::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(ImGui::GetCurrentContext()));
    const auto draw = [&] {
        EditorWorkspaceViewCommandData command;
        fixture.imgui.BeginFrame();
        view.Draw(model, command, GuiContentRegion{0, 0, 1280, 1100});
        fixture.imgui.EndFrame();
        return command;
    };
    const auto activateConnect = [&] {
        const auto frame = capture.Frame();
        const auto &label = fixture.localization.Get("editor", "workspace.decision_graph.edit_connect");
        const auto item = std::ranges::find_if(frame.controls, [&](const auto &entry) {
            return frame.Text(entry.name) == label;
        });
        REQUIRE(item != frame.controls.end());
        ImGui::ActivateItemByID(item->item);
    };

    REQUIRE(host.FocusDocument(first).HasValue());
    CHECK(draw().command == EditorWorkspaceViewCommand::None);
    activateConnect();
    REQUIRE(host.FocusDocument(second).HasValue());
    CHECK(draw().command == EditorWorkspaceViewCommand::None);
    activateConnect();
    ++model.Ai().decisionGraphDocuments.back().revision;
    CHECK(draw().command == EditorWorkspaceViewCommand::None);
    activateConnect();
    model.PlayInspection().decisionGraphFocus = PlayDecisionGraphFocus{{second, 8}, Node(23), 1};
    CHECK(draw().command == EditorWorkspaceViewCommand::None);
    activateConnect();
    const auto fresh = draw();
    REQUIRE(fresh.command == EditorWorkspaceViewCommand::EditDecisionStateMachine);
    REQUIRE(fresh.ai.Values());
    REQUIRE(fresh.ai.Values()->stateMachineEdit);
    const auto &request = *fresh.ai.Values()->stateMachineEdit;
    CHECK(request.operation == StateMachineEditOperation::Connect);
    CHECK(request.instance == second);
    CHECK(request.revision == 8);
    CHECK(request.node == Node(23));
    CHECK(request.target == Node(22));
}

TEST_CASE("Workspace menus and project transport occupy separate rows with aligned menu labels", "[editor][gui][workspace][toolbar]") {
    using namespace Horo::Editor;
    const float width = GENERATE(360.0F, 1000.0F, 1280.0F);
    const int scale = GENERATE(100, 150);
    const auto locale = GENERATE("en-US", "tr-TR");
    Tests::EditorGuiContextFixture fixture{{width, 800}};
    REQUIRE(fixture.localization.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor" /
                                                 (std::string{locale} + ".json")));
    REQUIRE(fixture.localization.Prepare(LocaleTag{locale}));
    REQUIRE(fixture.localization.ActivatePrepared());
    Theme::Apply(ImGui::GetStyle());
    Theme::ApplyUiScale(scale, 1.0F);
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    WorkspacePanelRegistry panels;
    auto input = fixture.input.PushContext(Horo::Input::InputContextId{"editor.workspace"}, Horo::Input::InputContextKind::EditorWorkspace);
    EditorWorkspaceView view{fixture.context, panels, 0, fixture.input, input};
    EditorWorkspaceViewModel model;
    model.projectRoot = "/projects/example";
    model.projectName = "Very long localized project name — Uzun Proje Adı";
    model.recoveryAvailable = true;
    for (int frame = 0; frame < 3; ++frame) {
        fixture.imgui.BeginFrame();
        EditorWorkspaceViewCommandData command;
        view.Draw(model, command, GuiContentRegion{0, 0, width, 800});
        fixture.imgui.EndFrame();
    }
    const auto *menu = ImGui::FindWindowByName("##MenuBar");
    const auto *toolbar = ImGui::FindWindowByName("##WorkspaceToolbar");
    const auto *recovery = ImGui::FindWindowByName("##SceneRecoveryBar");
    REQUIRE(toolbar);
    REQUIRE(recovery);
    if (UsesNativeEditorMenuBar()) {
        CHECK(toolbar->Pos.y == 0.0F);
    } else {
        REQUIRE(menu);
        CHECK(toolbar->Pos.y == menu->Pos.y + menu->Size.y);
    }
    CHECK(recovery->Pos.y == toolbar->Pos.y + toolbar->Size.y);
    CHECK(toolbar->ScrollMax.x == 0.0F);
    CHECK(toolbar->ScrollMax.y == 0.0F);
    CHECK(toolbar->Size.y >= Ui::ScaledLayoutValue(32));

    if (width == 1280.0F && scale == 100 && std::string_view{locale} == "en-US") {
        fixture.imgui.BeginFrame();
        auto *bar = ImGui::FindWindowByName("##WorkspaceToolbar");
        REQUIRE(bar);
        const auto scope = ImHashStr("workspace_play_toggle", 0, bar->ID);
        const auto id = ImHashStr("##icon-button", 0, scope);
        ImGui::FocusWindow(bar);
        ImGui::SetFocusID(id, bar);
        auto &gui = *ImGui::GetCurrentContext();
        gui.NavLayer = ImGuiNavLayer_Main;
        gui.NavActivateId = gui.NavActivateDownId = gui.NavActivatePressedId = id;
        EditorWorkspaceViewCommandData command;
        view.Draw(model, command, GuiContentRegion{0, 0, width, 800});
        fixture.imgui.EndFrame();
        CHECK(command.command == EditorWorkspaceViewCommand::StartPlay);
    }

    if (menu && std::string_view{locale} == "en-US") {
        auto *const font = fixture.imgui.Fonts().sans;
        const auto textOrigin = [&](const char letter) {
            const auto *glyph = font->FindGlyph(static_cast<ImWchar>(letter));
            REQUIRE(glyph);
            for (const auto &vertex : menu->DrawList->VtxBuffer) {
                if (vertex.col == Theme::U32(Theme::Text()) && vertex.uv.x == glyph->U0 && vertex.uv.y == glyph->V0)
                    return vertex.pos.y - glyph->Y0 * Theme::TextPx::Label() / font->FontSize;
            }
            FAIL("Menu glyph was not rendered");
            return 0.0F;
        };
        CHECK(textOrigin('F') == Catch::Approx(textOrigin('E')).margin(0.6F));
    }
}
