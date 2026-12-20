#include "../../support/AllocationProbe.h"
#include "../../support/SceneAllocationQualification.h"
#include "../runtime/prefab/PrefabLayerOverrideTestSupport.h"
#include "Horo/Prefab/PrefabHierarchyOverrides.h"
#include "Horo/Runtime/Scene/RuntimeSceneView.h"
#include "PrefabDocumentSessionTestSupport.h"

#include <fstream>
#include <vector>

namespace Horo::Editor {
    namespace {
        using namespace Prefab::LayerTest;
        using namespace Prefab::ValueTestSupport;
        using Fixture = PrefabDocumentSessionTestSupport::Fixture;

        /** @brief Reproduce identical rows and revision without sharing the captured publication. */
        Assets::AssetRegistrySnapshot IndependentPublication(const Assets::AssetRegistrySnapshot &captured) {
            Assets::AssetRegistry other;
            const auto records = captured.Records();
            REQUIRE(other.Publish(std::vector<Assets::AssetRecord>(records.begin(), records.end())).status ==
                    Assets::AssetRegistryBuildStatus::Complete);
            const auto snapshot = other.Snapshot();
            REQUIRE(snapshot.Revision() == captured.Revision());
            REQUIRE_FALSE(snapshot.SharesPublication(captured));
            return snapshot;
        }

        void RequireStale(const Result<void> &result) {
            REQUIRE(result.HasError());
            CHECK(result.ErrorValue().code.Value() == Prefab::PrefabErrors::ResolutionStale.code.Value());
        }

        /** @brief Opens an actual canonical layered source through the same document/sidecar authority used by the workspace. */
        void OpenLayer(Fixture &fixture, bool nested = false) {
            const auto previous = fixture.document->Snapshot();
            REQUIRE(fixture.document->Close(previous.fence, true).HasValue());
            fixture.document.reset();
            Prefab::PrefabDocumentData data{.projectVersion = Revision(1).projectVersion, .assetId = fixture.project.asset};
            if (nested) {
                data.objects = {{.localId = {0}, .name = "Host"}};
                data.composition =
                    Prefab::PrefabComposition{.nestedPlacements = {{.placementLocalId = {7},
                                                                    .sourcePrefab = Take(Prefab::PrefabAssetReference::Create(Asset())),
                                                                    .authoredAgainst = Revision(1)}}};
            } else
                data.composition = Prefab::PrefabComposition{.variantParent = Take(Prefab::PrefabAssetReference::Create(Asset())),
                                                             .variantAuthoredAgainst = Revision(1)};
            data.referencedAssets = {Asset()};
            const auto source = Take(Prefab::PrefabDocument::Create(std::move(data), fixture.limits));
            {
                std::ofstream output(fixture.project.source, std::ios::binary | std::ios::trunc);
                output << Take(source.SerializeCanonical());
            }
            fixture.document =
                Take(PrefabDocumentSession::Open(fixture.project.directory.path, fixture.project.source, fixture.project.asset,
                                                 previous.identity, previous.fence.owner, fixture.limits));
        }

        /** @brief Sends typed author intent rather than replacing serialized layer bytes from a test helper. */
        Result<void> Edit(Fixture &fixture, const Prefab::PrefabSourceResolverSnapshot &sources, Prefab::PrefabValueEditKind kind,
                          double value = 3.0, std::optional<Prefab::LocalObjectId> placement = {}) {
            return fixture.document->ExecuteLayer(fixture.document->Snapshot().fence, placement, sources,
                                                  Prefab::PrefabValueEdit{kind, Property(), value});
        }
    }  // namespace

    TEST_CASE("Prefab stage replacement rejects an unrelated registry without retiring the published preview", "[editor][prefab][layer]") {
        Fixture fixture;
        const auto sources = fixture.Capture();
        const auto registry = fixture.project.registry.Snapshot();
        const auto &resolver = sources.sources.resolver;
        REQUIRE(fixture.document->ActivateStage(registry, resolver, {41}).HasValue());
        const auto preview = fixture.document->StageView();
        REQUIRE(preview);
        const auto initial = fixture.document->Snapshot();
        RequireStale(fixture.document->ActivateStage(IndependentPublication(registry), resolver, {42}));
        REQUIRE(fixture.document->StageView());
        CHECK(fixture.document->StageView()->SameIncarnation(*preview));
        CHECK(fixture.document->Snapshot().previewRevision == initial.previewRevision);
        CHECK_FALSE(fixture.document->Snapshot().dirty);
        REQUIRE(fixture.document->ActivateStage(registry, resolver, {43}).HasValue());
        CHECK(fixture.document->Snapshot().previewRevision == initial.previewRevision + 1);
    }

