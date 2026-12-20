#include "Horo/Application/VfxGraphSource.h"

#include "Horo/Assets/AssetSourcePublication.h"

#include <algorithm>
#include <format>
#include <limits>
#include <map>
#include <new>
#include <optional>
#include <set>
#include <tuple>

namespace Horo::Application {
    namespace {
        using Order = Result<std::vector<std::uint32_t>>;
        const ErrorCodeDescriptor InvalidGraph{ErrorDomainId{"horo.application.asset_import"}, ErrorCode{"asset.import.effect.graph"},
                                               ErrorSeverity::Error, "Invalid effect graph.",
                                               "Check the selected node schemas, typed ports and synchronous connections."};

        /** @brief Keeps a stable node address and authored line even after the host reorders its catalog. */
        Error GraphError(std::string message, const std::uint32_t node = 0, const std::uint32_t line = 0) {
            auto error = MakeError(InvalidGraph, message);
            const auto validLine = line <= std::numeric_limits<int>::max() ? line : 0U;
            error.diagnostics.push_back({.code = DiagnosticCode{InvalidGraph.code.Value()},
                                         .message = std::move(message),
                                         .location = {.line = validLine},
                                         .path = node ? std::format("/nodes/{}", node) : "/"});
            return error;
        }

        /** @brief V1 port IDs are unique per direction and required inputs have exactly one writer. */
        bool ValidPorts(std::span<const EffectPortSchema> ports, const bool inputs) {
            std::set<std::uint32_t> ids;
            for (const auto &port : ports)
                if (!port.id || port.type > EffectPortType::Color || (!inputs && port.required) || !ids.insert(port.id).second)
                    return false;
            return true;
        }

        struct Node final {
            const EffectGraphNode &source;
            const EffectNodeSchema &schema;
            std::map<std::uint32_t, std::uint32_t> writers;
            std::vector<std::uint32_t> readers;
            std::size_t pending{};
        };

        using Nodes = std::map<std::uint32_t, Node>;

        /** @brief Walks unresolved predecessors until a node on the actual cycle repeats. */
        Order RejectCycle(const Nodes &nodes) {
            auto id = std::ranges::find_if(nodes, [](const auto &item) {
                return item.second.pending != 0;
            })->first;
            std::set<std::uint32_t> seen;
            while (seen.insert(id).second) {
                const auto &writers = nodes.at(id).writers;
                id = std::ranges::find_if(writers, [&](const auto &input) {
                    return nodes.at(input.second).pending != 0;
                })->second;
            }
            return Order::Failure(GraphError(std::format("Break the synchronous cycle at node {}.", id), id, nodes.at(id).source.line));
        }

        /** @brief Chooses the lowest missing required port ID independently of registration order. */
        std::optional<std::uint32_t> MissingRequiredInput(const Node &node) {
            std::optional<std::uint32_t> missing;
            for (const auto &port : node.schema.inputs)
                if (port.required && !node.writers.contains(port.id) && (!missing || port.id < *missing))
                    missing = port.id;
            return missing;
        }

        /** @brief Ensures every chain terminates at an output and emits a stable order without recursion. */
        Order Schedule(Nodes &nodes, const CancellationToken &stop) {
            std::set<std::pair<EffectGraphContext, std::uint32_t>> ready;
            for (const auto &[id, node] : nodes) {
                if (const auto missing = MissingRequiredInput(node))
                    return Order::Failure(
                        GraphError(std::format("Connect required input {} on node {}.", *missing, id), id, node.source.line));
                if (node.source.context != EffectGraphContext::Output && node.readers.empty())
                    return Order::Failure(GraphError(std::format("Connect node {} to an output.", id), id, node.source.line));
                if (!node.pending)
                    ready.emplace(node.source.context, id);
            }
            std::vector<std::uint32_t> order;
            order.reserve(nodes.size());
            while (!ready.empty()) {
                if (stop.IsCancellationRequested())
                    return Order::Failure(MakeError(Assets::AssetSourceErrors::Cancelled));
                const auto id = ready.begin()->second;
                ready.erase(ready.begin());
                order.push_back(id);
                for (const auto target : nodes.at(id).readers) {
                    auto &consumer = nodes.at(target);
                    if (--consumer.pending == 0)
                        ready.emplace(consumer.source.context, target);
                }
            }
            if (order.size() != nodes.size())
                return RejectCycle(nodes);
            return Order::Success(std::move(order));
        }

        /** @brief Points to the surviving endpoint or the graph root when neither node exists. */
        Error MissingEndpoint(const EffectGraphConnection &edge, bool hasSource, bool hasTarget) {
            const char *missing = "source and target nodes";
            std::uint32_t location{};
            if (hasSource) {
                missing = "target node";
                location = edge.sourceNode;
            } else if (hasTarget) {
                missing = "source node";
                location = edge.targetNode;
            }
            return GraphError(std::format("Restore the missing {} for the connection from {}:{} to {}:{}.", missing, edge.sourceNode,
                                          edge.sourcePort, edge.targetNode, edge.targetPort),
                              location, edge.line);
        }

