#pragma once

/** @file BehaviorRuntimeServiceBindings.h
 * @brief Host-selected capability leases supplied to one Scene behavior activation.
 */

#include "Horo/Foundation/CancellationToken.h"
#include "Horo/Gameplay/BehaviorTypeId.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Horo::Runtime::Ui {
    class RuntimeUiClient;
}

namespace Horo::Gameplay {
    class GameplayAnimationContext;
    class GameplayCharacterContext;
    class GameplayNavigationContext;
    class GameplayPhysicsContext;
    class GameplayVfxContext;

    /** @brief Host-issued animation access for an exact frozen behavior type. */
    struct BehaviorAnimationGrant final {
        BehaviorTypeId type;
        std::shared_ptr<const GameplayAnimationContext> context;
    };

    /**
     * @brief Inert host-supplied service scopes for one BehaviorRuntime activation.
     * @details Copying these holders grants no new authority and selects no service/backend.
     * Create validates their exact Scene bindings and derives independent Character/UI children.
     * An absent holder preserves the corresponding unavailable context; prefab scope remains
     * explicit and is accepted only by the RuntimeSceneService factory.
     */
    struct BehaviorRuntimeServiceBindings final {
        std::shared_ptr<const GameplayPhysicsContext> physics;         /**< Explicit module/world Physics admission. */
        std::shared_ptr<const GameplayNavigationContext> navigation;   /**< Exact module/Scene Navigation scope. */
        std::shared_ptr<const GameplayCharacterContext> character;     /**< Character scope dependent on the admitted Physics scope. */
        std::shared_ptr<const Runtime::Ui::RuntimeUiClient> runtimeUi; /**< Exact host UI grant, independently derived by the runner. */
        std::shared_ptr<const GameplayVfxContext> vfx;                 /**< Explicit module/Scene presentation grant. */
        std::string vfxModuleId; /**< Trusted composition principal; never inferred from an effect tag or behavior type. */
        std::shared_ptr<const GameplayAnimationContext> animation; /**< Exact current module and Scene animation grant. */
        std::vector<BehaviorAnimationGrant> animationBehaviors;    /**< Explicit exact-type Scene grants. */
        std::optional<CancellationSource> animationLifetime;       /**< Runtime-owned retirement for exact-type grants. */
    };
}  // namespace Horo::Gameplay