    TEST_CASE("Stage hierarchy edits preserve nested mounts and publish one reversible source transaction", "[editor][prefab][hierarchy]") {
        Fixture fixture;
        OpenLayer(fixture, true);
        Graph graph;
        const auto initial = fixture.document->Snapshot();
        graph.sources.push_back({*initial.source, initial.sourceRevision});
        const auto dependencies = graph.Snapshot();
        const auto instance = Take(Prefab::PrefabInstanceId::Create(initial.fence.instance.Value()));
        Prefab::PrefabHierarchyOverrides edits{initial.source->Data().assetId,
                                               instance,
                                               {{{7}, 1, Prefab::AddPrefabChild{{}, "Child", {}}}}};
        const auto apply = [&] {
            return fixture.document->ApplyStageHierarchy(initial.fence, edits, graph.registry.Snapshot(), dependencies);
        };
        const auto collision = apply();
        REQUIRE(collision.HasError());
        CHECK(collision.ErrorValue().code.Value() == Prefab::PrefabErrors::OverrideConflict.code.Value());
        CHECK_FALSE(fixture.document->Snapshot().canUndo);
        edits.changes.front().child = {8};
        edits.changes.push_back({{9}, 2, Prefab::AddPrefabChild{{8}, "Leaf", {}}});
        RequireStale(
            fixture.document->ApplyStageHierarchy(initial.fence, edits, IndependentPublication(graph.registry.Snapshot()), dependencies));
        CHECK(fixture.document->Snapshot().source == initial.source);
        CHECK_FALSE(fixture.document->Snapshot().dirty);
        CHECK_FALSE(fixture.document->Snapshot().canUndo);
        const auto applied = apply();
        INFO((applied.HasError() ? applied.ErrorValue().message : "Hierarchy accepted"));
        REQUIRE(applied.HasValue());
        const auto changed = fixture.document->Snapshot();
        REQUIRE(changed.dirty);
        REQUIRE(changed.source->Data().objects.size() == 3);
        CHECK(changed.source->Data().composition == initial.source->Data().composition);
        CHECK(changed.source->Data().objects.back().parentLocalId == Prefab::LocalObjectId{8});
        CHECK(apply().HasError());
        REQUIRE(fixture.document->Replay(changed.fence, false).HasValue());
        CHECK(fixture.document->Snapshot().source->Data() == initial.source->Data());
        REQUIRE(fixture.document->Replay(fixture.document->Snapshot().fence, true).HasValue());
        CHECK(fixture.document->Snapshot().source->Data() == changed.source->Data());
    }

    TEST_CASE("Variant base replacement validates the proposed ancestry before changing source history", "[editor][prefab][layer]") {
        Fixture fixture;
        OpenLayer(fixture);
        Graph graph;
        const auto initial = fixture.document->Snapshot();
        graph.sources.push_back({*initial.source, initial.sourceRevision});
        const auto replacement = Take(Prefab::PrefabAssetReference::Create(Id(92)));
        SECTION("A compatible parent publishes one reversible source revision") {
            graph.AddParent(92, 91, Revision(1));
            const auto dependencies = graph.Snapshot();
            const auto foreign = IndependentPublication(graph.registry.Snapshot());
            RequireStale(fixture.document->ChangeVariantBase(initial.fence, *initial.source->Data().composition->variantParent, foreign,
                                                             dependencies));
            RequireStale(fixture.document->ChangeVariantBase(initial.fence, replacement, foreign, dependencies));
            CHECK(fixture.document->Snapshot().source == initial.source);
            CHECK_FALSE(fixture.document->Snapshot().dirty);
            CHECK_FALSE(fixture.document->Snapshot().canUndo);
            REQUIRE(fixture.document->ChangeVariantBase(initial.fence, replacement, graph.registry.Snapshot(), dependencies).HasValue());
            const auto changed = fixture.document->Snapshot();
            REQUIRE(changed.dirty);
            REQUIRE(changed.source->Data().composition->variantParent == replacement);
            CHECK(changed.source->Data().composition->variantAuthoredAgainst == Revision(92));
            CHECK(changed.source->Data().referencedAssets == std::vector{Id(92)});
            CHECK(fixture.document->ChangeVariantBase(initial.fence, replacement, graph.registry.Snapshot(), dependencies).HasError());
            REQUIRE(fixture.document->Replay(changed.fence, false).HasValue());
            CHECK(fixture.document->Snapshot().source->Data() == initial.source->Data());
            REQUIRE(fixture.document->Replay(fixture.document->Snapshot().fence, true).HasValue());
            CHECK(fixture.document->Snapshot().source->Data() == changed.source->Data());
        }
        SECTION("Proposed parent already inherits the edited variant") {
            REQUIRE(fixture.project.asset == Id(1));
            graph.AddParent(92, 1, initial.sourceRevision);
            const auto dependencies = graph.Snapshot();
            CHECK(fixture.document->ChangeVariantBase(initial.fence, replacement, graph.registry.Snapshot(), dependencies).HasError());
            CHECK(fixture.document->Snapshot().source == initial.source);
            CHECK_FALSE(fixture.document->Snapshot().canUndo);
        }
        SECTION("Cancellation and absent parents preserve the accepted source") {
            const auto dependencies = graph.Snapshot();
            CancellationSource cancelled;
            cancelled.RequestCancellation();
            CHECK(
                fixture.document->ChangeVariantBase(initial.fence, replacement, graph.registry.Snapshot(), dependencies, cancelled.Token())
                    .HasError());
            CHECK(fixture.document->ChangeVariantBase(initial.fence, replacement, graph.registry.Snapshot(), dependencies).HasError());
            CHECK(fixture.document->Snapshot().source == initial.source);
            CHECK_FALSE(fixture.document->Snapshot().dirty);
        }
    }

