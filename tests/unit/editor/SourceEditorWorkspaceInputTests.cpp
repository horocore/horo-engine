#include "EditorWorkspaceControllerPolicyTestSupport.h"
#include "Horo/Editor/GuiScreen.h"
#include "Horo/Editor/ProposedChangeSet.h"
#include "Horo/Editor/SourceEditingPlan.h"
#include "Horo/Editor/SourceSaveResult.h"
#include "Horo/Editor/WorkspacePanelHost.h"
#include "editor/input/EditorInputActions.h"
#include "editor/screens/workspace/EditorWorkspaceScreen.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/ai/WorkspaceAiPresentation.h"
#include "editor/screens/workspace/EditorWorkspaceView.h"
#include "editor/screens/workspace/ai/queries/EnvironmentQueryWorkspaceDocument.h"
#include "editor/screens/workspace/commands/WorkspaceAiAuthoringRequests.h"
#include "editor/screens/workspace/commands/WorkspaceAiHistoryTarget.h"
#include "editor/screens/workspace/screen/EditorWorkspaceInputRouting.h"
#include "editor/screens/workspace/source/SourceLanguageAction.h"
#include "editor/screens/workspace/source/SourceLanguageStatus.h"
#include "editor/screens/workspace/source/SourceWorkspacePresentation.h"
#include "editor/source_editor/SourceReviewOverlay.h"
#include "helpers/editor_ui/HeadlessEditorGuiFixture.h"
#include "support/OwnedTestDirectory.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <fstream>
#include <imgui_internal.h>
#include <tuple>

TEST_CASE("Editor Play projects a rebindable interaction as one gameplay press", "[editor][play][input]") {
    using namespace Horo;
    using namespace Horo::Editor;
    Input::InputRouter router;
    REQUIRE(router.SetActionMap(BuildEditorInputActions()).HasValue());
    Input::InputBindingProfile profile;
    profile.overrides.push_back({Input::ActionId{kGameplayInteractAction},
                                 {{.kind = Input::BindingControlKind::Key, .key = Input::Key::Space}}});
    REQUIRE(router.SetProfile(profile).HasValue());
    WorkspaceScreenDetail::WorkspaceInputState workspace{router};
    Input::RawInputCollector input;
    input.BeginFrame(1);
    input.SetKey(Input::Key::Right, true);
    input.SetKey(Input::Key::Space, true);
    router.BeginFrame(input.Commit());
    workspace.gameplayFrames.Capture(router, workspace.context);

    const auto pressed = workspace.ConsumeGameplay(10);
    REQUIRE(pressed.size() == 2);
    CHECK(pressed[0].action.Value() == kGameplayMoveAction);
    CHECK(pressed[0].x == 1.0F);
    CHECK(pressed[1].action.Value() == kGameplayInteractAction);
    CHECK(pressed[1].pressed);
    CHECK_FALSE(pressed[1].released);

    const auto catchup = workspace.ConsumeGameplay(11);
    REQUIRE(catchup.size() == 1);
    CHECK(catchup.front().x == 1.0F);
}

