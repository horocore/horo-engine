#include "Horo/Prefab/PrefabErrors.h"
#include "Horo/Prefab/PrefabTemplateProvider.h"
#include "NativeCacheFiles.h"
#include "PrefabSceneCookHostFixture.h"

#include <algorithm>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <stdexcept>
#include <thread>

namespace {
    using namespace Horo;
    using namespace Horo::Application;
    using namespace Horo::Assets;
    using namespace Horo::Assets::ServiceTestSupport;
    using namespace Horo::Application::PrefabCookTestSupport;

    /** @brief Exercises complete, unavailable and cyclic source dependency declarations through the real host. */
    class DependencyCooker final : public ICookerStrategy {
    public:
        std::optional<std::vector<AssetId>> dependencies;
        std::shared_ptr<std::atomic<unsigned>> calls;
        std::optional<AssetId> dependencySource;
        bool throwDeclaration{};

        DependencyCooker(std::optional<std::vector<AssetId>> values, std::shared_ptr<std::atomic<unsigned>> counter)
            : dependencies(std::move(values)), calls(std::move(counter)) {}

        Result<std::optional<std::vector<AssetId>>> InputDependencies(const CookSourceView &source,
                                                                      const CancellationToken &) const override {
            if (throwDeclaration)
                throw std::runtime_error("test dependency provider");
            if (dependencySource && source.id != *dependencySource)
                return Result<std::optional<std::vector<AssetId>>>::Success(std::vector<AssetId>{});
            return Result<std::optional<std::vector<AssetId>>>::Success(dependencies);
        }

        Result<CookOutputSink> Cook(const CookSourceView &, const CancellationToken &) const override {
            ++*calls;
            return Result<CookOutputSink>::Success({{1}, {}, {}});
        }
    };

    /** @brief Reads actual published envelope bytes without treating a cache directory as authority. */
    Result<AssetCookArtifact> GenerationArtifact(const AssetCookGeneration &generation, const AssetId id) {
        auto inventory = ReadCookGenerationContents(Horo::NativeDurableFileSystem{}, generation, 1024U * 1024U);
        if (inventory.HasError())
            return Result<AssetCookArtifact>::Failure(inventory.ErrorValue());
        for (const auto &bytes : inventory.Value().artifacts) {
            auto artifact = DecodeCookedArtifact(bytes);
            if (artifact.HasError())
                return artifact;
            if (artifact.Value().id == id)
                return artifact;
        }
        return Result<AssetCookArtifact>::Failure(MakeError(PrefabSceneCookErrors::Invalid));
    }

    /** @brief Reads logical template data and verifies its dependency against the same target's published manifest. */
    Prefab::CookedPrefabData PublishedTemplateData(const AssetCookGeneration &generation, const AssetCookArtifact &artifact,
                                                   const AssetId dependency) {
        const auto inventory = ReadCookGenerationContents(NativeDurableFileSystem{}, generation, 1024U * 1024U);
        REQUIRE(inventory.HasValue());
        const auto resource = std::ranges::find(inventory.Value().entries, dependency, &AssetCookManifestEntry::assetId);
        REQUIRE(resource != inventory.Value().entries.end());
        CHECK(artifact.target == generation.target);
        const auto profile = Prefab::PrefabLimitProfile::Create({}).Value();
        const auto decoded = Prefab::CookedPrefab::Parse(std::as_bytes(std::span{artifact.payload}), artifact.id, profile);
        REQUIRE(decoded.HasValue());
        auto data = decoded.Value().Data();
        REQUIRE(data.dependencies.size() == 1);
        CHECK(data.dependencies.front().asset.id == dependency);
        CHECK(data.dependencies.front().asset.expectedType == resource->assetType);
        CHECK(data.dependencies.front().artifactDigest == resource->artifactHash);
        return data;
    }

    /** @brief Produces another structurally valid template while retaining the original requested source/cache identity. */
    void ReplaceTemplatePayload(AssetCookArtifact &artifact) {
        const auto limits = Prefab::PrefabLimitProfile::Create({}).Value();
        auto decoded = Prefab::CookedPrefab::Parse(std::as_bytes(std::span{artifact.payload}), artifact.id, limits);
        REQUIRE(decoded.HasValue());
        auto data = decoded.Value().Data();
        data.entities[1].localTransform.translation.y = 99;
        auto replacement = Prefab::CookedPrefab::Create(std::move(data), limits);
        REQUIRE(replacement.HasValue());
        artifact.payload.clear();
        for (const auto byte : replacement.Value().Bytes())
            artifact.payload.push_back(std::to_integer<std::uint8_t>(byte));
    }

    /** @brief Loads complete host-produced envelopes from one immutable generation through the asynchronous runtime path. */
    struct GenerationProvider final {
        FilesystemAssetProvider bytes;
        AssetLoadService loads;
        Runtime::RuntimeSceneService scenes;
        Prefab::PrefabTemplateProvider provider;

        GenerationProvider(HostFixture &fixture, const AssetCookGeneration &generation)
            : bytes(generation.generationRoot), loads(fixture.jobs, bytes), scenes(fixture.registry, loads),
              provider(fixture.registry, loads, scenes, Prefab::PrefabLimitProfile::Create({}).Value()) {
            REQUIRE(scenes.Startup({}).HasValue());
            Runtime::SceneDefinitionBuilder builder{{7}, {1}};
            auto definition = std::move(builder).Build();
            REQUIRE(definition.HasValue());
            REQUIRE(scenes.QueuePreparation(std::move(definition).Value()).HasValue());
            REQUIRE(scenes.OnPhase(Runtime::RuntimePhase::CommitDeferredLifecycleChanges, {1, {}, 0.0, 0, {}, false, {}}).HasValue());
            REQUIRE(provider.Startup({}).HasValue());
        }

