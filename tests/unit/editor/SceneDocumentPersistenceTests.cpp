#include "Horo/Editor/ProjectMutation.h"
#include "Horo/Foundation/Platform.h"
#include "Horo/Scene/SceneSource.h"
#include "SceneDocumentPersistenceTestSupport.h"
#include "editor/core/document/SceneDocumentPersistence.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <variant>
#include <vector>

using namespace Horo;
using namespace Horo::Editor;
using namespace Horo::Editor::PersistenceTestSupport;

namespace {
    [[nodiscard]] Result<ProjectSceneSaveResult> SaveDefaultScene(const TemporaryProject &project, const SceneDocumentSnapshot &snapshot) {
        NativeDurableFileSystem files;
        ProjectMutationCoordinator mutations(files);
        const auto expected = InspectProjectSceneFingerprint(project.Root(), project.ScenePath());
        if (expected.HasError())
            return Result<ProjectSceneSaveResult>::Failure(expected.ErrorValue());
        return SaveProjectScene(project.Root(), project.ScenePath(), snapshot, expected.Value(), false, mutations, files);
    }

    [[nodiscard]] Result<void> WriteRecoveryForTest(const TemporaryProject &project, const SceneDocumentSnapshot &snapshot) {
        NativeDurableFileSystem files;
        ProjectMutationCoordinator mutations(files);
        return WriteProjectSceneRecovery(project.Root(), project.ScenePath(), snapshot, DocumentRevision{}, DocumentStateId{1}, mutations,
                                         files);
    }
}  // namespace

TEST_CASE("Project Scene Save Reopens The Same Authored State", "[unit][editor][persistence]") {
    TemporaryProject project;
    project.PrepareEmptyScene();

    NativeDurableFileSystem files;
    ProjectMutationCoordinator mutations(files);
    const SceneDocumentSnapshot authored = AuthoredScene();
    auto expected = InspectProjectSceneFingerprint(project.Root(), project.ScenePath());
    REQUIRE((expected.HasValue()));
    auto saved = SaveProjectScene(project.Root(), project.ScenePath(), authored, expected.Value(), false, mutations, files);
    REQUIRE((saved.HasValue()));
    REQUIRE((saved.Value().status == ProjectSceneSaveStatus::Saved));

    auto loaded = LoadProjectDefaultScene(project.Root());
    const std::string loadError = loaded.HasError() ? loaded.ErrorValue().code.Value() + ": " + loaded.ErrorValue().message : std::string{};
    INFO(loadError);
    REQUIRE((loaded.HasValue()));
    REQUIRE((loaded.Value().has_value()));
    REQUIRE((loaded.Value()->absolutePath.is_absolute()));
    REQUIRE((loaded.Value()->objects.size() == authored.objects.size()));
    REQUIRE((loaded.Value()->prefabInstances.size() == 1));

    SceneDocument reopened;
    REQUIRE((reopened.LoadSaved(std::move(loaded.Value()->objects), std::move(loaded.Value()->prefabInstances)).HasValue()));
    REQUIRE((!reopened.IsDirty()));
    REQUIRE((reopened.Objects().size() == authored.objects.size()));
    for (std::size_t index = 0; index < authored.objects.size(); ++index)
        RequireSameSceneObject(reopened.Objects()[index], authored.objects[index]);
    REQUIRE((reopened.PrefabInstances().size() == 1));
    REQUIRE((reopened.PrefabInstances().front() == authored.prefabInstances.front()));
}

TEST_CASE("Project default scene mutation validates containment and replaces metadata durably", "[unit][editor][persistence]") {
    TemporaryProject project;
    project.PrepareEmptyScene();

    NativeDurableFileSystem files;
    ProjectMutationCoordinator mutations(files);
    CHECK(SetProjectDefaultScenePath(project.Root() / "relative", project.ScenePath(), mutations, files).HasError());
    CHECK(SetProjectDefaultScenePath(project.Root(), project.Root().parent_path() / "outside.horo", mutations, files).HasError());
    CHECK(SetProjectDefaultScenePath(project.Root(), project.Root() / "assets/scenes/main.json", mutations, files).HasError());

    REQUIRE((SetProjectDefaultScenePath(project.Root(), project.ScenePath(), mutations, files).HasValue()));
    const auto loaded = LoadProjectDefaultScene(project.Root());
    REQUIRE((loaded.HasValue() && loaded.Value().has_value()));
    CHECK(std::filesystem::weakly_canonical(loaded.Value()->absolutePath) == std::filesystem::weakly_canonical(project.ScenePath()));
}

TEST_CASE("Project default scene mutation removes its prepared file after replacement failure", "[unit][editor][persistence]") {
    TemporaryProject project;
    project.PrepareEmptyScene();
    ReplaceFailingFileSystem files;
    ProjectMutationCoordinator mutations(files);

    const auto result = SetProjectDefaultScenePath(project.Root(), project.ScenePath(), mutations, files);
    REQUIRE(result.HasError());
    CHECK_FALSE(std::filesystem::exists(project.Root() / ".horo/project.json.save.tmp"));
}