TEST_CASE("Workspace language requests require the focused source publication", "[editor][source][language]") {
    using namespace Horo::Editor;
    Horo::Tests::OwnedTestDirectory directory{"source-language-focus"};
    const auto &root = directory.Path();
    REQUIRE(std::filesystem::create_directory(root / ".horo"));
    std::ofstream(root / ".horo/script-language.json") << R"({"schemaVersion":1,"bindings":[
        {"source":"one.horo_script","package":"sample.pack","module":"sample.pack.runner"},
        {"source":"two.horo_script","package":"sample.pack","module":"sample.pack.runner"}
    ]})";
    HoroEditorWorkspaceControllerPolicyTests::FocusedWorkspaceController controller{root, {}, [](const SourceOpenResult &) {
        return true;
    }};
    const auto open = [&](const char *name) {
        std::ofstream(root / name) << '\n';
        EditorWorkspaceViewCommandData command{.command = EditorWorkspaceViewCommand::OpenSourceFile};
        command.sourceOpenRequest = SourceOpenRequest{.path = name, .mode = SourceOpenMode::EmbeddedOnly};
        controller.ProcessCommand(command);
    };
    open("one.horo_script");
    open("two.horo_script");
    const auto &source = controller.ViewModel().Source();
    REQUIRE(source.documents.size() == 2);
    const auto focused = controller.ViewModel().ActiveDocument();
    REQUIRE(focused == source.documents.back().Identity().instance);
    const auto request = [&](const SourceDocumentSnapshot &publication) {
        const auto action = SourceLanguageAction{
            SourceLanguageIntent{publication.PublicationFence(), SourceLanguageRequestKind::Completion, {}}};
        const EditorWorkspaceViewCommandData command{.command = EditorWorkspaceViewCommand::SourceLanguage,
                                                    .sourceLanguage = std::make_shared<const SourceLanguageAction>(action)};
        controller.ProcessCommand(command);
    };
    controller.ProcessCommand({.command = EditorWorkspaceViewCommand::SourceLanguage});
    CHECK_FALSE(source.status.has_value());
    request(source.documents.front());
    CHECK_FALSE(source.status.has_value());
    request(source.documents.back());
    REQUIRE(source.status.has_value());
    CHECK(source.status->kind == SourceLanguageStatusKind::ScriptModuleUnavailable);
    CHECK(source.status->source.SharesStateWith(source.documents.back()));
}

