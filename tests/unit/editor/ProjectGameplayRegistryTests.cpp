#include "GameplayModuleTestSupport.h"
#include "GameplayRetirementTestSupport.h"
#include "GameplayRuntimeTestSupport.h"
#include "Horo/AI/BlackboardUsageInspection.h"
#include "Horo/AI/DecisionGraphInstance.h"
#include "Horo/AI/DecisionNodeRegistration.h"
#include "Horo/AI/DecisionPlanCodec.h"
#include "Horo/Application/ProjectSourceDocument.h"
#include "Horo/Gameplay/BehaviorRuntime.h"
#include "Horo/Gameplay/GameModuleRetirement.h"
#include "Horo/Gameplay/GameplayErrors.h"
#include "ProjectReplicationTestSupport.h"
#include "editor/gameplay/ProjectGameplayRegistry.h"
#include "editor/gameplay/ReplicationInspectorProjection.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <memory>
#include <ranges>
#include <string_view>

namespace {
    using namespace Horo;

    struct TemporaryProject {
        std::filesystem::path root =
            std::filesystem::temp_directory_path() /
            ("horo-gameplay-registry-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

        TemporaryProject() {
            std::filesystem::create_directories(root / "assets" / "scripts");
            Tests::WriteReplicationProject(root);
        }

        ~TemporaryProject() {
            std::error_code error;
            std::filesystem::remove_all(root, error);
        }
    };

    void Write(const std::filesystem::path &path, const std::string &value) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream stream{path, std::ios::binary | std::ios::trunc};
        REQUIRE(stream.good());
        stream << value;
        stream.close();
        REQUIRE(stream.good());
    }

    std::string Source(const int amount) {
        return "return horo.behavior { type_id='game.tests.watched', display_name='Watched', "
               "on_fixed_update=function(ctx, dt) local x,y,z=ctx.transform.position(); "
               "ctx.transform.set_position(x+" +
               std::to_string(amount) + ",y,z) end }";
    }

    Runtime::RuntimeSceneDefinition Definition(const Runtime::SceneDefinitionId id, const std::string_view behaviorType) {
        return Tests::SingleBehaviorSceneDefinition(id, Runtime::SceneDefinitionRevision{1}, Runtime::SceneObjectId{1},
                                                    Gameplay::BehaviorInstanceId{1}, Gameplay::BehaviorTypeId::Parse(behaviorType).Value());
    }

    void WriteNativeManifest(const TemporaryProject &project) {
        Tests::WriteGameplayModuleManifest(project.root, HORO_TEST_GAME_MODULE_PATH, "game.tests",
                                           Gameplay::CurrentGameplayBuildFingerprint(),
                                           Tests::ReadDescriptorRevision(HORO_TEST_GAME_MODULE_REVISION_PATH));
    }

    std::filesystem::path PrepareNativeLuaProject(const TemporaryProject &project) {
        const std::filesystem::path source = project.root / "assets" / "scripts" / "Watched.horo_script";
        Write(source, Source(1));
        Write(source.string() + ".meta", R"({"schemaVersion":1,"runtime":"lua","behaviorTypeId":"game.tests.watched"})");
        WriteNativeManifest(project);
        return source;
    }

    void RequireValidRegistry(const Editor::ProjectGameplayRegistry &registry) {
        for (const auto &diagnostic : registry.Diagnostics()) {
            const auto source = diagnostic.source.u8string();
            UNSCOPED_INFO(std::string(source.begin(), source.end()) << ": " << diagnostic.error.domain.Value() << ":"
                                                                    << diagnostic.error.code.Value() << ": " << diagnostic.error.message);
        }
        REQUIRE_FALSE(registry.HasBlockingDiagnostics());
    }

    /** @brief Reads a checked-in guard example asset from the copied project. */
    std::vector<std::uint8_t> ReadGuardAsset(const std::filesystem::path &path) {
        std::ifstream stream{path, std::ios::binary};
        REQUIRE(stream.is_open());
        return {std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
    }

    /** @brief Installs the sample in a fresh project using its real source assets and sidecars. */
    std::filesystem::path CopyGuardRecovery(const TemporaryProject &project) {
        const auto sample = std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "examples/gameplay-ai/Assets";
        const auto assets = project.root / "assets";
        for (const auto *name : {"RecoverTarget.horo_script", "RecoverTarget.horo_script.meta"}) {
            REQUIRE(std::filesystem::copy_file(sample / "Scripts" / name, assets / "scripts" / name));
        }
        for (const auto *name : {"Guard.horo_bb", "Guard.horo_bb.horo", "RecoverTarget.horo_bt", "RecoverTarget.horo_bt.horo"}) {
            REQUIRE(std::filesystem::copy_file(sample / name, assets / name));
        }
        return assets;
    }

    /** @brief Admits the authored recovery graph against the discovered Project provider generation. */
    std::shared_ptr<const AI::CookedDecisionPlan> CompileGuardRecovery(const std::filesystem::path &asset,
                                                                       const AI::DecisionCompilationEnvironment &environment) {
        AI::DecisionGraphAssetId root;
        const auto source = AI::DecisionPlanCodec::DecodeSource(ReadGuardAsset(asset), root);
        REQUIRE(source.HasValue());
        const auto compiled = AI::DecisionGraphCompiler::Compile(root, source.Value(), environment);
        REQUIRE(compiled.HasValue());
        for (const auto &diagnostic : compiled.Value().validation.Diagnostics())
            UNSCOPED_INFO(diagnostic.message);
        REQUIRE(compiled.Value().plan);
        return compiled.Value().plan;
    }

    Network::ReplicationSchemaDescriptor ScriptSchema() {
        using namespace Network;
        return {.id = ReplicationSchemaId::Create(42).Value(),
                .version = {1, 0},
                .compatibility = {{1, 0}, {1, 0}},
                .owner = ModuleId{"game.script"},
                .fields = {{.id = FieldId::Create(7).Value(),
                            .valueType = ReplicationValueTypeId::Create(1).Value(),
                            .codec = ReplicationCodecId::Create(2).Value(),
                            .introducedVersion = {1, 0},
                            .limits = {8, 1}}}};
    }

    std::filesystem::path WriteReplicatedScript(const TemporaryProject &project) {
        const auto source = project.root / "assets/scripts/Replicated.horo_script";
        Write(source, R"(return horo.behavior { display_name="Replicated", replication={major=1, minor=0,
            minimum_minor=0, maximum_minor=0, capture_phase="gameplay", apply_phase="pre_physics",
            fields={{id=7, value_type=1, codec=2, kind="number", introduced_major=1, introduced_minor=0,
                     condition="always", requirement="required", maximum_bytes=8, maximum_elements=1}}, tombstones={}} })");
        Write(source.string() + ".meta", R"({"schemaVersion":1,"runtime":"lua","behaviorTypeId":"game.script.replicated",
            "replicationSchemaId":42,"replicationModuleId":"game.script"})");
        return source;
    }
}  // namespace

