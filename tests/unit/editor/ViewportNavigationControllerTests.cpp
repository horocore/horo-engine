#include "editor/core/project_model/EditorViewportCamera.h"
#include "editor/screens/workspace/panels/viewport/interaction/ViewportInteractionCapture.h"
#include "editor/screens/workspace/panels/viewport/navigation/ViewportNavigationController.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

namespace Horo::Editor {
    namespace {
        /** @brief Keeps the routed capture and input frame used by the headless navigation adapter. */
        struct NavigationFixture final : IViewportCaptureCancellationSink {
            Input::InputContextId workspaceId{"workspace"};
            Input::InputRouter router;
            Input::InputContextToken workspace{router.PushContext(workspaceId, Input::InputContextKind::EditorWorkspace)};
            ViewportNavigationController navigation;
            ViewportInteractionCapture capture{*this};
            Input::RawInputCollector input;
            EditorViewportCamera camera;
            Input::FrameNumber frame{1};

            NavigationFixture() {
                capture.Attach(router, workspace);
            }

            void OnViewportCaptureCancelled(Input::CaptureCancellationReason) noexcept override {
                navigation.Reset();
            }

            /** @brief Begins collection for the next physical input frame. */
            void BeginFrame() {
                input.BeginFrame(frame++);
            }

            /** @brief Routes collected input into the same viewport rectangle for every test frame. */
            ViewportNavigationIntent Update() {
                router.BeginFrame(input.Commit());
                return navigation.Update({.origin = {20.0F, 30.0F},
                                          .width = 400.0F,
                                          .height = 200.0F,
                                          .hovered = true,
                                          .input = router.Snapshot(),
                                          .camera = camera,
                                          .preferences = {},
                                          .hasSelectionBounds = true,
                                          .depthRange = Math::ClipDepthRange::ZeroToOne},
                                         capture);
            }
        };
    }  // namespace

    TEST_CASE("Viewport navigation resolves focus on capture release before wheel motion", "[unit][editor][viewport][navigation]") {
        using namespace Input;
        NavigationFixture fixture;
        const ActionDescriptor focus{ActionId{"editor.viewport.focus_selected"},
                                     ActionValueType::Digital,
                                     fixture.workspaceId,
                                     true,
                                     {InputBinding{.kind = BindingControlKind::Key, .key = Key::F}}};
        REQUIRE(fixture.router.SetActionMap({focus}).HasValue());

        fixture.BeginFrame();
        fixture.input.SetPointerButton(PointerButton::Secondary, true);
        CHECK(std::holds_alternative<std::monostate>(fixture.Update()));
        REQUIRE(fixture.navigation.IsActive());

        fixture.BeginFrame();
        fixture.input.SetPointerButton(PointerButton::Secondary, false);
        fixture.input.SetKey(Key::F, true);
        fixture.input.AddPointerWheel(0.0F, -1.0F);
        const auto intent = fixture.Update();
        REQUIRE(std::holds_alternative<ViewportFocusSelection>(intent));
        CHECK(std::get<ViewportFocusSelection>(intent).aspect == 2.0F);
        CHECK_FALSE(fixture.navigation.IsActive());
        CHECK_FALSE(fixture.router.HasCapture());
    }

    TEST_CASE("Viewport navigation gives wheel motion priority over picking", "[unit][editor][viewport][navigation]") {
        using namespace Input;
        NavigationFixture fixture;
        fixture.BeginFrame();
        fixture.input.SetPointerPosition(120.0F, 180.0F);
        fixture.input.SetPointerButton(PointerButton::Primary, true);
        fixture.input.AddPointerWheel(0.0F, -1.0F);
        const auto motion = fixture.Update();
        REQUIRE(std::holds_alternative<EditorViewportNavigationDelta>(motion));
        CHECK(std::get<EditorViewportNavigationDelta>(motion).dollyScale > 1.0F);

        fixture.BeginFrame();
        fixture.input.SetPointerButton(PointerButton::Primary, false);
        CHECK(std::holds_alternative<std::monostate>(fixture.Update()));
        fixture.BeginFrame();
        fixture.input.SetModifiers({.control = true});
        fixture.input.SetPointerButton(PointerButton::Primary, true);
        const auto picked = fixture.Update();
        REQUIRE(std::holds_alternative<ViewportPickRequest>(picked));
        const auto &pick = std::get<ViewportPickRequest>(picked);
        CHECK(pick.normalizedX == Catch::Approx(0.25F));
        CHECK(pick.normalizedY == Catch::Approx(0.75F));
        CHECK(pick.depthRange == Math::ClipDepthRange::ZeroToOne);
        CHECK(pick.toggleSelection);
    }
}  // namespace Horo::Editor
