#include "Horo/Gameplay/BehaviorInstanceId.h"
#include "Horo/Gameplay/GameplayTypeIdentityErrors.h"
#include "Horo/Runtime/Scene/SceneCellSchemas.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#if __has_include("Horo/Gameplay/BehaviorTypes.h") ||                                                                                      \
                  __has_include("Horo/Gameplay/BehaviorComponent.h") ||                                                                    \
                                __has_include("Horo/Gameplay/BehaviorDescriptor.h") ||                                                     \
                                              __has_include("Horo/Gameplay/BehaviorField.h") ||                                            \
                                                            __has_include("Horo/Gameplay/SerializedComponent.h") ||                        \
                                                                          __has_include("Horo/Gameplay/ComponentRegistry.h")
#error "Scene cell schemas expose gameplay authoring payloads or registries."
#endif

namespace Horo::Gameplay::Tests {
    static_assert(!BehaviorInstanceId{}.IsValid());
    static_assert(BehaviorInstanceId{1}.IsValid());

    TEST_CASE("Scene cell schemas carry standalone gameplay type identities", "[gameplay][scene][identity]") {
        const auto componentType = ComponentTypeId::Parse("game.sample.health");
        const auto behaviorType = BehaviorTypeId::Parse("game.sample.movement");
        REQUIRE(componentType.HasValue());
        REQUIRE(behaviorType.HasValue());

        const Runtime::SceneCellComponentSchema component{.type = componentType.Value(), .version = 4};
        const Runtime::SceneCellBehaviorSchema behavior{.type = behaviorType.Value(), .version = 7};
        CHECK(component.type.Value() == "game.sample.health");
        CHECK(component.version == 4);
        CHECK(behavior.type.Value() == "game.sample.movement");
        CHECK(behavior.version == 7);
    }

    TEST_CASE("Gameplay type identity parsers retain separate stable errors", "[gameplay][scene][identity]") {
        const auto *invalid = GENERATE("engine.sample.health", "game.sample.", "game.Sample.health", "game..health");
        const auto component = ComponentTypeId::Parse(invalid);
        const auto behavior = BehaviorTypeId::Parse(invalid);
        REQUIRE(component.HasError());
        REQUIRE(behavior.HasError());
        CHECK(component.ErrorValue().code.Value() == GameplayErrors::InvalidComponentTypeId.code.Value());
        CHECK(behavior.ErrorValue().code.Value() == GameplayErrors::InvalidBehaviorTypeId.code.Value());
    }
}  // namespace Horo::Gameplay::Tests