TEST_CASE("project gameplay discovers and executes the guard recovery example", "[editor][decision][lua][example]") {
    using namespace Horo::AI;
    TemporaryProject project;
    const auto assets = CopyGuardRecovery(project);

    const auto registry = Editor::ProjectGameplayRegistry::Discover(project.root);
    RequireValidRegistry(*registry);
    const auto providers = registry->AcquireDecisionAuthoringGeneration();
    REQUIRE(providers.HasValue());
    REQUIRE(providers.Value()->HasImplementation(DecisionNodeTypeId::Create(83013).Value()));
    auto decoded = BlackboardSchemaSourceCodec::Decode(ReadGuardAsset(assets / "Guard.horo_bb"));
    REQUIRE(decoded.HasValue());
    const auto schema = std::make_shared<const BlackboardSchema>(std::move(decoded).Value().schema);
    const auto plan = CompileGuardRecovery(assets / "RecoverTarget.horo_bt", {.nodes = providers.Value(), .schemas = {schema}});

    const AgentHandle agent{AiRuntimeIncarnation::Create(1).Value(), {0, 1}};
    const BlackboardInstanceBinding boardBinding{agent, schema->Identity(), schema->Version(), 1, 1};
    auto board = BlackboardInstance::Create(boardBinding, schema);
    REQUIRE(board.HasValue());
    CancellationSource cancellation;
    const AiTaskOperationContext operation{TaskId::Create(1).Value(), {agent.incarnation, {0, 1}}, agent, cancellation.Token()};
    auto graph = DecisionGraphInstance::Create(plan, providers.Value(), {boardBinding, operation, 1, plan->Storage().taskSlots});
    REQUIRE(graph.HasValue());
    const auto step = [&](const std::uint64_t tick) {
        const auto snapshot = board.Value()->Snapshot();
        REQUIRE(snapshot.HasValue());
        const auto evaluated = graph.Value()->Step({tick, boardBinding, snapshot.Value(), {}});
        REQUIRE(evaluated.HasValue());
        return evaluated.Value();
    };
    REQUIRE(step(1) == AiTaskState::Running);
    SECTION("the guard returns to its routine after three recovery ticks") {
        CHECK(step(2) == AiTaskState::Running);
        CHECK(step(3) == AiTaskState::Running);
        CHECK(step(4) == AiTaskState::Succeeded);
    }
    SECTION("a committed reacquisition releases recovery so chase can take priority") {
        auto write = board.Value()->BeginWriteBatch();
        REQUIRE(write.HasValue());
        auto batch = std::move(write).Value();
        REQUIRE(batch.Stage({BlackboardKeyId::Create(1).Value(), BlackboardValue{BlackboardScalarValue{true}}}).HasValue());
        REQUIRE(board.Value()->CommitAtBlackboardSync(std::move(batch)).HasValue());
        CHECK(step(2) == AiTaskState::Failed);
    }
}

TEST_CASE("project gameplay registry discovers and safely reloads compatible Lua source") {
    TemporaryProject project;
    const std::filesystem::path source = project.root / "assets" / "scripts" / "Watched.horo_script";
    Write(source, Source(1));
    Write(source.string() + ".meta", R"({"schemaVersion":1,"runtime":"lua","behaviorTypeId":"game.tests.watched"})");

    auto registry = Editor::ProjectGameplayRegistry::Discover(project.root);
    RequireValidRegistry(*registry);
    Tests::ActiveBehaviorRuntime active = Tests::ActivateBehaviorRuntime(Definition(Runtime::SceneDefinitionId{1}, "game.tests.watched"),
                                                                         Runtime::SceneRuntimeId{1}, registry->Registry());
    REQUIRE(Tests::FixedUpdateAndReadPosition(*active.scene, *active.runtime, Runtime::SceneObjectId{1}).x == 1.0F);

    Write(source, Source(3));
    std::error_code timeError;
    const auto newer = std::filesystem::last_write_time(source, timeError) + std::chrono::seconds(2);
    REQUIRE_FALSE(timeError);
    std::filesystem::last_write_time(source, newer, timeError);
    REQUIRE_FALSE(timeError);
    REQUIRE(registry->ReloadChangedLuaSources().empty());
    REQUIRE(Tests::FixedUpdateAndReadPosition(*active.scene, *active.runtime, Runtime::SceneObjectId{1}).x == 4.0F);
}