        Result<Prefab::PrefabTemplateLease> Load(const Prefab::PrefabTemplateLoadRequest &request) {
            auto loading = provider.LoadAsync(request);
            REQUIRE(loading.HasValue());
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
            while (loading.Value().State() == Prefab::PrefabTemplateLoadState::Loading && std::chrono::steady_clock::now() < deadline) {
                if (auto advanced = provider.Advance(); advanced.HasError())
                    FAIL(advanced.ErrorValue().message);
                std::this_thread::yield();
            }
            REQUIRE(loading.Value().State() != Prefab::PrefabTemplateLoadState::Loading);
            return provider.TakeResult(loading.Value());
        }

        Prefab::PrefabTemplateLease RequireLease(const Prefab::PrefabTemplateLoadRequest &request) {
            auto result = Load(request);
            REQUIRE(result.HasValue());
            return std::move(result).Value();
        }
    };

    /** @brief Resolves both expected hashes from the selected generation independently of cache and source paths. */
    struct SelectedTemplate final {
        AssetCookGeneration generation;
        Prefab::PrefabTemplateLoadRequest root;
        Sha256Digest mesh;
    };

    SelectedTemplate ReadSelectedTemplate(const HostFixture &fixture) {
        auto selected = ResolveCurrentCookGeneration(NativeDurableFileSystem{}, fixture.cooked.path);
        REQUIRE(selected.HasValue());
        const auto inventory = ReadCookGenerationContents(NativeDurableFileSystem{}, selected.Value(), 1024U * 1024U);
        REQUIRE(inventory.HasValue());
        const auto &entries = inventory.Value().entries;
        const auto root = std::ranges::find(entries, fixture.prefabId, &AssetCookManifestEntry::assetId);
        const auto mesh = std::ranges::find(entries, TestMeshRecord().id, &AssetCookManifestEntry::assetId);
        REQUIRE(root != entries.end());
        REQUIRE(mesh != entries.end());
        return {std::move(selected).Value(), {fixture.prefabId, root->artifactHash, fixture.request.assets.target}, mesh->artifactHash};
    }
}  // namespace

TEST_CASE("Host publishes dynamic templates resources and expanded scenes once and loads the generation provider",
          "[native][prefab-cook][host][template]") {
    HostFixture fixture;
    fixture.WritePrefab(4, {TestMeshRecord().id});
    fixture.request.runtimePrefabRoots = {fixture.prefabId};
    auto files = std::make_shared<HostPublicationFiles>();
    fixture.request.assets.publicationFiles = files;
    const auto first = fixture.Cook();
    REQUIRE(first.HasValue());
    CHECK(first.Value().generation.artifactCount == 3);
    CHECK(files->observed);
    CHECK(files->selectorWrites == 1);
    const auto artifact = GenerationArtifact(first.Value().generation, fixture.prefabId);
    REQUIRE(artifact.HasValue());
    auto cooked = Prefab::CookedPrefab::Parse(std::as_bytes(std::span{artifact.Value().payload}), fixture.prefabId,
                                              Prefab::PrefabLimitProfile::Create({}).Value());
    REQUIRE(cooked.HasValue());
    REQUIRE(cooked.Value().Data().dependencies.size() == 1);
    const auto inventory = ReadCookGenerationContents(Horo::NativeDurableFileSystem{}, first.Value().generation, 1024U * 1024U);
    REQUIRE(inventory.HasValue());
    const auto resource = std::ranges::find(inventory.Value().entries, TestMeshRecord().id, &AssetCookManifestEntry::assetId);
    REQUIRE(resource != inventory.Value().entries.end());
    CHECK(cooked.Value().Data().dependencies[0].artifactDigest == resource->artifactHash);
    const auto root = std::ranges::find(inventory.Value().entries, fixture.prefabId, &AssetCookManifestEntry::assetId);
    REQUIRE(root != inventory.Value().entries.end());
    {
        GenerationProvider runtime{fixture, first.Value().generation};
        const auto lease = runtime.RequireLease({fixture.prefabId, root->artifactHash, fixture.request.assets.target});
        CHECK(lease.Template()->GetObjectCount() == 2);
        CHECK(lease.Dependencies().size() == 1);
        runtime.provider.Shutdown();
        CHECK(lease.Template()->Data().entities[1].localTransform.translation.y == 4);
    }
    const auto repeated = fixture.Cook();
    REQUIRE(repeated.HasValue());
    CHECK(repeated.Value().cacheHits == 3);
    CHECK(repeated.Value().generation.manifestDigest == first.Value().generation.manifestDigest);
}

TEST_CASE("Dynamic root selection is canonical and excludes unselected templates under the same registry revision",
          "[native][prefab-cook][host][template]") {
    HostFixture fixture;
    const auto other = fixture.AddSpawnableRoot();
    const auto revision = fixture.registry.Snapshot().Revision();
    fixture.request.runtimePrefabRoots = {other, fixture.prefabId};
    const auto first = fixture.Cook();
    REQUIRE(first.HasValue());
    CHECK(first.Value().generation.artifactCount == 4);
    std::ranges::reverse(fixture.request.runtimePrefabRoots);
    const auto reordered = fixture.Cook();
    REQUIRE(reordered.HasValue());
    CHECK(reordered.Value().cacheHits == 4);
    CHECK(reordered.Value().generation.manifestDigest == first.Value().generation.manifestDigest);
    fixture.request.runtimePrefabRoots = {other};
    const auto selected = fixture.Cook();
    REQUIRE(selected.HasValue());
    CHECK(selected.Value().generation.artifactCount == 3);
    CHECK(GenerationArtifact(selected.Value().generation, fixture.prefabId).HasError());
    CHECK(GenerationArtifact(selected.Value().generation, other).HasValue());
    CHECK(fixture.registry.Snapshot().Revision() == revision);
}