TEST_CASE("Project default scene mutation reports unreadable and incomplete metadata", "[unit][editor][persistence]") {
    TemporaryProject project;
    project.PrepareEmptyScene();
    NativeDurableFileSystem files;
    ProjectMutationCoordinator mutations(files);

    std::filesystem::remove(project.Root() / ".horo/project.json");
    CHECK(SetProjectDefaultScenePath(project.Root(), project.ScenePath(), mutations, files).HasError());

    {
        std::ofstream metadata{project.Root() / ".horo/project.json"};
        metadata << "{invalid";
    }
    CHECK(SetProjectDefaultScenePath(project.Root(), project.ScenePath(), mutations, files).HasError());

    {
        std::ofstream metadata{project.Root() / ".horo/project.json"};
        metadata << R"({"settings":{}})";
    }
    CHECK(SetProjectDefaultScenePath(project.Root(), project.ScenePath(), mutations, files).HasError());
}

TEST_CASE("Navigation link direction and modifier shape round trip explicitly", "[unit][editor][persistence][navigation]") {
    TemporaryProject project;
    project.PrepareEmptyScene();
    SceneDocumentSnapshot authored = AuthoredScene();
    authored.prefabInstances.clear();
    auto &components = authored.objects.front().components;
    components.navigationModifier->volume =
        Runtime::NavigationLocalBounds{.center = {-1.0F, 2.0F, 3.0F}, .halfExtents = {4.0F, 5.0F, 6.0F}};
    components.navigationModifier->operation = Runtime::NavigationModifierOperation::Exclude;
    components.navigationModifier->area.reset();
    components.navigationModifier->traversalCost.reset();
    components.navigationLink->kind = Runtime::NavigationLinkKind::Jump;
    components.navigationLink->direction = Runtime::NavigationLinkDirection::StartToEnd;
    components.navigationAgent = Runtime::NavigationAgentComponent{
        .schemaVersion = 1,
        .profile = Navigation::NavigationAgentProfileId::Create(6).Value(),
        .filter = Navigation::NavigationFilterId::Create(8).Value(),
        .radiusOverride = 0.65F,
        .movementCapability = Navigation::NavigationAgentMovementCapability::Grounded,
    };

    NativeDurableFileSystem files;
    ProjectMutationCoordinator mutations(files);
    auto expected = InspectProjectSceneFingerprint(project.Root(), project.ScenePath());
    REQUIRE(expected.HasValue());
    REQUIRE(SaveProjectScene(project.Root(), project.ScenePath(), authored, expected.Value(), false, mutations, files).HasValue());

    auto loaded = LoadProjectDefaultScene(project.Root());
    REQUIRE(loaded.HasValue());
    REQUIRE(loaded.Value().has_value());
    const auto &loadedComponents = loaded.Value()->objects.front().components;
    REQUIRE(loadedComponents.navigationModifier == components.navigationModifier);
    REQUIRE(loadedComponents.navigationLink == components.navigationLink);
    REQUIRE(loadedComponents.navigationAgent == components.navigationAgent);
    REQUIRE(std::holds_alternative<Runtime::NavigationLocalBounds>(loadedComponents.navigationModifier->volume));
    REQUIRE(loadedComponents.navigationLink->direction == Runtime::NavigationLinkDirection::StartToEnd);
}

TEST_CASE("AI scene component bindings remain inspectable when activation descriptors are unavailable", "[unit][editor][persistence][ai]") {
    TemporaryProject project;
    project.PrepareEmptyScene();
    SceneDocumentSnapshot snapshot{
        .revision = DocumentRevision{1},
        .state = DocumentStateId{1},
        .objects = {SceneObjectSnapshot{
            .id = SceneObjectId{1},
            .name = "Unresolved AI Agent",
            .components =
                SceneObjectComponentSet{
                    .aiAgent = AI::AiAgentComponent{.agent = AI::AgentId::Create(41).Value(), .enabled = true},
                    .aiController = AI::AiControllerComponent{.controller = AI::ControllerTypeId::Create(51).Value(),
                                                              .decisionAsset = AI::DecisionGraphAssetId::Create(61).Value(),
                                                              .blackboardSchema = AI::BlackboardSchemaId::Create(71).Value(),
                                                              .requiredCapabilities = AI::AiCapabilitySet::Of(AI::AiCapability::Behavior),
                                                              .enabled = true},
                },
        }},
    };

    REQUIRE(SaveDefaultScene(project, snapshot).HasValue());
    const auto loaded = LoadProjectDefaultScene(project.Root());
    REQUIRE(loaded.HasValue());
    REQUIRE(loaded.Value().has_value());
    REQUIRE(loaded.Value()->objects.size() == 1);
    REQUIRE(loaded.Value()->objects.front().components.aiAgent.has_value());
    REQUIRE(loaded.Value()->objects.front().components.aiController.has_value());
    CHECK(loaded.Value()->objects.front().components.aiAgent->agent.Value() == 41);
    CHECK(loaded.Value()->objects.front().components.aiController->controller.Value() == 51);
    CHECK(loaded.Value()->objects.front().components.aiController->decisionAsset.Value() == 61);
    CHECK(loaded.Value()->objects.front().components.aiController->blackboardSchema.Value() == 71);
}