TEST_CASE("project gameplay registry contributes Lua Decision scripts and safely reloads the same identity", "[editor][decision][lua]") {
    TemporaryProject project;
    const auto source = project.root / "assets/scripts/Patrol.horo_script";
    const auto metadata = project.root / "assets/scripts/Patrol.horo_script.meta";
    const auto type = AI::DecisionNodeTypeId::Create(701).Value();
    constexpr auto task = R"(return {
        role = "task",
        start = function(self, context) return 2 end,
        resume = function(self, context) return 2 end,
        abort = function(self, context) end,
        cleanup = function(self, context) end
    })";
    constexpr auto firstSidecar =
        R"({"schemaVersion":1,"runtime":"lua","decisionNode":{"typeId":"701","providerId":"702","descriptorVersion":1}})";
    Write(source, task);
    Write(metadata, firstSidecar);
    PrepareNativeLuaProject(project);

    auto registry = Editor::ProjectGameplayRegistry::Discover(project.root);
    RequireValidRegistry(*registry);
    const auto original = registry->DecisionUsageMetadata();
    REQUIRE(original);
    const auto first = registry->AcquireDecisionAuthoringGeneration();
    REQUIRE(first.HasValue());
    const auto exact = std::ranges::find(original->Descriptors(), type, &AI::DecisionNodeDescriptor::type);
    REQUIRE(exact != original->Descriptors().end());
    CHECK(exact->origin.kind == AI::DecisionDescriptorSourceKind::Script);
    CHECK(exact->origin.version == 1);
    CHECK(exact->source.source == "assets/scripts/Patrol.horo_script");
    CHECK(first.Value()->HasImplementation(type));
    CHECK(registry->AcquireDecisionAuthoringGeneration().Value() == first.Value());

    SECTION("runtime behavior and Decision source discovery remain distinct") {
        CHECK(registry->Registry().Registrations().size() >= 2);
        const auto cloned = registry->CaptureLuaGeneration();
        REQUIRE(cloned.HasValue());
        REQUIRE(cloned.Value().decisions.size() == 1);
        REQUIRE(cloned.Value().programs.size() == 1);
    }
    SECTION("successful reload replaces the actual VM authority and refreshes the metadata") {
        Write(metadata, R"({"schemaVersion":1,"runtime":"lua","decisionNode":{"typeId":"701","providerId":"702","descriptorVersion":2}})");
        Tests::AdvanceLastWriteTime(metadata);
        CHECK(registry->ReloadChangedLuaSources().empty());
        REQUIRE(registry->DecisionUsageMetadata());
        CHECK(registry->DecisionUsageMetadata() != original);
        CHECK_FALSE(first.Value()->CanUse());
        const auto admitted = registry->AcquireDecisionAuthoringGeneration();
        REQUIRE(admitted.HasValue());
        const auto contracts = admitted.Value()->Contracts();
        const auto replacement = std::ranges::find_if(contracts, [type](const auto &contract) {
            return contract.descriptor.type == type;
        });
        REQUIRE(replacement != contracts.end());
        CHECK(replacement->descriptor.origin.version == 2);
    }
    SECTION("a malformed replacement preserves the last working provider generation") {
        Write(source, "return nil");
        Tests::AdvanceLastWriteTime(source);
        REQUIRE(registry->ReloadChangedLuaSources().size() == 1);
        CHECK(registry->DecisionUsageMetadata() == original);
        CHECK(first.Value()->CanUse());
        CHECK(registry->AcquireDecisionAuthoringGeneration().Value() == first.Value());
    }
    SECTION("changing persistent identity requires rediscovery through an explicit migration") {
        Write(metadata, R"({"schemaVersion":1,"runtime":"lua","decisionNode":{"typeId":"704","providerId":"702","descriptorVersion":1}})");
        Tests::AdvanceLastWriteTime(metadata);
        REQUIRE(registry->ReloadChangedLuaSources().size() == 1);
        CHECK(registry->DecisionUsageMetadata() == original);
        CHECK(first.Value()->CanUse());
    }
}

TEST_CASE("project Decision catalog admits and withdraws the exact package leaves at the owner boundary", "[editor][decision][packages]") {
    TemporaryProject project;
    PrepareNativeLuaProject(project);
    auto registry = Editor::ProjectGameplayRegistry::Discover(project.root);
    RequireValidRegistry(*registry);
    const auto original = registry->DecisionUsageMetadata();
    REQUIRE(original);

    const auto type = AI::DecisionNodeTypeId::Create(903).Value();
    AI::DecisionNodeContract contract;
    contract.role = AI::DecisionNodeRole::Task;
    contract.descriptor = {type,
                           {AI::DecisionDescriptorSourceKind::Package, AI::DecisionProviderId::Create(904).Value(), 1},
                           {},
                           {"extensions/native/fixture", 0, 0}};
    auto granted = std::make_shared<std::atomic_bool>(true);
    using Leaves = std::vector<std::shared_ptr<const AI::DecisionNodeGeneration>>;
    const auto source = [node = AI::DecisionNodeRegistration{std::move(contract), {}}, granted] {
        auto captured = AI::DecisionNodeGeneration::Capture(std::array{node}, granted);
        if (captured.HasError())
            return Result<Leaves>::Failure(captured.ErrorValue());
        return Result<Leaves>::Success({std::move(captured).Value()});
    };
    const auto boundSource = std::make_shared<const Editor::ProjectPackageDecisionNodeSource>(source);
    REQUIRE(registry->ReplacePackageDecisionNodeSource(boundSource).HasValue());
    const auto merged = registry->DecisionUsageMetadata();
    REQUIRE(merged);
    REQUIRE(registry->ReplacePackageDecisionNodeSource(boundSource).HasValue());
    CHECK(registry->DecisionUsageMetadata() == merged);
    CHECK(merged->Descriptors().size() == original->Descriptors().size() + 1);
    CHECK(std::ranges::find(merged->Descriptors(), type, &AI::DecisionNodeDescriptor::type) != merged->Descriptors().end());
    const auto generation = registry->AcquireDecisionAuthoringGeneration();
    REQUIRE(generation.HasValue());
    CHECK(generation.Value()->CanAdmit());

    const auto conflicting =
        registry->ReplacePackageDecisionNodeSource(std::make_shared<const Editor::ProjectPackageDecisionNodeSource>([&source] {
        auto acquired = source();
        if (acquired.HasError())
            return acquired;
        auto leaves = std::move(acquired).Value();
        const auto duplicate = leaves.front();
        leaves.push_back(duplicate);
        return Result<Leaves>::Success(std::move(leaves));
    }));
    REQUIRE(conflicting.HasError());
    CHECK(conflicting.ErrorValue().code.Value() == AI::AIErrors::DecisionAssetDescriptorAmbiguous.code.Value());
    CHECK(registry->DecisionUsageMetadata() == merged);

    granted->store(false);
    CHECK_FALSE(generation.Value()->CanAdmit());
    CHECK(registry->AcquireDecisionAuthoringGeneration().HasError());
    REQUIRE(registry->ReplacePackageDecisionNodeSource({}).HasValue());
    const auto withdrawn = registry->DecisionUsageMetadata();
    REQUIRE(withdrawn);
    CHECK(withdrawn->Descriptors().size() == original->Descriptors().size());
    CHECK(std::ranges::find(withdrawn->Descriptors(), type, &AI::DecisionNodeDescriptor::type) == withdrawn->Descriptors().end());
    REQUIRE(registry->AcquireDecisionAuthoringGeneration().HasValue());
}