    TEST_CASE("Changing a variant base never transfers existing overrides by coincidental identity", "[editor][prefab][layer]") {
        Fixture fixture;
        OpenLayer(fixture);
        Graph graph;
        graph.AddParent(92, 91, Revision(1));
        const auto dependencies = graph.Snapshot();
        REQUIRE(Edit(fixture, dependencies, Prefab::PrefabValueEditKind::Assign).HasValue());
        const auto before = fixture.document->Snapshot();
        const auto parent = Take(Prefab::PrefabAssetReference::Create(Id(92)));
        const auto changed = fixture.document->ChangeVariantBase(before.fence, parent, graph.registry.Snapshot(), dependencies);
        REQUIRE(changed.HasError());
        CHECK(changed.ErrorValue().code.Value() == Prefab::PrefabErrors::OverrideConflict.code.Value());
        CHECK(fixture.document->Snapshot().source == before.source);
        CHECK(fixture.document->Snapshot().fence.revision == before.fence.revision);
    }

    TEST_CASE("Prefab source layer transactions apply revert undo redo and stale fences without changing referenced source",
              "[editor][prefab][layer]") {
        Fixture fixture;
        OpenLayer(fixture);
        Graph graph;
        const auto sources = graph.Snapshot();
        const auto original = Take(fixture.document->Snapshot().source->SerializeCanonical());
        REQUIRE(Edit(fixture, sources, Prefab::PrefabValueEditKind::Assign).HasValue());
        const auto accepted = fixture.document->Snapshot();
        REQUIRE(accepted.source->Data().composition->variantOverrides);
        CHECK(accepted.source->Data().composition->variantOverrides->records.size() == 1);
        REQUIRE(fixture.document->Replay(accepted.fence, false).HasValue());
        CHECK(Take(fixture.document->Snapshot().source->SerializeCanonical()) == original);
        REQUIRE(fixture.document->Replay(fixture.document->Snapshot().fence, true).HasValue());
        CHECK(Take(fixture.document->Snapshot().source->SerializeCanonical()) == Take(accepted.source->SerializeCanonical()));
        CHECK(fixture.document
                  ->ExecuteLayer(accepted.fence, {}, sources, Prefab::PrefabValueEdit{Prefab::PrefabValueEditKind::Revert, Property(), 0.0})
                  .HasError());
        REQUIRE(Edit(fixture, sources, Prefab::PrefabValueEditKind::Revert).HasValue());
        CHECK_FALSE(fixture.document->Snapshot().source->Data().composition->variantOverrides);
        CHECK(Speed(graph.Resolve(Asset()), Object()) == 2.0);
    }

