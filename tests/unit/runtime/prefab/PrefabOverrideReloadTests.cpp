#include "PrefabValueOverrideTestSupport.h"

#include <algorithm>
#include <string>

namespace Horo::Prefab {
    namespace {
        using namespace ValueTestSupport;

        PrefabValueOverrideResolution Reload(const EffectivePrefabCandidate &candidate, const std::string &bytes,
                                             const PrefabValueSchemaSnapshot &schemas) {
            const auto parsed = ParsePrefabValueOverrides(bytes, Limits());
            REQUIRE(parsed.HasValue());
            auto result =
                PreparePrefabValueEdit(candidate, parsed.Value(), {PrefabValueEditKind::Rebase, Object(), false}, &schemas, Limits());
            REQUIRE(result.HasValue());
            return std::move(result).Value();
        }

        TEST_CASE("Serialized prefab intent survives conflict, rename and recovery without retargeting a peer edit",
                  "[unit][prefab][override][reload]") {
            const auto schemas = Schemas();
            const auto source = Source();
            const auto limits = Limits();
            const auto property =
                PreparePrefabValueEdit(source, std::nullopt, {PrefabValueEditKind::Assign, Property(), 5.0}, &schemas, limits);
            REQUIRE(property.HasValue());
            const Math::Transform moved{.translation = {3, 0, 0}};
            const auto both =
                PreparePrefabValueEdit(source, property.Value().rebased, {PrefabValueEditKind::Assign, Object(), moved}, &schemas, limits);
            REQUIRE(both.HasValue());
            const auto original = SerializePrefabValueOverrides(both.Value().rebased, limits).Value();
            auto reordered = both.Value().rebased;
            std::ranges::reverse(reordered.records);
            const auto initial = SerializePrefabValueOverrides(reordered, limits).Value();
            REQUIRE(initial == original);

            const auto changed = Source(R"({"speed":3.0})", 2);
            const auto conflict = Reload(changed, initial, schemas);
            REQUIRE_FALSE(conflict.effective);
            REQUIRE(conflict.rebased.conflicts.size() == 1);
            const auto &evidence = conflict.rebased.conflicts.front();
            CHECK(evidence.original == property.Value().rebased.records.front());
            CHECK(evidence.authoredAgainst == source.Revision().rootSource);
            CHECK(evidence.observedSource == changed.Revision().rootSource);
            const auto conflicted = SerializePrefabValueOverrides(conflict.rebased, limits).Value();
            CHECK(SerializePrefabValueOverrides(Reload(changed, conflicted, schemas).rebased, limits).Value() == conflicted);

            const auto renamed = Source(R"({"velocity":2.0})", 3);
            const auto missing = Reload(renamed, conflicted, schemas);
            REQUIRE_FALSE(missing.effective);
            REQUIRE(missing.rebased.orphans.size() == 1);
            CHECK(missing.rebased.orphans.front().reason == PrefabValueOverrideIssue::TargetRemoved);
            CHECK(missing.rebased.orphans.front().original == evidence.original);
            CHECK(missing.rebased.orphans.front().authoredAgainst == evidence.authoredAgainst);
            const auto orphaned = SerializePrefabValueOverrides(missing.rebased, limits).Value();
            CHECK(SerializePrefabValueOverrides(Reload(renamed, orphaned, schemas).rebased, limits).Value() == orphaned);

            const auto recovered = Reload(source, orphaned, schemas);
            REQUIRE(recovered.effective);
            CHECK(recovered.effective->Objects().front().effectiveLocalTransform == moved);
            CHECK(SerializePrefabValueOverrides(recovered.rebased, limits).Value() == original);
            CHECK(SerializePrefabValueOverrides(both.Value().rebased, limits).Value() == original);
        }

        TEST_CASE("Retyping a prefab property keeps the original numeric edit recoverable across reloads",
                  "[unit][prefab][override][reload]") {
            const auto source = Source();
            const auto schemas = Schemas();
            const auto edit = PreparePrefabValueEdit(source, {}, {PrefabValueEditKind::Assign, Property(), 5.0}, &schemas, Limits());
            REQUIRE(edit.HasValue());
            const auto original = SerializePrefabValueOverrides(edit.Value().rebased, Limits()).Value();
            const auto retyped = PrefabValueSchemaSnapshot::Create({{Type(), PrefabPropertyId::Create(7).Value(),
                                                                     Gameplay::ComponentPropertyId::Parse("speed").Value(), 1,
                                                                     Gameplay::ComponentPropertyKind::Boolean, false}},
                                                                   Limits());
            REQUIRE(retyped.HasValue());
            const auto changed = Source(R"({"speed":true})", 2);
            const auto blocked = Reload(changed, original, retyped.Value());
            REQUIRE_FALSE(blocked.effective);
            REQUIRE(blocked.rebased.orphans.size() == 1);
            const auto &orphan = blocked.rebased.orphans.front();
            CHECK(orphan.reason == PrefabValueOverrideIssue::SchemaChanged);
            CHECK(orphan.original == edit.Value().rebased.records.front());
            CHECK(orphan.authoredAgainst == source.Revision().rootSource);
            const auto persisted = SerializePrefabValueOverrides(blocked.rebased, Limits()).Value();
            const auto repeated = Reload(changed, persisted, retyped.Value());
            CHECK(SerializePrefabValueOverrides(repeated.rebased, Limits()).Value() == persisted);
            const auto recovered = Reload(source, persisted, schemas);
            REQUIRE(recovered.effective);
            CHECK(SerializePrefabValueOverrides(recovered.rebased, Limits()).Value() == original);
        }
    }  // namespace
}  // namespace Horo::Prefab
