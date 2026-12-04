#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/screen/EditorWorkspaceDependencies.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/ui_canvas/UiCanvasWorkspaceAction.h"
#include "support/UiCanvasRenderFixture.h"
#include "support/UiStyleWorkspaceFixture.h"

#include <chrono>
#include <thread>

using namespace Horo::Editor;
using namespace Horo::Editor::Tests::UiCanvasRendering;
using namespace Horo::Runtime::Ui;

namespace {
    /** @brief Drive the actual explicit theme command and nonblocking controller handoff. */
    UiCanvasWorkspaceDocument PrepareControllerTheme(EditorWorkspaceController &controller) {
        auto source = controller.ViewModel().uiCanvasDocuments.front();
        REQUIRE(source.inspectorThemes);
        REQUIRE(source.inspectorThemes->size() == 1);
        CHECK_FALSE(source.inspectorStyles.IsValid());
        const UiCanvasWorkspaceAction selectTheme{.kind = UiCanvasActionKind::SelectTheme,
                                                  .document = source.identity.instance,
                                                  .state = source.state,
                                                  .assets = source.inspectorAssets,
                                                  .resourcePublication = source.inspectorResourcePublication,
                                                  .theme = source.inspectorThemes->front().id};
        controller.ProcessCommand({.command = EditorWorkspaceViewCommand::UiCanvas}, &selectTheme);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{30};
        while (controller.ViewModel().uiCanvasDocuments.front().inspectorStylePending && std::chrono::steady_clock::now() < deadline) {
            controller.UpdateUiCanvasResources();
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        controller.UpdateUiCanvasResources();
        source = controller.ViewModel().uiCanvasDocuments.front();
        REQUIRE(source.inspectorStyles.IsValid());
        return source;
    }

    /** @brief Construct the same owned publication request emitted by the visible inspector adapter. */
    UiCanvasWorkspaceAction PresentationRequest(const UiCanvasWorkspaceDocument &source, const UiElementPresentation &value) {
        return {.kind = UiCanvasActionKind::ApplyPresentation,
                .document = source.identity.instance,
                .state = source.state,
                .element = source.selection,
                .presentation = UiCanvasSetPresentation{source.selection, value},
                .selectionRevision = source.selectionRevision,
                .documentRevision = source.documentRevision,
                .assets = source.inspectorAssets,
                .styles = source.inspectorStyles,
                .resourcePublication = source.inspectorResourcePublication};
    }
}  // namespace

TEST_CASE("Real project style preparation reaches workspace controller and visible inspector command projection",
          "[editor][ui][inspector][pipeline]") {
    UiRenderHarness gui;
    Horo::UiStyleTest::Project project;
    static_cast<void>(project.WriteCanvas());
    Horo::Runtime::RuntimeSceneService runtime;
    Horo::CancellationSource cancellation;
    REQUIRE(runtime.Startup(cancellation.Token()).HasValue());
    EditorWorkspaceController controller{project.root,
                                         runtime,
                                         project.assets.Snapshot(),
                                         {.assets = {.mutableAssetRegistry = &project.assets},
                                          .world = {.documentSessionOwner = project.workspace},
                                          .uiInspectorResources = project.resources.get(),
                                          .mutations = &project.mutations,
                                          .durableFiles = &project.files,
                                          .jobs = &project.jobs}};
    const Horo::Runtime::FrameContext frame{1, {}, 0.0, 0, {}, false, cancellation.Token()};
    REQUIRE(runtime.OnPhase(Horo::Runtime::RuntimePhase::CommitDeferredLifecycleChanges, frame).HasValue());
    controller.SynchronizeRuntimeScenePreview();
    EditorWorkspaceViewCommandData open;
    open.command = EditorWorkspaceViewCommand::OpenSourceFile;
    open.sourceOpenRequest = SourceOpenRequest{.path = "Hud.uicanvas"};
    controller.ProcessCommand(open);
    controller.UpdateUiCanvasResources();
    REQUIRE(controller.ViewModel().uiCanvasDocuments.size() == 1);
    auto source = PrepareControllerTheme(controller);
    const UiCanvasWorkspaceAction select{.kind = UiCanvasActionKind::Select,
                                         .document = source.identity.instance,
                                         .state = source.state,
                                         .element = source.root};
    controller.ProcessCommand({.command = EditorWorkspaceViewCommand::UiCanvas}, &select);
    source = controller.ViewModel().uiCanvasDocuments.front();
    REQUIRE(source.selectedElement);
    UiCanvasInspectorPanel panel;
    DrawSource(panel, source, gui);
    auto value = *source.selectedElement->presentation;
    value.inlineStyle = {
        {CoreUiStylePropertyId(UiCoreStyleProperty::Fill), UiStyleValueSource::Literal(UiStyleColor{0.8F, 0.2F, 0.1F, 1}), false}};
    const auto edit = PresentationRequest(source, value);
    controller.ProcessCommand({.command = EditorWorkspaceViewCommand::UiCanvas}, &edit);
    source = controller.ViewModel().uiCanvasDocuments.front();
    REQUIRE(source.selectedElement);
    CHECK(source.selectedElement->presentation == value);
    CHECK(source.dirty);
    CHECK(source.canUndo);
    DrawSource(panel, source, gui);
}