TEST_CASE("project gameplay registry merges a fingerprinted native module with Lua behaviors") {
    TemporaryProject project;
    PrepareNativeLuaProject(project);

    auto registry = Editor::ProjectGameplayRegistry::Discover(project.root);
    RequireValidRegistry(*registry);
    REQUIRE(registry->Registry().Find(Gameplay::BehaviorTypeId::Parse("game.tests.dynamic_mover").Value()) != nullptr);
    REQUIRE(registry->Registry().Find(Gameplay::BehaviorTypeId::Parse("game.tests.watched").Value()) != nullptr);
    REQUIRE(registry->Components().Find(Gameplay::ComponentTypeId::Parse("game.tests.movement_settings").Value()) != nullptr);
    REQUIRE(registry->Components().IsFrozen());
    REQUIRE(registry->AssetTypes().Find(Gameplay::GameAssetTypeId::Parse("game.tests.quest_definition").Value()) != nullptr);
    REQUIRE_FALSE(registry->ConsumeNativeArtifactChange());
    const std::filesystem::path manifestPath = project.root / ".horo" / "local" / "gameplay_module.json";
    std::error_code timeError;
    std::filesystem::last_write_time(manifestPath, std::filesystem::last_write_time(manifestPath, timeError) + std::chrono::seconds(2),
                                     timeError);
    REQUIRE_FALSE(timeError);
    REQUIRE(registry->ConsumeNativeArtifactChange());
    REQUIRE_FALSE(registry->ConsumeNativeArtifactChange());

    Tests::ActiveBehaviorRuntime active =
        Tests::ActivateBehaviorRuntime(Definition(Runtime::SceneDefinitionId{2}, "game.tests.dynamic_mover"), Runtime::SceneRuntimeId{2},
                                       registry->Registry());
    const auto blocked = registry->PrepareNativeReload();
    REQUIRE(blocked.HasError());
    CHECK(blocked.ErrorValue().code.Value() == Gameplay::GameplayErrors::GameplayReloadRestartRequired.code.Value());
    const auto rejected = Gameplay::BehaviorRuntime::Create(*active.scene, registry->Registry());
    REQUIRE(rejected.HasError());
    CHECK(rejected.ErrorValue().code.Value() == Gameplay::GameplayErrors::GameplayReloadRestartRequired.code.Value());
    active.runtime.reset();
    CHECK(registry->PrepareNativeReload().HasValue());
}

TEST_CASE("project gameplay registry reports native sources without a published successful artifact") {
    TemporaryProject project;
    Write(project.root / "source" / "gameplay" / "Player.cpp", "// native behavior source\n");
    auto registry = Editor::ProjectGameplayRegistry::Discover(project.root);
    REQUIRE(registry->HasBlockingDiagnostics());
    REQUIRE(registry->Diagnostics().front().source == project.root / ".horo" / "local" / "gameplay_module.json");
    REQUIRE(registry->AssetTypes().IsFrozen());
    REQUIRE(registry->AssetTypes().Registrations().empty());
    REQUIRE(registry->Components().IsFrozen());
    REQUIRE(registry->Components().Descriptors().empty());
}

TEST_CASE("project gameplay registry preserves and restores an unloaded native generation") {
    TemporaryProject project;
    const std::filesystem::path source = PrepareNativeLuaProject(project);

    auto registry = Editor::ProjectGameplayRegistry::Discover(project.root);
    RequireValidRegistry(*registry);
    auto preserved = registry->PreserveNativeArtifactForRollback(project.root / ".horo" / "local" / "rollback");
    REQUIRE(preserved.HasValue());
    REQUIRE(std::filesystem::is_regular_file(preserved.Value().path));
    auto luaGeneration = registry->CaptureLuaGeneration();
    REQUIRE(luaGeneration.HasValue());
    auto snapshot = registry->PrepareNativeReload();
    REQUIRE(snapshot.HasValue());
    registry.reset();
    Write(source, Source(9));

    auto rollback = Editor::ProjectGameplayRegistry::DiscoverRollback(project.root, preserved.Value(), luaGeneration.Value());
    REQUIRE_FALSE(rollback->HasBlockingDiagnostics());
    REQUIRE(rollback->HasNativeModule());
    REQUIRE(rollback->RestoreNativeReload(snapshot.Value()).HasValue());
    Tests::ActiveBehaviorRuntime active = Tests::ActivateBehaviorRuntime(Definition(Runtime::SceneDefinitionId{1}, "game.tests.watched"),
                                                                         Runtime::SceneRuntimeId{19}, rollback->Registry());
    CHECK(Tests::FixedUpdateAndReadPosition(*active.scene, *active.runtime, Runtime::SceneObjectId{1}).x == 1.0F);
}