TEST_CASE("Invalid dynamic root selection preserves the current complete generation", "[native][prefab-cook][host][template]") {
    HostFixture fixture;
    fixture.request.runtimePrefabRoots = {fixture.prefabId};
    const auto first = fixture.Cook();
    REQUIRE(first.HasValue());
    SECTION("duplicate") {
        fixture.request.runtimePrefabRoots.push_back(fixture.prefabId);
    }
    SECTION("missing") {
        fixture.request.runtimePrefabRoots = {Id("00000000-0000-0000-0000-000000000099")};
    }
    SECTION("wrong type") {
        fixture.request.runtimePrefabRoots = {TestMeshRecord().id};
    }
    SECTION("too many roots") {
        fixture.request.runtimePrefabRoots.assign(fixture.request.assets.limits.maximumAssets + 1, fixture.prefabId);
    }
    REQUIRE(fixture.Cook().HasError());
    fixture.AssertRetained(first.Value().generation);
}

TEST_CASE("Host flattens nested and variant source closure without publishing source-only templates",
          "[native][prefab-cook][host][template][composition]") {
    HostFixture fixture;
    const auto base = fixture.AddSpawnableRoot();
    const auto limits = Prefab::PrefabLimitProfile::Create({}).Value();
    const auto baseDocument = Prefab::PrefabDocument::Create({.projectVersion = fixture.version,
                                                              .assetId = base,
                                                              .objects = {{.localId = {0}, .name = "Second root"}}},
                                                             limits);
    REQUIRE(baseDocument.HasValue());
    const auto canonical = baseDocument.Value().SerializeCanonical().Value();
    const Prefab::PrefabSourceRevision revision{fixture.version, ComputeSha256(std::as_bytes(std::span{canonical}))};
    Prefab::PrefabDocumentData root{.projectVersion = fixture.version,
                                    .assetId = fixture.prefabId,
                                    .objects = {{.localId = {0}, .name = "Dynamic root"}},
                                    .referencedAssets = {base}};
    std::size_t count{};
    SECTION("nested") {
        root.composition =
            Prefab::PrefabComposition{.nestedPlacements = {{.placementLocalId = {7},
                                                            .sourcePrefab = Prefab::PrefabAssetReference::Create(base).Value(),
                                                            .authoredAgainst = revision}}};
        count = 2;
    }
    SECTION("variant") {
        root.objects.clear();
        root.composition = Prefab::PrefabComposition{.variantParent = Prefab::PrefabAssetReference::Create(base).Value(),
                                                     .variantAuthoredAgainst = revision};
        count = 1;
    }
    const auto document = Prefab::PrefabDocument::Create(root, limits);
    REQUIRE(document.HasValue());
    fixture.WriteText("assets/hierarchy.prefab", document.Value().SerializeCanonical().Value());
    fixture.request.runtimePrefabRoots = {fixture.prefabId};
    const auto cooked = fixture.Cook();
    REQUIRE(cooked.HasValue());
    CHECK(cooked.Value().generation.artifactCount == 3);
    CHECK(GenerationArtifact(cooked.Value().generation, base).HasError());
    const auto artifact = GenerationArtifact(cooked.Value().generation, fixture.prefabId);
    REQUIRE(artifact.HasValue());
    const auto prefab = Prefab::CookedPrefab::Parse(std::as_bytes(std::span{artifact.Value().payload}), fixture.prefabId, limits);
    REQUIRE(prefab.HasValue());
    CHECK(prefab.Value().GetObjectCount() == count);
    CHECK(prefab.Value().Data().entities.back().provenance.sourceAsset == base);
    CHECK(prefab.Value().Data().dependencies.empty());

    auto changedBase = baseDocument.Value().Data();
    changedBase.objects.front().localTransform.translation.x = 3.0F;
    const auto updatedBase = Prefab::PrefabDocument::Create(std::move(changedBase), limits);
    REQUIRE(updatedBase.HasValue());
    const auto updatedCanonical = updatedBase.Value().SerializeCanonical();
    REQUIRE(updatedCanonical.HasValue());
    fixture.WriteText("assets/second.prefab", updatedCanonical.Value());
    REQUIRE(fixture.Cook().HasError());
    fixture.AssertRetained(cooked.Value().generation);

    const Prefab::PrefabSourceRevision updatedRevision{fixture.version, ComputeSha256(std::as_bytes(std::span{updatedCanonical.Value()}))};
    if (root.composition->variantParent)
        root.composition->variantAuthoredAgainst = updatedRevision;
    else
        root.composition->nestedPlacements.front().authoredAgainst = updatedRevision;
    const auto rebased = Prefab::PrefabDocument::Create(std::move(root), limits);
    REQUIRE(rebased.HasValue());
    fixture.WriteText("assets/hierarchy.prefab", rebased.Value().SerializeCanonical().Value());
    const auto recooked = fixture.Cook();
    REQUIRE(recooked.HasValue());
    CHECK(recooked.Value().cacheHits == 1);
    for (const auto id : {fixture.prefabId, fixture.sceneId}) {
        const auto before = GenerationArtifact(cooked.Value().generation, id);
        const auto after = GenerationArtifact(recooked.Value().generation, id);
        REQUIRE(before.HasValue());
        REQUIRE(after.HasValue());
        CHECK(before.Value().cacheKeyDigest != after.Value().cacheKeyDigest);
        CHECK(before.Value().payload != after.Value().payload);
    }
}