        /** @brief Validates and stages one connection without consulting mutable provider state. */
        std::optional<Error> Connect(Nodes &nodes, const EffectGraphConnection &edge) {
            const auto from = nodes.find(edge.sourceNode);
            const auto to = nodes.find(edge.targetNode);
            if (from == nodes.end() || to == nodes.end())
                return MissingEndpoint(edge, from != nodes.end(), to != nodes.end());
            if (!edge.line || edge.line > std::numeric_limits<int>::max())
                return GraphError("Supply a valid connection source line.", edge.targetNode, edge.line);
            auto &source = from->second;
            auto &target = to->second;
            const auto &outputs = source.schema.outputs;
            const auto &inputs = target.schema.inputs;
            const auto output = std::ranges::find(outputs, edge.sourcePort, &EffectPortSchema::id);
            const auto input = std::ranges::find(inputs, edge.targetPort, &EffectPortSchema::id);
            if (output == outputs.end() || input == inputs.end() || output->type != input->type ||
                source.source.context > target.source.context)
                return GraphError(std::format("Check port types and context order from {}:{} to {}:{}.", edge.sourceNode, edge.sourcePort,
                                              edge.targetNode, edge.targetPort),
                                  edge.targetNode, edge.line);
            if (!target.writers.emplace(edge.targetPort, edge.sourceNode).second)
                return GraphError(std::format("Remove the extra writer for input {}.", edge.targetPort), edge.targetNode, edge.line);
            source.readers.push_back(edge.targetNode);
            ++target.pending;
            return std::nullopt;
        }
    }  // namespace

    /** @copydoc PlanEffectGraph */
    Result<std::vector<std::uint32_t>> PlanEffectGraph(const EffectGraphSource &graph, std::span<const EffectNodeSchema> catalog,
                                                       const CancellationToken &cancellation) try {
        if (cancellation.IsCancellationRequested())
            return Order::Failure(MakeError(Assets::AssetSourceErrors::Cancelled));
        if (graph.version != EffectGraphSource::Version || graph.nodes.empty())
            return Order::Failure(GraphError("Supply a nonempty V1 effect graph."));
        if (graph.nodes.size() > EffectGraphSource::MaximumNodes || catalog.size() > EffectGraphSource::MaximumNodes ||
            graph.connections.size() > EffectGraphSource::MaximumConnections)
            return Order::Failure(MakeError(Assets::AssetSourceErrors::Limit));
        std::map<std::uint32_t, const EffectNodeSchema *> schemas;
        for (const auto &schema : catalog) {
            if (cancellation.IsCancellationRequested())
                return Order::Failure(MakeError(Assets::AssetSourceErrors::Cancelled));
            if (schema.inputs.size() > EffectGraphSource::MaximumPortsPerDirection ||
                schema.outputs.size() > EffectGraphSource::MaximumPortsPerDirection)
                return Order::Failure(MakeError(Assets::AssetSourceErrors::Limit));
            if (!schema.type || !schema.version || schema.context > EffectGraphContext::Output ||
                (schema.context == EffectGraphContext::Output && !schema.outputs.empty()) || !ValidPorts(schema.inputs, true) ||
                !ValidPorts(schema.outputs, false) || !schemas.emplace(schema.type, &schema).second)
                return Order::Failure(GraphError(std::format("Invalid or ambiguous effect schema {}.", schema.type)));
        }
        Nodes nodes;
        for (const auto &node : graph.nodes) {
            if (cancellation.IsCancellationRequested())
                return Order::Failure(MakeError(Assets::AssetSourceErrors::Cancelled));
            const auto schema = schemas.find(node.type);
            if (!node.id || !node.line || node.line > std::numeric_limits<int>::max() || schema == schemas.end() ||
                node.version != schema->second->version || node.context != schema->second->context ||
                !nodes.try_emplace(node.id, Node{node, *schema->second, {}, {}}).second)
                return Order::Failure(GraphError(std::format("Check node {} and its type {} version {}.", node.id, node.type, node.version),
                                                 node.id, node.line));
        }
        auto connections = graph.connections;
        std::ranges::sort(connections, {}, [](const EffectGraphConnection &edge) {
            return std::tuple{edge.targetNode, edge.targetPort, edge.sourceNode, edge.sourcePort, edge.line};
        });
        for (const auto &edge : connections) {
            if (cancellation.IsCancellationRequested())
                return Order::Failure(MakeError(Assets::AssetSourceErrors::Cancelled));
            if (auto failure = Connect(nodes, edge))
                return Order::Failure(std::move(*failure));
        }
        return Schedule(nodes, cancellation);
    } catch (const std::bad_alloc &) {  // Report sort storage exhaustion as a source limit.

        return Order::Failure(MakeError(Assets::AssetSourceErrors::Limit));
    }
}  // namespace Horo::Application
