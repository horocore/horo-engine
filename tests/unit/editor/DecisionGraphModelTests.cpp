#include "../../support/DecisionGraphCompilerTestSupport.h"
#include "Horo/AI/DecisionGraphCompiler.h"
#include "editor/screens/workspace/ai/decisions/graph/DecisionGraphCanvasModel.h"
#include "editor/screens/workspace/ai/decisions/graph/DecisionGraphLayout.h"

#include <array>
#include <catch2/catch_test_macros.hpp>

namespace Horo::Editor {
    TEST_CASE("Decision canvas validation resolves only exact visible nodes and clears replaced findings",
              "[unit][editor][decision][canvas]") {
        const auto graph = AI::DecisionGraphAssetId::Create(10).Value();
        const auto other = AI::DecisionGraphAssetId::Create(11).Value();
        const auto node = AI::DecisionNodeId::Create(1).Value();
        const auto sibling = AI::DecisionNodeId::Create(2).Value();
        GraphViewSnapshot view{.nodes = {{.id = node}, {.id = sibling}}};
        const std::array findings{
            AI::DecisionAssetValidationDiagnostic{.severity = DiagnosticSeverity::Warning, .target = {graph, node}},
            AI::DecisionAssetValidationDiagnostic{.severity = DiagnosticSeverity::Error, .target = {graph, node}},
            AI::DecisionAssetValidationDiagnostic{.severity = DiagnosticSeverity::Fatal, .target = {other, node}},
            AI::DecisionAssetValidationDiagnostic{.severity = DiagnosticSeverity::Fatal, .target = {other, sibling}},
        };
        ApplyDecisionCanvasValidation(view, graph, findings);
        CHECK(view.nodes[0].validationSeverity == DiagnosticSeverity::Error);
        CHECK_FALSE(view.nodes[1].validationSeverity);
        ApplyDecisionCanvasValidation(view, graph, {});
        CHECK_FALSE(view.nodes[0].validationSeverity);
    }

    TEST_CASE("Decision projection ranks sparse tree child orders within each parent", "[unit][editor][decision][canvas]") {
        using namespace AI::DecisionGraphTestSupport;
        using enum AI::DecisionControlKind;
        auto sequence = TreeNode(2, Sequence);
        sequence.kind = AI::BehaviorTreeNodeKind::Composite;
        sequence.minimumChildren = 1;
        sequence.maximumChildren = 2;
        sequence.pins.back().cardinality = AI::BehaviorTreePinCardinality::Multiple;
        const auto graph = Tree(11, {TreeNode(1, Root), sequence, TreeNode(3, Task), TreeNode(4, Task)},
                                {Edge(1, 1, 2), Edge(2, 2, 3, 9), Edge(3, 2, 4, 4)});
        const DecisionGraphDocumentFence fence{DocumentInstanceId::Create(7).Value(), 1};
        const auto view = ProjectDecisionCanvas(graph, fence, true);
        REQUIRE(view.nodes.size() == 4);
        CHECK_FALSE(view.nodes[0].incomingOrder);
        CHECK(view.nodes[1].incomingOrder == 0);
        CHECK(view.nodes[2].incomingOrder == 1);
        CHECK(view.nodes[3].incomingOrder == 0);
    }

    TEST_CASE("Decision projection retains maximum machine transitions and utility option links", "[unit][editor][decision][canvas]") {
        const auto node = [](std::size_t id) {
            return AI::DecisionNodeId::Create(id).Value();
        };
        const DecisionGraphDocumentFence fence{DocumentInstanceId::Create(7).Value(), 1};
        AI::StateMachineAssetDescriptor machine{.initial = node(1)};
        for (std::size_t index = 0; index < AI::StateMachineLimits::States; ++index) {
            const auto origin = node(index + 1);
            machine.states.push_back({.id = origin});
            machine.transitions.push_back({.id = node(AI::StateMachineLimits::States + index * 2 + 1),
                                           .source = origin,
                                           .target = node((index + 1) % AI::StateMachineLimits::States + 1)});
            machine.transitions.push_back({.id = node(AI::StateMachineLimits::States + index * 2 + 2), .source = origin, .target = origin});
        }
        const auto states = ProjectDecisionCanvas(AI::DecisionGraphSource{.body = machine}, fence, true);
        REQUIRE(states.nodes.size() == AI::StateMachineLimits::States);
        REQUIRE(states.links.size() == AI::StateMachineLimits::Transitions);
        REQUIRE(states.pins.size() == AI::StateMachineLimits::States * 2);
        for (std::size_t index = 0; index < machine.transitions.size(); ++index) {
            const auto &link = states.links[index];
            const auto &transition = machine.transitions[index];
            CHECK(link.authoredId == transition.id.Value());
            CHECK(states.pins[link.from].node == transition.source);
            CHECK(states.pins[link.to].node == transition.target);
        }
        CHECK(AutomaticDecisionLayout(states).size() == AI::StateMachineLimits::States);

        AI::UtilityDecisionSource utility{.root = node(1)};
        for (std::size_t index = 0; index < AI::UtilitySelector::MaximumOptions; ++index)
            utility.options.push_back({.option = {.id = node(index + 2)}});
        const auto options = ProjectDecisionCanvas(AI::DecisionGraphSource{.body = utility}, fence, true);
        REQUIRE(options.nodes.size() == AI::UtilitySelector::MaximumOptions + 1);
        REQUIRE(options.links.size() == AI::UtilitySelector::MaximumOptions);
        for (std::size_t index = 0; index < utility.options.size(); ++index) {
            const auto &link = options.links[index];
            CHECK(link.role == GraphLinkRole::UtilityOption);
            CHECK(options.pins[link.from].node == utility.root);
            CHECK(options.pins[link.to].node == utility.options[index].option.id);
        }
        CHECK(AutomaticDecisionLayout(options).size() == AI::UtilitySelector::MaximumOptions + 1);
    }
}  // namespace Horo::Editor
