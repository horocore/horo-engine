#pragma once
/** @file CharacterDebugTable.h
 * @brief Owner-lane copy of committed Character observations for the Physics dock.
 */

#include "Horo/Physics/CharacterWorld.h"
#include "Horo/Physics/PhysicsSceneActivation.h"
#include "PhysicsDebugPresentation.h"

namespace Horo::Editor {
    /** @brief Bindings from one coherent published Scene, valid only during the copy. */
    struct CharacterPaneSource final {
        const Character::CharacterWorld &world;
        std::span<const Physics::PhysicsSceneCharacterBinding> bindings;
    };

    /** @brief Copy at most 64 controller rows from an exact, quiescent Physics and Character pair.
     * @param source Current scene-owned bindings and paired Character owner.
     * @param stamp Independent Physics observation. A missing or mismatched tick withdraws the section.
     * @return Owned rows, omission counts and source availability. Failed captures never invent support.
     */
    [[nodiscard]] PhysicsPaneSection CaptureCharacterPane(const CharacterPaneSource &source, PhysicsPaneStamp stamp);
}  // namespace Horo::Editor
