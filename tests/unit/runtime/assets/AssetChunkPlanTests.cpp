#include "AllocationProbe.h"
#include "Horo/Assets/AssetChunkPlan.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <string>
#include <vector>

using namespace Horo::Assets;

namespace {
    AssetChunkId Chunk(const char *text) {
        auto parsed = AssetChunkId::Parse(text);
        REQUIRE(parsed.HasValue());
        return std::move(parsed).Value();
    }

    AssetId Asset(const char *text) {
        auto parsed = AssetId::Parse(text);
        REQUIRE(parsed.HasValue());
        return std::move(parsed).Value();
    }

    AssetChunkDefinition Definition(const char *name, const char *asset, const AssetChunkKind kind = AssetChunkKind::Base) {
        return AssetChunkDefinition{.id = Chunk(name), .kind = kind, .assets = {Asset(asset)}};
    }
}  // namespace

TEST_CASE("Release chunk plan canonicalizes independent input order", "[assets][release]") {
    auto later = Definition("world", "00000000-0000-0000-0000-000000000002", AssetChunkKind::Optional);
    later.dependencies.push_back(Chunk("core"));
    auto earlier = Definition("core", "00000000-0000-0000-0000-000000000001");
    const std::array input{later, earlier};

    auto result = AssetChunkPlan::Create(input);
    REQUIRE(result.HasValue());
    REQUIRE(result.Value().Chunks().size() == 2U);
    CHECK(result.Value().Chunks()[0].id.Value() == "core");
    CHECK(result.Value().Chunks()[1].id.Value() == "world");
    CHECK(result.Value().Chunks()[1].dependencies[0].Value() == "core");
}

TEST_CASE("Release chunk plan rejects ambiguous or missing membership", "[assets][release]") {
    const auto first = Definition("core", "00000000-0000-0000-0000-000000000001");
    auto duplicateAsset = Definition("other", "00000000-0000-0000-0000-000000000001");
    CHECK(AssetChunkPlan::Create(std::array{first, duplicateAsset}).HasError());

    duplicateAsset.assets[0] = Asset("00000000-0000-0000-0000-000000000002");
    duplicateAsset.dependencies.push_back(Chunk("missing"));
    CHECK(AssetChunkPlan::Create(std::array{first, duplicateAsset}).HasError());
}

TEST_CASE("Release chunk plan rejects cycles and self dependencies", "[assets][release]") {
    auto first = Definition("a", "00000000-0000-0000-0000-000000000001");
    auto second = Definition("b", "00000000-0000-0000-0000-000000000002");
    first.dependencies.push_back(Chunk("b"));
    second.dependencies.push_back(Chunk("a"));
    CHECK(AssetChunkPlan::Create(std::array{first, second}).HasError());

    first.dependencies[0] = Chunk("a");
    CHECK(AssetChunkPlan::Create(std::array{first, second}).HasError());
}

TEST_CASE("Release chunk plan resolves shared dependencies before dependents", "[assets][release]") {
    auto core = Definition("core", "00000000-0000-0000-0000-000000000001");
    auto audio = Definition("audio", "00000000-0000-0000-0000-000000000002");
    auto world = Definition("world", "00000000-0000-0000-0000-000000000003");
    auto dlc = Definition("dlc", "00000000-0000-0000-0000-000000000004", AssetChunkKind::Optional);
    world.dependencies = {Chunk("core"), Chunk("audio")};
    dlc.dependencies = {Chunk("world")};
    CHECK(AssetChunkPlan::Create(std::array{dlc, world, audio, core}).HasValue());

    audio.dependencies = {Chunk("dlc")};
    CHECK(AssetChunkPlan::Create(std::array{dlc, world, audio, core}).HasError());
}

TEST_CASE("DLC chunks require exact base compatibility evidence", "[assets][release]") {
    auto dlc = Definition("dlc", "00000000-0000-0000-0000-000000000001", AssetChunkKind::Dlc);
    CHECK(AssetChunkPlan::Create(std::array{dlc}).HasError());

    Horo::Sha256Digest base{};
    base.bytes[0] = 1U;
    dlc.requiredBaseManifest = base;
    CHECK(AssetChunkPlan::Create(std::array{dlc}).HasValue());
    dlc.kind = AssetChunkKind::Base;
    CHECK(AssetChunkPlan::Create(std::array{dlc}).HasError());
}

TEST_CASE("Release chunk plan enforces finite bounds", "[assets][release]") {
    const auto core = Definition("core", "00000000-0000-0000-0000-000000000001");
    CHECK(AssetChunkPlan::Create(std::array{core}, {.maximumChunks = 1U, .maximumAssets = 1U}).HasValue());
    CHECK(AssetChunkPlan::Create(std::array{core}, {.maximumChunks = 1U, .maximumAssets = 0U}).HasError());
    CHECK(AssetChunkPlan::Create(std::array{core}, {.maximumChunks = 0U, .maximumAssets = 1U}).HasError());
}

