#include "Horo/Prefab/PrefabHierarchyOverrides.h"
#include "PrefabLayerOverrideTestSupport.h"

#include <algorithm>

namespace Horo::Prefab {
    namespace {
        using namespace LayerTest;

        PrefabDocument Tree() {
            PrefabDocumentData data{.projectVersion = Revision(1).projectVersion, .assetId = Id(1)};
            data.objects = {{.localId = {0}, .name = "Root"},
                            {.localId = {3}, .parentLocalId = LocalObjectId{}, .name = "Left"},
                            {.localId = {7}, .parentLocalId = LocalObjectId{3}, .name = "Leaf"},
                            {.localId = {8}, .parentLocalId = LocalObjectId{}, .name = "Right"}};
            return Take(PrefabDocument::Create(std::move(data), Limits()));
        }

        PrefabHierarchyOverrides Changes() {
            return {Id(1),
                    Take(PrefabInstanceId::Create(8)),
                    {{{7}, 5, MovePrefabChild{{3}, {9}}},
                     {{9}, 8, AddPrefabChild{{}, "Replacement", {}}},
                     {{3}, 0, RemovePrefabChild{{}}}}};
        }

        TEST_CASE("Instance child edits resolve in stable parent order across source and request permutations", "[prefab][hierarchy]") {
            const auto source = Tree();
            auto edits = Changes();
            const auto candidate = Take(PreparePrefabHierarchyOverrides(source, edits.instance, edits, Limits()));
            const auto &objects = candidate.Data().objects;
            REQUIRE(objects.size() == 4);
            CHECK(objects[0].localId.IsRoot());
            CHECK(objects[1].localId == LocalObjectId{8});
            CHECK(objects[2].localId == LocalObjectId{9});
            CHECK(objects[3].localId == LocalObjectId{7});
            CHECK(objects[3].parentLocalId == LocalObjectId{9});
            CHECK(objects[3].name == "Leaf");

            auto reordered = source.Data();
            std::rotate(reordered.objects.begin() + 1, reordered.objects.end() - 1, reordered.objects.end());
            const auto replacement = Take(PrefabDocument::Create(std::move(reordered), Limits()));
            std::ranges::reverse(edits.changes);
            CHECK(Take(PreparePrefabHierarchyOverrides(replacement, edits.instance, edits, Limits())).Data() == candidate.Data());
            edits.changes.clear();
            CHECK(Take(PreparePrefabHierarchyOverrides(source, edits.instance, edits, Limits())).Data() == source.Data());
        }

        TEST_CASE("Instance hierarchy rejects foreign placements, duplicate targets and malformed parent edges", "[prefab][hierarchy]") {
            const auto source = Tree();
            auto edits = Changes();
            auto instance = edits.instance;
            SECTION("foreign instance") {
                instance = Take(PrefabInstanceId::Create(99));
            }
            SECTION("foreign source") {
                edits.asset = Id(2);
            }
            SECTION("root deletion") {
                edits.changes = {{{}, 0, RemovePrefabChild{{}}}};
            }
            SECTION("duplicate intent") {
                edits.changes.push_back(edits.changes.front());
            }
            SECTION("mutual cycle") {
                edits.changes = {{{3}, 1, MovePrefabChild{{}, {7}}}};
            }
            SECTION("orphaned unchanged descendant") {
                edits.changes = {{{3}, 0, RemovePrefabChild{{}}}};
            }
            SECTION("missing new parent") {
                edits.changes = {{{8}, 0, MovePrefabChild{{}, {20}}}};
            }
            CHECK(PreparePrefabHierarchyOverrides(source, instance, edits, Limits()).HasError());
            CHECK(source.Data() == Tree().Data());
        }

        TEST_CASE("Hierarchy reconciliation preserves detached intent after deletion, reparent or identity collision",
                  "[prefab][hierarchy]") {
            const auto source = Tree();
            const auto edits = Changes();
            auto changed = source.Data();
            const auto *reason = &PrefabErrors::OverrideConflict;
            SECTION("source deleted the target") {
                changed.objects.erase(changed.objects.begin() + 2);
                reason = &PrefabErrors::OverrideOrphan;
            }
            SECTION("source changed the original parent") {
                changed.objects[2].parentLocalId = LocalObjectId{};
            }
            SECTION("source now owns the added slot") {
                changed.objects.push_back({.localId = {9}, .parentLocalId = LocalObjectId{}, .name = "Source"});
            }
            const auto replacement = Take(PrefabDocument::Create(std::move(changed), Limits()));
            const auto result = PreparePrefabHierarchyOverrides(replacement, edits.instance, edits, Limits());
            REQUIRE(result.HasError());
            CHECK(result.ErrorValue().code.Value() == reason->code.Value());
            CHECK(PreparePrefabHierarchyOverrides(source, edits.instance, edits, Limits()).HasValue());
        }

        TEST_CASE("Hierarchy overrides enforce final capacity, name bounds and cancellation", "[prefab][hierarchy]") {
            const auto source = Tree();
            auto edits = Changes();
            PrefabProjectPolicy policy;
            policy.maximumObjectCount = source.Data().objects.size();
            const auto limits = Take(PrefabLimitProfile::Create(policy));
            REQUIRE(PreparePrefabHierarchyOverrides(source, edits.instance, edits, limits).HasValue());
            edits.changes.push_back({{12}, 1, AddPrefabChild{{}, "Extra", {}}});
            CHECK(PreparePrefabHierarchyOverrides(source, edits.instance, edits, limits).HasError());
            auto &extra = std::get<AddPrefabChild>(edits.changes.back().action);
            extra.name.assign(MaximumPrefabObjectNameBytes + 1, 'x');
            CHECK(PreparePrefabHierarchyOverrides(source, edits.instance, edits, Limits()).HasError());
            CancellationSource stop;
            stop.RequestCancellation();
            const auto cancelled = PreparePrefabHierarchyOverrides(source, edits.instance, edits, limits, stop.Token());
            REQUIRE(cancelled.HasError());
            CHECK(cancelled.ErrorValue().code.Value() == PrefabErrors::Cancelled.code.Value());
        }
    }  // namespace
}  // namespace Horo::Prefab
