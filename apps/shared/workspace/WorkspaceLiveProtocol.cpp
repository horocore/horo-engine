#include "WorkspaceLiveProtocol.h"

#include "WorkspaceLiveClientProtocol.h"

#include <cstddef>
#include <utility>

namespace Horo::Application::Internal {
    namespace {
        using Json = nlohmann::json;
        constexpr std::string_view ReadTool{"scene.snapshot"};
        constexpr std::string_view ProposeTool{"scene.propose_edits"};
        constexpr std::size_t MaximumInvocationArgumentBytes = 8192;

        /** @brief Rejects an entire invalid or excessively nested JSON packet. */
        Json ParsePacket(const std::string_view packet) {
            constexpr int MaximumDepth = 8;
            bool bounded = true;
            auto parsed = Json::parse(
                packet,
                [&bounded](const int depth, Json::parse_event_t, Json &) {
                    bounded &= depth <= MaximumDepth;
                    return bounded;
                },
                false);
            return bounded ? std::move(parsed) : Json(Json::value_t::discarded);
        }
    }  // namespace

    /** @copydoc EncodeWorkspaceLiveRequest */
    std::optional<std::string> EncodeWorkspaceLiveRequest(const bool propose, const std::optional<std::string_view> arguments) {
        if ((!arguments && propose) || (arguments && arguments->size() > MaximumInvocationArgumentBytes))
            return std::nullopt;
        auto input = arguments ? ParsePacket(*arguments) : Json::object();
        if (!input.is_object())
            return std::nullopt;
        return Json{{"tool", propose ? ProposeTool : ReadTool}, {"arguments", std::move(input)}}.dump();
    }

    /** @copydoc DecodeWorkspaceLiveRequest */
    std::optional<WorkspaceLiveRequest> DecodeWorkspaceLiveRequest(const std::string_view packet) {
        auto message = ParsePacket(packet);
        if (!message.is_object() || message.size() != 2)
            return std::nullopt;
        const auto tool = message.find("tool");
        const auto arguments = message.find("arguments");
        if (tool == message.end() || arguments == message.end() || !tool->is_string() || !arguments->is_object())
            return std::nullopt;
        auto &name = tool->get_ref<std::string &>();
        if (name != ReadTool && name != ProposeTool)
            return std::nullopt;
        return WorkspaceLiveRequest{std::move(name), std::move(*arguments)};
    }

    /** @copydoc EncodeWorkspaceLiveReply */
    std::string EncodeWorkspaceLiveReply(const bool succeeded, const Json &result) {
        return (succeeded ? Json{{"result", result}} : Json{{"error", "request_rejected"}}).dump();
    }

    /** @copydoc DecodeWorkspaceLiveReply */
    std::optional<std::string> DecodeWorkspaceLiveReply(const std::string_view packet) {
        const auto message = ParsePacket(packet);
        if (!message.is_object())
            return std::nullopt;
        const auto result = message.find("result");
        if (result == message.end())
            return std::nullopt;
        return result->dump();
    }
}  // namespace Horo::Application::Internal