TEST_CASE("Workspace review controls follow the selected source tab at high DPI", "[editor][source][review]") {
    using namespace Horo;
    using namespace Horo::Editor;
    using namespace Horo::Editor::Proposals;
    Editor::Tests::EditorGuiContextFixture gui;
    const auto catalog = std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor/en-US.json";
    REQUIRE(gui.localization.LoadCatalogFile(catalog));
    REQUIRE(gui.localization.Prepare(LocaleTag{"en-US"}));
    REQUIRE(gui.localization.ActivatePrepared());
    ImGui::GetIO().DisplayFramebufferScale = {2, 2};
    Horo::Tests::OwnedTestDirectory directory{"source-review-tabs"};
    const std::string original = "first\n" + std::string(4'096, 'x') + "\nlast\n";
    std::ofstream(directory.Path() / "one.cpp", std::ios::binary) << original;
    std::ofstream(directory.Path() / "two.cpp", std::ios::binary) << "other\n";
    HoroEditorWorkspaceControllerPolicyTests::FocusedWorkspaceController controller{directory.Path(), {}, [](const SourceOpenResult &) {
        return true;
    }};
    const auto open = [&](const char *path) {
        EditorWorkspaceViewCommandData command{.command = EditorWorkspaceViewCommand::OpenSourceFile};
        command.sourceOpenRequest = SourceOpenRequest{.path = path, .mode = SourceOpenMode::EmbeddedOnly};
        controller.ProcessCommand(command);
    };
    open("one.cpp");
    REQUIRE(controller.ViewModel().Source().documents.size() == 1);
    const auto one = controller.ViewModel().Source().documents.front();
    open("two.cpp");
    REQUIRE(controller.ViewModel().Source().documents.size() == 2);
    const auto two = *controller.ViewModel().ActiveDocument();
    const auto path = one.Identity().key.source;
    const auto policy = ProjectPolicy::Capture("workspace", 1, {{path, false}}).Value();
    const auto proposal = ChangeSet::Capture(policy, {"review",
                                                      1,
                                                      {"provider", "model", "request"},
                                                      {EditFile{FileBase::Capture(one).Value(), {{0, "first", "new"}}}}})
                              .Value();
    const std::array observations{SourcePathObservation{path, one}};
    const auto plan = PlanWorkspaceEdits(proposal, policy, observations).Value();
    auto overlay = std::make_shared<const SourceReviewOverlay>(SourceReviewOverlay::Capture(proposal, plan, 0).Value());
    WorkspacePanelRegistry panels;
    auto inputContext =
        gui.input.PushContext(Input::InputContextId{kEditorWorkspaceInputContext}, Input::InputContextKind::EditorWorkspace);
    EditorWorkspaceView view{gui.context, panels, 0, gui.input, inputContext};
    REQUIRE(view.StageSourceReview(overlay));
    const auto draw = [&](const DocumentInstanceId instance) {
        controller.ProcessCommand({.command = EditorWorkspaceViewCommand::FocusWorkspaceDocument, .documentInstance = instance});
        gui.imgui.BeginFrame();
        ImGui::LogToBuffer();
        EditorWorkspaceViewCommandData command;
        view.Draw(controller.ViewModel(), command, {.width = 520, .height = 600});
        const std::string text = ImGui::GetCurrentContext()->LogBuffer.c_str();
        ImGui::LogFinish();
        gui.imgui.EndFrame();
        CHECK(command.command == EditorWorkspaceViewCommand::None);
        return text;
    };
    const auto unrelated = draw(two);
    CHECK(unrelated.find("Next change") == std::string::npos);
    CHECK(unrelated.find("No language diagnostics for this source revision.") == std::string::npos);
    const auto reviewed = draw(one.Identity().instance);
    CHECK(reviewed.find("Next change") != std::string::npos);
    CHECK(reviewed.find("No language diagnostics for this source revision.") != std::string::npos);
    CHECK(draw(two).find("Next change") == std::string::npos);
    CHECK(draw(one.Identity().instance).find("Dismiss review") != std::string::npos);
    CHECK(one.Text() == original);
    CHECK(one.IsCurrent());
}

TEST_CASE("Actual workspace carries first-frame source ownership when Delete and navigation produce no edit",
          "[editor][source][widget][input]") {
    using namespace Horo;
    using namespace Horo::Editor;
    Editor::Tests::EditorGuiContextFixture gui;
    Horo::Tests::OwnedTestDirectory directory{"source-first-focus"};
    std::ofstream(directory.Path() / "empty.cpp");
    HoroEditorWorkspaceControllerPolicyTests::FocusedWorkspaceController controller{directory.Path(), {}, [](const SourceOpenResult &) {
        return true;
    }};
    EditorWorkspaceViewCommandData open;
    open.command = EditorWorkspaceViewCommand::OpenSourceFile;
    open.sourceOpenRequest = SourceOpenRequest{.path = "empty.cpp", .mode = SourceOpenMode::EmbeddedOnly};
    controller.ProcessCommand(open);
    REQUIRE(controller.ViewModel().Source().documents.size() == 1);
    WorkspacePanelRegistry panels;
    REQUIRE(gui.input.SetActionMap(BuildEditorInputActions()).HasValue());
    auto inputContext =
        gui.input.PushContext(Input::InputContextId{kEditorWorkspaceInputContext}, Input::InputContextKind::EditorWorkspace);
    Input::RawInputCollector collector;
    collector.BeginFrame(1);
    collector.SetKey(Input::Key::Delete, true);
    gui.input.BeginFrame(collector.Commit());
    EditorWorkspaceView view{gui.context, panels, 0, gui.input, inputContext};
    ImGui::GetIO().WantTextInput = false;
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Delete, true);
    gui.imgui.BeginFrame();
    EditorWorkspaceViewCommandData command;
    view.Draw(controller.ViewModel(), command, {.width = 1280, .height = 800});
    RouteWorkspaceInputAction(gui.input, inputContext, controller.ViewModel(), command, false, {});
    gui.imgui.EndFrame();
    CHECK(command.command == EditorWorkspaceViewCommand::None);
    CHECK(command.sourceTextInputOwned);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Delete, false);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_LeftArrow, true);
    gui.imgui.BeginFrame();
    command = {};
    view.Draw(controller.ViewModel(), command, {.width = 1280, .height = 800});
    gui.imgui.EndFrame();
    CHECK(command.command == EditorWorkspaceViewCommand::None);
    CHECK(command.sourceTextInputOwned);
}