TEST_CASE("Dynamic prefab reload isolates live resources across selector rollback and successful retry",
          "[native][prefab-cook][host][template][lifetime]") {
    HostFixture fixture;
    fixture.WritePrefab(4, {TestMeshRecord().id});
    fixture.request.runtimePrefabRoots = {fixture.prefabId};
    auto host = fixture.MakeHost();
    REQUIRE(host.Cook(fixture.request).HasValue());
    const auto first = ReadSelectedTemplate(fixture);
    GenerationProvider previous{fixture, first.generation};
    auto original = previous.RequireLease(first.root);
    REQUIRE(original.Dependencies().size() == 1);

    fixture.WritePrefab(8, {TestMeshRecord().id});
    WriteFile(fixture.project.sourceFile, std::array<std::uint8_t, 3>{7, 8, 9});
    auto files = std::make_shared<HostPublicationFiles>();
    files->failReplacement = true;
    fixture.request.assets.publicationFiles = files;
    REQUIRE(host.Cook(fixture.request).HasError());
    REQUIRE(files->observed);
    fixture.AssertRetained(first.generation);
    CHECK(previous.provider.ValidateAdmission(original).HasValue());

    files->failReplacement = false;
    REQUIRE(host.Cook(fixture.request).HasValue());
    const auto next = ReadSelectedTemplate(fixture);
    REQUIRE(next.root.artifactDigest != first.root.artifactDigest);
    REQUIRE(next.mesh != first.mesh);
    GenerationProvider replacement{fixture, next.generation};
    const auto stale = replacement.Load(first.root);
    REQUIRE(stale.HasError());
    CHECK(stale.ErrorValue().code.Value() == Prefab::PrefabErrors::CorruptedPayload.code.Value());
    CHECK(replacement.provider.PayloadSnapshot().retainedPayloadBytes == 0);
    CHECK(replacement.provider.ValidateAdmission(original).HasError());
    auto updated = replacement.RequireLease(next.root);
    REQUIRE(updated.Dependencies().size() == 1);
    CHECK(updated.RegistryRevision() == original.RegistryRevision());

    previous.provider.Shutdown();
    replacement.provider.Shutdown();
    CHECK(original.Template()->Data().entities.at(1).localTransform.translation.y == 4);
    CHECK(updated.Template()->Data().entities.at(1).localTransform.translation.y == 8);
    CHECK(original.Artifact().Digest() == first.root.artifactDigest);
    CHECK(updated.Artifact().Digest() == next.root.artifactDigest);
    CHECK(original.Dependencies().front().artifact.Digest() == first.mesh);
    CHECK(updated.Dependencies().front().artifact.Digest() == next.mesh);
    original = {};
    CHECK(previous.provider.PayloadSnapshot().retainedPayloadBytes == 0);
    CHECK(replacement.provider.PayloadSnapshot().retainedPayloadBytes > 0);
    updated = {};
    CHECK(replacement.provider.PayloadSnapshot().retainedPayloadBytes == 0);
}

TEST_CASE("Dynamic template cache binds actual changed resource envelopes without a registry replacement",
          "[native][prefab-cook][host][template]") {
    HostFixture fixture;
    fixture.WritePrefab(4, {TestMeshRecord().id});
    fixture.request.runtimePrefabRoots = {fixture.prefabId};
    const auto revision = fixture.registry.Snapshot().Revision();
    const auto first = fixture.Cook();
    REQUIRE(first.HasValue());
    const auto oldArtifact = GenerationArtifact(first.Value().generation, fixture.prefabId);
    REQUIRE(oldArtifact.HasValue());
    WriteFile(fixture.project.sourceFile, std::array<std::uint8_t, 3>{7, 8, 9});
    const auto changed = fixture.Cook();
    REQUIRE(changed.HasValue());
    CHECK(changed.Value().cacheHits == 0);
    const auto newArtifact = GenerationArtifact(changed.Value().generation, fixture.prefabId);
    REQUIRE(newArtifact.HasValue());
    CHECK(oldArtifact.Value().payloadDigest != newArtifact.Value().payloadDigest);
    CHECK(oldArtifact.Value().sourceDigest == newArtifact.Value().sourceDigest);
    CHECK(oldArtifact.Value().cacheKeyDigest != newArtifact.Value().cacheKeyDigest);
    CHECK(fixture.registry.Snapshot().Revision() == revision);
}

