#include "Horo/Editor/Localization/LocalizationService.h"
#include "editor/core/project_model/EditorViewportCamera.h"
#include "editor/screens/workspace/panels/viewport/interaction/ViewportInteractionController.h"
#include "helpers/editor_ui/ComponentImGuiFixture.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <variant>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
    using Horo::Editor::Tests::ImGuiTestContext;
    using Horo::Editor::Tests::RenderImGuiFrame;
}  // namespace

TEST_CASE("Viewport interaction routes a collider pick before a scene pick and retains the admitted fence", "[unit][editor][viewport]") {
    ImGuiTestContext imgui({400.0F, 400.0F});
    imgui.io->IniFilename = nullptr;
    const LocalizationService localization{LocaleTag{"en-US"}};
    const EditorViewportCamera camera;
    const ColliderEditTarget target{{1}, {2}};
    const std::array selection{target};
    const std::array colliders{ColliderPresentation{.target = target,
                                                    .generation = 1,
                                                    .shape = Runtime::PhysicsSphereCollider{},
                                                    .editable = true,
                                                    .visible = true}};
    constexpr auto depthRange = Math::ClipDepthRange::ZeroToOne;
    const bool canEdit = GENERATE(true, false);
    CAPTURE(canEdit);

    Input::RawInputCollector collector;
    collector.BeginFrame(1);
    collector.SetPointerPosition(200.0F, 200.0F);
    collector.SetPointerButton(Input::PointerButton::Primary, true);
    Input::InputRouter router;
    auto workspace = router.PushContext(Input::InputContextId{"workspace"}, Input::InputContextKind::EditorWorkspace);
    router.BeginFrame(collector.Commit());
    ViewportInteractionController interaction;
    interaction.Attach(router, workspace);
    const ViewportInteractionView view{.transform = {.viewportCamera = camera, .activeTransformTool = EditorTransformTool::Select},
                                       .viewportColliders = colliders,
                                       .selectedColliders = selection,
                                       .physicsContext = {.session = {.generation = 4}, .revision = 9, .state = 12, .canEdit = canEdit},
                                       .colliderSelectionRevision = 19,
                                       .sceneEditMode = true};
    ViewportInteractionIntent intent;
    RenderImGuiFrame([&] {
        ImGui::Begin("DetachedViewportInput");
        intent = interaction.Draw({.drawList = *ImGui::GetWindowDrawList(),
                                   .origin = {},
                                   .width = 400.0F,
                                   .height = 400.0F,
                                   .hovered = true,
                                   .view = view,
                                   .localization = localization,
                                   .depthRange = depthRange});
        ImGui::End();
    });
    interaction.Detach();
    router.EndFrame();

    if (canEdit) {
        const auto *selected = std::get_if<ColliderViewportIntent>(&intent);
        REQUIRE(selected);
        CHECK(selected->action == ColliderViewportAction::Select);
        CHECK(selected->request.context.session == view.physicsContext.session);
        CHECK(selected->request.context.revision == view.physicsContext.revision);
        CHECK(selected->request.context.state == view.physicsContext.state);
        CHECK(selected->request.selectionRevision == view.colliderSelectionRevision);
        REQUIRE(selected->request.selection.size() == 1);
        CHECK(selected->request.selection.front() == target);
        CHECK(selected->request.edits.empty());
    } else {
        const auto *navigation = std::get_if<ViewportNavigationIntent>(&intent);
        REQUIRE(navigation);
        const auto *pick = std::get_if<ViewportPickRequest>(navigation);
        REQUIRE(pick);
        CHECK(pick->normalizedX == 0.5F);
        CHECK(pick->normalizedY == 0.5F);
        CHECK(pick->depthRange == depthRange);
    }
}