TEST_CASE("Every authored light kind survives project scene save and reload", "[unit][editor][persistence]") {
    TemporaryProject project;
    project.PrepareEmptyScene();
    const SceneDocumentSnapshot snapshot{
        .revision = DocumentRevision{3},
        .state = DocumentStateId{3},
        .objects =
            {
                SceneObjectSnapshot{.id = SceneObjectId{1},
                                    .name = "Directional",
                                    .components =
                                        SceneObjectComponentSet{.light = Runtime::LightComponent{.kind = Runtime::LightKind::Directional}},
                                    .editorState = SceneObjectEditorState{.visible = false}},
                SceneObjectSnapshot{.id = SceneObjectId{2},
                                    .name = "Point",
                                    .components =
                                        SceneObjectComponentSet{.light = Runtime::LightComponent{.kind = Runtime::LightKind::Point}},
                                    .editorState = SceneObjectEditorState{.locked = true}},
                SceneObjectSnapshot{.id = SceneObjectId{3},
                                    .name = "Spot",
                                    .components =
                                        SceneObjectComponentSet{.light = Runtime::LightComponent{.kind = Runtime::LightKind::Spot}}},
            },
    };

    const auto saved = SaveDefaultScene(project, snapshot);
    REQUIRE((saved.HasValue()));

    auto loaded = LoadProjectDefaultScene(project.Root());
    REQUIRE((loaded.HasValue() && loaded.Value().has_value()));
    REQUIRE((loaded.Value()->objects.size() == 3));
    REQUIRE((loaded.Value()->objects[0].components.light->kind == Runtime::LightKind::Directional));
    REQUIRE((loaded.Value()->objects[1].components.light->kind == Runtime::LightKind::Point));
    REQUIRE((loaded.Value()->objects[2].components.light->kind == Runtime::LightKind::Spot));
    REQUIRE_FALSE((loaded.Value()->objects[0].editorState.visible));
    REQUIRE((loaded.Value()->objects[1].editorState.locked));
    REQUIRE((loaded.Value()->objects[2].editorState == SceneObjectEditorState{}));
}

TEST_CASE("Imported mesh asset identity persists without a source path", "[unit][editor][persistence][asset]") {
    TemporaryProject project;
    project.PrepareEmptyScene();
    const auto asset = Assets::AssetId::Parse("00112233-4455-6677-8899-aabbccddeeff");
    REQUIRE((asset.HasValue()));
    SceneDocumentSnapshot snapshot{
        .revision = DocumentRevision{1},
        .state = DocumentStateId{1},
        .objects = {SceneObjectSnapshot{.id = SceneObjectId{1}, .name = "Chair", .meshAsset = asset.Value()}},
    };

    const auto saved = SaveDefaultScene(project, snapshot);
    REQUIRE((saved.HasValue()));
    auto loaded = LoadProjectDefaultScene(project.Root());
    REQUIRE((loaded.HasValue() && loaded.Value().has_value()));
    REQUIRE((loaded.Value()->objects.size() == 1));
    CHECK(loaded.Value()->objects.front().meshAsset == asset.Value());
    CHECK_FALSE(loaded.Value()->objects.front().primitiveMesh.has_value());
}

TEST_CASE("Failed Atomic Scene Replace Preserves Canonical Bytes", "[unit][editor][persistence]") {
    TemporaryProject project;
    const std::string original = "{\"schemaVersion\":1,\"objects\":[]}\n";
    project.PrepareEmptyScene(original);

    ReplaceFailingFileSystem files;
    ProjectMutationCoordinator mutations(files);
    auto expected = InspectProjectSceneFingerprint(project.Root(), project.ScenePath());
    REQUIRE((expected.HasValue()));
    REQUIRE((SaveProjectScene(project.Root(), project.ScenePath(), AuthoredScene(), expected.Value(), false, mutations, files).HasError()));

    std::ifstream input(project.ScenePath(), std::ios::binary);
    const std::string persisted{std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{}};
    REQUIRE((persisted == original));
    REQUIRE((!std::filesystem::exists(project.ScenePath().string() + ".save.tmp")));
}

TEST_CASE("Project Scene Resolver Rejects Parent Traversal", "[unit][editor][persistence]") {
    TemporaryProject project;
    project.WriteMetadata("../outside.horo");
    REQUIRE((LoadProjectDefaultScene(project.Root()).HasError()));
}

TEST_CASE("Project Scene Resolver Rejects A Missing Configured Default Scene", "[unit][editor][persistence]") {
    TemporaryProject project;
    project.WriteMetadata();
    REQUIRE((LoadProjectDefaultScene(project.Root()).HasError()));
}

