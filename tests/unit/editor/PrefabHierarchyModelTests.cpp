#include "Horo/Prefab/PrefabErrors.h"
#include "Horo/Scene/ScenePrefabProjectionModel.h"
#include "editor/core/prefab/hierarchy/PrefabHierarchyCommand.h"
#include "editor/core/prefab/hierarchy/PrefabHierarchyProjection.h"

#include <catch2/catch_test_macros.hpp>
#include <memory>

namespace Horo::Editor {
    TEST_CASE("Prefab hierarchy retains broken placement identity for repair and source navigation", "[editor][prefab][hierarchy]") {
        const auto sourceAsset = Assets::AssetId::Parse("00000000-0000-0000-0000-000000000001").Value();
        const auto document = Assets::AssetId::Parse("00000000-0000-0000-0000-000000000009").Value();
        const auto limits = Prefab::PrefabLimitProfile::Create({}).Value();
        const auto instance = Prefab::PrefabInstanceId::Create(7).Value();
        auto source = std::make_shared<SceneSource::ScenePrefabProjection>();
        source->instances.push_back({.authored = {.instanceId = instance,
                                                  .sourcePrefab = Prefab::PrefabAssetReference::Create(sourceAsset).Value()}});

        const auto projection = BuildPrefabHierarchyProjection(document, 2, 3, source, 1, {}, limits);
        REQUIRE(projection.HasValue());
        const auto &current = projection.Value();
        REQUIRE(current.entries.size() == 1);
        const auto &placement = current.entries.front();
        CHECK(placement.target.instance == instance);
        CHECK(placement.source == sourceAsset);
        CHECK_FALSE(placement.target.member.has_value());
        CHECK(BuildPrefabHierarchyProjection({}, 2, 3, source, 1, {}, limits).HasError());

        PrefabHierarchyCommand openSource{.documentSession = current.documentSession,
                                          .publication = current.publication,
                                          .documentRevision = current.documentRevision,
                                          .target = placement.target,
                                          .action = PrefabHierarchyAction::OpenSource};
        const auto allowed = ValidatePrefabHierarchyCommand(openSource, current);
        REQUIRE(allowed.HasValue());
        CHECK(allowed.Value() == &placement);
        ++openSource.documentRevision;
        const auto stale = ValidatePrefabHierarchyCommand(openSource, current);
        REQUIRE(stale.HasError());
        CHECK(stale.ErrorValue().code.Value() == Prefab::PrefabErrors::ResolutionStale.code.Value());
    }
}  // namespace Horo::Editor
