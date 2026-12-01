#pragma once

/** @file NavigationDefinitionSnapshot.h @brief Immutable revision-bound lease on an authored Navigation definition. */

#include "Horo/Assets/AssetId.h"

#include <cstdint>
#include <memory>

namespace Horo::Navigation {
    class NavigationDefinition;
}

namespace Horo::Editor {
    /** @brief Exact immutable document state; host-issued session never enters authored bytes. */
    struct NavigationDefinitionSnapshot final {
        Assets::AssetId asset;
        std::uint64_t session{};
        std::uint64_t revision{};
        std::uint64_t state{};
        std::shared_ptr<const Navigation::NavigationDefinition> definition;
    };
}  // namespace Horo::Editor