TEST_CASE("native gameplay rollback artifact cleanup ownership follows moves") {
    TemporaryProject project;
    WriteNativeManifest(project);
    auto registry = Editor::ProjectGameplayRegistry::Discover(project.root);
    RequireValidRegistry(*registry);

    std::filesystem::path artifactPath;
    {
        auto preserved = registry->PreserveNativeArtifactForRollback(project.root / ".horo" / "local" / "rollback");
        REQUIRE(preserved.HasValue());
        artifactPath = preserved.Value().path;
        Editor::NativeGameplayRollbackArtifact firstOwner = std::move(preserved).Value();
        Editor::NativeGameplayRollbackArtifact finalOwner;
        finalOwner = std::move(firstOwner);
        CHECK(std::filesystem::is_regular_file(artifactPath));
    }
    CHECK_FALSE(std::filesystem::exists(artifactPath));
}

TEST_CASE("Editor discovery reserves application rollback ownership before native factories", "[editor][gameplay][retirement]") {
    TemporaryProject project;
    WriteNativeManifest(project);
    Horo::Tests::NativeGameplayFailureControl native{2};
    auto queue = std::make_shared<Gameplay::GameModuleRetirementQueue>(1);
    auto reserved = queue->Reserve();
    REQUIRE(reserved.HasValue());
    Gameplay::GameModuleHost loader;
    auto loaded = loader.Load(HORO_TEST_GAME_MODULE_PATH, Horo::Tests::NativeRetirementExpectation());
    REQUIRE(loaded.HasValue());
    auto candidate = std::move(loaded).Value();
    REQUIRE(candidate.diagnostic);
    REQUIRE(native.callback);
    auto admission = std::move(reserved).Value();
    admission.Retain(std::move(candidate.owner));
    auto blocked = Editor::ProjectGameplayRegistry::Discover(project.root, queue);
    REQUIRE(blocked->HasBlockingDiagnostics());
    CHECK_FALSE(blocked->HasNativeModule());
    CHECK(native.control.created == 1);
    blocked.reset();
    CHECK(queue->Close().HasError());
    std::async(std::launch::async, [callback = std::move(native.callback)]() mutable {
        callback.reset();
    }).get();
    REQUIRE(queue->Close().HasValue());
    native.configure(nullptr);
    auto healthy = Editor::ProjectGameplayRegistry::Discover(project.root, queue);
    REQUIRE_FALSE(healthy->HasBlockingDiagnostics());
    REQUIRE(healthy->HasNativeModule());
    healthy.reset();
    REQUIRE(queue->Close().HasValue());
}

TEST_CASE("actual native and Lua discovery publishes deep inert replication metadata", "[editor][replication]") {
    TemporaryProject project;
    WriteNativeManifest(project);
    WriteReplicatedScript(project);
    Network::NetworkReplicationInventory inventory{Network::NetworkReplicationInventoryCompleteness::Complete, {{ScriptSchema()}}};
    Tests::WriteReplicationProject(project.root, inventory);
    auto registry = Editor::ProjectGameplayRegistry::Discover(project.root);
    RequireValidRegistry(*registry);
    const auto metadata = registry->ReplicationMetadata();
    REQUIRE(metadata);
    REQUIRE(metadata->Registered()->Schemas().size() == 2);
    CHECK(metadata->Registered()->Find(Network::ReplicationSchemaId::Create(1001).Value()).HasValue());
    CHECK(metadata->Registered()->Find(Network::ReplicationSchemaId::Create(42).Value()).HasValue());
    REQUIRE(metadata->Modules().size() == 2);
    CHECK(metadata->Modules()[0].value == "game.script");
    CHECK(metadata->Modules()[1].value == "game.tests");
    REQUIRE(registry->ReplicationInspection());
    CHECK_FALSE(registry->ReplicationInspection()->Admitted());
    CHECK(registry->ReplicationInspection()->Diagnostics().empty());
    CHECK(metadata->Assess(Network::ReplicationDeclarationUse::Cook).Value().Admitted());
    const auto projection = registry->ReplicationProjection();
    REQUIRE(projection);
    CHECK_FALSE(projection->failed);
    CHECK_FALSE(projection->stale);
    CHECK_FALSE(projection->overflow);
    CHECK(projection->diagnostics.empty());
    registry.reset();
    REQUIRE(projection->schemas.size() == 2);
    for (const auto &row : projection->schemas) {
        const auto schema = metadata->Registered()->Find(row.id);
        REQUIRE(schema.HasValue());
        CHECK(row.version == schema.Value()->version);
        CHECK(row.compatibility == schema.Value()->compatibility);
        CHECK(row.tombstonedFields == schema.Value()->tombstonedFields);
        CHECK(row.module == schema.Value()->owner.value);
        if (row.id.Value() == 1001) {
            CHECK_FALSE(row.scripted);
            CHECK_FALSE(row.scriptSource);
            CHECK(row.kind == Editor::ReplicationInspectorOwner::Component);
            CHECK(row.typeId == "game.tests.movement_settings");
        } else {
            CHECK(row.id.Value() == 42);
            CHECK(row.scripted);
            REQUIRE(row.scriptSource);
            CHECK(row.scriptSource->String() == "assets/scripts/Replicated.horo_script");
            CHECK(row.kind == Editor::ReplicationInspectorOwner::Behavior);
            CHECK(row.typeId == "game.script.replicated");
        }
        REQUIRE(row.fields.size() == 1);
        const auto &field = row.fields.front();
        const auto &source = schema.Value()->fields.front();
        CHECK(field.id == source.id);
        CHECK(field.valueType == source.valueType);
        CHECK(field.codec == source.codec);
        CHECK(field.introducedVersion == source.introducedVersion);
        CHECK(field.condition == source.condition);
        CHECK(field.requirement == source.requirement);
        CHECK(field.writePolicy == source.writePolicy);
        CHECK(field.limits == source.limits);
        CHECK(field.customCondition == source.customCondition);
    }
    CHECK(metadata->Registered()->Schemas().size() == 2);
    CHECK(metadata->Inventory()->declarations.front().schema == ScriptSchema());
}

