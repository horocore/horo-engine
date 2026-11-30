#include "editor/screens/workspace/panels/viewport/gizmo/TransformGizmoController.h"
#include "editor/screens/workspace/panels/viewport/interaction/ViewportInteractionCapture.h"

#include <catch2/catch_test_macros.hpp>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;

    class TestViewportCaptureSink final : public IViewportCaptureCancellationSink {
    public:
        void OnViewportCaptureCancelled(const Input::CaptureCancellationReason) noexcept override {}
    };
}  // namespace

TEST_CASE("Transform gizmo controller resolves selected objects before filtering inactive tools", "[unit][editor][viewport][gizmo]") {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = {400.0F, 400.0F};
    io.DeltaTime = 1.0F / 60.0F;
    io.Fonts->AddFontDefault();
    static_cast<void>(io.Fonts->Build());
    ImGui::NewFrame();
    ImGui::Begin("TransformGizmoControllerTest");

    TestViewportCaptureSink sink;
    ViewportInteractionCapture capture(sink);
    TransformGizmoController controller;
    Input::RawInputSnapshot input;
    EditorWorkspaceViewModel viewModel;
    EditorWorkspaceViewCommandData command;
    viewModel.activeTransformTool = EditorTransformTool::Move;
    TransformGizmoDrawContext context{.origin = {},
                                      .width = 400.0F,
                                      .height = 400.0F,
                                      .hovered = false,
                                      .input = input,
                                      .viewModel = viewModel,
                                      .command = command};

    CHECK_FALSE(controller.Draw(*ImGui::GetWindowDrawList(), context, capture));

    viewModel.objects.push_back(SceneObject{.id = SceneObjectId{1}, .name = "Selected"});
    viewModel.primarySelection = SceneObjectId{1};
    viewModel.activeTransformTool = EditorTransformTool::Select;
    CHECK_FALSE(controller.Draw(*ImGui::GetWindowDrawList(), context, capture));
    CHECK_FALSE(controller.IsActive());

    ImGui::End();
    ImGui::Render();
    ImGui::DestroyContext();
}
