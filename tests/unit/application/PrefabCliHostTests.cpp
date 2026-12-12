#include "../../support/OwnedTestDirectory.h"
#include "Horo/Cli/CliErrors.h"
#include "Horo/Editor/ProjectMigrationTransaction.h"
#include "PrefabCliHost.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <utility>

namespace Horo::Application::Internal {
    /** @brief Exercise a real prefab adapter through the command registry and dispatcher. */
    static Cli::CliTerminalResult DispatchPrefab(Cli::CliCommandAdapterRegistration registration, Cli::CliCommandRequest request) {
        using namespace Cli;
        const auto descriptor = registration.adapter->GetDescriptor();
        request.command = descriptor.path;
        const auto &grants = descriptor.requiredCapabilities;
        auto registry = CliCommandRegistry::Create(std::array{descriptor}, {.activeHost = CliHostKind::HoroEngine,
                                                                            .supportedContractVersion = {1, 0, 0},
                                                                            .grantedCapabilities = grants});
        REQUIRE(registry.HasValue());
        std::vector<CliCommandAdapterRegistration> registrations;
        registrations.push_back(std::move(registration));
        auto admitted = CliDispatcher::Create(std::move(registry).Value(), std::move(registrations),
                                              {.activeHost = CliHostKind::HoroEngine,
                                               .maximumSideEffects = CliSideEffectPolicy::WritesFiles,
                                               .grantedCapabilities = grants});
        REQUIRE(admitted.HasValue());
        ConfigurationSchema schema;
        REQUIRE(schema.Seal().HasValue());
        const auto configuration = ConfigurationResolver::Resolve(schema, {}, 1);
        REQUIRE(configuration.HasValue());
        auto dispatcher = std::move(admitted).Value();
        return dispatcher.Dispatch(request, {.invocation = {1}, .configuration = &configuration.Value()});
    }

    TEST_CASE("Prefab cook cannot acquire write authority from a configured project root", "[prefab-cli][authorization]") {
        using namespace Cli;
        const auto suffix = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto path =
            (std::filesystem::temp_directory_path() / ("horo-unadmitted-prefab-" + std::to_string(suffix))).generic_u8string();
        const CliCommandRequest request{.options = {{.name = "project",
                                                     .values = {{.value = CliPathValue{std::string{path.begin(), path.end()}},
                                                                 .source = CliValueSource::Configuration}}},
                                                    {.name = "target",
                                                     .values = {
                                                         {.value = std::string{"headless-null"}, .source = CliValueSource::Invocation}}}}};
        const auto outcome = DispatchPrefab(MakePrefabCookCommandAdapter(), request);
        REQUIRE(outcome.Outcome().HasError());
        CHECK(outcome.Outcome().ErrorValue().code.Value() == CliErrors::ParseFailed.code.Value());
        CHECK_FALSE(outcome.Correlation().operation.has_value());
    }

    TEST_CASE("Prefab migration planning distinguishes pending recovery from missing adoption", "[prefab-cli][migration]") {
        using namespace Cli;
        Tests::OwnedTestDirectory project{"prefab recovery ü"};
        const auto root = std::filesystem::canonical(project.Path());
        const std::string operation(32, 'b');
        const auto path = root / ".horo/local/migration" / operation / "journal.json";
        REQUIRE(std::filesystem::create_directories(path.parent_path()));
        const auto contract = Editor::FormatMigrationRecoveryContractId(Editor::CurrentMigrationRecoveryContractId());
        const std::string journal = R"({"writerHoroVersion":"0.0.0","recoveryContract":")" + contract + R"(","operationId":")" + operation +
                                    R"(","state":"Preparing","sourceVersion":"0.0.0","targetVersion":"0.0.1",)"
                                    R"("projectId":"private-project","engineBuildIdentity":"private-build","records":[]})";
        REQUIRE((std::ofstream{path, std::ios::binary} << journal));
        const auto utf8 = root.generic_u8string();
        CliCommandRequest request{.options = {{.name = "project",
                                               .values = {{.value = CliPathValue{std::string{utf8.begin(), utf8.end()}},
                                                           .source = CliValueSource::Invocation}}}}};
        if (GENERATE(false, true))
            request.options.push_back({.name = "verify", .values = {{.value = true, .source = CliValueSource::Invocation}}});
        const auto outcome = DispatchPrefab(MakePrefabMigrationPlanCommandAdapter(), std::move(request));
        REQUIRE(outcome.Outcome().HasError());
        const auto &error = outcome.Outcome().ErrorValue();
        CHECK(error.code.Value() == "project.migration.recovery_failed");
        CHECK(error.message == "Project migration failed.");
        std::ifstream retained(path, std::ios::binary);
        REQUIRE(retained.is_open());
        CHECK(std::string{std::istreambuf_iterator<char>{retained}, std::istreambuf_iterator<char>{}} == journal);
        CHECK_FALSE(std::filesystem::exists(root / ".horo/migration_history.json"));
    }
}  // namespace Horo::Application::Internal
