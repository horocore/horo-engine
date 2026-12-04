#include "../../support/AllocationProbe.h"
#include "Horo/Scene/ScenePrefabProjectionModel.h"
#include "editor/core/prefab/hierarchy/PrefabHierarchyProjection.h"
#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/screens/workspace/panels/hierarchy/HierarchyEditSession.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <utility>

namespace Horo::Editor {
    using SceneSource::SceneObjectId;

    namespace {
        /** @brief Pins the source-qualified root and member rows used by the session tests. */
        std::shared_ptr<const PrefabHierarchyProjection> PrefabPresentation() {
            const auto asset = Assets::AssetId::Parse("00000000-0000-0000-0000-000000000001").Value();
            const auto instance = Prefab::PrefabInstanceId::Create(1).Value();
            const PrefabHierarchyTarget root{instance, std::nullopt};
            const PrefabHierarchyTarget member{instance, Prefab::ExpandedPrefabObjectKey{instance, {}}};
            auto sources = std::make_shared<SceneSource::ScenePrefabProjection>();
            sources->instances.push_back(
                {.authored = {.instanceId = instance, .sourcePrefab = Prefab::PrefabAssetReference::Create(asset).Value()}});
            auto projection = std::make_shared<PrefabHierarchyProjection>();
            projection->documentSession = asset;
            projection->publication = 2;
            projection->documentRevision = 3;
            projection->sources = std::move(sources);
            projection->entries = {
                {.target = root, .source = asset, .name = "Prefab root"},
                {.target = member, .parent = root, .source = asset, .name = "Prefab member"},
            };
            return projection;
        }

        /** @brief Measures only repeated reads after projection and visible-row caches have been populated. */
        Horo::Tests::AllocationProbe::Measurement UnchangedProjectionAllocations(HierarchyEditSession &session,
                                                                                 const HierarchySessionView &frame) {
            Horo::Tests::AllocationProbe::ScopedMeasurement allocations;
            for (int repeat = 0; repeat < 16; ++repeat) {
                session.Synchronize(frame);
                static_cast<void>(session.VisibleRows(""));
            }
            return allocations.Snapshot();
        }
    }  // namespace

    TEST_CASE("Hierarchy row aliases never become ordinary mutation targets and survive refresh", "[editor][prefab][hierarchy][native]") {
        const std::array objects{SceneObject{.id = {std::numeric_limits<std::uint64_t>::max()}, .name = "Reserved authored identity"}};
        auto projection = PrefabPresentation();
        std::optional prefabSelection{projection->entries.back().target};
        const HierarchySessionView frame{.objects = objects,
                                         .documentRevision = {1},
                                         .prefabHierarchy = projection,
                                         .prefabSelection = prefabSelection};
        HierarchyEditSession session;
        session.Synchronize(frame);
        const auto selected = session.SelectedId();
        REQUIRE(selected.has_value());
        CHECK(*selected != objects.front().id.value);
        const auto intent = std::get<PrefabHierarchyCommand>(session.SelectCommand(*selected, HierarchySelectionGesture::Replace));
        CHECK(intent.target == *prefabSelection);
        CHECK(intent.documentSession == projection->documentSession);
        CHECK(intent.publication == projection->publication);
        CHECK(intent.documentRevision == projection->documentRevision);
        CHECK(intent.action == PrefabHierarchyAction::Select);
        const auto rejected = std::get<PrefabHierarchyCommand>(session.DeleteSelectionCommand());
        CHECK(ValidatePrefabHierarchyCommand(rejected, *projection).HasError());
        projection = std::make_shared<const PrefabHierarchyProjection>(*projection);
        session.Synchronize(frame);
        CHECK(session.SelectedId() == selected);
        static_cast<void>(session.VisibleRows(""));
        CHECK(UnchangedProjectionAllocations(session, frame).requests == 0);
        projection.reset();
        prefabSelection.reset();
        session.Synchronize(frame);
        CHECK(session.PrefabTarget(*selected) == nullptr);
    }

    TEST_CASE("Hierarchy inclusive range selects authored rows while excluding source-owned Prefab aliases",
              "[editor][prefab][hierarchy][selection]") {
        const std::array objects{SceneObject{.id = {1}, .name = "A authored start"}, SceneObject{.id = {2}, .name = "Z authored end"}};
        const std::array selection{SceneObjectId{1}};
        const auto projection = PrefabPresentation();
        const std::optional<PrefabHierarchyTarget> prefabSelection;
        const HierarchySessionView frame{.objects = objects,
                                         .documentRevision = {1},
                                         .primarySelection = selection[0],
                                         .selectedObjects = selection,
                                         .prefabHierarchy = projection,
                                         .prefabSelection = prefabSelection};
        HierarchyEditSession session;
        session.Synchronize(frame);
        const auto &rows = session.VisibleRows("");
        REQUIRE(std::ranges::any_of(rows, [&session](const auto &row) {
            return row.node && session.PrefabTarget(row.node->id) != nullptr;
        }));
        static_cast<void>(session.SelectCommand(1, HierarchySelectionGesture::Replace));
        const auto range = std::get<HierarchySelectionIntent>(session.SelectCommand(2, HierarchySelectionGesture::Range));
        CHECK((range.objects == std::vector<SceneObjectId>{{1}, {2}}));
        CHECK(range.primary == SceneObjectId{2});
        static_cast<void>(session.VisibleRows("Z authored end"));
        const auto missingAnchor = std::get<HierarchySelectionIntent>(session.SelectCommand(2, HierarchySelectionGesture::Range));
        CHECK(missingAnchor.objects == std::vector<SceneObjectId>{{2}});
    }
}  // namespace Horo::Editor