TEST_CASE("Actual workspace shortcut router suppresses scene edits for source ownership and preserves Save",
          "[editor][source][widget][input]") {
    using namespace Horo;
    using namespace Horo::Editor;
    Input::InputRouter input;
    REQUIRE(input.SetActionMap(BuildEditorInputActions()).HasValue());
    auto context = input.PushContext(Input::InputContextId{kEditorWorkspaceInputContext}, Input::InputContextKind::EditorWorkspace);
    Input::RawInputCollector collector;
    EditorWorkspaceViewModel model;
    model.primarySelection = SceneObjectId{7};
    const auto key = GENERATE(Input::Key::Delete, Input::Key::Z, Input::Key::W);
    collector.BeginFrame(1);
    collector.SetModifiers({.control = key == Input::Key::Z});
    collector.SetKey(key, true);
    input.BeginFrame(collector.Commit());
    EditorWorkspaceViewCommandData captured;
    const auto capture = GENERATE(0, 1, 2);
    captured.sourceTextInputOwned = capture == 0;
    RouteWorkspaceInputAction(input, context, model, captured, false, {.textInputRequested = capture == 1, .popupOpen = capture == 2});
    CHECK(captured.command == EditorWorkspaceViewCommand::None);
    collector.BeginFrame(2);
    collector.SetKey(key, false);
    input.BeginFrame(collector.Commit());
    collector.BeginFrame(3);
    collector.SetKey(key, true);
    input.BeginFrame(collector.Commit());
    EditorWorkspaceViewCommandData scene;
    RouteWorkspaceInputAction(input, context, model, scene, false, {});
    CHECK(scene.command != EditorWorkspaceViewCommand::None);
    collector.BeginFrame(4);
    collector.SetKey(key, false);
    collector.SetModifiers({.control = true});
    collector.SetKey(Input::Key::S, true);
    input.BeginFrame(collector.Commit());
    EditorWorkspaceViewCommandData save;
    save.sourceTextInputOwned = true;
    RouteWorkspaceInputAction(input, context, model, save, false, {.textInputRequested = true, .popupOpen = true});
    CHECK(save.command == EditorWorkspaceViewCommand::SaveScene);
}

TEST_CASE("Application Save remains source-document scoped while first-frame source text owns input", "[editor][source][widget][input]") {
    using namespace Horo;
    using namespace Horo::Editor;
    Horo::Tests::OwnedTestDirectory directory{"source-save-input"};
    std::ofstream(directory.Path() / "code.cpp") << "saved";
    HoroEditorWorkspaceControllerPolicyTests::FocusedWorkspaceController controller{directory.Path(), {}, [](const SourceOpenResult &) {
        return true;
    }};
    EditorWorkspaceViewCommandData open;
    open.command = EditorWorkspaceViewCommand::OpenSourceFile;
    open.sourceOpenRequest = SourceOpenRequest{.path = "code.cpp", .mode = SourceOpenMode::EmbeddedOnly};
    controller.ProcessCommand(open);
    REQUIRE(controller.ViewModel().Source().documents.size() == 1);
    Input::InputRouter input;
    REQUIRE(input.SetActionMap(BuildEditorInputActions()).HasValue());
    auto context = input.PushContext(Input::InputContextId{kEditorWorkspaceInputContext}, Input::InputContextKind::EditorWorkspace);
    Input::RawInputCollector collector;
    collector.BeginFrame(1);
    collector.SetModifiers({.control = true});
    collector.SetKey(Input::Key::S, true);
    input.BeginFrame(collector.Commit());
    EditorWorkspaceViewCommandData command;
    command.sourceTextInputOwned = true;
    RouteWorkspaceInputAction(input, context, controller.ViewModel(), command, false, {.textInputRequested = true});
    CHECK(command.command == EditorWorkspaceViewCommand::SaveSourceDocument);
    REQUIRE(command.sourceSave);
    CHECK(command.sourceSave->instance == controller.ViewModel().Source().documents.front().Identity().instance);
    controller.ProcessCommand(command);
    REQUIRE(controller.SourceSaveOutcome());
    CHECK(controller.SourceSaveOutcome()->HasValue());
}

