#pragma once

/** @file WorkspaceLiveClientProtocol.h @brief Serialized request and reply values for the live Workspace terminal. */

#include <optional>
#include <string>
#include <string_view>

namespace Horo::Application::Internal {
    /** @brief Encodes an invocation's optional argument text. @return A packet only for bounded object arguments. */
    [[nodiscard]] std::optional<std::string> EncodeWorkspaceLiveRequest(bool propose, std::optional<std::string_view> arguments);

    /** @brief Reads the operation's structured result. @return Serialized JSON for a successful reply. */
    [[nodiscard]] std::optional<std::string> DecodeWorkspaceLiveReply(std::string_view packet);
}  // namespace Horo::Application::Internal