TEST_CASE("Release plan rejects oversized membership before copying nested inputs", "[assets][release][allocation]") {
    const auto core = Definition("core", "00000000-0000-0000-0000-000000000001");
    auto extra = Definition("extra", "00000000-0000-0000-0000-000000000002", AssetChunkKind::Optional);
    constexpr std::size_t count = 4096;
    SECTION("aggregate assets exceed the budget by one") {
        extra.assets.resize(count, extra.assets.front());
    }
    SECTION("dependency count exceeds the per-chunk budget") {
        extra.dependencies.resize(count, core.id);
    }
    const std::array input{core, std::move(extra)};
    Horo::Tests::AllocationProbe::Measurement allocations;
    const auto rejected = [&] {
        Horo::Tests::AllocationProbe::ScopedMeasurement probe;
        auto result = AssetChunkPlan::Create(input, {.maximumAssets = count, .maximumDependenciesPerChunk = count - 1});
        allocations = probe.Snapshot();
        return result;
    }();
    REQUIRE(rejected.HasError());
    CHECK(rejected.ErrorValue().code.Value() == "asset.chunk.resource_limit");
    CHECK(allocations.largestRequest < count * sizeof(AssetId));
}

TEST_CASE("Release mount planning bounds allocations for long chunk IDs and deep chains", "[assets][release][allocation]") {
    Horo::Sha256Digest base{};
    base.bytes.front() = 1;
    constexpr auto count = AssetChunkPlanLimits{}.maximumChunks;
    std::vector<AssetChunkDefinition> definitions;
    std::vector<AssetChunkId> selected;
    for (std::size_t i = 0; i < count; ++i) {
        const auto asset = AssetId::FromBytes({1, static_cast<std::uint8_t>(i >> 8U), static_cast<std::uint8_t>(i & 255U)});
        // Long, lexically increasing IDs force heap storage when a comparator copies them.
        auto id = AssetChunkId::Parse("release-content-chunk-with-long-identity-" + std::to_string(10000 + i)).Value();
        selected.push_back(id);
        definitions.push_back({.id = std::move(id), .kind = i == 0 ? AssetChunkKind::Base : AssetChunkKind::Optional, .assets = {asset}});
    }
    std::ranges::reverse(selected);
    SECTION("ready fan-out") {
        for (std::size_t i = 1; i < count; ++i)
            definitions[i].dependencies.push_back(definitions.front().id);
    }
    SECTION("full-depth chain") {
        for (std::size_t i = 1; i < count; ++i)
            definitions[i].dependencies.push_back(definitions[i - 1].id);
        definitions.front().dependencies.push_back(definitions.back().id);
        CHECK(AssetChunkPlan::Create(definitions).HasError());
        definitions.front().dependencies.clear();
    }
    const auto plan = AssetChunkPlan::Create(definitions);
    REQUIRE(plan.HasValue());
    Horo::Tests::AllocationProbe::Measurement allocations;
    const auto mounted = [&] {
        Horo::Tests::AllocationProbe::ScopedMeasurement probe;
        auto result = ResolveAssetChunkMountOrder(plan.Value(), selected, base);
        allocations = probe.Snapshot();
        return result;
    }();
    REQUIRE(mounted.HasValue());
    CHECK(std::ranges::equal(mounted.Value(), definitions, {}, {}, &AssetChunkDefinition::id));
    // Allow output strings, adjacency storage and checked-library bookkeeping per node, never one copy per comparison.
    CHECK(allocations.requests <= 8 * count);
}