TEST_CASE("Host prefab cook preserves portable semantics across targets and profile changes",
          "[native][prefab-cook][host][template][target]") {
    HostFixture fixture;
    const auto runtimeRoot = fixture.AddSpawnableRoot();
    const auto dependency = TestMeshRecord().id;
    const auto type = Gameplay::ComponentTypeId::Parse("game.tests.portable_data").Value();
    Gameplay::ComponentRegistry schemas;
    REQUIRE(schemas.Register({.typeId = type, .schemaVersion = 1, .displayName = "Portable data", .category = "Tests"}).HasValue());
    REQUIRE(schemas.Freeze().HasValue());
    const auto captured = PrefabCookSchemaContext::Capture(schemas, {});
    REQUIRE(captured.HasValue());
    fixture.request.schemas = captured.Value();
    fixture.request.runtimePrefabRoots = {runtimeRoot};

    Prefab::PrefabObjectNode root{.localId = {0}, .name = "Portable root"};
    root.components.push_back({.instance = Prefab::PrefabComponentInstanceId::Create(1).Value(),
                               .component = {.typeId = type, .schemaVersion = 1, .payload = {std::byte{'{'}, std::byte{'}'}}}});
    const Prefab::PrefabObjectNode child{.localId = {2},
                                         .parentLocalId = Prefab::LocalObjectId{0},
                                         .localTransform = {.translation = {2, 4, 8}}};
    const auto document = Prefab::PrefabDocument::Create({.projectVersion = fixture.version,
                                                          .assetId = runtimeRoot,
                                                          .objects = {root, child},
                                                          .referencedAssets = {dependency}},
                                                         Prefab::PrefabLimitProfile::Create({}).Value());
    REQUIRE(document.HasValue());
    fixture.WriteText("assets/second.prefab", document.Value().SerializeCanonical().Value());

    const auto headless = fixture.request.assets.target;
    const auto desktop = Target("desktop-opengl");
    CookerCatalog catalog;
    REQUIRE(catalog
                .Register({.contributionId = "test.mesh",
                           .assetType = Type("core.mesh"),
                           .targets = {headless, desktop},
                           .strategy = std::make_shared<const SettingsCooker>(1)})
                .HasValue());
    const auto sealed = catalog.Publish();
    REQUIRE(sealed.HasValue());
    PrefabSceneCookHost host{fixture.jobs, sealed.Value(), fixture.registry, fixture.inspector, fixture.mutations, fixture.migrations};

    const auto first = host.Cook(fixture.request);
    REQUIRE(first.HasValue());
    const auto firstArtifact = GenerationArtifact(first.Value().generation, runtimeRoot);
    REQUIRE(firstArtifact.HasValue());
    auto firstData = PublishedTemplateData(first.Value().generation, firstArtifact.Value(), dependency);
    REQUIRE(firstData.entities.size() == 2);
    REQUIRE(firstData.entities.front().members.size() == 1);
    CHECK(std::get<Prefab::RawComponentPayload>(firstData.entities.front().members.front()).component.typeId == type);
    CHECK(firstData.entities.back().parent == Prefab::CookedPrefabEntitySlot{0});

    TempDir desktopOutput;
    fixture.request.assets.target = desktop;
    fixture.request.assets.cookedRoot = desktopOutput.path;
    const auto second = host.Cook(fixture.request);
    REQUIRE(second.HasValue());
    CHECK(second.Value().cacheHits == 0);
    CHECK(second.Value().generation.artifactCount == first.Value().generation.artifactCount);
    const auto secondArtifact = GenerationArtifact(second.Value().generation, runtimeRoot);
    REQUIRE(secondArtifact.HasValue());
    CHECK(secondArtifact.Value().sourceDigest == firstArtifact.Value().sourceDigest);
    CHECK(secondArtifact.Value().cacheKeyDigest != firstArtifact.Value().cacheKeyDigest);
    const auto secondData = PublishedTemplateData(second.Value().generation, secondArtifact.Value(), dependency);
    CHECK(firstData.dependencies.front().artifactDigest != secondData.dependencies.front().artifactDigest);
    firstData.dependencies.front().artifactDigest = secondData.dependencies.front().artifactDigest;
    CHECK(firstData == secondData);
    const auto repeated = host.Cook(fixture.request);
    REQUIRE(repeated.HasValue());
    CHECK(repeated.Value().cacheHits == second.Value().generation.artifactCount);

    fixture.request.prefabPolicy.maximumObjectCount = 4;
    const auto changedProfile = host.Cook(fixture.request);
    REQUIRE(changedProfile.HasValue());
    const auto profiledArtifact = GenerationArtifact(changedProfile.Value().generation, runtimeRoot);
    REQUIRE(profiledArtifact.HasValue());
    CHECK(profiledArtifact.Value().cacheKeyDigest != secondArtifact.Value().cacheKeyDigest);
    const auto profiledData = PublishedTemplateData(changedProfile.Value().generation, profiledArtifact.Value(), dependency);
    auto secondSemantics = secondData;
    secondSemantics.dependencies.front().artifactDigest = profiledData.dependencies.front().artifactDigest;
    CHECK(secondSemantics == profiledData);
    fixture.AssertRetained(first.Value().generation);

    const auto unsupported = Target("desktop-vulkan");
    fixture.request.assets.target = unsupported;
    const auto rejected = host.Cook(fixture.request);
    REQUIRE(rejected.HasError());
    CHECK(rejected.ErrorValue().code.Value() == Prefab::PrefabErrors::DependencyUnavailable.code.Value());
    CHECK(rejected.ErrorValue().message.find(unsupported.Value()) != std::string::npos);
    CHECK(rejected.ErrorValue().message.find(TestMeshRecord().type.Value()) != std::string::npos);
    const auto retained = ResolveCurrentCookGeneration(NativeDurableFileSystem{}, desktopOutput.path);
    REQUIRE(retained.HasValue());
    CHECK(retained.Value().target == desktop);
    CHECK(retained.Value().manifestDigest == changedProfile.Value().generation.manifestDigest);
}

TEST_CASE("A host retarget during publication admission applies to the next prefab cook only",
          "[native][prefab-cook][host][template][target]") {
    HostFixture fixture;
    fixture.request.runtimePrefabRoots = {fixture.prefabId};
    auto host = fixture.MakeHost();
    const auto warm = host.Cook(fixture.request);
    REQUIRE(warm.HasValue());

    auto &assets = fixture.request.assets;
    const auto nextPublication = assets.newPublicationOperationId;
    const auto nextTarget = Target("desktop-vulkan");
    assets.newPublicationOperationId = [&] {
        assets.target = nextTarget;
        fixture.request.runtimePrefabRoots.clear();
        return nextPublication();
    };
    const auto selected = host.Cook(fixture.request);
    REQUIRE(selected.HasValue());
    CHECK(selected.Value().generation.target == warm.Value().generation.target);
    CHECK(selected.Value().generation.manifestDigest == warm.Value().generation.manifestDigest);
    CHECK(selected.Value().cacheHits == warm.Value().generation.artifactCount);
    CHECK(assets.target == nextTarget);
    CHECK(fixture.request.runtimePrefabRoots.empty());

    assets.newPublicationOperationId = nextPublication;
    CHECK(host.Cook(fixture.request).HasError());
    fixture.AssertRetained(selected.Value().generation);
}

