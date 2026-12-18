#include "Horo/AI/AIErrors.h"
#include "Horo/AI/AINavigationMovementTask.h"
#include "Horo/Navigation/NavigationErrors.h"
#include "NavigationCoordinates.h"

#include <utility>
#include <variant>

namespace Horo::AI {
    namespace {
        using namespace Navigation;
        using Request = Result<NavigationMovementRequest>;

        Request RestorePoint(const Math::WorldCoordinate64 &point, const AiNavigationRestoreBinding &binding,
                             NavigationMovementRequest policy) {
            if (policy.mode != NavigationMovementMode::MoveTo)
                return Request::Failure(MakeError(AIErrors::BlackboardValueInvalid));
            const auto local = Detail::NavigationPoint(point, binding.origin);
            if (local.HasError())
                return Request::Failure(local.ErrorValue());
            policy.entity.reset();
            policy.destination = local.Value();
            return Request::Success(std::move(policy));
        }

        Request RestoreTarget(const BlackboardStoredEntityReference &reference, NavigationMovementRequest policy,
                              const NavigationMovementObservation &current) {
            const auto scene = current.binding.scene;
            const NavigationAgentOwner target{scene, reference.slot, reference.generation};
            if (!reference.IsValid() || reference.sceneIncarnation != scene.Value() || !current.target || current.target->owner != target ||
                !current.target->revision)
                return Request::Failure(MakeError(AIErrors::CanonicalRestoreStale));
            policy.entity = target;
            policy.destination = {};
            return Request::Success(std::move(policy));
        }
    }  // namespace

    /** @copydoc RestoreNavigationIntent */
    Request RestoreNavigationIntent(const AiRuntimeCapability &ai, AgentHandle agent, const AiNavigationRestoreBinding &binding,
                                    NavigationMovementRequest policy, const NavigationMovementObservation &current) {
        if (!current.binding.IsValid() || !policy.capabilityRevision || !ValidateNavigationOutcomeProvenance(current.path.provenance) ||
            current.path.provenance.originRevision != binding.originRevision || current.path.provenance.world != current.binding.world)
            return Request::Failure(MakeError(NavigationErrors::StaleSnapshot));
        if (policy.mode >= NavigationMovementMode::Count)
            return Request::Failure(MakeError(AIErrors::BlackboardValueInvalid));
        const auto owner = ai.ResolveAgentOwner(agent);
        if (owner.HasError())
            return Request::Failure(owner.ErrorValue());
        if (owner.Value().runtime.value != current.binding.scene.Value())
            return Request::Failure(MakeError(AIErrors::CanonicalRestoreStale));
        const auto goal = ai.ReadBlackboard(agent, binding.goal);
        if (goal.HasError())
            return Request::Failure(goal.ErrorValue());
        const auto *scalar = goal.Value() ? std::get_if<BlackboardScalarValue>(&*goal.Value()) : nullptr;
        if (!scalar)
            return Request::Failure(MakeError(AIErrors::BlackboardValueInvalid));
        if (const auto *point = std::get_if<Math::WorldCoordinate64>(scalar))
            return RestorePoint(*point, binding, std::move(policy));
        if (const auto *target = std::get_if<BlackboardStoredEntityReference>(scalar))
            return RestoreTarget(*target, std::move(policy), current);
        return Request::Failure(MakeError(AIErrors::BlackboardValueInvalid));
    }
}  // namespace Horo::AI
