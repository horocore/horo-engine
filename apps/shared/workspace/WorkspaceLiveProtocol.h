#pragma once

/** @file WorkspaceLiveProtocol.h @brief Shared names and bounds for the private local Scene exchange. */

#include <nlohmann/json.hpp>
#include <string_view>
#include <utility>

namespace Horo::Application::Internal {
    inline constexpr std::string_view WorkspaceReadTool{"scene.snapshot"};
    inline constexpr std::string_view WorkspaceProposeTool{"scene.propose_edits"};

    /** @brief Decodes one size-bounded message, rejecting the entire packet on excessive nesting. */
    inline nlohmann::json ParseWorkspaceLivePacket(const std::string_view packet) {
        constexpr int MaximumDepth = 8;
        bool bounded = true;
        auto parsed = nlohmann::json::parse(packet, [&bounded](const int depth, nlohmann::json::parse_event_t, nlohmann::json &) {
            bounded &= depth <= MaximumDepth;
            return bounded;
        }, false);
        return bounded ? std::move(parsed) : nlohmann::json(nlohmann::json::value_t::discarded);
    }
}  // namespace Horo::Application::Internal
