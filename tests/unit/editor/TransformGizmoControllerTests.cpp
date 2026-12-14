#include "editor/core/project_model/EditorViewportCamera.h"
#include "editor/screens/workspace/panels/viewport/gizmo/TransformGizmoController.h"
#include "editor/screens/workspace/panels/viewport/interaction/ViewportInteractionCapture.h"
#include "helpers/editor_ui/ComponentImGuiFixture.h"

#include <catch2/catch_test_macros.hpp>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
    using Horo::Editor::Tests::ImGuiTestContext;
    using Horo::Editor::Tests::RenderImGuiFrame;

    class TestViewportCaptureSink final : public IViewportCaptureCancellationSink {
    public:
        explicit TestViewportCaptureSink(TransformGizmoController &controller) noexcept : controller_(controller) {}

        void OnViewportCaptureCancelled(const Input::CaptureCancellationReason) noexcept override {
            controller_.OnCaptureCancelled();
        }

    private:
        TransformGizmoController &controller_;
    };
}  // namespace

TEST_CASE("Transform gizmo ignores empty targets and inactive tools", "[unit][editor][viewport][gizmo]") {
    ImGuiTestContext imgui({400.0F, 400.0F});
    TransformGizmoController controller;
    TestViewportCaptureSink sink(controller);
    ViewportInteractionCapture capture(sink);
    Input::RawInputSnapshot input;
    const EditorViewportCamera camera;
    TransformGizmoView viewModel{.viewportCamera = camera, .activeTransformTool = EditorTransformTool::Move};
    TransformGizmoIntent intent;
    TransformGizmoDrawContext context{.origin = {},
                                      .width = 400.0F,
                                      .height = 400.0F,
                                      .hovered = false,
                                      .input = input,
                                      .viewModel = viewModel,
                                      .intent = intent};

    RenderImGuiFrame([&] {
        ImGui::Begin("TransformGizmoControllerTest");
        CHECK_FALSE(controller.Draw(*ImGui::GetWindowDrawList(), context, capture));
        viewModel.target = TransformGizmoTarget{.id = SceneSource::SceneObjectId{1}};
        viewModel.activeTransformTool = EditorTransformTool::Select;
        CHECK_FALSE(controller.Draw(*ImGui::GetWindowDrawList(), context, capture));
        CHECK_FALSE(controller.IsActive());
        CHECK(intent.action == TransformGizmoAction::None);
        ImGui::End();
    });
}

TEST_CASE("Transform gizmo emits preview and one terminal gesture", "[unit][editor][viewport][gizmo]") {
    ImGuiTestContext imgui({400.0F, 400.0F});
    Input::InputRouter router;
    auto workspace = router.PushContext(Input::InputContextId{"workspace"}, Input::InputContextKind::EditorWorkspace);
    TransformGizmoController controller;
    TestViewportCaptureSink sink(controller);
    ViewportInteractionCapture capture(sink);
    capture.Attach(router, workspace);
    Input::RawInputSnapshot input;
    auto &primary = input.pointer.buttons[static_cast<std::size_t>(Input::PointerButton::Primary)];
    const EditorViewportCamera camera;
    const SceneSource::SceneObjectId object{17};
    const TransformGizmoView view{.viewportCamera = camera,
                                  .activeTransformTool = EditorTransformTool::Move,
                                  .target = TransformGizmoTarget{.id = object},
                                  .primarySelectionWorldTransform = Math::Mat4::Identity(),
                                  .primarySelectionParentWorldTransform = Math::Mat4::Identity()};
    TransformGizmoIntent intent;
    const TransformGizmoDrawContext context{.width = 400.0F,
                                            .height = 400.0F,
                                            .hovered = true,
                                            .input = input,
                                            .viewModel = view,
                                            .intent = intent,
                                            .contributedAxis = 0};
    const auto draw = [&] {
        intent = {};
        RenderImGuiFrame([&] {
            ImGui::Begin("Transform gesture");
            static_cast<void>(controller.Draw(*ImGui::GetWindowDrawList(), context, capture));
            ImGui::End();
        });
    };

    input.pointer.x = 200.0F;
    input.pointer.y = 200.0F;
    primary = {.down = true, .pressed = true};
    draw();
    REQUIRE(controller.IsActive());
    CHECK(intent.action == TransformGizmoAction::None);

    primary.pressed = false;
    input.pointer.x += 32.0F;
    draw();
    REQUIRE(intent.action == TransformGizmoAction::Preview);
    CHECK(intent.object == object);
    const auto preview = intent.transform;

    SECTION("release commits the last preview once") {
        primary = {.released = true};
        draw();
        CHECK(intent.action == TransformGizmoAction::Commit);
        CHECK(intent.object == object);
        CHECK(intent.transform == preview);
    }
    SECTION("escape cancels the preview") {
        input.keyboard[static_cast<std::size_t>(Input::Key::Escape)].pressed = true;
        draw();
        CHECK(intent.action == TransformGizmoAction::Cancel);
        input.keyboard[static_cast<std::size_t>(Input::Key::Escape)].pressed = false;
    }
    CHECK_FALSE(controller.IsActive());
    CHECK_FALSE(router.HasCapture());
    primary = {};
    draw();
    CHECK(intent.action == TransformGizmoAction::None);
}
