#include "DecisionGraphCanvasModel.h"

#include "Horo/AI/BlackboardUsageInspection.h"
#include "Horo/AI/DecisionGraphCompiler.h"

#include <algorithm>
#include <map>
#include <type_traits>

namespace Horo::Editor {
    namespace {
        /** @brief Converts an already validated tree identity into the shared authored node namespace. */
        AI::DecisionNodeId TreeNode(AI::BehaviorTreeNodeId id) {
            return AI::DecisionNodeId::Create(id.Value()).Value();
        }

        /** @brief Translates canonical tree node kinds into localized presentation roles. */
        GraphNodeRole TreeRole(const AI::BehaviorTreeNode &node) {
            using enum AI::BehaviorTreeNodeKind;
            switch (node.kind) {
                case Root:
                    return GraphNodeRole::Root;
                case Composite:
                    if (node.control.kind == AI::DecisionControlKind::Sequence)
                        return GraphNodeRole::Sequence;
                    if (node.control.kind == AI::DecisionControlKind::Selector)
                        return GraphNodeRole::Selector;
                    return GraphNodeRole::Composite;
                case Decorator:
                    return GraphNodeRole::Decorator;
                case Service:
                    return GraphNodeRole::Service;
                case Task:
                    return node.control.kind == AI::DecisionControlKind::Subplan ? GraphNodeRole::Subtree : GraphNodeRole::Task;
                default:
                    return GraphNodeRole::Unknown;
            }
        }

        /** @brief Preserves real tree connections, stable pin IDs, and child execution order. */
        void ProjectTree(const AI::BehaviorTreeAsset &tree, GraphViewSnapshot &out) {
            std::map<AI::BehaviorTreePinId, std::size_t> pins;
            std::map<AI::BehaviorTreeNodeId, std::size_t> nodes;
            out.nodes.reserve(tree.Nodes().size());
            for (const auto &node : tree.Nodes()) {
                const auto id = TreeNode(node.id);
                nodes.emplace(node.id, out.nodes.size());
                out.nodes.push_back({.id = id,
                                     .role = TreeRole(node),
                                     .label = node.displayName,
                                     .firstPin = out.pins.size(),
                                     .pinCount = node.pins.size(),
                                     .initial = node.id == tree.Root(),
                                     .missing = node.kind == AI::BehaviorTreeNodeKind::Unknown});
                for (const auto &pin : node.pins) {
                    pins.emplace(pin.id, out.pins.size());
                    out.pins.push_back({id, pin.id.Value(), pin.direction == AI::BehaviorTreePinDirection::Output});
                }
            }
            out.links.reserve(tree.Edges().size());
            AI::BehaviorTreeNodeId parent;
            std::size_t childRank{};
            for (const auto &edge : tree.Edges()) {
                const bool child = edge.kind == AI::BehaviorTreeEdgeKind::Child;
                out.links.push_back({child ? GraphLinkRole::Child : GraphLinkRole::Service, edge.id.Value(), pins.at(edge.sourcePin),
                                     pins.at(edge.targetPin)});
                if (!child)
                    continue;
                // Edges are canonical by source, kind and order. Authored order keys can have gaps after edits.
                if (parent != edge.sourceNode) {
                    parent = edge.sourceNode;
                    childRank = 0;
                }
                out.nodes[nodes.at(edge.targetNode)].incomingOrder = childRank++;
            }
        }

        /** @brief Assembles synthetic visual endpoints for a family with endpoint identities on the nodes. */
        std::size_t AppendEndpointNode(GraphViewSnapshot &out, AI::DecisionNodeId id, GraphNodeRole role, bool initial) {
            const auto start = out.pins.size();
            out.nodes.push_back({.id = id, .role = role, .firstPin = start, .pinCount = 2, .initial = initial});
            out.pins.push_back({id, 0, false});
            out.pins.push_back({id, 0, true});
            return start;
        }

