#pragma once

#include "editor/core/document/SceneDocumentInternal.h"

namespace Horo::Editor::SceneDocumentDetail {
    struct PreparedDuplicatedComponents final {
        SceneObjectComponentSet components;
        std::optional<std::uint64_t> aiAgentId;
    };

    struct DuplicatedIdentityCounters final {
        std::uint64_t aiAgentId;
        std::uint64_t behaviorInstanceId;
        std::uint64_t navigationSurfaceId;
        std::uint64_t navigationRegionId;
        std::uint64_t navigationModifierId;
        std::uint64_t navigationLinkId;
    };

    struct PreparedDuplicatedObject final {
        SceneObjectComponentSet components;
        DuplicatedIdentityCounters counters;
    };

    /** @brief Copies, regenerates, and validates component identities for one duplicated scene object. */
    [[nodiscard]] inline Result<PreparedDuplicatedComponents> PrepareDuplicatedComponents(
        const std::span<const SceneObjectSnapshot> objects, const SceneObjectSnapshot &source, const DuplicatedIdentityCounters &counters) {
        PreparedDuplicatedComponents prepared{.components = source.components};
        if (prepared.components.aiAgent) {
            if (counters.aiAgentId == 0)
                return Result<PreparedDuplicatedComponents>::Failure(
                    MakeError(AI::AIErrors::AgentCapacityExceeded, "AI agent identities are exhausted for this document session."));
            const auto duplicateAgent = AI::AgentId::Create(counters.aiAgentId);
            if (duplicateAgent.HasError())
                return Result<PreparedDuplicatedComponents>::Failure(duplicateAgent.ErrorValue());
            prepared.components.aiAgent->agent = duplicateAgent.Value();
            prepared.aiAgentId = counters.aiAgentId;
        }
        if (Result<void> regenerated =
                RegenerateDuplicatedNavigationIdentities(prepared.components, counters.navigationSurfaceId, counters.navigationRegionId,
                                                         counters.navigationModifierId, counters.navigationLinkId);
            regenerated.HasError())
            return Result<PreparedDuplicatedComponents>::Failure(regenerated.ErrorValue());
        if (Result<void> navigation = ValidateSceneNavigationComponents(objects, std::nullopt, &prepared.components); navigation.HasError())
            return Result<PreparedDuplicatedComponents>::Failure(navigation.ErrorValue());
        if (Result<void> ai = ValidateSceneAiComponents(objects, std::nullopt, &prepared.components); ai.HasError())
            return Result<PreparedDuplicatedComponents>::Failure(ai.ErrorValue());
        return Result<PreparedDuplicatedComponents>::Success(std::move(prepared));
    }

    /** @brief Regenerates all identity-bearing component values and returns their staged counters. */
    [[nodiscard]] inline Result<DuplicatedIdentityCounters> PrepareDuplicatedIdentityCounters(
        SceneObjectComponentSet &components, const std::optional<std::uint64_t> duplicatedAiAgentId, DuplicatedIdentityCounters next) {
        if (duplicatedAiAgentId.has_value())
            next.aiAgentId = *duplicatedAiAgentId == std::numeric_limits<std::uint64_t>::max() ? 0 : *duplicatedAiAgentId + 1;
        for (Gameplay::BehaviorComponent &behavior : components.behaviors) {
            if (next.behaviorInstanceId == 0)
                return Result<DuplicatedIdentityCounters>::Failure(
                    MakeDocumentError(SceneDocumentErrors::InvalidBehavior, "Behavior instance identity space is exhausted."));
            behavior.instanceId = Gameplay::BehaviorInstanceId{next.behaviorInstanceId};
            next.behaviorInstanceId =
                next.behaviorInstanceId == std::numeric_limits<std::uint64_t>::max() ? 0 : next.behaviorInstanceId + 1;
        }
        ObserveNavigationComponentIds(components, next.navigationSurfaceId, next.navigationRegionId, next.navigationModifierId,
                                      next.navigationLinkId);
        return Result<DuplicatedIdentityCounters>::Success(next);
    }

    /** @brief Prepares one complete duplicate and stages every counter it would consume. */
    [[nodiscard]] inline Result<PreparedDuplicatedObject> PrepareDuplicatedObject(const std::span<const SceneObjectSnapshot> objects,
                                                                                  const SceneObjectSnapshot &source,
                                                                                  const DuplicatedIdentityCounters &counters) {
        auto preparedComponents = PrepareDuplicatedComponents(objects, source, counters);
        if (preparedComponents.HasError())
            return Result<PreparedDuplicatedObject>::Failure(preparedComponents.ErrorValue());
        PreparedDuplicatedComponents prepared = std::move(preparedComponents).Value();
        auto nextCounters = PrepareDuplicatedIdentityCounters(prepared.components, prepared.aiAgentId, counters);
        if (nextCounters.HasError())
            return Result<PreparedDuplicatedObject>::Failure(nextCounters.ErrorValue());
        return Result<PreparedDuplicatedObject>::Success(
            PreparedDuplicatedObject{std::move(prepared.components), std::move(nextCounters).Value()});
    }
}  // namespace Horo::Editor::SceneDocumentDetail
