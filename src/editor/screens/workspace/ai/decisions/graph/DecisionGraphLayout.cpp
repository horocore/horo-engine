#include "DecisionGraphLayout.h"

#include "DecisionGraphCanvasModel.h"
#include "DecisionGraphLayoutValidation.h"
#include "Horo/Application/DecisionCookErrors.h"

#include <algorithm>
#include <map>
#include <set>
#include <utility>

namespace Horo::Editor {
    using DecisionLayoutDetail::ValidPlacements;

    /** @copydoc AutomaticDecisionLayout */
    DecisionGraphLayout AutomaticDecisionLayout(const GraphViewSnapshot &graph) {
        constexpr std::size_t PinsPerRow = 9;
        const auto missing = graph.nodes.size();
        std::map<AI::DecisionNodeId, std::size_t> indices;
        std::vector<std::vector<std::size_t>> connections(graph.nodes.size());
        std::vector<std::size_t> depth(graph.nodes.size(), missing);
        std::vector<std::size_t> pending;
        pending.reserve(graph.nodes.size());
        for (std::size_t index = 0; index < graph.nodes.size(); ++index) {
            const auto &node = graph.nodes[index];
            indices.emplace(node.id, index);
            if (node.initial) {
                depth[index] = 0;
                pending.push_back(index);
            }
        }
        for (const auto &link : graph.links)
            connections[indices.at(graph.pins[link.from].node)].push_back(indices.at(graph.pins[link.to].node));
        for (std::size_t cursor = 0; cursor < pending.size(); ++cursor) {
            const auto origin = pending[cursor];
            for (const auto target : connections[origin]) {
                if (depth[target] == missing) {
                    depth[target] = depth[origin] + 1;
                    pending.push_back(target);
                }
            }
        }

        const auto lastReachable = pending.empty() ? 0 : depth[pending.back()];
        std::vector<float> rows(lastReachable + 2, 32.0F);
        DecisionGraphLayout result;
        result.reserve(graph.nodes.size());
        for (std::size_t index = 0; index < graph.nodes.size(); ++index) {
            const auto &node = graph.nodes[index];
            const auto column = depth[index] == missing ? lastReachable + 1 : depth[index];
            const auto pinRows = (node.pinCount + PinsPerRow - 1) / PinsPerRow;
            result.push_back({node.id, 32.0F + static_cast<float>(column) * 236.0F, rows[column]});
            rows[column] += 116.0F + 24.0F * static_cast<float>(pinRows);
        }
        std::ranges::sort(result, {}, &DecisionNodePlacement::node);
        return result;
    }

    /** @copydoc ApplyDecisionLayout */
    Result<DecisionGraphLayout> ApplyDecisionLayout(const GraphViewSnapshot &graph, const DecisionGraphLayout &current,
                                                    const DecisionGraphLayoutRequest &request) {
        using Layout = Result<DecisionGraphLayout>;
        const auto fail = [] {
            return Layout::Failure(MakeError(Application::DecisionCookErrors::Invalid));
        };
        if (graph.instance != request.fence.instance || graph.revision != request.fence.revision)
            return Layout::Failure(MakeError(Application::DecisionCookErrors::Stale));
        if (graph.nodes.size() > MaximumDecisionLayoutNodes)
            return fail();
        if (request.operation == DecisionLayoutOperation::AutoLayout) {
            if (!request.placements.empty())
                return fail();
            auto automatic = AutomaticDecisionLayout(graph);
            return ValidPlacements(automatic) ? Layout::Success(std::move(automatic)) : fail();
        }
        if (request.operation != DecisionLayoutOperation::Move || !ValidPlacements(request.placements))
            return fail();
        auto candidate = PruneDecisionLayout(current, graph);
        const auto nodes = [&] {
            std::set<AI::DecisionNodeId> result;
            for (const auto &node : graph.nodes)
                result.insert(node.id);
            return result;
        }();
        for (const auto &position : request.placements) {
            if (!nodes.contains(position.node))
                return fail();
            const auto found = std::ranges::lower_bound(candidate, position.node, {}, &DecisionNodePlacement::node);
            if (found == candidate.end() || found->node != position.node)
                candidate.insert(found, position);
            else
                *found = position;
        }
        return ValidPlacements(candidate) ? Layout::Success(std::move(candidate)) : fail();
    }

    /** @copydoc PruneDecisionLayout */
    DecisionGraphLayout PruneDecisionLayout(const DecisionGraphLayout &layout, const GraphViewSnapshot &graph) {
        std::set<AI::DecisionNodeId> nodes;
        for (const auto &node : graph.nodes)
            nodes.insert(node.id);
        auto retained = layout;
        std::erase_if(retained, [&](const auto &position) {
            return !nodes.contains(position.node);
        });
        return retained;
    }
}  // namespace Horo::Editor
