#pragma once

/** @file WorkspaceLiveProtocol.h @brief Request and reply codec for the private local Scene exchange. */

#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>

namespace Horo::Application::Internal {
    /** @brief A local request admitted by the wire protocol. MCP still authorizes and dispatches it. */
    struct WorkspaceLiveRequest {
        std::string tool;
        nlohmann::json arguments;
    };

    /** @brief Encodes an invocation's optional argument text. @return A packet only for bounded object arguments. */
    [[nodiscard]] std::optional<std::string> EncodeWorkspaceLiveRequest(bool propose, std::optional<std::string_view> arguments);

    /** @brief Decodes one local request. @return An admitted Scene tool and its object arguments. */
    [[nodiscard]] std::optional<WorkspaceLiveRequest> DecodeWorkspaceLiveRequest(std::string_view packet);

    /** @brief Encodes a completed operation or rejection. @return The reply packet. */
    [[nodiscard]] std::string EncodeWorkspaceLiveReply(bool succeeded, const nlohmann::json &result);

    /** @brief Reads the operation's structured result. @return Serialized JSON for a successful reply. */
    [[nodiscard]] std::optional<std::string> DecodeWorkspaceLiveReply(std::string_view packet);
}  // namespace Horo::Application::Internal
