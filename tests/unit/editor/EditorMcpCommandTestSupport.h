#pragma once

#include "EditorCommandMcpSession.h"
#include "Horo/Mcp/McpInProcessAdapter.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>

namespace Horo::Editor::McpCommandTests {
    using Mcp::McpRequest;
    using Json = nlohmann::json;

    inline void Approve(EditorCommandMcpSession &session, const McpRequest &request) {
        const auto challenge = session.RequestApproval(request);
        REQUIRE(challenge.HasValue());
        REQUIRE(session.Decide(challenge.Value(), true).HasValue());
    }

    inline Json QueueAndPump(const EditorCommandMcpSession &session, const McpRequest &request) {
        const auto client = session.Client();
        const auto accepted = client->Call(request);
        REQUIRE(accepted.HasValue());
        REQUIRE(session.Pump().HasValue());
        return {{"operationId", accepted.Value().at("operationId")}};
    }

    inline Json Execute(const EditorCommandMcpSession &session, const McpRequest &request) {
        const auto operation = QueueAndPump(session, request);
        const auto status = session.Client()->Call({.id = "read-result", .method = "operations/get", .params = operation});
        REQUIRE(status.HasValue());
        return status.Value();
    }

    inline McpRequest Command(std::string id, std::string tool, Json arguments = Json::object()) {
        return {.id = std::move(id), .method = "tools/call", .params = {{"name", std::move(tool)}, {"arguments", std::move(arguments)}}};
    }
}  // namespace Horo::Editor::McpCommandTests
