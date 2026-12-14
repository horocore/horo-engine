#include "Horo/Cli/CliErrors.h"
#include "WorkspaceLiveCli.h"
#include "WorkspaceLivePipe.h"
#include "WorkspaceLiveProtocol.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <functional>
#include <future>
#include <random>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace Horo::Application::Internal {
    namespace {
        /** @brief Uses the native fixture's own local session address. */
        std::string TestSessionToken() {
            std::random_device random;
            constexpr std::string_view hex = "0123456789abcdef";
            std::string token(WorkspaceLivePipe::TokenLength, '0');
            for (char &digit : token)
                digit = hex[random() & 0xFU];
            return token;
        }

        /** @brief Captures one real pipe request and supplies the fixture's reply before the test deadline. */
        std::optional<WorkspaceLiveRequest> ReplyToWorkspace(WorkspaceLivePipe &pipe, const nlohmann::json &reply) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
            while (std::chrono::steady_clock::now() < deadline) {
                const auto message = pipe.Receive();
                if (message.HasError())
                    return {};
                if (message.Value()) {
                    const auto request = DecodeWorkspaceLiveRequest(*message.Value());
                    if (request && pipe.Send(EncodeWorkspaceLiveReply(true, reply)).HasValue())
                        return request;
                    return {};
                }
                std::this_thread::sleep_for(std::chrono::milliseconds{5});
            }
            return {};
        }

    }  // namespace

    TEST_CASE("Live workspace routes preserve the terminal's query and proposal contracts", "[workspace][cli]") {
        const auto commands = DescribeWorkspaceLiveCommands();
        using namespace Cli;
        const auto registry =
            CliCommandRegistry::Create(commands, {.activeHost = CliHostKind::HoroEngine, .supportedContractVersion = {1, 0, 0}});
        REQUIRE(registry.HasValue());
        const auto *query = registry.Value().Find({{"workspace", "scene"}});
        const auto *proposal = registry.Value().Find({{"workspace", "propose"}});
        REQUIRE(query);
        REQUIRE(proposal);
        CHECK(query->output.id == "horo.cli.workspace-scene");
        CHECK(proposal->output.id == "horo.cli.workspace-proposal");
        CHECK(query->sideEffects == CliSideEffectPolicy::ReadsState);
        CHECK(proposal->sideEffects == CliSideEffectPolicy::MutatesState);

        constexpr std::array<std::string_view, 4> read{"workspace", "scene", "--session", "local-session"};
        constexpr std::array<std::string_view, 4> missingProposal{"workspace", "propose", "--session", "local-session"};
        CHECK(CliOptionParser::Parse(read, registry.Value()).HasValue());
        CHECK(CliOptionParser::Parse(missingProposal, registry.Value()).HasError());
        CHECK(IsWorkspaceLiveInvocation(read));
        CHECK(IsWorkspaceLiveInvocation(std::array<std::string_view, 2>{"workspace", "unknown"}));
        CHECK_FALSE(IsWorkspaceLiveInvocation(std::array<std::string_view, 2>{"host", "inspect"}));
        CHECK_FALSE(IsWorkspaceLiveInvocation({}));
        CHECK_FALSE(BindWorkspaceLiveCommand({.path = {{"workspace", "save"}}}));
        CHECK_FALSE(BindWorkspaceLiveCommand({.path = {{"host", "inspect"}}}));
    }

    TEST_CASE("Live workspace dispatch rejects malformed proposal arguments before connecting", "[workspace][cli]") {
        constexpr std::array<std::string_view, 7> arguments{"workspace",   "propose", "--session",    "local-session",
                                                            "--arguments", "[]",      "--output=json"};
        std::ostringstream output;
        std::ostringstream diagnostics;
        REQUIRE(RunWorkspaceLiveCli(arguments, output, diagnostics, false) == 2);
        CHECK(diagnostics.str().empty());
        CHECK(nlohmann::json::parse(output.str()).at("error").at("code") == Cli::CliErrors::ParseFailed.code.Value());
    }

    TEST_CASE("Live workspace admission presents native syntax errors as JSONL", "[workspace][cli]") {
        const auto subcommand = GENERATE(std::string_view{"unknown"}, std::string_view{"scene"});
        const std::array arguments{std::string_view{"workspace"}, subcommand, std::string_view{"--output=jsonl"}};
        std::ostringstream output;
        std::ostringstream diagnostics;
        REQUIRE(RunWorkspaceLiveCli(arguments, output, diagnostics, false) == 2);
        CHECK(diagnostics.str().empty());
        const auto &expected = subcommand == "scene" ? Cli::CliErrors::ParseFailed : Cli::CliErrors::CommandUnknown;
        const auto envelope = nlohmann::json::parse(output.str());
        CHECK(envelope.at("error").at("code") == expected.code.Value());
    }

    TEST_CASE("Native workspace invocation sends and presents a reply without a product host", "[workspace][cli]") {
        if (!WorkspaceLivePipe::Supported())
            SKIP("The live Workspace native pipe is supported on Windows.");
        const bool propose = GENERATE(false, true);
        const auto token = TestSessionToken();
        const auto reply = nlohmann::json{{"sequence", 7}, {"dirty", true}};
        auto listener = WorkspaceLivePipe::Listen(token);
        REQUIRE(listener.HasValue());
        auto pipe = std::move(listener).Value();

        const std::array<std::string_view, 9> arguments{"workspace",    propose ? "propose" : "scene", "--session",    token,
                                                        "--arguments",  R"({"sequence":7})",           "--timeout-ms", "3000",
                                                        "--output=json"};
        std::ostringstream output;
        std::ostringstream diagnostics;
        auto server = std::async(std::launch::async, ReplyToWorkspace, std::ref(pipe), std::cref(reply));
        const int exitCode = RunWorkspaceLiveCli(arguments, output, diagnostics, false);
        const auto packet = server.get();
        INFO(output.str());
        REQUIRE(exitCode == 0);
        CHECK(diagnostics.str().empty());
        REQUIRE(packet);
        CHECK(packet->tool == (propose ? "scene.propose_edits" : "scene.snapshot"));
        CHECK(packet->arguments.at("sequence") == 7);
        CHECK(nlohmann::json::parse(output.str()).at("result").at("result") == reply.dump());
    }
}  // namespace Horo::Application::Internal