TEST_CASE("An empty prefab cook target cannot start a publication attempt or displace a warm generation",
          "[native][prefab-cook][host][template][target]") {
    HostFixture fixture;
    fixture.request.runtimePrefabRoots = {fixture.prefabId};
    auto host = fixture.MakeHost();
    const auto first = host.Cook(fixture.request);
    REQUIRE(first.HasValue());

    auto &assets = fixture.request.assets;
    const auto target = assets.target;
    const auto nextPublication = assets.newPublicationOperationId;
    unsigned attempts{};
    assets.newPublicationOperationId = [&] {
        ++attempts;
        return nextPublication();
    };
    assets.target = {};
    const auto rejected = host.Cook(fixture.request);
    REQUIRE(rejected.HasError());
    CHECK(rejected.ErrorValue().code.Value() == AssetCookTargetErrors::Invalid.code.Value());
    CHECK(attempts == 0);
    fixture.AssertRetained(first.Value().generation);

    assets.target = target;
    const auto retry = host.Cook(fixture.request);
    REQUIRE(retry.HasValue());
    CHECK(retry.Value().cacheHits == first.Value().generation.artifactCount);
    CHECK(retry.Value().generation.manifestDigest == first.Value().generation.manifestDigest);
}

TEST_CASE("Dynamic template keys bind changed resource cooker settings with identical source and registry inputs",
          "[native][prefab-cook][host][template][cache]") {
    HostFixture fixture;
    fixture.WritePrefab(4, {TestMeshRecord().id});
    fixture.request.runtimePrefabRoots = {fixture.prefabId};
    const auto revision = fixture.registry.Snapshot().Revision();
    const auto first = fixture.Cook();
    REQUIRE(first.HasValue());
    const auto oldArtifact = GenerationArtifact(first.Value().generation, fixture.prefabId);
    REQUIRE(oldArtifact.HasValue());
    const auto changed = fixture.MakeHost(2).Cook(fixture.request);
    REQUIRE(changed.HasValue());
    const auto newArtifact = GenerationArtifact(changed.Value().generation, fixture.prefabId);
    REQUIRE(newArtifact.HasValue());
    CHECK(oldArtifact.Value().sourceDigest == newArtifact.Value().sourceDigest);
    CHECK(oldArtifact.Value().cacheKeyDigest != newArtifact.Value().cacheKeyDigest);
    CHECK(oldArtifact.Value().payloadDigest != newArtifact.Value().payloadDigest);
    CHECK(fixture.registry.Snapshot().Revision() == revision);
}

TEST_CASE("Dynamic candidate failures retain the prior generation at the common selector fence", "[native][prefab-cook][host][template]") {
    HostFixture fixture;
    fixture.request.runtimePrefabRoots = {fixture.prefabId};
    const auto first = fixture.Cook();
    REQUIRE(first.HasValue());
    fixture.WritePrefab(8);
    auto files = std::make_shared<HostPublicationFiles>();
    CancellationSource cancelled;
    SECTION("cancelled after candidate staging") {
        files->staged = [&cancelled] {
            cancelled.RequestCancellation();
        };
    }
    SECTION("source drift after staging") {
        files->staged = [&fixture] {
            fixture.WritePrefab(9);
        };
    }
    SECTION("selector replacement failure") {
        files->failReplacement = true;
    }
    fixture.request.assets.publicationFiles = files;
    REQUIRE(fixture.Cook(cancelled.Token()).HasError());
    CHECK(files->observed);
    fixture.AssertRetained(first.Value().generation);
}

TEST_CASE("Dynamic cache admission rejects corrupt and valid but different HPFB payloads under the requested key",
          "[native][prefab-cook][host][template][cache]") {
    HostFixture fixture;
    fixture.request.runtimePrefabRoots = {fixture.prefabId};
    const auto first = fixture.Cook();
    REQUIRE(first.HasValue());
    auto original = GenerationArtifact(first.Value().generation, fixture.prefabId);
    REQUIRE(original.HasValue());
    auto poisoned = std::move(original).Value();
    SECTION("HPFB integrity differs despite a valid outer envelope") {
        std::as_writable_bytes(std::span{poisoned.payload}).back() ^= std::byte{1};
    }
    SECTION("another valid template is not the expected output") {
        ReplaceTemplatePayload(poisoned);
    }
    poisoned.payloadDigest = ComputeSha256(std::as_bytes(std::span{poisoned.payload}));
    const auto envelope = EncodeCookedArtifact(poisoned);
    REQUIRE(envelope.HasValue());
    TempDir poisonedCache;
    const auto poisonedFiles = Horo::TestSupport::NativeCacheFiles(poisonedCache.path);
    AssetCookCache cache{*poisonedFiles};
    REQUIRE(cache.Store({poisoned.cacheKeyDigest}, envelope.Value(), {}).HasValue());
    fixture.request.assets.cacheFiles = poisonedFiles;
    REQUIRE(fixture.Cook().HasError());
    fixture.AssertRetained(first.Value().generation);
}

