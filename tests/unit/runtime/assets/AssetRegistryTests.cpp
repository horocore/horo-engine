#include "Horo/Assets/AssetErrorDomain.h"
#include "Horo/Assets/AssetRegistry.h"

#include <algorithm>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <new>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

TEST_CASE("Asset error registration still publishes identity diagnostics", "[unit][runtime][assets]") {
    const auto domain = Horo::Assets::AssetErrorDomain();
    CHECK(domain.id.Value() == "horo.asset");
    for (const std::string_view code : {"asset.identity.invalid", "asset.type.invalid", "asset.import.provider_failed",
                                        "asset.cook.cooker_failed"}) {
        const auto descriptor = std::ranges::find_if(domain.descriptors, [code](const auto *entry) {
            return entry->code.Value() == code;
        });
        REQUIRE(descriptor != domain.descriptors.end());
        CHECK((*descriptor)->domain.Value() == domain.id.Value());
    }
}

TEST_CASE("Identity sidecar decoder is bounded and uses canonical registry rules without I/O", "[unit][assets][sidecar-decoder]") {
    using Horo::Assets::DecodeAssetIdentitySidecar;
    constexpr auto source = "Assets/navigation.horoasset";
    constexpr auto metadata =
        R"({"schemaVersion":1,"assetId":"10213243-5465-7687-98a9-bacbdcedfe0f","assetType":"core.navmesh.definition"})";
    const auto decoded = DecodeAssetIdentitySidecar(source, metadata);
    REQUIRE(decoded.HasValue());
    REQUIRE(decoded.Value().type.Value() == "core.navmesh.definition");
    REQUIRE(decoded.Value().sourcePath.String() == source);
    REQUIRE(decoded.Value().metadataPath.String() == std::string{source} + ".horo");
    REQUIRE(DecodeAssetIdentitySidecar("../escape.horoasset", metadata).HasError());
    REQUIRE(DecodeAssetIdentitySidecar(std::string(4092U, 'x'), metadata).HasError());
    REQUIRE(DecodeAssetIdentitySidecar(source, "{}").HasError());
    REQUIRE(DecodeAssetIdentitySidecar(source, "").HasError());
    REQUIRE(DecodeAssetIdentitySidecar(source, std::string(1024U * 1024U + 1U, 'x')).HasError());
    REQUIRE(
        DecodeAssetIdentitySidecar(
            source,
            R"({"schemaVersion":1,"schemaVersion":1,"assetId":"10213243-5465-7687-98a9-bacbdcedfe0f","assetType":"core.navmesh.definition"})")
            .HasError());
}

namespace {
    std::atomic<std::size_t> gAllocations{};

    void *Allocate(const std::size_t size) {
        gAllocations.fetch_add(1, std::memory_order_relaxed);
        if (void *memory = std::malloc(size))
            return memory;
        throw std::bad_alloc{};
    }
}  // namespace

void *operator new(const std::size_t size) {
    return Allocate(size);
}

void *operator new[](const std::size_t size) {
    return Allocate(size);
}

void operator delete(void *memory) noexcept {
    std::free(memory);
}

void operator delete[](void *memory) noexcept {
    std::free(memory);
}

void operator delete(void *memory, std::size_t) noexcept {
    std::free(memory);
}

void operator delete[](void *memory, std::size_t) noexcept {
    std::free(memory);
}

namespace {
    using namespace Horo;
    using namespace Horo::Assets;

    AssetId Id(const std::string_view value) {
        auto parsed = AssetId::Parse(value);
        REQUIRE((parsed.HasValue()));
        return parsed.Value();
    }

    AssetTypeId MeshType() {
        auto parsed = AssetTypeId::Parse("core.mesh");
        REQUIRE((parsed.HasValue()));
        return parsed.Value();
    }

    AssetTypeId PrefabType() {
        auto parsed = AssetTypeId::Parse("core.prefab");
        REQUIRE((parsed.HasValue()));
        return parsed.Value();
    }

    ProjectPath Path(const std::string_view value) {
        auto parsed = ProjectPath::Parse(value);
        REQUIRE((parsed.HasValue()));
        return parsed.Value();
    }

    AssetRecord Record(const AssetId id, const std::string_view source) {
        return {id, MeshType(), Path(source), Path(std::string{source} + ".horo")};
    }

