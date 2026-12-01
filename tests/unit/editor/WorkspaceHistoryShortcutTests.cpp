#include "editor/input/WorkspaceHistoryShortcut.h"
#include "editor/input/WorkspaceSceneShortcut.h"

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

        const bool allowHistory = GENERATE(false, true);
        CHECK(ReadWorkspaceHistoryShortcut(router, context, allowHistory) == WorkspaceHistoryShortcut::Save);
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

        CHECK_FALSE(ReadWorkspaceHistoryShortcut(router, context, false).has_value());
        const auto expected = redo ? WorkspaceHistoryShortcut::Redo : WorkspaceHistoryShortcut::Undo;
        CHECK(ReadWorkspaceHistoryShortcut(router, context, true) == expected);
        CHECK_FALSE(ReadWorkspaceHistoryShortcut(router, context, true).has_value());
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

        const auto shortcut = ReadWorkspaceSceneShortcut(router, context, WorkspaceSceneShortcutTarget::Viewport);
        CHECK(shortcut == WorkspaceSceneShortcut{EditorTransformTool::Select});
        CHECK(router.ReadAction(context, ActionId{kActionToolMove}).pressed);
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
