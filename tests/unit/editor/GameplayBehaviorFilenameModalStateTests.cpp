#include "OwnedTestDirectory.h"
#include "editor/modals/gameplay_behavior/GameplayBehaviorFilenameModalState.h"
#include "editor/screens/workspace/gameplay/GameplayBehaviorDestination.h"

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>

namespace {
    using namespace Horo::Editor;

    TEST_CASE("Behavior destination defaults and browse choices respect project roots", "[unit][editor][behavior]") {
        namespace fs = std::filesystem;
        const Horo::Tests::OwnedTestDirectory owned{"behavior-destination"};
        const auto project = fs::canonical(owned.Path());
        const auto scripts = project / "assets" / "scripts";
        const auto selected = scripts / "Behaviors";
        const auto sibling = project / "assets" / "scripts-other";
        fs::create_directories(selected);
        fs::create_directories(sibling);

        CHECK(ResolveGameplayBehaviorDestination(project, GameplayBehaviorKind::Native, selected) == project / "source" / "gameplay");
        CHECK(ResolveGameplayBehaviorDestination(project, GameplayBehaviorKind::Lua, selected) == selected);
        CHECK(ResolveGameplayBehaviorDestination(project, GameplayBehaviorKind::Lua, sibling) == scripts);
        CHECK(ResolveBrowsedLuaBehaviorDestination(project, selected) == selected);
        CHECK_FALSE(ResolveBrowsedLuaBehaviorDestination(project, sibling));
        CHECK_FALSE(ResolveBrowsedLuaBehaviorDestination(project, scripts / "missing"));

        REQUIRE(std::ofstream{selected / "NewBehavior.horo_script"}.good());
        CHECK(SuggestGameplayBehaviorBaseName(selected, GameplayBehaviorKind::Lua) == "NewBehavior2");
        CHECK(SuggestGameplayBehaviorBaseName(selected, GameplayBehaviorKind::Native) == "NewBehavior");
    }

    TEST_CASE("Behavior filename modal preserves kind destination and editable base name", "[unit][editor][behavior]") {
        GameplayBehaviorFilenameModalState state(GameplayBehaviorKind::Native, "/project/assets/scripts", "PlayerBehavior");

        REQUIRE(state.Kind() == GameplayBehaviorKind::Native);
        REQUIRE(state.Destination() == "/project/assets/scripts");
        REQUIRE(state.BaseName() == "PlayerBehavior");
        REQUIRE(state.Validation().HasValue());
    }

    TEST_CASE("Behavior filename modal validates edits without mutating external state", "[unit][editor][behavior]") {
        GameplayBehaviorFilenameModalState state(GameplayBehaviorKind::Lua, "/project/assets/scripts", "PlayerBehavior");

        state.SetBaseName("bad/name");
        REQUIRE(state.Validation().HasError());
        REQUIRE(!state.Confirm().has_value());

        state.SetBaseName("PlayerBehavior");
        const auto request = state.Confirm();
        REQUIRE(request.has_value());
        REQUIRE(request->kind == GameplayBehaviorKind::Lua);
        REQUIRE(request->destination == "/project/assets/scripts");
        REQUIRE(request->baseName == "PlayerBehavior");
    }

    TEST_CASE("Behavior filename modal cancel never returns a creation request", "[unit][editor][behavior]") {
        GameplayBehaviorFilenameModalState state(GameplayBehaviorKind::Lua, "/project/assets/scripts", "PlayerBehavior");

        REQUIRE(!state.Dispatch(GameplayBehaviorFilenameModalAction::Cancel).has_value());
    }

    TEST_CASE("Behavior filename modal revalidates language and destination changes", "[unit][editor][behavior]") {
        GameplayBehaviorFilenameModalState state(GameplayBehaviorKind::Lua, "/project/Assets/Scripts", "Player Movement");
        REQUIRE(state.Validation().HasValue());

        state.SetKind(GameplayBehaviorKind::Native, "/project/source/gameplay");
        REQUIRE(state.Validation().HasError());
        state.SetBaseName("PlayerMovement");
        REQUIRE(state.Validation().HasValue());
        REQUIRE(state.Confirm()->kind == GameplayBehaviorKind::Native);

        state.SetKind(GameplayBehaviorKind::Lua, "/project/Assets/Scripts");
        state.SetDestination("/project/Assets/Scripts/Actors");
        REQUIRE(state.Confirm()->destination == "/project/Assets/Scripts/Actors");
    }

    TEST_CASE("Behavior filename modal confirm returns no request while invalid", "[unit][editor][behavior]") {
        GameplayBehaviorFilenameModalState state(GameplayBehaviorKind::Lua, "relative/scripts", "PlayerBehavior");

        REQUIRE(state.Validation().HasError());
        REQUIRE(!state.Dispatch(GameplayBehaviorFilenameModalAction::Confirm).has_value());
    }
}  // namespace
