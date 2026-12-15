#include "AllocationProbe.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/commands/WorkspaceAiAuthoringRequests.h"

#include <catch2/catch_test_macros.hpp>
#include <utility>

namespace Horo::Editor {
    TEST_CASE("An empty workspace AI authoring command needs no allocation", "[unit][editor][ai][workspace]") {
        Tests::AllocationProbe::Measurement allocations;
        bool empty = false;
        {
            Tests::AllocationProbe::ScopedMeasurement measurement;
            WorkspaceAiAuthoringCommand command;
            WorkspaceAiAuthoringCommand copy{command};
            WorkspaceAiAuthoringCommand move{std::move(copy)};
            copy = command;
            move = std::move(copy);
            empty = !command.Values() && !move.Values();
            allocations = measurement.Snapshot();
        }
        REQUIRE(empty);
        REQUIRE(allocations.requests == 0);
    }

    TEST_CASE("Workspace AI authoring commands own independent request values", "[unit][editor][ai][workspace]") {
        EditorWorkspaceViewCommandData original{.command = EditorWorkspaceViewCommand::CreateStateMachine,
                                                .ai = WorkspaceAiAuthoringRequests{.newStateMachine =
                                                                                       StateMachineCreationRequest{.name = "Original"}}};
        auto copy = original;
        REQUIRE(copy.ai.Values()->newStateMachine.has_value());
        copy.ai.Values()->newStateMachine->name = "Copy";
        copy.ai.Edit().blackboard = BlackboardWorkspaceRequest{.operation = BlackboardDocumentOperation::Undo};

        REQUIRE(original.ai.Values()->newStateMachine->name == "Original");
        REQUIRE_FALSE(original.ai.Values()->blackboard.has_value());

        original.ai = copy.ai;
        auto moved = std::move(copy);
        REQUIRE_FALSE(copy.ai.Values());
        REQUIRE(moved.ai.Values()->newStateMachine->name == "Copy");
        REQUIRE(moved.ai.Values()->blackboard->operation == BlackboardDocumentOperation::Undo);

        moved.ai = WorkspaceAiAuthoringCommand{};
        REQUIRE_FALSE(moved.ai.Values());
        REQUIRE(original.ai.Values()->newStateMachine->name == "Copy");
        REQUIRE(original.ai.Values()->blackboard->operation == BlackboardDocumentOperation::Undo);
    }
}  // namespace Horo::Editor
