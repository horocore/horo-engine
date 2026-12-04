#pragma once

/** @file GameplayQueryTests.h @brief Pinned query-test bindings supplied by one gameplay module generation. */

#include <memory>

namespace Horo::AI {
    class GameplayQueryTestRegistry;
    class QuerySchemaRegistry;
}  // namespace Horo::AI

namespace Horo::Gameplay {
    /** @brief Schema metadata and revocable test bindings captured from the same native image. */
    struct GameplayQueryTests final {
        std::shared_ptr<const AI::QuerySchemaRegistry> schema;
        std::shared_ptr<const AI::GameplayQueryTestRegistry> tests;
    };
}  // namespace Horo::Gameplay