TEST_CASE("Focused query history shares one revision fence and blocks scene fallback while read-only", "[editor][source][input][eqs]") {
    using namespace Horo;
    using namespace Horo::Editor;
    EditorWorkspaceViewModel model;
    DocumentIdentityRegistry identities;
    WorkspacePanelHost host{model.PanelPresentation(), identities};
    const auto source = SourceDocumentId::Parse("assets/line_of_sight.horo_eqs");
    REQUIRE(source.HasValue());
    const auto opened = host.OpenDocument({DocumentKind::EnvironmentQuery, source.Value()});
    REQUIRE(opened.HasValue());
    const auto &identity = opened.Value().identity;
    model.Ai().environmentQueryDocuments.push_back({.identity = identity, .revision = 7});

    Input::InputRouter input;
    REQUIRE(input.SetActionMap(BuildEditorInputActions()).HasValue());
    auto context = input.PushContext(Input::InputContextId{kEditorWorkspaceInputContext}, Input::InputContextKind::EditorWorkspace);
    Input::RawInputCollector collector;
    collector.BeginFrame(1);
    collector.SetModifiers({.control = true});
    collector.SetKey(Input::Key::S, true);
    input.BeginFrame(collector.Commit());

    const WorkspaceAiHistoryTarget readOnly{model};
    REQUIRE(readOnly.OwnsHistory());
    CHECK_FALSE(readOnly.CanRequestHistory());
    CHECK(readOnly.MakeCommand(WorkspaceHistoryShortcut::Save).command == EditorWorkspaceViewCommand::None);
    EditorWorkspaceViewCommandData command;
    RouteWorkspaceInputAction(input, context, model, command, false, {});
    CHECK(command.command == EditorWorkspaceViewCommand::None);

    model.Ai().environmentQueryDocuments.front().settings.emplace();
    command.sourceTextInputOwned = true;
    RouteWorkspaceInputAction(input, context, model, command, false, {.popupOpen = true});
    const WorkspaceAiHistoryTarget editable{model};
    const auto menu = editable.MakeCommand(WorkspaceHistoryShortcut::Save);
    REQUIRE(command.command == EditorWorkspaceViewCommand::EditEnvironmentQuery);
    REQUIRE(menu.command == command.command);
    REQUIRE(command.ai.Values());
    REQUIRE(command.ai.Values()->environmentQueryEdit);
    REQUIRE(menu.ai.Values());
    REQUIRE(menu.ai.Values()->environmentQueryEdit);
    CHECK(command.ai.Values()->environmentQueryEdit->fence == EnvironmentQueryDocumentFence{identity.instance, 7});
    CHECK(command.ai.Values()->environmentQueryEdit->action == EnvironmentQueryEditAction::Save);
    CHECK(menu.ai.Values()->environmentQueryEdit->fence == command.ai.Values()->environmentQueryEdit->fence);
    CHECK(command.sourceTextInputOwned);
}

TEST_CASE("Graph shortcuts retain source capture and route through the graph-owning controller", "[editor][source][widget][input][pcg]") {
    using namespace Horo;
    using namespace Horo::Editor;
    using Command = EditorWorkspaceViewCommand;
    using Case = std::tuple<Input::Key, bool, bool, Command>;
    const auto [key, control, shift, expected] =
        GENERATE(Case{Input::Key::Delete, false, false, Command::DeleteSelectedObjects},
                 Case{Input::Key::Z, true, false, Command::UndoScene}, Case{Input::Key::Z, true, true, Command::RedoScene},
                 Case{Input::Key::W, false, false, Command::None}, Case{Input::Key::S, true, false, Command::SaveScene});
    Input::InputRouter input;
    REQUIRE(input.SetActionMap(BuildEditorInputActions()).HasValue());
    auto context = input.PushContext(Input::InputContextId{kEditorWorkspaceInputContext}, Input::InputContextKind::EditorWorkspace);
    Input::RawInputCollector collector;
    collector.BeginFrame(1);
    collector.SetModifiers({.control = control, .shift = shift});
    collector.SetKey(key, true);
    input.BeginFrame(collector.Commit());
    EditorWorkspaceViewModel model;
    model.primarySelection = SceneObjectId{7};
    EditorWorkspaceViewCommandData command;
    command.sourceTextInputOwned = GENERATE(false, true);
    RouteWorkspaceInputAction(input, context, model, command, true, {});
    CHECK(command.command == (command.sourceTextInputOwned && key != Input::Key::S ? Command::None : expected));
    CHECK_FALSE(command.objectPayload);
}

