#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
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
        EditorWorkspaceViewCommandData selectTheme;
        selectTheme.command = EditorWorkspaceViewCommand::UiCanvasSelectTheme;
        selectTheme.documentInstance = source.identity.instance;
        selectTheme.uiCanvasState = source.state;
        selectTheme.uiCanvasInspectorAssets = source.inspectorAssets;
        selectTheme.uiCanvasInspectorResourcePublication = source.inspectorResourcePublication;
        selectTheme.uiCanvasTheme = source.inspectorThemes->front().id;
        controller.ProcessCommand(selectTheme);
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
    EditorWorkspaceViewCommandData PresentationRequest(const UiCanvasWorkspaceDocument &source, const UiElementPresentation &value) {
        EditorWorkspaceViewCommandData edit;
        edit.command = EditorWorkspaceViewCommand::UiCanvasApplyPresentation;
        edit.documentInstance = source.identity.instance;
        edit.uiCanvasState = source.state;
        edit.uiCanvasElement = source.selection;
        edit.uiCanvasDocumentRevision = source.documentRevision;
        edit.uiCanvasSelectionRevision = source.selectionRevision;
        edit.uiCanvasInspectorStyles = source.inspectorStyles;
        edit.uiCanvasInspectorAssets = source.inspectorAssets;
        edit.uiCanvasInspectorResourcePublication = source.inspectorResourcePublication;
        edit.uiCanvasPresentation = UiCanvasSetPresentation{source.selection, value};
        return edit;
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
    EditorWorkspaceViewCommandData select;
    select.command = EditorWorkspaceViewCommand::UiCanvasSelect;
    select.documentInstance = source.identity.instance;
    select.uiCanvasState = source.state;
    select.uiCanvasElement = source.root;
    controller.ProcessCommand(select);
    source = controller.ViewModel().uiCanvasDocuments.front();
    REQUIRE(source.selectedElement);
    UiCanvasInspectorPanel panel;
    DrawSource(panel, source, gui);
    auto value = *source.selectedElement->presentation;
    value.inlineStyle = {
        {CoreUiStylePropertyId(UiCoreStyleProperty::Fill), UiStyleValueSource::Literal(UiStyleColor{0.8F, 0.2F, 0.1F, 1}), false}};
    const auto edit = PresentationRequest(source, value);
    controller.ProcessCommand(edit);
    source = controller.ViewModel().uiCanvasDocuments.front();
    REQUIRE(source.selectedElement);
    CHECK(source.selectedElement->presentation == value);
    CHECK(source.dirty);
    CHECK(source.canUndo);
    DrawSource(panel, source, gui);
}
