#pragma once

/** @file CharacterBodyPush.h
 * @brief Owner-lane one-way interaction contract. No public backend identifiers or proxy.
 */
#include "Horo/Physics/CharacterControllerContracts.h"
#include "Horo/Physics/PhysicsBodyDynamics.h"

#include <span>

namespace Horo::Character::Detail {
    /** @brief Version-one fixed stack limit, additionally bounded by both worlds' configured work budgets. */
    inline constexpr std::size_t MaximumPushContacts = 128;

    /** @brief Immutable per-attempt policy. Masses are kilograms, impulse limits are newton seconds. */
    struct CharacterPushProfile final {
        float virtualMass{};
        float minimumMass{};
        float maximumMass{};
        float normalTransfer{};
        float tangentTransfer{};
        float perContact{};
        float perBody{};
        float perTick{};
        std::uint32_t maximumBodies{};
        Physics::PhysicsWakePolicy wake{Physics::PhysicsWakePolicy::PreserveSleeping};
    };

    /** @brief Borrowed blocking evidence. The index within each sorted controller/body/child run is the contact ordinal. */
    struct CharacterPushContact final {
        CharacterControllerHandle controller;
        const CharacterSurfaceContact *hit{};
    };

    /** @brief Frozen Character tick. The enclosing Physics tick supplies scene, destination world and solver tick. */
    struct CharacterPushFrame final {
        CharacterPushProfile profile;
        Physics::PhysicsWorldId physicsWorld;
        std::uint64_t revision{};
        std::uint64_t filterGeneration{};
        std::uint64_t tick{};
        std::span<const CharacterPushContact> contacts;
    };
}  // namespace Horo::Character::Detail