TEST_CASE("Dynamic host captures required portable schemas and rejects their absence without replacing the generation",
          "[native][prefab-cook][host][template][schema]") {
    HostFixture fixture;
    const auto type = Gameplay::ComponentTypeId::Parse("game.tests.data").Value();
    Gameplay::ComponentRegistry components;
    REQUIRE(components.Register({.typeId = type, .schemaVersion = 1, .displayName = "Data", .category = "Tests"}).HasValue());
    REQUIRE(components.Freeze().HasValue());
    auto schemas = PrefabCookSchemaContext::Capture(components, {});
    REQUIRE(schemas.HasValue());
    fixture.request.schemas = schemas.Value();
    fixture.request.runtimePrefabRoots = {fixture.prefabId};
    Prefab::PrefabObjectNode root{.localId = {0}, .name = "Portable root"};
    root.components.push_back({.instance = Prefab::PrefabComponentInstanceId::Create(1).Value(),
                               .component = {.typeId = type, .schemaVersion = 1, .payload = {std::byte{'{'}, std::byte{'}'}}}});
    auto document = Prefab::PrefabDocument::Create({.projectVersion = fixture.version, .assetId = fixture.prefabId, .objects = {root}},
                                                   Prefab::PrefabLimitProfile::Create({}).Value());
    REQUIRE(document.HasValue());
    fixture.WriteText("assets/hierarchy.prefab", document.Value().SerializeCanonical().Value());
    // Static scene projection uses a plain prefab; portable members belong to the selected runtime template.
    const auto staticPrefab = fixture.AddSpawnableRoot();
    const std::vector<SceneSource::ScenePrefabInstance> placements{
        {.instanceId = Prefab::PrefabInstanceId::Create(7).Value(),
         .sourcePrefab = Prefab::PrefabAssetReference::Create(staticPrefab).Value()}};
    fixture.WriteText("assets/level.scene", SceneSource::EncodeSceneSource({{}, placements}));
    const auto first = fixture.Cook();
    REQUIRE(first.HasValue());
    const auto artifact = GenerationArtifact(first.Value().generation, fixture.prefabId);
    REQUIRE(artifact.HasValue());
    const auto cooked = Prefab::CookedPrefab::Parse(std::as_bytes(std::span{artifact.Value().payload}), fixture.prefabId,
                                                    Prefab::PrefabLimitProfile::Create({}).Value());
    REQUIRE(cooked.HasValue());
    CHECK(std::get<Prefab::RawComponentPayload>(cooked.Value().Data().entities[0].members[0]).component.typeId == type);
    Gameplay::ComponentRegistry changedRegistry;
    REQUIRE(changedRegistry
                .Register({.typeId = type,
                           .schemaVersion = 1,
                           .displayName = "Data",
                           .category = "Tests",
                           .properties = {{Gameplay::ComponentPropertyId::Parse("optional").Value(), "Optional",
                                           Gameplay::ComponentPropertyKind::String, false}}})
                .HasValue());
    REQUIRE(changedRegistry.Freeze().HasValue());
    const auto changedSchemas = PrefabCookSchemaContext::Capture(changedRegistry, {});
    REQUIRE(changedSchemas.HasValue());
    fixture.request.schemas = changedSchemas.Value();
    const auto changed = fixture.Cook();
    REQUIRE(changed.HasValue());
    CHECK(changed.Value().cacheHits == 2);  // Resource and scene do not consume this component schema.
    const auto changedArtifact = GenerationArtifact(changed.Value().generation, fixture.prefabId);
    REQUIRE(changedArtifact.HasValue());
    CHECK(changedArtifact.Value().cacheKeyDigest != artifact.Value().cacheKeyDigest);
    fixture.request.schemas.reset();
    REQUIRE(fixture.Cook().HasError());
    fixture.AssertRetained(changed.Value().generation);
}

TEST_CASE("Dynamic template payload ceilings accept the exact encoded boundary and reject the next byte",
          "[native][prefab-cook][host][template][limits]") {
    HostFixture fixture;
    fixture.request.runtimePrefabRoots = {fixture.prefabId};
    const auto first = fixture.Cook();
    REQUIRE(first.HasValue());
    const auto artifact = GenerationArtifact(first.Value().generation, fixture.prefabId);
    REQUIRE(artifact.HasValue());
    fixture.request.prefabPolicy.maximumCookedPayloadBytes = artifact.Value().payload.size() - Prefab::CookedPrefabHeaderBytes;
    const auto exact = fixture.Cook();
    REQUIRE(exact.HasValue());
    --fixture.request.prefabPolicy.maximumCookedPayloadBytes;
    REQUIRE(fixture.Cook().HasError());
    fixture.AssertRetained(exact.Value().generation);
}

TEST_CASE("Dependency local cook keys retain unrelated template scene and resource hits", "[native][prefab-cook][host][closure-key]") {
    HostFixture fixture;
    const auto unrelated = fixture.AddSpawnableRoot();
    fixture.request.runtimePrefabRoots = {fixture.prefabId, unrelated};
    const auto first = fixture.Cook();
    REQUIRE(first.HasValue());
    fixture.WritePrefab(19);
    const auto changed = fixture.Cook();
    REQUIRE(changed.HasValue());
    CHECK(changed.Value().cacheHits == 2);  // Independent template and resource.
    for (const auto id : {unrelated, TestMeshRecord().id}) {
        const auto before = GenerationArtifact(first.Value().generation, id);
        const auto after = GenerationArtifact(changed.Value().generation, id);
        REQUIRE(before.HasValue());
        REQUIRE(after.HasValue());
        CHECK(before.Value().cacheKeyDigest == after.Value().cacheKeyDigest);
        CHECK(before.Value().payload == after.Value().payload);
    }
    for (const auto id : {fixture.prefabId, fixture.sceneId}) {
        const auto before = GenerationArtifact(first.Value().generation, id);
        const auto after = GenerationArtifact(changed.Value().generation, id);
        REQUIRE(before.HasValue());
        REQUIRE(after.HasValue());
        CHECK(before.Value().cacheKeyDigest != after.Value().cacheKeyDigest);
        CHECK(before.Value().payload != after.Value().payload);
    }
    fixture.request.runtimePrefabRoots = {fixture.prefabId};
    const auto reduced = fixture.Cook();
    REQUIRE(reduced.HasValue());
    CHECK(reduced.Value().cacheHits == 3);
    fixture.request.runtimePrefabRoots = {unrelated, fixture.prefabId};
    const auto restored = fixture.Cook();
    REQUIRE(restored.HasValue());
    CHECK(restored.Value().cacheHits == 4);
}

