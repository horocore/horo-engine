#pragma once

/** @file DecisionStateMachineAuthoring.h @brief Authored State Machine topology and action inspection helpers. */

#include "DecisionDocumentIntents.h"
#include "Horo/AI/StateMachine.h"

#include <optional>

namespace Horo::Editor {
    /** @brief Locates a typed provider action without depending on a widget position. */
    [[nodiscard]] constexpr auto StateMachineTaskSlot(StateMachineTaskPhase phase) noexcept
        -> std::optional<AI::StateMachineProviderAction> AI::StateMachineState::* {
        using enum StateMachineTaskPhase;
        switch (phase) {
            case Entry:
                return &AI::StateMachineState::entryProvider;
            case Update:
                return &AI::StateMachineState::updateProvider;
            case Exit:
                return &AI::StateMachineState::exitProvider;
            default:
                return nullptr;
        }
    }

    /** @brief Reports whether ordinary topology commands support every state in this machine. */
    [[nodiscard]] bool CanEditStateMachineTopology(const AI::StateMachineAssetDescriptor &machine);
}  // namespace Horo::Editor