TEST_CASE("Release diamond mounts honor ready priority and ID within a selected base", "[assets][release]") {
    const auto root = Definition("root", "00000000-0000-0000-0000-000000000001");
    const auto alternate = Definition("alternate", "00000000-0000-0000-0000-000000000002");
    auto left = Definition("alpha", "00000000-0000-0000-0000-000000000003", AssetChunkKind::Optional);
    auto right = Definition("beta", "00000000-0000-0000-0000-000000000004", AssetChunkKind::Optional);
    auto leaf = Definition("addon", "00000000-0000-0000-0000-000000000005", AssetChunkKind::Optional);
    left.dependencies = {root.id};
    right.dependencies = {root.id};
    leaf.dependencies = {right.id, left.id};
    leaf.mountPriority = 2;
    SECTION("equal priority uses ID") {
        left.mountPriority = 0;
    }
    SECTION("priority precedes ID") {
        left.mountPriority = 1;
    }
    Horo::Sha256Digest base{};
    base.bytes.front() = 1;
    const auto plan = AssetChunkPlan::Create(std::array{leaf, alternate, left, root, right}).Value();
    const auto mounted = ResolveAssetChunkMountOrder(plan, std::array{leaf.id, right.id, left.id, root.id}, base);
    REQUIRE(mounted.HasValue());
    const auto expected =
        left.mountPriority == 0 ? std::array{root.id, left.id, right.id, leaf.id} : std::array{root.id, right.id, left.id, leaf.id};
    CHECK(std::ranges::equal(mounted.Value(), expected));
    CHECK(ResolveAssetChunkMountOrder(plan, std::array{alternate.id}, base).HasValue());
    CHECK(ResolveAssetChunkMountOrder(plan, std::array{alternate.id, root.id}, base).HasError());
    CHECK(ResolveAssetChunkMountOrder(plan, std::array{alternate.id, left.id}, base).HasError());
    CHECK(ResolveAssetChunkMountOrder(plan, std::array{root.id, right.id, right.id}, base).HasError());
}

TEST_CASE("Optional and DLC mounts require exact base and dependency closure", "[assets][release]") {
    auto core = Definition("core", "00000000-0000-0000-0000-000000000001");
    auto optional = Definition("optional", "00000000-0000-0000-0000-000000000002", AssetChunkKind::Optional);
    auto dlc = Definition("dlc", "00000000-0000-0000-0000-000000000003", AssetChunkKind::Dlc);
    Horo::Sha256Digest base{};
    base.bytes[0] = 1U;
    optional.dependencies = {core.id};
    optional.mountPriority = 1;
    optional.requiredBaseManifest = base;
    dlc.dependencies = {optional.id};
    dlc.mountPriority = 2;
    dlc.requiredBaseManifest = base;
    auto plan = AssetChunkPlan::Create(std::array{dlc, optional, core});
    REQUIRE(plan.HasValue());

    auto mounted = ResolveAssetChunkMountOrder(plan.Value(), std::array{dlc.id, core.id, optional.id}, base);
    REQUIRE(mounted.HasValue());
    CHECK(mounted.Value()[0].Value() == "core");
    CHECK(mounted.Value()[1].Value() == "optional");
    CHECK(mounted.Value()[2].Value() == "dlc");
    CHECK(ResolveAssetChunkMountOrder(plan.Value(), std::array{core.id, dlc.id}, base).HasError());
    CHECK(ResolveAssetChunkMountOrder(plan.Value(), std::array{core.id, core.id}, base).HasError());
    CHECK(ResolveAssetChunkMountOrder(plan.Value(), std::array{core.id, dlc.id, optional.id}, Horo::Sha256Digest{}).HasError());
    Horo::Sha256Digest differentBase = base;
    differentBase.bytes[0] = 2U;
    CHECK(ResolveAssetChunkMountOrder(plan.Value(), std::array{core.id, dlc.id, optional.id}, differentBase).HasError());
    CHECK(ResolveAssetChunkMountOrder(plan.Value(), std::array{core.id, optional.id}, differentBase).HasError());
}

TEST_CASE("Chunk removal preserves mounted dependents and refuses a partial base removal", "[assets][release]") {
    auto core = Definition("core", "00000000-0000-0000-0000-000000000001");
    auto optional = Definition("optional", "00000000-0000-0000-0000-000000000002", AssetChunkKind::Optional);
    optional.dependencies = {core.id};
    optional.mountPriority = 1;
    auto plan = AssetChunkPlan::Create(std::array{core, optional});
    REQUIRE(plan.HasValue());
    Horo::Sha256Digest base{};
    base.bytes[0] = 1U;
    const std::array mounted{core.id, optional.id};
    CHECK(PlanAssetChunkRemoval(plan.Value(), mounted, core.id, base).HasError());
    auto withoutOptional = PlanAssetChunkRemoval(plan.Value(), mounted, optional.id, base);
    REQUIRE(withoutOptional.HasValue());
    REQUIRE(withoutOptional.Value().size() == 1U);
    CHECK(withoutOptional.Value().front() == core.id);
    auto empty = PlanAssetChunkRemoval(plan.Value(), std::array{core.id}, core.id, base);
    REQUIRE(empty.HasValue());
    CHECK(empty.Value().empty());

    optional.mountPriority = -1;
    auto invalidPriority = AssetChunkPlan::Create(std::array{core, optional});
    REQUIRE(invalidPriority.HasValue());
    CHECK(ResolveAssetChunkMountOrder(invalidPriority.Value(), mounted, base).HasError());
}