    void Write(const std::filesystem::path &path, const std::string_view contents) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output << contents;
        REQUIRE((output.good()));
    }

    std::filesystem::path TemporaryProject() {
        static std::atomic<unsigned> sequence{};
        // Claim a process-independent root atomically; never erase another live CTest project's files.
        for (unsigned attempt = 0; attempt < 1024; ++attempt) {
            const auto root = std::filesystem::temp_directory_path() / ("horo-assets-registry-" + std::to_string(sequence.fetch_add(1)));
            if (!std::filesystem::create_directory(root))
                continue;
            std::filesystem::create_directories(root / ".horo");
            std::filesystem::create_directories(root / "assets/models");
            return root;
        }
        FAIL("Unable to claim an unused asset registry test root after 1024 attempts.");
        return {};
    }

    AssetRegistryBuildReport RebuildSingleDegradedAsset(AssetRegistry &registry, const std::filesystem::path &root) {
        auto rebuilt = RebuildAssetRegistry(registry, root, AssetRegistryOpenMode::ReadOnly);
        REQUIRE((rebuilt.HasValue()));
        REQUIRE((rebuilt.Value().status == AssetRegistryBuildStatus::Degraded));
        REQUIRE((rebuilt.Value().registeredAssets == 1));
        return std::move(rebuilt).Value();
    }

    TEST_CASE("Snapshot Publish Is Atomic Pinned And Allocation Free", "[unit][runtime][assets]") {
        AssetRegistry registry;
        const AssetId firstId = Id("00112233-4455-6677-8899-aabbccddeeff");
        auto first = registry.Publish({Record(firstId, "assets/models/first.obj")});
        REQUIRE((first.status == AssetRegistryBuildStatus::Complete));
        const AssetRegistrySnapshot pinned = registry.Snapshot();

        const std::size_t before = gAllocations.load(std::memory_order_relaxed);
        for (int iteration = 0; iteration < 1000; ++iteration) {
            REQUIRE((pinned.Find(firstId) != nullptr));
            REQUIRE((pinned.FindByPath("assets/models/first.obj") != nullptr));
        }
        REQUIRE((gAllocations.load(std::memory_order_relaxed) == before));

        const AssetId secondId = Id("11112233-4455-6677-8899-aabbccddeeff");
        auto second = registry.Publish({Record(secondId, "assets/models/second.obj")});
        REQUIRE((second.status == AssetRegistryBuildStatus::Complete));
        REQUIRE((pinned.Find(firstId) != nullptr));
        REQUIRE((registry.Snapshot().Find(firstId) == nullptr));

        const auto preserved = registry.Snapshot();
        auto duplicate = registry.Publish({Record(secondId, "assets/models/a.obj"), Record(secondId, "assets/models/b.obj")});
        REQUIRE((duplicate.status == AssetRegistryBuildStatus::Failed));
        REQUIRE((registry.Snapshot().Revision() == preserved.Revision()));
        auto collision = registry.Publish({Record(firstId, "assets/models/Thing.obj"), Record(secondId, "assets/models/thing.obj")});
        REQUIRE((collision.status == AssetRegistryBuildStatus::Failed));
        REQUIRE((registry.Snapshot().Revision() == preserved.Revision()));
        auto duplicatePath = registry.Publish({Record(firstId, "assets/models/same.obj"), Record(secondId, "assets/models/same.obj")});
        REQUIRE((duplicatePath.status == AssetRegistryBuildStatus::Failed));
        REQUIRE((registry.Snapshot().Revision() == preserved.Revision()));
    }

    TEST_CASE("Concurrent Readers Observe Complete Snapshots", "[unit][runtime][assets]") {
        AssetRegistry registry;
        const AssetId firstId = Id("00112233-4455-6677-8899-aabbccddeeff");
        const AssetId secondId = Id("11112233-4455-6677-8899-aabbccddeeff");
        REQUIRE((registry.Publish({Record(firstId, "assets/models/a.obj")}).status == AssetRegistryBuildStatus::Complete));
        std::atomic<bool> stop{};
        std::atomic<bool> invalid{};
        std::thread reader([&] {
            while (!stop.load(std::memory_order_acquire)) {
                const AssetRegistrySnapshot snapshot = registry.Snapshot();
                if (snapshot.Records().size() != 1 || (snapshot.Find(firstId) == nullptr && snapshot.Find(secondId) == nullptr))
                    invalid.store(true, std::memory_order_release);
            }
        });
        for (int index = 0; index < 500; ++index) {
            const bool first = index % 2 == 0;
            const auto published =
                registry.Publish({Record(first ? firstId : secondId, first ? "assets/models/a.obj" : "assets/models/b.obj")});
            REQUIRE((published.status == AssetRegistryBuildStatus::Complete));
        }
        stop.store(true, std::memory_order_release);
        reader.join();
        REQUIRE((!invalid.load(std::memory_order_acquire)));
    }

    TEST_CASE("Rebuild Classifies Invalid Assets And Preserves Moved Identity", "[unit][runtime][assets]") {
        const std::filesystem::path root = TemporaryProject();
        Write(root / "assets/models/good.obj", "mesh");
        Write(root / "assets/models/good.obj.horo",
              R"({"schemaVersion":1,"assetId":"00112233-4455-6677-8899-aabbccddeeff","assetType":"core.mesh"})");
        Write(root / "assets/models/untracked.obj", "mesh");
        Write(root / "assets/models/missing-id.obj", "mesh");
        Write(root / "assets/models/missing-id.obj.horo", R"({"schemaVersion":1,"assetType":"core.mesh"})");
        Write(root / "assets/models/invalid-id.obj", "mesh");
        Write(root / "assets/models/invalid-id.obj.horo", R"({"schemaVersion":1,"assetId":"invalid","assetType":"core.mesh"})");
        Write(root / "assets/models/malformed.obj", "mesh");
        Write(root / "assets/models/malformed.obj.horo", "{");
        Write(root / "assets/models/future.obj", "mesh");
        Write(root / "assets/models/future.obj.horo",
              R"({"schemaVersion":2,"assetId":"11112233-4455-6677-8899-aabbccddeeff","assetType":"core.mesh"})");
        Write(root / "assets/models/orphan.fbx.horo",
              R"({"schemaVersion":1,"assetId":"21112233-4455-6677-8899-aabbccddeeff","assetType":"core.mesh"})");
        std::error_code symlinkError;
        std::filesystem::create_symlink(root / "assets/models/good.obj", root / "assets/models/link.obj", symlinkError);

        AssetRegistry registry;
        const AssetRegistryBuildReport rebuilt = RebuildSingleDegradedAsset(registry, root);
        REQUIRE((!std::filesystem::exists(root / ".horo/asset_index.json")));
        std::vector<std::string> codes;
        for (const auto &diagnostic : rebuilt.diagnostics)
            codes.push_back(diagnostic.error.code.Value());
        REQUIRE((std::ranges::find(codes, "asset.registry.sidecar_missing") != codes.end()));
        REQUIRE((std::ranges::find(codes, "asset.registry.identity_missing") != codes.end()));
        REQUIRE((std::ranges::find(codes, "asset.registry.identity_invalid") != codes.end()));
        REQUIRE((std::ranges::find(codes, "asset.registry.sidecar_malformed") != codes.end()));
        REQUIRE((std::ranges::find(codes, "asset.registry.schema_unsupported") != codes.end()));
        REQUIRE((std::ranges::find(codes, "asset.registry.source_missing") != codes.end()));
        if (!symlinkError)
            REQUIRE((std::ranges::find(codes, "asset.registry.symlink_ambiguous") != codes.end()));

        AssetRegistry deterministicRegistry;
        auto deterministic = RebuildAssetRegistry(deterministicRegistry, root, AssetRegistryOpenMode::ReadOnly);
        REQUIRE((deterministic.HasValue()));
        std::vector<std::string> repeatedCodes;
        for (const auto &diagnostic : deterministic.Value().diagnostics)
            repeatedCodes.push_back(diagnostic.error.code.Value());
        REQUIRE((repeatedCodes == codes));

        std::filesystem::rename(root / "assets/models/good.obj", root / "assets/models/moved.obj");
        std::filesystem::rename(root / "assets/models/good.obj.horo", root / "assets/models/moved.obj.horo");
        auto moved = RebuildAssetRegistry(registry, root, AssetRegistryOpenMode::Edit);
        REQUIRE((moved.HasValue()));
        const AssetId stable = Id("00112233-4455-6677-8899-aabbccddeeff");
        REQUIRE((registry.Snapshot().Find(stable) != nullptr));
        REQUIRE((registry.Snapshot().Find(stable)->sourcePath.String() == "assets/models/moved.obj"));
        REQUIRE((std::filesystem::exists(root / ".horo/asset_index.json")));

        Write(root / ".horo/asset_index.json", "{");
        AssetRegistry fallback;
        auto loaded = LoadAssetRegistry(fallback, root, AssetRegistryOpenMode::ReadOnly);
        REQUIRE((loaded.HasValue()));
        REQUIRE((loaded.Value().status == AssetRegistryBuildStatus::Degraded));
        REQUIRE((loaded.Value().diagnostics.front().error.code.Value() == "asset.registry.index_malformed"));
        REQUIRE((fallback.Snapshot().Find(stable) != nullptr));
        std::filesystem::remove_all(root);
    }

    TEST_CASE("Prepared Candidate Does Not Publish Until Owner Install", "[unit][runtime][assets]") {
        const std::filesystem::path root = TemporaryProject();
        Write(root / "assets/models/prepared.obj", "mesh");
        Write(root / "assets/models/prepared.obj.horo",
              R"({"schemaVersion":1,"assetId":"00112233-4455-6677-8899-aabbccddeeff","assetType":"core.mesh"})");
        AssetRegistry authoritative;
        const AssetRegistryRevision before = authoritative.Snapshot().Revision();
        auto prepared = PrepareAssetRegistryCandidate(root);
        REQUIRE((prepared.HasValue()));
        REQUIRE((authoritative.Snapshot().Revision() == before));
        const auto published = authoritative.Publish(std::move(prepared).Value());
        REQUIRE((published.status == AssetRegistryBuildStatus::Complete));
        REQUIRE((authoritative.Snapshot().Records().size() == 1));
        std::filesystem::remove_all(root);
    }

    TEST_CASE("Prefab Registry Enforces Typed Sidecars And Preserves Identity Across Moves", "[unit][runtime][assets][prefab]") {
        const std::filesystem::path root = TemporaryProject();
        Write(root / "assets/prefabs/player.prefab", R"({"projectVersion":"0.1.0"})");
        Write(root / "assets/prefabs/player.prefab.horo",
              R"({"schemaVersion":1,"assetId":"00112233-4455-6677-8899-aabbccddeeff","assetType":"core.prefab"})");
        Write(root / "assets/prefabs/missing.prefab", R"({"projectVersion":"0.1.0"})");
        Write(root / "assets/prefabs/wrong.prefab", R"({"projectVersion":"0.1.0"})");
        Write(root / "assets/prefabs/wrong.prefab.horo",
              R"({"schemaVersion":1,"assetId":"11112233-4455-6677-8899-aabbccddeeff","assetType":"core.mesh"})");
        Write(root / "assets/models/not-prefab.obj", "mesh");
        Write(root / "assets/models/not-prefab.obj.horo",
              R"({"schemaVersion":1,"assetId":"21112233-4455-6677-8899-aabbccddeeff","assetType":"core.prefab"})");

        AssetRegistry registry;
        const AssetRegistryBuildReport rebuilt = RebuildSingleDegradedAsset(registry, root);
        REQUIRE((std::ranges::count(rebuilt.diagnostics, "asset.registry.type_mismatch", [](const AssetRegistryDiagnostic &diagnostic) {
            return diagnostic.error.code.Value();
        }) == 2));
        REQUIRE((std::ranges::count(rebuilt.diagnostics, "asset.registry.sidecar_missing", [](const AssetRegistryDiagnostic &diagnostic) {
            return diagnostic.error.code.Value();
        }) == 1));

        const AssetId prefabId = Id("00112233-4455-6677-8899-aabbccddeeff");
        const AssetRegistrySnapshot beforeMoveSnapshot = registry.Snapshot();
        const AssetRecord *beforeMove = beforeMoveSnapshot.Find(prefabId);
        REQUIRE((beforeMove != nullptr));
        REQUIRE((beforeMove->type == PrefabType()));
        REQUIRE((beforeMove->sourcePath.String() == "assets/prefabs/player.prefab"));
        REQUIRE((beforeMove->metadataPath.String() == "assets/prefabs/player.prefab.horo"));

        std::filesystem::create_directories(root / "assets/templates");
        std::filesystem::rename(root / "assets/prefabs/player.prefab", root / "assets/templates/hero.prefab");
        std::filesystem::rename(root / "assets/prefabs/player.prefab.horo", root / "assets/templates/hero.prefab.horo");
        auto moved = RebuildAssetRegistry(registry, root, AssetRegistryOpenMode::ReadOnly);
        REQUIRE((moved.HasValue()));
        const AssetRegistrySnapshot afterMoveSnapshot = registry.Snapshot();
        const AssetRecord *afterMove = afterMoveSnapshot.Find(prefabId);
        REQUIRE((afterMove != nullptr));
        REQUIRE((afterMove->type == PrefabType()));
        REQUIRE((afterMove->sourcePath.String() == "assets/templates/hero.prefab"));
        REQUIRE((afterMove->metadataPath.String() == "assets/templates/hero.prefab.horo"));
        REQUIRE((afterMoveSnapshot.FindByPath("assets/prefabs/player.prefab") == nullptr));
        REQUIRE((beforeMoveSnapshot.Find(prefabId)->sourcePath.String() == "assets/prefabs/player.prefab"));
        std::filesystem::remove_all(root);
    }

    TEST_CASE("Prefab Registry Rejects Duplicate Sidecar Identities", "[unit][runtime][assets][prefab]") {
        const std::filesystem::path root = TemporaryProject();
        constexpr std::string_view sidecar =
            R"({"schemaVersion":1,"assetId":"00112233-4455-6677-8899-aabbccddeeff","assetType":"core.prefab"})";
        Write(root / "assets/prefabs/first.prefab", "{}");
        Write(root / "assets/prefabs/first.prefab.horo", sidecar);

        AssetRegistry registry;
        auto initial = RebuildAssetRegistry(registry, root, AssetRegistryOpenMode::ReadOnly);
        REQUIRE((initial.HasValue()));
        REQUIRE((initial.Value().status == AssetRegistryBuildStatus::Complete));
        const AssetRegistryRevision before = registry.Snapshot().Revision();

        Write(root / "assets/prefabs/second.prefab", "{}");
        Write(root / "assets/prefabs/second.prefab.horo", sidecar);

        auto rebuilt = RebuildAssetRegistry(registry, root, AssetRegistryOpenMode::ReadOnly);
        REQUIRE((rebuilt.HasValue()));
        REQUIRE((rebuilt.Value().status == AssetRegistryBuildStatus::Failed));
        REQUIRE((rebuilt.Value().registeredAssets == 1));
        REQUIRE((registry.Snapshot().Revision() == before));
        REQUIRE((registry.Snapshot().Find(Id("00112233-4455-6677-8899-aabbccddeeff")) != nullptr));
        REQUIRE((std::ranges::any_of(rebuilt.Value().diagnostics, [](const AssetRegistryDiagnostic &diagnostic) {
            return diagnostic.error.code.Value() == "asset.registry.duplicate_id";
        })));
        std::filesystem::remove_all(root);
    }

    TEST_CASE("Prefab Registry Handles Case Folded Extensions And Malformed Sidecars", "[unit][runtime][assets][prefab]") {
        const std::filesystem::path root = TemporaryProject();
        Write(root / "assets/prefabs/upper.PREFAB", "{}");
        Write(root / "assets/prefabs/upper.PREFAB.horo",
              R"({"schemaVersion":1,"assetId":"00112233-4455-6677-8899-aabbccddeeff","assetType":"core.prefab"})");
        Write(root / "assets/prefabs/malformed.prefab", "{}");
        Write(root / "assets/prefabs/malformed.prefab.horo", "{");

        AssetRegistry registry;
        const AssetRegistryBuildReport rebuilt = RebuildSingleDegradedAsset(registry, root);
        REQUIRE((registry.Snapshot().Find(Id("00112233-4455-6677-8899-aabbccddeeff")) != nullptr));
        REQUIRE((std::ranges::any_of(rebuilt.diagnostics, [](const AssetRegistryDiagnostic &diagnostic) {
            return diagnostic.error.code.Value() == "asset.registry.sidecar_malformed";
        })));
        std::filesystem::remove_all(root);
    }

    TEST_CASE("Derived Index Enforces Prefab Source Type", "[unit][runtime][assets][prefab]") {
        const std::filesystem::path root = TemporaryProject();
        const std::filesystem::path index = root / ".horo/asset_index.json";
        Write(
            index,
            R"({"schemaVersion":1,"assets":[{"assetId":"00112233-4455-6677-8899-aabbccddeeff","assetType":"core.prefab","sourcePath":"assets/prefabs/player.prefab","metadataPath":"assets/prefabs/player.prefab.horo"}]})");
        auto valid = AssetIndexStore::Load(index);
        REQUIRE((valid.HasValue()));
        REQUIRE((valid.Value().size() == 1));
        REQUIRE((valid.Value().front().type == PrefabType()));

        Write(index, std::string{R"({"schemaVersion":1,"assets":[]})"} + '\0' + "{}");
        const auto trailing = AssetIndexStore::Load(index);
        REQUIRE(trailing.HasError());
        CHECK(trailing.ErrorValue().code.Value() == "asset.registry.index_malformed");

        Write(
            index,
            R"({"schemaVersion":1,"assets":[{"assetId":"00112233-4455-6677-8899-aabbccddeeff","assetType":"core.mesh","sourcePath":"assets/prefabs/player.prefab","metadataPath":"assets/prefabs/player.prefab.horo"}]})");
        auto mismatch = AssetIndexStore::Load(index);
        REQUIRE((mismatch.HasError()));
        REQUIRE((mismatch.ErrorValue().code.Value() == "asset.registry.type_mismatch"));

        Write(
            index,
            R"({"schemaVersion":1,"assets":[{"assetId":"00112233-4455-6677-8899-aabbccddeeff","assetType":"core.prefab","sourcePath":"assets/prefabs/first.prefab","metadataPath":"assets/prefabs/first.prefab.horo"},{"assetId":"00112233-4455-6677-8899-aabbccddeeff","assetType":"core.prefab","sourcePath":"assets/prefabs/second.prefab","metadataPath":"assets/prefabs/second.prefab.horo"}]})");
        auto duplicate = AssetIndexStore::Load(index);
        REQUIRE((duplicate.HasError()));
        REQUIRE((duplicate.ErrorValue().code.Value() == "asset.registry.duplicate_id"));

        AssetRegistry registry;
        auto programmaticMismatch =
            registry.Publish({AssetRecord{Id("11112233-4455-6677-8899-aabbccddeeff"), MeshType(), Path("assets/prefabs/wrong.prefab"),
                                          Path("assets/prefabs/wrong.prefab.horo")}});
        REQUIRE((programmaticMismatch.status == AssetRegistryBuildStatus::Failed));
        REQUIRE((std::ranges::any_of(programmaticMismatch.diagnostics, [](const AssetRegistryDiagnostic &diagnostic) {
            return diagnostic.error.code.Value() == "asset.registry.type_mismatch";
        })));
        std::filesystem::remove_all(root);
    }

    TEST_CASE("Runtime UI style source and sidecar classify as one actual registry asset", "[unit][assets][ui-style]") {
        const auto root = TemporaryProject();
        const auto source = root / "assets" / std::filesystem::path{u8"tema_日本 style.uistyle"};
        Write(source, "{}");
        Write(std::filesystem::path{source}.concat(".horo"),
              R"({"schemaVersion":1,"assetId":"10213243-5465-7687-98a9-bacbdcedfe0f","assetType":"core.ui_style"})");
        AssetRegistry registry;
        const auto rebuilt = RebuildAssetRegistry(registry, root, AssetRegistryOpenMode::ReadOnly);
        REQUIRE(rebuilt.HasValue());
        CHECK(rebuilt.Value().status == AssetRegistryBuildStatus::Complete);
        CHECK(rebuilt.Value().registeredAssets == 1);
        CHECK(rebuilt.Value().diagnostics.empty());
        const auto snapshot = registry.Snapshot();
        const auto *record = snapshot.Find(Id("10213243-5465-7687-98a9-bacbdcedfe0f"));
        REQUIRE(record != nullptr);
        CHECK(record->type.Value() == "core.ui_style");
        CHECK(record->metadataPath.String() == record->sourcePath.String() + ".horo");
        std::filesystem::remove_all(root);
    }
}  // namespace