TEST_CASE("Project Scene Resolver Accepts An Empty Default Scene", "[unit][editor][persistence]") {
    TemporaryProject project;
    project.WriteMetadata("");
    const auto loaded = LoadProjectDefaultScene(project.Root());
    REQUIRE((loaded.HasValue()));
    REQUIRE_FALSE((loaded.Value().has_value()));
}

TEST_CASE("Project Scene Loader Rejects Unknown Schema Versions", "[unit][editor][persistence]") {
    TemporaryProject project;
    project.PrepareEmptyScene("{\"schemaVersion\":999,\"objects\":[]}\n");
    REQUIRE((LoadProjectDefaultScene(project.Root()).HasError()));
}

TEST_CASE("Project Scene Loader Rejects Partial Object Snapshots", "[unit][editor][persistence]") {
    TemporaryProject project;
    project.PrepareEmptyScene(R"({"schemaVersion":1,"objects":[{"id":1,"parent":null,"name":"Partial"}]})");
    REQUIRE((LoadProjectDefaultScene(project.Root()).HasError()));
}

TEST_CASE("Project Scene Loader Rejects Malformed Prefab Instance Records", "[unit][editor][persistence][prefab]") {
    TemporaryProject project;
    project.PrepareEmptyScene(R"({"schemaVersion":1,"objects":[],"prefabInstances":{}})");
    REQUIRE((LoadProjectDefaultScene(project.Root()).HasError()));

    project.WriteScene(R"({"schemaVersion":1,"objects":[],"prefabInstances":[{"instanceId":1,"sourceAsset":"not-an-id"}]})");
    REQUIRE((LoadProjectDefaultScene(project.Root()).HasError()));
}

TEST_CASE("Scene Save Detects External Byte Changes Before Atomic Replacement", "[unit][editor][persistence][conflict]") {
    TemporaryProject project;
    const std::string original = "{\"schemaVersion\":1,\"objects\":[]}\n";
    project.PrepareEmptyScene(original);

    NativeDurableFileSystem files;
    ProjectMutationCoordinator mutations(files);
    auto expected = InspectProjectSceneFingerprint(project.Root(), project.ScenePath());
    REQUIRE((expected.HasValue()));

    const std::string external = "{\n  \"schemaVersion\": 1,\n  \"objects\": []\n}\n";
    project.WriteScene(external);
    auto conflict = SaveProjectScene(project.Root(), project.ScenePath(), AuthoredScene(), expected.Value(), false, mutations, files);
    REQUIRE((conflict.HasValue()));
    REQUIRE((conflict.Value().status == ProjectSceneSaveStatus::Conflict));

    std::ifstream input(project.ScenePath(), std::ios::binary);
    const std::string bytes{std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{}};
    REQUIRE((bytes == external));
    REQUIRE((!std::filesystem::exists(project.ScenePath().string() + ".save.tmp")));
}

TEST_CASE("Explicit Scene Conflict Overwrite Returns The New Canonical Identity", "[unit][editor][persistence][conflict]") {
    TemporaryProject project;
    project.PrepareEmptyScene();

    NativeDurableFileSystem files;
    ProjectMutationCoordinator mutations(files);
    auto expected = InspectProjectSceneFingerprint(project.Root(), project.ScenePath());
    REQUIRE((expected.HasValue()));
    project.WriteScene("{\n\"schemaVersion\":1,\"objects\":[]}\n");

    auto saved = SaveProjectScene(project.Root(), project.ScenePath(), AuthoredScene(), expected.Value(), true, mutations, files);
    REQUIRE((saved.HasValue()));
    REQUIRE((saved.Value().status == ProjectSceneSaveStatus::Saved));
    auto current = InspectProjectSceneFingerprint(project.Root(), project.ScenePath());
    REQUIRE((current.HasValue()));
    REQUIRE((current.Value() == saved.Value().fingerprint));
}

TEST_CASE("Scene Destination Save Requires Explicit Existing File Approval", "[unit][editor][persistence][save-as]") {
    TemporaryProject project;
    project.PrepareEmptyScene();
    const std::filesystem::path destination = project.Root() / "assets/scenes/existing.horo";
    const std::string original = "{\"schemaVersion\":1,\"objects\":[]}\n";
    {
        std::ofstream output(destination, std::ios::binary);
        output << original;
    }

    NativeDurableFileSystem files;
    ProjectMutationCoordinator mutations(files);
    auto rejected = SaveProjectSceneToPath(project.Root(), destination, AuthoredScene(), false, mutations, files);
    REQUIRE((rejected.HasValue()));
    REQUIRE((rejected.Value().status == ProjectSceneDestinationSaveStatus::DestinationExists));

    {
        std::ifstream input(destination, std::ios::binary);
        const std::string unchanged{std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{}};
        REQUIRE((unchanged == original));
    }

    auto saved = SaveProjectSceneToPath(project.Root(), destination, AuthoredScene(), true, mutations, files);
    REQUIRE((saved.HasValue()));
    REQUIRE((saved.Value().status == ProjectSceneDestinationSaveStatus::Saved));
}