    TEST_CASE("Rebasing a variant source preserves exact conflict evidence in source history until explicit assignment",
              "[editor][prefab][revision]") {
        Fixture fixture;
        OpenLayer(fixture);
        Graph graph;
        REQUIRE(Edit(fixture, graph.Snapshot(), Prefab::PrefabValueEditKind::Assign).HasValue());
        const auto accepted = fixture.document->Snapshot();
        graph.sources[0] = Sources("{\"speed\":4.0}", 2).Sources()[0];
        const auto current = graph.Snapshot();
        REQUIRE(Edit(fixture, current, Prefab::PrefabValueEditKind::Rebase).HasValue());
        const auto rebased = fixture.document->Snapshot();
        REQUIRE(rebased.source->Data().composition->variantOverrides);
        const auto &layer = *rebased.source->Data().composition->variantOverrides;
        REQUIRE(layer.conflicts.size() == 1);
        CHECK(layer.conflicts[0].authoredAgainst == Revision(1));
        CHECK(layer.conflicts[0].observedSource == Revision(2));
        CHECK(*rebased.source->Data().composition->variantAuthoredAgainst == Revision(2));
        REQUIRE(fixture.document->Replay(rebased.fence, false).HasValue());
        CHECK(Take(fixture.document->Snapshot().source->SerializeCanonical()) == Take(accepted.source->SerializeCanonical()));
        REQUIRE(Edit(fixture, current, Prefab::PrefabValueEditKind::Assign, 5.0).HasValue());
        CHECK_FALSE(fixture.document->Snapshot().source->Data().composition->variantOverrides->HasUnresolved());
    }

    TEST_CASE("Nested source layer cancellation and malformed selectors preserve document source and history",
              "[editor][prefab][lifecycle]") {
        Fixture fixture;
        OpenLayer(fixture, true);
        Graph graph;
        const auto sources = graph.Snapshot();
        REQUIRE(Edit(fixture, sources, Prefab::PrefabValueEditKind::Assign, 3.0, Prefab::LocalObjectId{7}).HasValue());
        const auto accepted = fixture.document->Snapshot();
        CancellationSource cancellation;
        cancellation.RequestCancellation();
        CHECK(fixture.document
                  ->ExecuteLayer(accepted.fence, Prefab::LocalObjectId{7}, sources,
                                 Prefab::PrefabValueEdit{Prefab::PrefabValueEditKind::Revert, Property(), 0.0}, cancellation.Token())
                  .HasError());
        CHECK(fixture.document
                  ->ExecuteLayer(accepted.fence, Prefab::LocalObjectId{8}, sources,
                                 Prefab::PrefabValueEdit{Prefab::PrefabValueEditKind::Revert, Property(), 0.0})
                  .HasError());
        const auto current = fixture.document->Snapshot();
        CHECK(current.fence.revision == accepted.fence.revision);
        CHECK(current.canUndo == accepted.canUndo);
        CHECK(Take(current.source->SerializeCanonical()) == Take(accepted.source->SerializeCanonical()));
    }
}  // namespace Horo::Editor

TEST_CASE("Source layer preparation preserves source revision and history at each injected allocation failure",
          "[editor][prefab][allocation]") {
    using namespace Horo;
    using namespace Horo::Editor;
    using namespace Prefab::LayerTest;
    using namespace Prefab::ValueTestSupport;
    Tests::RequireSupportedSceneAllocationInjection();
    PrefabDocumentSessionTestSupport::Fixture fixture;
    // The shared real-file setup helpers remain in Editor's translation-unit namespace.
    OpenLayer(fixture);
    Graph graph;
    const auto sources = graph.Snapshot();
    const auto before = fixture.document->Snapshot();
    const std::variant<Prefab::PrefabValueEdit, Prefab::PrefabComponentEdit> intent{
        Prefab::PrefabValueEdit{Prefab::PrefabValueEditKind::Assign, Property(), 3.0}};
    // Standard-library allocation counts differ by platform. Measure the real successful cold operation before injecting every site.
    const auto allocations = [&] {
        PrefabDocumentSessionTestSupport::Fixture probe;
        OpenLayer(probe);
        std::size_t requests{};
        const auto result = [&] {
            Tests::AllocationProbe::ScopedMeasurement measurement;
            auto edited = probe.document->ExecuteLayer(probe.document->Snapshot().fence, {}, sources, intent);
            requests = measurement.Snapshot().requests;
            return edited;
        }();
        REQUIRE(result.HasValue());
        return requests;
    }();
    REQUIRE(allocations < 32768);
    bool completed = false;
    for (std::size_t failure = 0; failure <= allocations * 2; ++failure) {
        INFO("Actual source-layer allocation failure index: " << failure);
        auto result = [&] {
            Tests::AllocationProbe::ScopedFailure allocation(failure);
            return fixture.document->ExecuteLayer(before.fence, {}, sources, intent);
        }();
        if (result.HasValue()) {
            completed = true;
            break;
        }
        const auto after = fixture.document->Snapshot();
        CHECK(after.fence.revision == before.fence.revision);
        CHECK(after.canUndo == before.canUndo);
        CHECK(Take(after.source->SerializeCanonical()) == Take(before.source->SerializeCanonical()));
    }
    REQUIRE(completed);
}