TEST_CASE("Unreferenced source and unused schema changes preserve semantic cook keys", "[native][prefab-cook][host][closure-key]") {
    HostFixture fixture;
    const auto unused = fixture.AddSpawnableRoot();
    fixture.request.runtimePrefabRoots = {fixture.prefabId};
    const auto first = fixture.Cook();
    REQUIRE(first.HasValue());
    auto document = Prefab::PrefabDocument::Create({.projectVersion = fixture.version,
                                                    .assetId = unused,
                                                    .objects = {{.localId = {0},
                                                                 .name = "Unrelated changed object",
                                                                 .localTransform = {.translation = {0, 7, 0}}}}},
                                                   Prefab::PrefabLimitProfile::Create({}).Value());
    REQUIRE(document.HasValue());
    fixture.WriteText("assets/second.prefab", document.Value().SerializeCanonical().Value());
    Gameplay::ComponentRegistry components;
    REQUIRE(components
                .Register({.typeId = Gameplay::ComponentTypeId::Parse("game.unused.schema").Value(),
                           .schemaVersion = 1,
                           .displayName = "Unused",
                           .category = "Tests"})
                .HasValue());
    REQUIRE(components.Freeze().HasValue());
    const auto schemas = PrefabCookSchemaContext::Capture(components, {});
    REQUIRE(schemas.HasValue());
    fixture.request.schemas = schemas.Value();
    const auto changed = fixture.Cook();
    REQUIRE(changed.HasValue());
    CHECK(changed.Value().cacheHits == 3);
    CHECK(first.Value().generation.manifestDigest == changed.Value().generation.manifestDigest);
    const auto revision = fixture.registry.Snapshot().Revision();
    fixture.PublishRegistry();  // Publication counters are freshness evidence, never content identity.
    CHECK(fixture.registry.Snapshot().Revision() != revision);
    const auto republished = fixture.Cook();
    REQUIRE(republished.HasValue());
    CHECK(republished.Value().cacheHits == 3);
}

TEST_CASE("Incomplete missing and cyclic resource closures fail before output and retain the prior generation",
          "[native][prefab-cook][host][closure-key]") {
    HostFixture fixture;
    const auto first = fixture.Cook();
    REQUIRE(first.HasValue());
    auto calls = std::make_shared<std::atomic<unsigned>>(0);
    std::optional<std::vector<AssetId>> dependencies;
    SECTION("undeclared producer") {
        dependencies = std::nullopt;
    }
    SECTION("missing dependency") {
        dependencies = std::vector{Id("00000000-0000-0000-0000-000000000099")};
    }
    SECTION("cyclic dependency") {
        dependencies = std::vector{TestMeshRecord().id};
    }
    CookerCatalog catalog;
    REQUIRE(catalog
                .Register({"test.dependency",
                           Type("core.mesh"),
                           {fixture.request.assets.target},
                           std::make_shared<const DependencyCooker>(dependencies, calls)})
                .HasValue());
    const auto published = catalog.Publish();
    REQUIRE(published.HasValue());
    PrefabSceneCookHost host{fixture.jobs, published.Value(), fixture.registry, fixture.inspector, fixture.mutations, fixture.migrations};
    const auto rejected = host.Cook(fixture.request);
    REQUIRE(rejected.HasError());
    CHECK(calls->load() == 0);
    fixture.AssertRetained(first.Value().generation);
}

TEST_CASE("Transitive resource source changes invalidate only their dependent cook branch", "[native][prefab-cook][host][closure-key]") {
    HostFixture fixture;
    const auto unrelated = fixture.AddSpawnableRoot();
    const auto second = AddSecondMesh(fixture.project);
    auto records = std::vector<AssetRecord>{fixture.registry.Snapshot().Records().begin(), fixture.registry.Snapshot().Records().end()};
    records.push_back(second);
    REQUIRE(fixture.registry.Publish(std::move(records)).status == AssetRegistryBuildStatus::Complete);
    fixture.WritePrefab(4, {TestMeshRecord().id});
    fixture.request.runtimePrefabRoots = {fixture.prefabId, unrelated};
    auto calls = std::make_shared<std::atomic<unsigned>>(0);
    auto strategy = std::make_shared<DependencyCooker>(std::vector{second.id}, calls);
    strategy->dependencySource = TestMeshRecord().id;
    CookerCatalog catalog;
    REQUIRE(catalog.Register({"test.transitive", Type("core.mesh"), {fixture.request.assets.target}, strategy}).HasValue());
    const auto published = catalog.Publish();
    REQUIRE(published.HasValue());
    PrefabSceneCookHost host{fixture.jobs, published.Value(), fixture.registry, fixture.inspector, fixture.mutations, fixture.migrations};
    const auto first = host.Cook(fixture.request);
    REQUIRE(first.HasValue());
    WriteFile(fixture.project.assetsDir / "second_mesh.fbx", std::array<std::uint8_t, 2>{8, 9});
    const auto changed = host.Cook(fixture.request);
    REQUIRE(changed.HasValue());
    CHECK(changed.Value().cacheHits == 1);
    for (const auto id : {TestMeshRecord().id, second.id, fixture.prefabId, fixture.sceneId}) {
        const auto before = GenerationArtifact(first.Value().generation, id);
        const auto after = GenerationArtifact(changed.Value().generation, id);
        REQUIRE(before.HasValue());
        REQUIRE(after.HasValue());
        CHECK(before.Value().cacheKeyDigest != after.Value().cacheKeyDigest);
    }
    const auto before = GenerationArtifact(first.Value().generation, unrelated);
    const auto after = GenerationArtifact(changed.Value().generation, unrelated);
    REQUIRE(before.HasValue());
    REQUIRE(after.HasValue());
    CHECK(before.Value().cacheKeyDigest == after.Value().cacheKeyDigest);
    auto throwing = std::make_shared<DependencyCooker>(std::vector<AssetId>{}, calls);
    throwing->throwDeclaration = true;
    CookerCatalog failedCatalog;
    REQUIRE(failedCatalog.Register({"test.throwing", Type("core.mesh"), {fixture.request.assets.target}, throwing}).HasValue());
    const auto failedPublished = failedCatalog.Publish();
    REQUIRE(failedPublished.HasValue());
    PrefabSceneCookHost failing{fixture.jobs,      failedPublished.Value(), fixture.registry,
                                fixture.inspector, fixture.mutations,       fixture.migrations};
    REQUIRE(failing.Cook(fixture.request).HasError());
    fixture.AssertRetained(changed.Value().generation);
}