TEST_CASE("Scene Destination Save Rejects Invalid Paths And Detects Races", "[unit][editor][persistence][save-as][conflict]") {
    TemporaryProject project;
    project.PrepareEmptyScene();
    const std::filesystem::path destination = project.Root() / "assets/scenes/copy.horo";

    NativeDurableFileSystem nativeFiles;
    ProjectMutationCoordinator nativeMutations(nativeFiles);
    REQUIRE(
        (SaveProjectSceneToPath(project.Root(), std::filesystem::path{"relative.horo"}, AuthoredScene(), true, nativeMutations, nativeFiles)
             .HasError()));
    REQUIRE((SaveProjectSceneToPath(project.Root(), project.Root() / "assets/scenes/copy.txt", AuthoredScene(), true, nativeMutations,
                                    nativeFiles)
                 .HasError()));
    REQUIRE((SaveProjectSceneToPath(project.Root(), project.Root().parent_path() / "outside.horo", AuthoredScene(), true, nativeMutations,
                                    nativeFiles)
                 .HasError()));

    const std::filesystem::path outsideDirectory = project.Root().parent_path() / (project.Root().filename().string() + "-outside");
    std::filesystem::create_directories(outsideDirectory);
    std::error_code symlinkError;
    const std::filesystem::path linkedDirectory = project.Root() / "assets/scenes/linked";
    std::filesystem::create_directory_symlink(outsideDirectory, linkedDirectory, symlinkError);
    if (!symlinkError) {
        REQUIRE(
            (SaveProjectSceneToPath(project.Root(), linkedDirectory / "escaped.horo", AuthoredScene(), true, nativeMutations, nativeFiles)
                 .HasError()));
    }
    std::error_code outsideCleanupError;
    std::filesystem::remove_all(outsideDirectory, outsideCleanupError);

    InterferingFileSystem interferingFiles(destination);
    ProjectMutationCoordinator interferingMutations(interferingFiles);
    auto conflict = SaveProjectSceneToPath(project.Root(), destination, AuthoredScene(), true, interferingMutations, interferingFiles);
    REQUIRE((conflict.HasValue()));
    REQUIRE((conflict.Value().status == ProjectSceneDestinationSaveStatus::Conflict));
    REQUIRE((!std::filesystem::exists(destination.string() + ".save.tmp")));
}

TEST_CASE("Scene Save Rechecks External Identity Immediately Before Replacement", "[unit][editor][persistence][conflict]") {
    TemporaryProject project;
    project.PrepareEmptyScene();

    auto expected = InspectProjectSceneFingerprint(project.Root(), project.ScenePath());
    REQUIRE((expected.HasValue()));
    InterferingFileSystem files(project.ScenePath());
    ProjectMutationCoordinator mutations(files);

    auto conflict = SaveProjectScene(project.Root(), project.ScenePath(), AuthoredScene(), expected.Value(), false, mutations, files);
    REQUIRE((conflict.HasValue()));
    REQUIRE((conflict.Value().status == ProjectSceneSaveStatus::Conflict));
    REQUIRE((!std::filesystem::exists(project.ScenePath().string() + ".save.tmp")));

    auto external = LoadProjectDefaultScene(project.Root());
    REQUIRE((external.HasValue()));
    REQUIRE((external.Value().has_value()));
    REQUIRE((external.Value()->objects.empty()));
}

TEST_CASE("Editor Scene save reload and recovery preserve authored Activated child references",
          "[unit][editor][persistence][scene-instances]") {
    TemporaryProject project;
    project.PrepareEmptyScene("{\"schemaVersion\":1,\"objects\":[]}\n");
    const auto asset = Assets::AssetId::Parse("00112233-4455-6677-8899-aabbccddeeff").Value();
    auto authored = AuthoredScene();
    authored.childScenes = {{{19}, asset}, {{4}, asset}};
    const auto found = SaveDefaultScene(project, authored);
    REQUIRE(found.HasValue());
    REQUIRE(found.Value().status == ProjectSceneSaveStatus::Saved);
    const auto loaded = LoadProjectDefaultScene(project.Root());
    REQUIRE(loaded.HasValue());
    REQUIRE(loaded.Value());
    CHECK(loaded.Value()->childScenes == authored.childScenes);
    std::ifstream input(project.ScenePath(), std::ios::binary);
    const std::string encoded{std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{}};
    CHECK(SceneSource::DecodeSceneSource(encoded).HasError());
    REQUIRE(SceneSource::DecodeSceneSourceWithChildReferences(encoded).HasValue());

    SceneDocument document;
    REQUIRE(document.LoadSaved(loaded.Value()->objects, loaded.Value()->prefabInstances, loaded.Value()->childScenes).HasValue());
    CHECK(document.Snapshot().childScenes == authored.childScenes);
    auto invalid = authored;
    invalid.childScenes.push_back(invalid.childScenes.front());
    CHECK(document.LoadSaved(invalid.objects, invalid.prefabInstances, invalid.childScenes).HasError());
    CHECK(document.Snapshot().childScenes == authored.childScenes);
    CHECK(SaveDefaultScene(project, invalid).HasError());
    CHECK(WriteRecoveryForTest(project, invalid).HasError());

    std::reverse(authored.childScenes.begin(), authored.childScenes.end());
    REQUIRE(WriteRecoveryForTest(project, authored).HasValue());
    const auto recovered = InspectProjectSceneRecovery(project.Root(), project.ScenePath());
    REQUIRE(recovered.HasValue());
    REQUIRE(recovered.Value());
    REQUIRE(
        document.LoadRecovered(recovered.Value()->objects, recovered.Value()->prefabInstances, recovered.Value()->childScenes).HasValue());
    CHECK(document.IsDirty());
    CHECK(document.Snapshot().childScenes == authored.childScenes);
    const auto unchanged = LoadProjectDefaultScene(project.Root());
    REQUIRE(unchanged.HasValue());
    REQUIRE(unchanged.Value());
    CHECK(unchanged.Value()->childScenes == loaded.Value()->childScenes);

    REQUIRE(document.LoadSaved({}, {}, {}).HasValue());
    CHECK(document.Snapshot().childScenes.empty());
}