        /** @brief Projects authored transition identities separately from structural parent relationships. */
        void ProjectStates(const AI::StateMachineAssetDescriptor &machine, GraphViewSnapshot &out) {
            std::map<AI::DecisionNodeId, std::size_t> pins;
            for (const auto &state : machine.states) {
                auto role = GraphNodeRole::RunningState;
                if (state.terminal == AI::DecisionStateTerminal::Succeeded)
                    role = GraphNodeRole::SucceededState;
                if (state.terminal == AI::DecisionStateTerminal::Failed)
                    role = GraphNodeRole::FailedState;
                pins.emplace(state.id, AppendEndpointNode(out, state.id, role, state.id == machine.initial));
            }
            const auto addLink = [&](GraphLinkRole role, std::uint64_t authored, AI::DecisionNodeId source, AI::DecisionNodeId target) {
                const auto from = pins.find(source);
                const auto to = pins.find(target);
                if (from != pins.end() && to != pins.end())
                    out.links.push_back({role, authored, from->second + 1, to->second});
            };
            for (const auto &state : machine.states)
                if (state.parent.IsValid())
                    addLink(GraphLinkRole::Hierarchy, state.id.Value(), state.parent, state.id);
            for (const auto &edge : machine.transitions)
                addLink(GraphLinkRole::Transition, edge.id.Value(), edge.source, edge.target);
        }

        /** @brief Shows options in the stable ID order used by UtilitySelector. */
        void ProjectUtility(const AI::UtilityDecisionSource &utility, GraphViewSnapshot &out) {
            std::vector<AI::DecisionNodeId> options;
            options.reserve(utility.options.size());
            for (const auto &option : utility.options)
                options.push_back(option.option.id);
            std::ranges::sort(options);

            const auto root = AppendEndpointNode(out, utility.root, GraphNodeRole::Root, true);
            for (std::size_t order = 0; order < options.size(); ++order) {
                const auto id = options[order];
                const auto target = AppendEndpointNode(out, id, GraphNodeRole::UtilityOption, false);
                out.nodes.back().incomingOrder = order;
                out.links.push_back({GraphLinkRole::UtilityOption, id.Value(), root + 1, target});
            }
        }
    }  // namespace

    /** @copydoc CanEditStateMachineTopology */
    bool CanEditStateMachineTopology(const AI::StateMachineAssetDescriptor &machine) {
        return std::ranges::none_of(machine.states, [](const auto &state) {
            return state.call || state.entry || state.update || state.exit || state.entryProvider || state.updateProvider ||
                   state.exitProvider;
        });
    }

    /** @copydoc ProjectDecisionCanvas */
    GraphViewSnapshot ProjectDecisionCanvas(const AI::DecisionGraphSource &graph, DecisionGraphDocumentFence fence, bool editable) {
        GraphViewSnapshot projection{.instance = fence.instance, .revision = fence.revision, .editable = editable};
        std::visit([&](const auto &source) {
            using Source = std::remove_cvref_t<decltype(source)>;
            if constexpr (std::is_same_v<Source, std::shared_ptr<const AI::BehaviorTreeAsset>>) {
                projection.family = AI::DecisionPlanKind::BehaviorTree;
                ProjectTree(*source, projection);
            } else if constexpr (std::is_same_v<Source, AI::StateMachineAssetDescriptor>) {
                projection.family = AI::DecisionPlanKind::StateMachine;
                ProjectStates(source, projection);
            } else {
                projection.family = AI::DecisionPlanKind::Utility;
                ProjectUtility(source, projection);
            }
        }, graph.body);
        return projection;
    }

    /** @copydoc ApplyDecisionCanvasProviderIssues */
    void ApplyDecisionCanvasProviderIssues(GraphViewSnapshot &view, const AI::DecisionGraphSource &source,
                                           const AI::DecisionBlackboardProviderMetadata *providers) {
        const auto issues = AI::InspectDecisionProviderBindings(source, providers);
        for (auto &node : view.nodes) {
            const auto issue = std::ranges::lower_bound(issues, node.id, {}, &AI::DecisionProviderBindingIssue::node);
            node.providerIssue = issue != issues.end() && issue->node == node.id ? std::optional{issue->kind} : std::nullopt;
        }
    }

    /** @copydoc ApplyDecisionCanvasValidation */
    void ApplyDecisionCanvasValidation(GraphViewSnapshot &view, AI::DecisionGraphAssetId asset,
                                       std::span<const AI::DecisionAssetValidationDiagnostic> findings) {
        std::map<AI::DecisionNodeId, DiagnosticSeverity> severities;
        for (const auto &finding : findings) {
            const auto &target = finding.target;
            if (target.asset != asset || !target.node.IsValid())
                continue;
            const auto [entry, inserted] = severities.try_emplace(target.node, finding.severity);
            if (!inserted)
                entry->second = std::max(entry->second, finding.severity);
        }
        for (auto &node : view.nodes) {
            const auto finding = severities.find(node.id);
            node.validationSeverity = finding == severities.end() ? std::nullopt : std::optional{finding->second};
        }
    }

