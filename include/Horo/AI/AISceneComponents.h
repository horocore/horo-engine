#pragma once

/**
 * @file AISceneComponents.h
 * @brief Typed authored AI scene components and activation descriptor contracts.
 */

#include "Horo/AI/AISceneModel.h"
#include "Horo/AI/DecisionAssetValidation.h"
#include "Horo/AI/PerceptionDescriptorRegistry.h"
#include "Horo/AI/PerceptionFiltering.h"
#include "Horo/Foundation/Result.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

namespace Horo::AI {
    class CookedDecisionPlan;

    /** @brief Paired writable collections; the smaller admitted key capacity bounds the atomic projection. */
    struct PerceptionBlackboardProjection final {
        BlackboardKeyId sources;   /**< EntityReference collection; exact admitted identities. */
        BlackboardKeyId positions; /**< WorldCoordinate collection; last-known memory facts only. */

        /**
         * @brief Validates the declared projection against the controller schema before sensing begins.
         * @param schema Captured blackboard schema for the recipient.
         * @return The shared item limit or a typed key, access or type failure.
         */
        [[nodiscard]] Result<std::size_t> Validate(const BlackboardSchema &schema) const;
    };

    /** @brief Inert authored endpoint selection resolved against the host's admitted Perception registry. */
    struct AiControllerPerceptionEndpoints final {
        static constexpr std::size_t MaximumSenses = 16;
        std::shared_ptr<const PerceptionDescriptorRegistry> registry;
        std::vector<PerceptionListenerTypeId> listeners;
        std::vector<SenseTypeId> sources;
        PerceptionParticipantFilter participant;
        PerceptionListenerFilter listenerFilter;
        std::vector<DecisionWakePerceptionDependency> decisionWatches;      /**< Nonempty selects event-only cooked execution. */
        std::optional<PerceptionBlackboardProjection> blackboardProjection; /**< Optional Scene-owned synchronized projection. */
    };

    /**
     * @brief Fully admitted immutable controller dependencies used during scene activation.
     * @details A descriptor is inert metadata. It owns no runtime lifecycle and invoking validation does not register or activate anything.
     */
    struct AiControllerDescriptor final {
        ControllerTypeId controller;
        DecisionGraphAssetId decisionAsset;
        DecisionPlanKind decisionKind{DecisionPlanKind::BehaviorTree};
        std::shared_ptr<const BlackboardSchema> blackboardSchema;
        std::shared_ptr<const DecisionAssetPlan> decisionPlan;
        std::shared_ptr<const AiControllerPerceptionEndpoints> perceptionEndpoints;
        std::shared_ptr<const CookedDecisionPlan> cookedPlan; /**< Optional executable closure with these exact root bindings. */
    };

    /**
     * @brief Validates one immutable controller dependency descriptor.
     * @param descriptor Descriptor and its admitted plan/schema snapshots.
     * @return Success or a typed controller descriptor error.
     */
    [[nodiscard]] Result<void> ValidateAiControllerDescriptor(const AiControllerDescriptor &descriptor);

    /**
     * @brief Checks that an authored controller exactly matches its admitted descriptor.
     * @param component Authored controller binding.
     * @param descriptor Immutable descriptor selected by controller identity.
     * @return Success or AIErrors::ControllerDescriptorIncompatible.
     */
    [[nodiscard]] Result<void> ValidateAiControllerBinding(const AiControllerComponent &component,
                                                           const AiControllerDescriptor &descriptor);
}  // namespace Horo::AI
