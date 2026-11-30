#include "Horo/Foundation/OperationStore.h"
#include "editor/screens/workspace/panels/global_dock/panes/operations/GlobalDockOperationsPane.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <vector>

namespace {
    TEST_CASE("Operation projections use typed status and case-insensitive text", "[unit][editor][gui]") {
        using namespace Horo;
        using Horo::Editor::GlobalDockOperationsPane;

        const std::array operations{
            OperationRecord{.id = 1, .kind = OperationKind::Import, .state = OperationState::Running, .title = "Import assets"},
            OperationRecord{.id = 2,
                            .kind = OperationKind::Validation,
                            .state = OperationState::Failed,
                            .title = "Validate project",
                            .message = "Missing source"},
        };
        REQUIRE((GlobalDockOperationsPane::ProjectRecords(operations, "FAILED") == std::vector<std::size_t>{1}));
        REQUIRE((GlobalDockOperationsPane::ProjectRecords(operations, "import") == std::vector<std::size_t>{0}));
    }
}  // namespace