TEST_CASE("Scene Recovery Round Trips Without Mutating Canonical Scene", "[unit][editor][persistence][recovery]") {
    TemporaryProject project;
    const std::string canonical = "{\"schemaVersion\":1,\"objects\":[]}\n";
    project.PrepareEmptyScene(canonical);

    NativeDurableFileSystem files;
    ProjectMutationCoordinator mutations(files);

    const SceneDocumentSnapshot authored = AuthoredScene();
    REQUIRE((WriteRecoveryForTest(project, authored).HasValue()));

    std::ifstream canonicalInput(project.ScenePath(), std::ios::binary);
    const std::string canonicalAfterAutosave{std::istreambuf_iterator<char>{canonicalInput}, std::istreambuf_iterator<char>{}};
    REQUIRE((canonicalAfterAutosave == canonical));
    REQUIRE((std::filesystem::exists(project.RecoveryPath())));

    auto inspected = InspectProjectSceneRecovery(project.Root(), project.ScenePath());
    REQUIRE((inspected.HasValue()));
    REQUIRE((inspected.Value().has_value()));
    REQUIRE((inspected.Value()->absoluteCanonicalPath == project.ScenePath()));
    REQUIRE((inspected.Value()->savedRevision == DocumentRevision{}));
    REQUIRE((inspected.Value()->savedState == DocumentStateId{1}));
    REQUIRE((inspected.Value()->recoveredRevision == authored.revision));
    REQUIRE((inspected.Value()->recoveredState == authored.state));
    CHECK_FALSE(inspected.Value()->approval);
    REQUIRE((inspected.Value()->objects.size() == authored.objects.size()));
    RequireSameSceneObject(inspected.Value()->objects.front(), authored.objects.front());

    SceneDocument restored;
    REQUIRE((restored.LoadRecovered(std::move(inspected.Value()->objects), std::move(inspected.Value()->prefabInstances)).HasValue()));
    REQUIRE((restored.PrefabInstances().size() == authored.prefabInstances.size()));
    REQUIRE((restored.IsDirty()));
    REQUIRE((restored.Objects().size() == authored.objects.size()));
    RequireSameSceneObject(restored.Objects().front(), authored.objects.front());

    REQUIRE((DiscardProjectSceneRecovery(project.Root(), mutations, files).HasValue()));
    REQUIRE((!std::filesystem::exists(project.RecoveryPath())));
    auto absent = InspectProjectSceneRecovery(project.Root(), project.ScenePath());
    REQUIRE((absent.HasValue()));
    REQUIRE((!absent.Value().has_value()));
}

TEST_CASE("Retiring a Scene checkpoint preserves another writer's newer recovery", "[unit][editor][persistence][recovery]") {
    TemporaryProject project;
    project.PrepareEmptyScene();
    NativeDurableFileSystem files;
    ProjectMutationCoordinator mutations(files);
    auto authored = AuthoredScene();
    const auto original = WriteProjectSceneRecovery(project.Root(), project.ScenePath(), authored, {}, {1}, mutations, files, std::nullopt);
    REQUIRE(original.HasValue());

    // Distinct editor sessions can reuse the same document revision and state IDs.
    authored.objects.front().name = "Newer recovery";
    const auto replacement =
        WriteProjectSceneRecovery(project.Root(), project.ScenePath(), authored, {}, {1}, mutations, files, std::nullopt);
    REQUIRE(replacement.HasValue());
    REQUIRE(DiscardProjectSceneRecovery(project.Root(), mutations, files, &original.Value()).HasValue());
    const auto inspected = InspectProjectSceneRecovery(project.Root(), project.ScenePath());
    REQUIRE(inspected.HasValue());
    REQUIRE(inspected.Value());
    CHECK(inspected.Value()->objects.front().name == authored.objects.front().name);

    REQUIRE(DiscardProjectSceneRecovery(project.Root(), mutations, files, &replacement.Value()).HasValue());
    CHECK_FALSE(std::filesystem::exists(project.RecoveryPath()));
    CHECK(DiscardProjectSceneRecovery(project.Root(), mutations, files, &replacement.Value()).HasValue());
}

