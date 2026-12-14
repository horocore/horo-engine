#include "Horo/Editor/NavigationInspector.h"
#include "NavigationDefinitionTestSupport.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <utility>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
    using namespace Horo::Tests::NavigationSettingsSupport;
}  // namespace

TEST_CASE("Navigation inspector prepares detached replacements against the complete surface graph", "[unit][editor][navigation]") {
    auto definition = Navigation::NavigationDefinition::Create(Definition());
    REQUIRE(definition.HasValue());
    auto document = NavigationDefinitionDocument::Open(Asset(1), 1, 1, std::move(definition).Value());
    REQUIRE(document.HasValue());
    auto definitionSnapshot = document.Value().Snapshot();
    REQUIRE(definitionSnapshot.HasValue());
    const std::array definitions{definitionSnapshot.Value()};

    SceneSource::SceneObjectSnapshot surface{.id = {1}, .name = "Surface"};
    surface.components.navigationSurface = Runtime::NavigationSurfaceComponent{.id = Id<Navigation::SurfaceId>(10),
                                                                               .definition = Asset(1),
                                                                               .profiles = {Id<Navigation::NavigationAgentProfileId>(1)}};
    SceneSource::SceneObjectSnapshot region{.id = {2}, .parent = surface.id, .name = "Region"};
    auto &original = region.components.navigationRegion.emplace();
    original.id = Id<Navigation::NavigationRegionId>(11);
    original.surface = surface.components.navigationSurface->id;
    auto proposed = original;
    proposed.localBounds.center.x = 7;
    SceneTransactionSnapshot snapshot{.objects = {surface, region}};

    SECTION("A valid edit advances the replacement generation and preserves its source") {
        const std::array edits{NavigationInspectorEdit{region.id, proposed}};
        const auto prepared = PrepareNavigationInspectorEdits(snapshot, edits, definitions);
        REQUIRE(prepared.HasValue());
        REQUIRE(prepared.Value().size() == 1);
        const auto &replacement = prepared.Value().front();
        CHECK(replacement.object == region.id);
        REQUIRE(replacement.desired);
        const auto &replacementRegion = replacement.desired->components.navigationRegion;
        REQUIRE(replacementRegion);
        CHECK(replacementRegion->generation == original.generation + 1);
        CHECK(replacementRegion->localBounds.center.x == 7);
        CHECK(snapshot.objects.back().components.navigationRegion == original);
    }

    SECTION("A locked ancestor rejects the edit") {
        snapshot.objects.front().editorState.locked = true;
        const std::array edits{NavigationInspectorEdit{region.id, proposed}};
        const auto prepared = PrepareNavigationInspectorEdits(snapshot, edits, definitions);
        REQUIRE(prepared.HasError());
        CHECK(prepared.ErrorValue().code.Value() == SceneTransactionError(SceneTransactionFailure::Unauthorized).code.Value());
    }

    SECTION("A missing surface rejects the proposed graph") {
        proposed.surface = Id<Navigation::SurfaceId>(99);
        const std::array edits{NavigationInspectorEdit{region.id, proposed}};
        CHECK(PrepareNavigationInspectorEdits(snapshot, edits, definitions).HasError());
    }
}