TEST_CASE("Detached replication inspection preserves canonical retired field identities", "[editor][replication]") {
    TemporaryProject project;
    const auto source = WriteReplicatedScript(project);
    Write(source, R"(return horo.behavior { display_name="Replicated", replication={major=1, minor=0,
        minimum_minor=0, maximum_minor=0, capture_phase="gameplay", apply_phase="pre_physics",
        fields={{id=7, value_type=1, codec=2, kind="number", introduced_major=1, introduced_minor=0,
                 condition="always", requirement="required", maximum_bytes=8, maximum_elements=1}}, tombstones={9052,8041}} })");
    auto registry = Editor::ProjectGameplayRegistry::Discover(project.root);
    RequireValidRegistry(*registry);
    const auto projection = registry->ReplicationProjection();
    registry.reset();
    REQUIRE(projection);
    REQUIRE(projection->schemas.size() == 1);
    const auto &schema = projection->schemas.front();
    REQUIRE(schema.fields.size() == 1);
    CHECK(schema.fields.front().id.Value() == 7);
    REQUIRE(schema.tombstonedFields.size() == 2);
    CHECK(schema.tombstonedFields[0].Value() == 8041);
    CHECK(schema.tombstonedFields[1].Value() == 9052);
}

TEST_CASE("A restored Lua generation cannot redirect the inspector outside its project", "[editor][replication]") {
    TemporaryProject project;
    const auto source = WriteReplicatedScript(project);
    auto registry = Editor::ProjectGameplayRegistry::Discover(project.root);
    RequireValidRegistry(*registry);
    auto generation = registry->CaptureLuaGeneration();
    REQUIRE(generation.HasValue());
    auto snapshot = std::move(generation).Value();
    REQUIRE(snapshot.programs.size() == 1);
    for (const auto &candidate :
         {source.filename(), project.root.parent_path() / source.filename(), source.parent_path() / "other" / ".." / source.filename()}) {
        snapshot.programs.front().source = candidate;
        auto restored = Editor::ProjectGameplayRegistry::DiscoverNativeGeneration(project.root, snapshot);
        const auto projection = restored->ReplicationProjection();
        REQUIRE(projection);
        REQUIRE(projection->schemas.size() == 1);
        CHECK(projection->schemas.front().scripted);
        CHECK_FALSE(projection->schemas.front().scriptSource);
    }
}

TEST_CASE("editor inspection retains opaque missing code without inventing loaded module identities", "[editor][replication]") {
    TemporaryProject project;
    Network::NetworkReplicationInventory inventory{Network::NetworkReplicationInventoryCompleteness::Complete, {{ScriptSchema()}}};
    Tests::WriteReplicationProject(project.root, inventory);
    auto required = Editor::ProjectGameplayRegistry::Discover(project.root);
    REQUIRE(required->HasBlockingDiagnostics());
    REQUIRE(required->ReplicationInspection());
    REQUIRE(required->ReplicationInspection()->OpaqueDeclarations().size() == 1);
    CHECK(required->ReplicationMetadata()->Modules().empty());
    CHECK(required->ReplicationInspection()->Diagnostics().front().problem == Network::ReplicationDeclarationProblem::MissingModule);
    const auto missing = required->ReplicationProjection();
    REQUIRE(missing);
    CHECK(missing->failed);
    CHECK_FALSE(missing->stale);
    CHECK(missing->schemas.empty());
    REQUIRE(missing->diagnostics.size() == 1);
    CHECK(missing->diagnostics.front().problem == Network::ReplicationDeclarationProblem::MissingModule);
    CHECK(missing->diagnostics.front().blocking);
    inventory.declarations.front().requirement = Network::ReplicationDeclarationRequirement::Optional;
    Tests::WriteReplicationProject(project.root, inventory);
    auto optional = Editor::ProjectGameplayRegistry::Discover(project.root);
    REQUIRE_FALSE(optional->HasBlockingDiagnostics());
    CHECK_FALSE(optional->ReplicationInspection()->Admitted());
    const auto omitted = optional->ReplicationProjection();
    REQUIRE(omitted);
    REQUIRE(omitted->diagnostics.size() == 1);
    CHECK_FALSE(omitted->diagnostics.front().blocking);
    CHECK_FALSE(omitted->failed);
    CHECK(optional->ReplicationMetadata()->Assess(Network::ReplicationDeclarationUse::Cook).Value().Admitted());
}

TEST_CASE("editor source watch retains last good replication metadata on invalid policy and recovers once", "[editor][replication]") {
    TemporaryProject project;
    WriteReplicatedScript(project);
    auto registry = Editor::ProjectGameplayRegistry::Discover(project.root);
    RequireValidRegistry(*registry);
    const auto previous = registry->ReplicationMetadata();
    REQUIRE(previous);
    const auto live = registry->ReplicationProjection();
    REQUIRE(live);
    REQUIRE(live->schemas.size() == 1);
    Write(project.root / ".horo/project.json", "{invalid}");
    REQUIRE_FALSE(registry->ReloadChangedLuaSources().empty());
    REQUIRE(registry->ReplicationMetadataError());
    const auto stale = registry->ReplicationProjection();
    REQUIRE(stale);
    REQUIRE(stale->stale);
    CHECK(stale->failed);
    CHECK(stale->schemas.empty());
    CHECK_FALSE(live->stale);
    CHECK(registry->HasBlockingDiagnostics());
    CHECK(registry->ReplicationMetadata() == previous);
    REQUIRE(registry->ReplicationInspection());
    Network::NetworkReplicationInventory complete{Network::NetworkReplicationInventoryCompleteness::Complete, {{ScriptSchema()}}};
    Tests::WriteReplicationProject(project.root, complete);
    REQUIRE(registry->ReloadChangedLuaSources().empty());
    CHECK_FALSE(registry->HasBlockingDiagnostics());
    CHECK_FALSE(registry->ReplicationMetadataError());
    const auto recoveredProjection = registry->ReplicationProjection();
    REQUIRE(recoveredProjection);
    CHECK_FALSE(recoveredProjection->stale);
    CHECK_FALSE(recoveredProjection->failed);
    REQUIRE(recoveredProjection->schemas.size() == 1);
    const auto recovered = registry->ReplicationMetadata();
    CHECK(recovered->Fingerprint() != previous->Fingerprint());
    REQUIRE(registry->ReloadChangedLuaSources().empty());
    CHECK(registry->ReplicationMetadata() == recovered);
    CHECK(registry->ReplicationProjection() == recoveredProjection);
}