TEST_CASE("Scene recovery validates redacted approval evidence separately from the Scene", "[unit][editor][persistence][recovery]") {
    TemporaryProject project;
    project.PrepareEmptyScene();
    NativeDurableFileSystem files;
    ProjectMutationCoordinator mutations(files);
    const SceneDocumentSnapshot authored = AuthoredScene();
    const SceneApprovalRecoveryReceipt approval{41, {authored.revision.value - 1}, authored.state, 1, true};
    auto stale = approval;
    ++stale.baseRevision.value;
    CHECK(WriteProjectSceneRecovery(project.Root(), project.ScenePath(), authored, {}, {1}, mutations, files, stale).HasError());
    CHECK_FALSE(std::filesystem::exists(project.RecoveryPath()));
    REQUIRE(WriteProjectSceneRecovery(project.Root(), project.ScenePath(), authored, {}, {1}, mutations, files, approval).HasValue());
    const auto original = InspectProjectSceneRecovery(project.Root(), project.ScenePath());
    REQUIRE(original.HasValue());
    REQUIRE(original.Value());
    CHECK(original.Value()->approval == approval);

    std::string raw;
    {
        std::ifstream input{project.RecoveryPath(), std::ios::binary};
        REQUIRE(input.good());
        raw.assign(std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{});
    }
    auto destination = project.ScenePath();
    std::string_view previous = "\"reviewId\": 41";
    std::string_view replacement = "\"reviewId\": 42";
    SECTION("changing the review identity invalidates the receipt") {}
    SECTION("changing the saved revision invalidates the receipt") {
        previous = "\"savedRevision\": 0";
        replacement = "\"savedRevision\": 1";
    }
    SECTION("moving the recovery to another Scene invalidates the receipt") {
        destination.replace_filename("other.horo");
        const auto previousName = project.ScenePath().filename().string();
        const auto found = raw.find(previousName, raw.find("\"canonicalPath\""));
        REQUIRE(found != std::string::npos);
        raw.replace(found, previousName.size(), destination.filename().string());
        previous = {};
    }
    if (!previous.empty()) {
        const auto found = raw.find(previous);
        REQUIRE(found != std::string::npos);
        raw.replace(found, previous.size(), replacement);
    }
    REQUIRE(static_cast<bool>(std::ofstream{project.RecoveryPath(), std::ios::binary | std::ios::trunc} << raw));
    const auto recovered = InspectProjectSceneRecovery(project.Root(), destination);
    REQUIRE(recovered.HasValue());
    REQUIRE(recovered.Value());
    CHECK_FALSE(recovered.Value()->approval);
    REQUIRE(recovered.Value()->objects.size() == authored.objects.size());
    RequireSameSceneObject(recovered.Value()->objects.front(), authored.objects.front());
}

TEST_CASE("An invalid recovery revision cannot replace an approved Scene checkpoint", "[unit][editor][persistence][recovery]") {
    TemporaryProject project;
    project.PrepareEmptyScene();
    NativeDurableFileSystem files;
    ProjectMutationCoordinator mutations(files);
    auto snapshot = AuthoredScene();
    const SceneApprovalRecoveryReceipt original{41, {snapshot.revision.value - 1}, snapshot.state, 1, true};
    REQUIRE(WriteProjectSceneRecovery(project.Root(), project.ScenePath(), snapshot, {}, {1}, mutations, files, original).HasValue());

    auto replacement = original;
    ++replacement.reviewId;
    DocumentRevision saved{};
    SECTION("the approval and snapshot both name an invalid state") {
        snapshot.state = {};
        replacement.committedState = {};
    }
    SECTION("the saved baseline has advanced beyond the approved edit") {
        saved = {snapshot.revision.value + 1};
    }
    CHECK(WriteProjectSceneRecovery(project.Root(), project.ScenePath(), snapshot, saved, {1}, mutations, files, replacement).HasError());

    const auto recovered = InspectProjectSceneRecovery(project.Root(), project.ScenePath());
    REQUIRE(recovered.HasValue());
    REQUIRE(recovered.Value());
    CHECK(recovered.Value()->approval == original);
    CHECK(recovered.Value()->recoveredState == original.committedState);
    CHECK(recovered.Value()->recoveredRevision == snapshot.revision);
}

