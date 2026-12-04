#pragma once

/** @file EditorPlayRuntimeBinding.h
 * @brief Revocable non-installed owner-lane binding for one Editor Play activation.
 */
#include "EditorPlaySaveSession.h"

#include <memory>
#include <optional>

namespace Horo::Gameplay {
    class BehaviorRuntime;
    class BehaviorRuntimeSceneOwner;
}  // namespace Horo::Gameplay

namespace Horo::Editor {
    /** @brief Shared owner-lane lookup slot; Scene callbacks never retain a controller address. */
    struct EditorPlayRuntimeBinding final {
        Gameplay::BehaviorRuntime *runtime{};
        std::weak_ptr<Gameplay::BehaviorRuntimeSceneOwner> owner; /**< Scene-owned lookup, never a strong runtime cycle. */
        EditorPlaySaveSession *save{};              /**< Owner-lane borrow revoked before Scene transfer or controller destruction. */
        std::optional<PlaySaveCommand> saveCommand; /**< One bounded UI intent; controller drains at its owner safe boundary. */
        std::optional<Error> saveError;
        bool revoked{};
    };
}  // namespace Horo::Editor
