#include "WorkspaceLiveCli.h"

#include "Horo/Cli/CliErrors.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <string_view>
#include <utility>
#include <vector>

namespace Horo::Application::Internal {
    TEST_CASE("Live workspace routes preserve the terminal's query and proposal contracts", "[workspace][cli]") {
        const auto commands = DescribeWorkspaceLiveCommands();
        using namespace Cli;
        const auto registry = CliCommandRegistry::Create(commands, {.activeHost = CliHostKind::HoroEngine,
                                                                    .supportedContractVersion = {1, 0, 0}});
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
        CHECK_FALSE(BindWorkspaceLiveCommand({.path = {{"workspace", "save"}}}));
        CHECK_FALSE(BindWorkspaceLiveCommand({.path = {{"host", "inspect"}}}));
    }

    TEST_CASE("Live workspace dispatch rejects malformed proposal arguments before connecting", "[workspace][cli]") {
        using namespace Cli;
        const auto commands = DescribeWorkspaceLiveCommands();
        auto registry = CliCommandRegistry::Create(commands, {.activeHost = CliHostKind::HoroEngine,
                                                              .supportedContractVersion = {1, 0, 0}});
        REQUIRE(registry.HasValue());
        constexpr std::array<std::string_view, 6> arguments{"workspace", "propose", "--session", "local-session", "--arguments", "[]"};
        const auto request = CliOptionParser::Parse(arguments, registry.Value());
        REQUIRE(request.HasValue());
        std::vector<CliCommandAdapterRegistration> adapters;
        for (const auto &command : registry.Value().Commands()) {
            auto adapter = BindWorkspaceLiveCommand(command);
            REQUIRE(adapter);
            adapters.push_back(std::move(*adapter));
        }
        auto dispatcher = CliDispatcher::Create(std::move(registry).Value(), std::move(adapters),
                                               {.activeHost = CliHostKind::HoroEngine,
                                                .maximumSideEffects = CliSideEffectPolicy::MutatesState});
        REQUIRE(dispatcher.HasValue());
        ConfigurationSchema schema;
        REQUIRE(schema.Seal().HasValue());
        const auto configuration = ConfigurationResolver::Resolve(schema, {}, 1);
        REQUIRE(configuration.HasValue());
        const CliInvocationContext invocation{.invocation = {1}, .configuration = &configuration.Value()};
        const auto terminal = std::move(dispatcher).Value().Dispatch(request.Value(), invocation);
        REQUIRE(terminal.Outcome().HasError());
        CHECK(terminal.Outcome().ErrorValue().code.Value() == CliErrors::ParseFailed.code.Value());
    }
}  // namespace Horo::Application::Internal