TEST_CASE("actual duplicate native Lua schema generation is rejected without partial metadata", "[editor][replication]") {
    TemporaryProject project;
    WriteNativeManifest(project);
    const auto source = WriteReplicatedScript(project);
    Write(source.string() + ".meta", R"({"schemaVersion":1,"runtime":"lua","behaviorTypeId":"game.script.replicated",
        "replicationSchemaId":1001,"replicationModuleId":"game.script"})");
    auto rejected = Editor::ProjectGameplayRegistry::Discover(project.root);
    REQUIRE(rejected->HasBlockingDiagnostics());
    CHECK_FALSE(rejected->ReplicationMetadata());
    const auto projection = rejected->ReplicationProjection();
    REQUIRE(projection);
    CHECK(projection->failed);
    CHECK(projection->duplicate);
    CHECK(projection->schemas.empty());
    REQUIRE(rejected->ReplicationMetadataError());
    CHECK(rejected->ReplicationMetadataError()->code.Value() == Network::NetworkErrors::ReplicationDescriptorConflict.code.Value());
}

TEST_CASE("Lua replication replacement validates authored inventory before replacing live generation", "[editor][replication]") {
    TemporaryProject project;
    const auto source = WriteReplicatedScript(project);
    Tests::WriteReplicationProject(project.root,
                                   Network::NetworkReplicationInventory{Network::NetworkReplicationInventoryCompleteness::Complete,
                                                                        {{ScriptSchema()}}});
    auto registry = Editor::ProjectGameplayRegistry::Discover(project.root);
    RequireValidRegistry(*registry);
    const auto previous = registry->ReplicationMetadata();
    std::ifstream input{source};
    const std::string original{std::istreambuf_iterator<char>{input}, {}};
    input.close();
    auto changed = original;
    changed.replace(changed.find("maximum_bytes=8"), std::string_view{"maximum_bytes=8"}.size(), "maximum_bytes=16");
    Write(source, changed);
    REQUIRE_FALSE(registry->ReloadChangedLuaSources().empty());
    CHECK(registry->ReplicationMetadata() == previous);
    const auto conflict = registry->ReplicationProjection();
    REQUIRE(conflict);
    CHECK(conflict->failed);
    CHECK(conflict->stale);
    CHECK(conflict->rejectedLuaCandidate);
    CHECK(conflict->schemas.empty());
    REQUIRE_FALSE(conflict->diagnostics.empty());
    CHECK(conflict->diagnostics.front().problem == Network::ReplicationDeclarationProblem::FieldIncompatible);
    CHECK(registry->Registry().Find(Gameplay::BehaviorTypeId::Parse("game.script.replicated").Value()) != nullptr);
    REQUIRE(registry->ReloadChangedLuaSources().empty());
    CHECK(registry->ReplicationProjection() == conflict);

    SECTION("a later parse failure no longer describes the rejected declaration") {
        Write(source, "return {{");
        REQUIRE_FALSE(registry->ReloadChangedLuaSources().empty());
    }
    SECTION("temporarily inaccessible source cannot restore old diagnostics from the same timestamp") {
        const auto temporary = source.string() + ".paused";
        std::filesystem::rename(source, temporary);
        REQUIRE_FALSE(registry->ReloadChangedLuaSources().empty());
        std::filesystem::rename(temporary, source);
        REQUIRE(registry->ReloadChangedLuaSources().empty());
    }
    const auto unavailable = registry->ReplicationProjection();
    REQUIRE(unavailable);
    CHECK(unavailable->stale);
    CHECK_FALSE(unavailable->rejectedLuaCandidate);
    CHECK(unavailable->diagnostics.empty());
    CHECK(unavailable->schemas.empty());
    CHECK(registry->ReplicationMetadata() == previous);
    Write(source, original + " ");
    REQUIRE(registry->ReloadChangedLuaSources().empty());
    CHECK(registry->ReplicationMetadata()->Fingerprint() == previous->Fingerprint());
    const auto recovered = registry->ReplicationProjection();
    REQUIRE(recovered);
    CHECK_FALSE(recovered->stale);
    CHECK_FALSE(recovered->rejectedLuaCandidate);
    REQUIRE(recovered->schemas.size() == 1);
    CHECK(conflict->stale);
}

TEST_CASE("A broken watched script cannot relabel a last-good schema as current", "[editor][replication]") {
    TemporaryProject project;
    const auto source = WriteReplicatedScript(project);
    auto registry = Editor::ProjectGameplayRegistry::Discover(project.root);
    RequireValidRegistry(*registry);
    const auto previous = registry->ReplicationMetadata();
    Write(source, "return {{");
    REQUIRE_FALSE(registry->ReloadChangedLuaSources().empty());
    const auto broken = registry->ReplicationProjection();
    REQUIRE(broken);
    CHECK(broken->stale);
    CHECK(broken->schemas.empty());
    Tests::WriteReplicationProject(project.root,
                                   Network::NetworkReplicationInventory{Network::NetworkReplicationInventoryCompleteness::Complete,
                                                                        {{ScriptSchema()}}});
    REQUIRE(registry->ReloadChangedLuaSources().empty());
    REQUIRE(registry->ReplicationProjection());
    CHECK(registry->ReplicationProjection()->stale);
    CHECK(registry->ReplicationProjection()->schemas.empty());
    WriteReplicatedScript(project);
    REQUIRE(registry->ReloadChangedLuaSources().empty());
    REQUIRE(registry->ReplicationProjection());
    CHECK_FALSE(registry->ReplicationProjection()->stale);
    REQUIRE(registry->ReplicationProjection()->schemas.size() == 1);
    CHECK(registry->ReplicationMetadata()->Registered()->Fingerprint() == previous->Registered()->Fingerprint());
}

