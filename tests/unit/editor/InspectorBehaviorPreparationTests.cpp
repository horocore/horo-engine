#include "Horo/Editor/InspectorBehaviorBinding.h"
#include "Horo/Gameplay/BehaviorDescriptor.h"

#include <array>
#include <catch2/catch_test_macros.hpp>

TEST_CASE("Inspector prepares detached authored behavior edits", "[editor][inspector][behavior]") {
    using namespace Horo;
    using namespace Horo::Editor;

    const auto type = Gameplay::BehaviorTypeId::Parse("game.fixture.controller").Value();
    const Gameplay::BehaviorDescriptor descriptor{.typeId = type, .fields = {{"count", std::int64_t{1}}}};
    SceneSource::SceneObjectSnapshot object{.id = {1}, .name = "Controller"};
    object.components.behaviors.push_back(
        {{11}, type, 1, true, {{"count", std::int64_t{9007199254740993LL}}, {"future", std::string{"preserve"}}}});
    const SceneTransactionSnapshot snapshot{.session = {Assets::AssetId::FromBytes({1}), 1},
                                            .revision = 6,
                                            .state = 2,
                                            .objects = {object}};
    const std::array targets{InspectorBehaviorTarget{{1}, {11}}};

    const auto draft = CaptureInspectorBehavior(snapshot, targets, descriptor, 7);
    REQUIRE(draft.HasValue());
    CHECK(draft.Value().revision == snapshot.revision);
    REQUIRE(draft.Value().fields.size() == 1);
    CHECK(std::get<std::int64_t>(draft.Value().fields.front().value) == 9007199254740993LL);

    const auto replacements = PrepareInspectorBehaviorEdit(draft.Value(), "count", std::int64_t{2}, 7);
    REQUIRE(replacements.HasValue());
    REQUIRE(replacements.Value().size() == 1);
    const auto &change = replacements.Value().front();
    CHECK(change.object == object.id);
    REQUIRE(change.desired.has_value());
    const auto &fields = change.desired->components.behaviors.front().fields;
    CHECK(fields.front().value == Gameplay::BehaviorFieldValue{std::int64_t{2}});
    CHECK(fields.back() == object.components.behaviors.front().fields.back());
    CHECK(snapshot.objects.front().components.behaviors == object.components.behaviors);
    CHECK(PrepareInspectorBehaviorEdit(draft.Value(), "count", std::int64_t{3}, 8).HasError());
}