    /** @copydoc CanRemoveMachineState */
    bool CanRemoveMachineState(const AI::StateMachineAssetDescriptor &machine, AI::DecisionNodeId id) {
        return id != machine.initial && std::ranges::none_of(machine.states, [id](const auto &state) {
            return state.parent == id || state.initialChild == id;
        });
    }

    /** @copydoc ProjectStateMachineTransitionOrder */
    StateMachineTransitionOrder ProjectStateMachineTransitionOrder(const AI::StateMachineAssetDescriptor &machine,
                                                                   const AI::StateMachineTransition &transition) {
        const auto predecessors = std::ranges::count_if(machine.transitions, [&](const AI::StateMachineTransition &candidate) {
            return candidate.source == transition.source && AI::StateMachineTransitionPrecedes(candidate, transition);
        });
        return {transition.priority, static_cast<std::size_t>(predecessors) + 1};
    }

    namespace {
        /** @brief Resolves a Tree connection as a move of the Child edge already bound to the input. */
        std::optional<DecisionCanvasEdit> ResolveTreeReparent(const GraphViewSnapshot &snapshot, const GraphPinView &output,
                                                              const GraphPinView &input) {
            const auto parent = std::ranges::find(snapshot.nodes, output.node, &GraphNodeView::id);
            if (output.node == input.node || parent == snapshot.nodes.end() ||
                (parent->role != GraphNodeRole::Sequence && parent->role != GraphNodeRole::Selector))
                return {};
            const auto link = std::ranges::find_if(snapshot.links, [&](const auto &edge) {
                return edge.role == GraphLinkRole::Child && edge.from < snapshot.pins.size() && edge.to < snapshot.pins.size() &&
                       snapshot.pins[edge.to] == input;
            });
            if (link == snapshot.links.end() || snapshot.pins[link->from].node == output.node)
                return {};
            const auto edge = AI::BehaviorTreeEdgeId::Create(link->authoredId);
            const auto inputPin = AI::BehaviorTreePinId::Create(input.authoredPin);
            const auto parentNode = AI::BehaviorTreeNodeId::Create(output.node.Value());
            const auto outputPin = AI::BehaviorTreePinId::Create(output.authoredPin);
            if (edge.HasError() || inputPin.HasError() || parentNode.HasError() || outputPin.HasError())
                return {};
            return BehaviorTreeEditRequest{.instance = snapshot.instance,
                                           .revision = snapshot.revision,
                                           .operation = BehaviorTreeEditOperation::ReparentBranch,
                                           .node = input.node,
                                           .reparent =
                                               BehaviorTreeReparent{edge.Value(), inputPin.Value(), parentNode.Value(), outputPin.Value()}};
        }
    }  // namespace

    /** @copydoc ResolveDecisionCanvasEdit */
    std::optional<DecisionCanvasEdit> ResolveDecisionCanvasEdit(const GraphViewSnapshot &snapshot, const GraphEditCommand &intent) {
        using enum AI::DecisionPlanKind;
        if (!snapshot.editable || (snapshot.family != StateMachine && snapshot.family != BehaviorTree) ||
            snapshot.instance != intent.fence.instance || snapshot.revision != intent.fence.revision)
            return {};
        StateMachineEditRequest request{.instance = snapshot.instance, .revision = snapshot.revision};
        if (const auto *link = std::get_if<GraphRemoveLinkIntent>(&intent.operation)) {
            if (snapshot.family != StateMachine || link->role != GraphLinkRole::Transition ||
                std::ranges::none_of(snapshot.links, [&](const auto &edge) {
                return edge.role == link->role && edge.authoredId == link->id;
            }))
                return {};
            const auto id = AI::DecisionNodeId::Create(link->id);
            if (id.HasError())
                return {};
            request.operation = StateMachineEditOperation::RemoveTransition;
            request.node = id.Value();
            return request;
        }
        const auto &[first, second] = std::get<GraphConnectIntent>(intent.operation);
        if (first.output == second.output || std::ranges::find(snapshot.pins, first) == snapshot.pins.end() ||
            std::ranges::find(snapshot.pins, second) == snapshot.pins.end())
            return {};
        const auto &output = first.output ? first : second;
        const auto &input = first.output ? second : first;
        if (snapshot.family == BehaviorTree)
            return ResolveTreeReparent(snapshot, output, input);
        request.operation = StateMachineEditOperation::Connect;
        request.node = output.node;
        request.target = input.node;
        const auto source = std::ranges::find(snapshot.nodes, request.node, &GraphNodeView::id);
        if (source == snapshot.nodes.end() || source->role != GraphNodeRole::RunningState)
            return {};
        return request;
    }
}  // namespace Horo::Editor