TEST_CASE("actual Lua declaration rejects a foreign module namespace with the original typed failure", "[editor][replication]") {
    TemporaryProject project;
    const auto source = WriteReplicatedScript(project);
    Write(source.string() + ".meta", R"({"schemaVersion":1,"runtime":"lua","behaviorTypeId":"game.tests.replicated",
        "replicationSchemaId":42,"replicationModuleId":"game.script"})");
    const auto loaded = Gameplay::LuaBehaviorProgram::LoadFiles(source, source.string() + ".meta");
    REQUIRE(loaded.HasError());
    UNSCOPED_INFO(loaded.ErrorValue().domain.Value() << ":" << loaded.ErrorValue().code.Value() << ": " << loaded.ErrorValue().message);
    CHECK(loaded.ErrorValue().domain.Value() == Gameplay::GameplayErrors::InvalidReplicationRegistration.domain.Value());
    CHECK(loaded.ErrorValue().code.Value() == Gameplay::GameplayErrors::InvalidReplicationRegistration.code.Value());
    auto registry = Editor::ProjectGameplayRegistry::Discover(project.root);
    REQUIRE(registry->HasBlockingDiagnostics());
    REQUIRE_FALSE(registry->Diagnostics().empty());
    CHECK(registry->Diagnostics().front().error.domain.Value() == loaded.ErrorValue().domain.Value());
    CHECK(registry->Diagnostics().front().error.code.Value() == loaded.ErrorValue().code.Value());
    const auto projection = registry->ReplicationProjection();
    REQUIRE(projection);
    CHECK(projection->failed);
    CHECK_FALSE(projection->stale);
    CHECK(projection->schemas.empty());
}

TEST_CASE("editor replication capture preserves missing canonical project source failure", "[editor][replication]") {
    TemporaryProject project;
    REQUIRE(std::filesystem::remove(project.root / ".horo/project.json"));
    const auto expected = Application::LoadProjectSourceDocument(project.root);
    REQUIRE(expected.HasError());
    auto registry = Editor::ProjectGameplayRegistry::Discover(project.root);
    REQUIRE(registry->HasBlockingDiagnostics());
    REQUIRE(registry->ReplicationMetadataError());
    CHECK(registry->ReplicationMetadataError()->domain.Value() == expected.ErrorValue().domain.Value());
    CHECK(registry->ReplicationMetadataError()->code.Value() == expected.ErrorValue().code.Value());
    CHECK_FALSE(registry->ReplicationMetadata());
}

TEST_CASE("project gameplay registry reloads Unicode Lua sources and preserves Unicode native artifacts") {
    TemporaryProject project;
    const auto source = project.root / "assets" / "scripts" / std::filesystem::path{u8"\u884c\u4e3a.horo_script"};
    auto metadata = source;
    metadata += ".meta";
    Write(source, Source(1));
    Write(metadata, R"({"schemaVersion":1,"runtime":"lua","behaviorTypeId":"game.tests.watched"})");
    const auto originalArtifact = std::filesystem::path{HORO_TEST_GAME_MODULE_PATH};
    auto artifact = project.root / std::filesystem::path{u8"\u6a21\u5757"};
    artifact += originalArtifact.extension();
    REQUIRE(std::filesystem::copy_file(originalArtifact, artifact));
    REQUIRE(Gameplay::GameModuleHost{}.ValidateArtifact(artifact, Tests::NativeRetirementExpectation()).HasValue());
    Tests::WriteGameplayModuleManifest(project.root, artifact, "game.tests", Gameplay::CurrentGameplayBuildFingerprint(),
                                       Tests::ReadDescriptorRevision(HORO_TEST_GAME_MODULE_REVISION_PATH));
    auto registry = Editor::ProjectGameplayRegistry::Discover(project.root);
    RequireValidRegistry(*registry);
    REQUIRE(registry->HasNativeModule());
    Tests::ActiveBehaviorRuntime active = Tests::ActivateBehaviorRuntime(Definition(Runtime::SceneDefinitionId{1}, "game.tests.watched"),
                                                                         Runtime::SceneRuntimeId{1}, registry->Registry());
    REQUIRE(Tests::FixedUpdateAndReadPosition(*active.scene, *active.runtime, Runtime::SceneObjectId{1}).x == 1.0F);
    Write(source, Source(3));
    Tests::AdvanceLastWriteTime(source);
    REQUIRE(registry->ReloadChangedLuaSources().empty());
    CHECK(Tests::FixedUpdateAndReadPosition(*active.scene, *active.runtime, Runtime::SceneObjectId{1}).x == 4.0F);
    auto preserved = registry->PreserveNativeArtifactForRollback(project.root / ".horo" / "local" / "rollback");
    REQUIRE(preserved.HasValue());
    CHECK(std::filesystem::is_regular_file(preserved.Value().path));
    CHECK(preserved.Value().path.extension() == artifact.extension());
    CHECK(preserved.Value().path.stem().u8string().find(artifact.stem().u8string()) != std::u8string::npos);
}

TEST_CASE("Unicode Lua input failures retain typed diagnostics and native locations") {
    TemporaryProject project;
    const auto source = project.root / std::filesystem::path{u8"\u884c\u4e3a.horo_script"};
    auto metadata = source;
    metadata += ".meta";
    const auto sourceUtf8 = source.u8string();
    const auto metadataUtf8 = metadata.u8string();
    auto missing = Gameplay::LuaBehaviorProgram::LoadFiles(source, metadata);
    REQUIRE(missing.HasError());
    CHECK(missing.ErrorValue().message.find(std::string{sourceUtf8.begin(), sourceUtf8.end()}) != std::string::npos);
    Write(source, Source(1));
    Write(metadata, "{invalid}");
    auto malformed = Gameplay::LuaBehaviorProgram::LoadFiles(source, metadata);
    REQUIRE(malformed.HasError());
    CHECK(malformed.ErrorValue().message.find(std::string{metadataUtf8.begin(), metadataUtf8.end()}) != std::string::npos);
}
