#include "WorkspaceLiveClientProtocol.h"
#include "WorkspaceLiveProtocol.h"

#include <catch2/catch_test_macros.hpp>

namespace Horo::Application::Internal {
    TEST_CASE("Live workspace requests round trip with the same Scene tools and object arguments", "[workspace][protocol]") {
        const auto read = EncodeWorkspaceLiveRequest(false, std::nullopt);
        REQUIRE(read);
        const auto query = DecodeWorkspaceLiveRequest(*read);
        REQUIRE(query);
        CHECK(query->tool == "scene.snapshot");
        CHECK(query->arguments == nlohmann::json::object());

        const auto propose = EncodeWorkspaceLiveRequest(true, R"({"revision":7})");
        REQUIRE(propose);
        const auto mutation = DecodeWorkspaceLiveRequest(*propose);
        REQUIRE(mutation);
        CHECK(mutation->tool == "scene.propose_edits");
        CHECK(mutation->arguments.at("revision") == 7);
    }

    TEST_CASE("Live workspace rejects inadmissible arguments and request envelopes", "[workspace][protocol]") {
        CHECK_FALSE(EncodeWorkspaceLiveRequest(true, std::nullopt));
        CHECK_FALSE(EncodeWorkspaceLiveRequest(false, "[]"));
        const std::string oversized(8193, ' ');
        CHECK_FALSE(EncodeWorkspaceLiveRequest(false, oversized));
        CHECK_FALSE(EncodeWorkspaceLiveRequest(false, R"({"a":[[[[[[[[[0]]]]]]]]]})"));
        CHECK_FALSE(DecodeWorkspaceLiveRequest(R"({"tool":"other","arguments":{}})"));
        CHECK_FALSE(DecodeWorkspaceLiveRequest(R"({"tool":"scene.snapshot","arguments":[]})"));
        CHECK_FALSE(DecodeWorkspaceLiveRequest(R"({"tool":"scene.snapshot","arguments":{},"extra":true})"));
    }

    TEST_CASE("Live workspace replies preserve the structured result and rejection envelope", "[workspace][protocol]") {
        const auto result = nlohmann::json{{"dirty", true}, {"revision", 7}};
        const auto decoded = DecodeWorkspaceLiveReply(EncodeWorkspaceLiveReply(true, result));
        REQUIRE(decoded);
        CHECK(*decoded == result.dump());

        const auto rejected = EncodeWorkspaceLiveReply(false, {});
        CHECK(rejected == R"({"error":"request_rejected"})");
        CHECK_FALSE(DecodeWorkspaceLiveReply(rejected));
        CHECK_FALSE(DecodeWorkspaceLiveReply("invalid"));
    }
}  // namespace Horo::Application::Internal