TEST_CASE("An unrestorable Scene cannot replace an approved checkpoint", "[unit][editor][persistence][recovery]") {
    TemporaryProject project;
    project.PrepareEmptyScene();
    NativeDurableFileSystem files;
    ProjectMutationCoordinator mutations(files);
    auto snapshot = AuthoredScene();
    const SceneApprovalRecoveryReceipt approval{41, {snapshot.revision.value - 1}, snapshot.state, 1, true};
    const auto original = WriteProjectSceneRecovery(project.Root(), project.ScenePath(), snapshot, {}, {1}, mutations, files, approval);
    REQUIRE(original.HasValue());

    SECTION("a later autosave repeats an object identity") {
        snapshot.objects.push_back(snapshot.objects.front());
    }
    SECTION("a later autosave introduces a hierarchy cycle") {
        snapshot.objects.front().parent = snapshot.objects.front().id;
    }
    SECTION("a later autosave leaves a prefab parent outside the Scene") {
        REQUIRE_FALSE(snapshot.prefabInstances.empty());
        snapshot.prefabInstances.front().parent = SceneObjectId{};
    }
    ++snapshot.revision.value;
    ++snapshot.state.value;
    CHECK(WriteProjectSceneRecovery(project.Root(), project.ScenePath(), snapshot, {}, {1}, mutations, files).HasError());

    auto recovered = InspectProjectSceneRecovery(project.Root(), project.ScenePath());
    REQUIRE(recovered.HasValue());
    REQUIRE(recovered.Value());
    CHECK(recovered.Value()->approval == approval);
    SceneDocument restored;
    const auto &record = *recovered.Value();
    CHECK(restored.LoadRecovered(record.objects, record.prefabInstances, record.childScenes).HasValue());
    REQUIRE(DiscardProjectSceneRecovery(project.Root(), mutations, files, &original.Value()).HasValue());
    CHECK_FALSE(std::filesystem::exists(project.RecoveryPath()));
}

TEST_CASE("Scene recovery retains exact approval evidence after deleting the last object", "[unit][editor][persistence][recovery]") {
    TemporaryProject project;
    project.PrepareEmptyScene();
    NativeDurableFileSystem files;
    ProjectMutationCoordinator mutations(files);
    auto authored = AuthoredScene();
    authored.objects.clear();
    authored.prefabInstances.clear();
    SceneApprovalRecoveryReceipt approval{41, {authored.revision.value - 1}, authored.state, 1, false};
    auto overBudget = approval;
    overBudget.affectedObjects = SceneApprovalRecoveryReceipt::MaximumAffectedObjects + 1;
    CHECK(WriteProjectSceneRecovery(project.Root(), project.ScenePath(), authored, {}, {1}, mutations, files, overBudget).HasError());
    REQUIRE(WriteProjectSceneRecovery(project.Root(), project.ScenePath(), authored, {}, {1}, mutations, files, approval).HasValue());
    const auto recovered = InspectProjectSceneRecovery(project.Root(), project.ScenePath());
    REQUIRE(recovered.HasValue());
    REQUIRE(recovered.Value());
    CHECK(recovered.Value()->objects.empty());
    CHECK(recovered.Value()->approval == approval);
}

TEST_CASE("Scene Recovery Rejects Payload Whose Checksum No Longer Matches", "[unit][editor][persistence][recovery]") {
    TemporaryProject project;
    project.PrepareEmptyScene();

    const SceneDocumentSnapshot authored = AuthoredScene();
    REQUIRE((WriteRecoveryForTest(project, authored).HasValue()));

    std::ifstream input(project.RecoveryPath(), std::ios::binary);
    std::string corrupted{std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{}};
    const std::size_t name = corrupted.find("Persisted Box");
    REQUIRE((name != std::string::npos));
    corrupted.replace(name, std::string{"Persisted Box"}.size(), "Corrupted Box");
    {
        std::ofstream output(project.RecoveryPath(), std::ios::binary | std::ios::trunc);
        output << corrupted;
    }

    REQUIRE((InspectProjectSceneRecovery(project.Root(), project.ScenePath()).HasError()));
}

TEST_CASE("Scene Recovery Rejects Unsupported Record Versions", "[unit][editor][persistence][recovery]") {
    TemporaryProject project;
    project.PrepareEmptyScene();
    REQUIRE((WriteRecoveryForTest(project, AuthoredScene()).HasValue()));

    std::ifstream input(project.RecoveryPath(), std::ios::binary);
    std::string recovery{std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{}};
    const std::string supportedVersion = "\"recordVersion\": 1";
    const std::size_t versionPosition = recovery.find(supportedVersion);
    REQUIRE((versionPosition != std::string::npos));
    recovery.replace(versionPosition, supportedVersion.size(), "\"recordVersion\": 2");
    {
        std::ofstream output(project.RecoveryPath(), std::ios::binary | std::ios::trunc);
        output << recovery;
    }

    REQUIRE((InspectProjectSceneRecovery(project.Root(), project.ScenePath()).HasError()));
}

TEST_CASE("Failed Atomic Recovery Replace Leaves No Partial Recovery", "[unit][editor][persistence][recovery]") {
    TemporaryProject project;
    project.PrepareEmptyScene();

    ReplaceFailingFileSystem files;
    ProjectMutationCoordinator mutations(files);
    REQUIRE((WriteProjectSceneRecovery(project.Root(), project.ScenePath(), AuthoredScene(), DocumentRevision{}, DocumentStateId{1},
                                       mutations, files)
                 .HasError()));
    REQUIRE((!std::filesystem::exists(project.RecoveryPath())));
    REQUIRE((!std::filesystem::exists(project.RecoveryPath().string() + ".source-publication.tmp")));
}
