#include "editor/input/EditorInputActions.h"
#include "editor/input/WorkspaceInputShortcut.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

namespace Horo::Editor {
    TEST_CASE("Workspace Save takes priority and remains available during text capture", "[unit][editor][input][headless]") {
        using namespace Input;
        InputRouter router;
        REQUIRE(router.SetActionMap(BuildEditorInputActions()).HasValue());
        auto context = router.PushContext(InputContextId{kEditorWorkspaceInputContext}, InputContextKind::EditorWorkspace);

        RawInputCollector input;
        input.BeginFrame(1);
        input.SetModifiers({.control = true});
        input.SetKey(Key::S, true);
        input.SetKey(Key::Z, true);
        router.BeginFrame(input.Commit());

        const bool textInputOwned = GENERATE(false, true);
        const bool popupOpen = GENERATE(false, true);
        CHECK(ReadWorkspaceInputShortcut(router, context, {.textInputOwned = textInputOwned, .popupOpen = popupOpen}) ==
              WorkspaceInputShortcut{WorkspaceHistoryShortcut::Save});
        CHECK(router.ReadAction(context, ActionId{kActionUndo}).pressed);
    }

    TEST_CASE("Workspace history leaves captured edits unconsumed and distinguishes undo from redo", "[unit][editor][input][headless]") {
        using namespace Input;
        InputRouter router;
        REQUIRE(router.SetActionMap(BuildEditorInputActions()).HasValue());
        auto context = router.PushContext(InputContextId{kEditorWorkspaceInputContext}, InputContextKind::EditorWorkspace);

        const bool redo = GENERATE(false, true);
        RawInputCollector input;
        input.BeginFrame(1);
        input.SetModifiers({.control = true, .shift = redo});
        input.SetKey(Key::Z, true);
        router.BeginFrame(input.Commit());

        const bool textInputOwned = GENERATE(false, true);
        CHECK(ReadWorkspaceInputShortcut(router, context, {.textInputOwned = textInputOwned, .popupOpen = !textInputOwned}) ==
              WorkspaceInputShortcut{});
        const auto expected = redo ? WorkspaceHistoryShortcut::Redo : WorkspaceHistoryShortcut::Undo;
        CHECK(ReadWorkspaceInputShortcut(router, context, {}) == WorkspaceInputShortcut{expected});
        CHECK(ReadWorkspaceInputShortcut(router, context, {}) == WorkspaceInputShortcut{});
    }

    TEST_CASE("Workspace viewport preserves transform tool priority", "[unit][editor][input][headless]") {
        using namespace Input;
        InputRouter router;
        REQUIRE(router.SetActionMap(BuildEditorInputActions()).HasValue());
        auto context = router.PushContext(InputContextId{kEditorWorkspaceInputContext}, InputContextKind::EditorWorkspace);

        RawInputCollector input;
        input.BeginFrame(1);
        input.SetKey(Key::Q, true);
        input.SetKey(Key::W, true);
        router.BeginFrame(input.Commit());

        const auto shortcut = ReadWorkspaceInputShortcut(router, context, {.sceneTarget = WorkspaceSceneShortcutTarget::Viewport});
        CHECK(shortcut == WorkspaceInputShortcut{EditorTransformTool::Select});
        CHECK(router.ReadAction(context, ActionId{kActionToolMove}).pressed);
    }

    TEST_CASE("Document and captured workspace shortcuts leave scene keys available", "[unit][editor][input][headless]") {
        using namespace Input;
        InputRouter router;
        REQUIRE(router.SetActionMap(BuildEditorInputActions()).HasValue());
        auto context = router.PushContext(InputContextId{kEditorWorkspaceInputContext}, InputContextKind::EditorWorkspace);

        RawInputCollector input;
        input.BeginFrame(1);
        input.SetKey(Key::Delete, true);
        router.BeginFrame(input.Commit());

        const auto scene = WorkspaceSceneShortcutTarget::ObjectSelection;
        CHECK(ReadWorkspaceInputShortcut(router, context, {}) == WorkspaceInputShortcut{});
        CHECK(ReadWorkspaceInputShortcut(router, context, {.sceneTarget = scene, .textInputOwned = true}) == WorkspaceInputShortcut{});
        CHECK(ReadWorkspaceInputShortcut(router, context, {.sceneTarget = scene, .popupOpen = true}) == WorkspaceInputShortcut{});
        CHECK(ReadWorkspaceInputShortcut(router, context, {.sceneTarget = scene}) ==
              WorkspaceInputShortcut{WorkspaceSelectionShortcut::DeleteObject});
    }

    TEST_CASE("Workspace scene shortcuts respect object and graph selection", "[unit][editor][input][headless]") {
        using namespace Input;
        using enum WorkspaceSceneShortcutTarget;
        InputRouter router;
        REQUIRE(router.SetActionMap(BuildEditorInputActions()).HasValue());
        auto context = router.PushContext(InputContextId{kEditorWorkspaceInputContext}, InputContextKind::EditorWorkspace);

        RawInputCollector input;
        input.BeginFrame(1);
        input.SetModifiers({.control = true});
        input.SetKey(Key::D, true);
        router.BeginFrame(input.Commit());

        CHECK(ReadWorkspaceSceneShortcut(router, context, Viewport) == WorkspaceSceneShortcut{});
        CHECK(ReadWorkspaceSceneShortcut(router, context, PCGGraph) == WorkspaceSceneShortcut{});
        CHECK(ReadWorkspaceSceneShortcut(router, context, ObjectSelection) ==
              WorkspaceSceneShortcut{WorkspaceSelectionShortcut::DuplicateObject});

        input.BeginFrame(2);
        input.SetModifiers({});
        input.SetKey(Key::D, false);
        input.SetKey(Key::Delete, true);
        router.BeginFrame(input.Commit());
        CHECK(ReadWorkspaceSceneShortcut(router, context, PCGGraph) ==
              WorkspaceSceneShortcut{WorkspaceSelectionShortcut::DeleteGraphSelection});
    }
}  // namespace Horo::Editor