TEST_CASE("Source history shortcuts preserve ownership when the widget pauses keyboard input for a command",
          "[editor][source][widget][input]") {
    using namespace Horo;
    using namespace Horo::Editor;
    const bool mac = GENERATE(true, false);
    Editor::Tests::EditorGuiContextFixture gui;
    ImGui::GetIO().ConfigMacOSXBehaviors = mac;
    Horo::Tests::OwnedTestDirectory directory{"source-history-input"};
    std::ofstream(directory.Path() / "code.cpp") << "saved";
    HoroEditorWorkspaceControllerPolicyTests::FocusedWorkspaceController controller{directory.Path(), {}, [](const SourceOpenResult &) {
        return true;
    }};
    EditorWorkspaceViewCommandData open;
    open.command = EditorWorkspaceViewCommand::OpenSourceFile;
    open.sourceOpenRequest = SourceOpenRequest{.path = "code.cpp", .mode = SourceOpenMode::EmbeddedOnly};
    controller.ProcessCommand(open);
    REQUIRE(controller.ViewModel().Source().documents.size() == 1);
    const auto original = controller.ViewModel().Source().documents.front();
    auto plan = PlanSourceReplacement(original, {0, 0, 0, {1}}, "changed");
    REQUIRE(plan.HasValue());
    EditorWorkspaceViewCommandData edit;
    edit.command = EditorWorkspaceViewCommand::SourceDocumentInteraction;
    edit.sourceInteraction = SourceEditSubmission{original.Identity().instance, std::move(plan).Value()};
    controller.ProcessCommand(edit);
    REQUIRE(controller.ViewModel().Source().history.front().undoEntries == 1);
    WorkspacePanelRegistry panels;
    REQUIRE(gui.input.SetActionMap(BuildEditorInputActions()).HasValue());
    auto context = gui.input.PushContext(Input::InputContextId{kEditorWorkspaceInputContext}, Input::InputContextKind::EditorWorkspace);
    EditorWorkspaceView view{gui.context, panels, 0, gui.input, context};
    const auto frame = [&] {
        gui.imgui.BeginFrame();
        EditorWorkspaceViewCommandData command;
        view.Draw(controller.ViewModel(), command, {.width = 1280, .height = 800});
        gui.imgui.EndFrame();
        return command;
    };
    frame();
    frame();
    Input::RawInputCollector collector;
    collector.BeginFrame(1);
    collector.SetModifiers({.control = !mac, .command = mac});
    collector.SetKey(Input::Key::Z, true);
    gui.input.BeginFrame(collector.Commit());
    ImGui::GetIO().AddKeyEvent(mac ? ImGuiMod_Super : ImGuiMod_Ctrl, true);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Z, true);
    auto command = frame();
    REQUIRE(command.sourceTextInputOwned);
    REQUIRE(command.command == EditorWorkspaceViewCommand::SourceDocumentInteraction);
    RouteWorkspaceInputAction(gui.input, context, controller.ViewModel(), command, false, {});
    REQUIRE(command.command == EditorWorkspaceViewCommand::SourceDocumentInteraction);
    controller.ProcessCommand(command);
    REQUIRE(controller.ViewModel().Source().documents.front().Text() == original.Text());
}
