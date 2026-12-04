#include "Horo/AI/AISceneModel.h"

#include "Horo/AI/AIErrors.h"

#include <functional>
#include <set>
#include <string>
#include <unordered_set>
#include <utility>

namespace Horo::AI {
    namespace {
        // Checked hash storage allocates iterator bookkeeping inside noexcept.
#if defined(_MSVC_STL_VERSION) && _ITERATOR_DEBUG_LEVEL != 0
        template <class Key, class Hash = std::hash<Key>> using ValidationSet = std::set<Key>;
#else
        template <class Key, class Hash = std::hash<Key>> using ValidationSet = std::unordered_set<Key, Hash>;
#endif

        /** @brief Reserves bucket capacity only for the compiled index representation. */
        template <class Index> void ReserveValidationIndex(Index &index, const std::size_t count) {
            if constexpr (requires { index.reserve(count); })
                index.reserve(count);
        }

        [[nodiscard]] Result<void> Failure(const ErrorCodeDescriptor &descriptor, std::string message) {
            return Result<void>::Failure(MakeError(descriptor, std::move(message)));
        }

        [[nodiscard]] bool IsValid(const AiStartupPolicy policy) noexcept {
            return policy < AiStartupPolicy::Count;
        }

        [[nodiscard]] bool IsValid(const DecisionPlanKind kind) noexcept {
            return kind < DecisionPlanKind::Count;
        }
    }  // namespace

    /** @copydoc ValidateAiAgentComponent */
    Result<void> ValidateAiAgentComponent(const AiAgentComponent &component) {
        if (!component.agent.IsValid() || component.schemaVersion != CurrentAiSceneComponentSchemaVersion ||
            !IsValid(component.startupPolicy))
            return Failure(AIErrors::SceneComponentInvalid,
                           "AI agent components require a valid identity, schema version, and startup policy.");
        return Result<void>::Success();
    }

    /** @copydoc ValidateAiControllerComponent */
    Result<void> ValidateAiControllerComponent(const AiControllerComponent &component) {
        if (!component.controller.IsValid() || !component.decisionAsset.IsValid() || !component.blackboardSchema.IsValid() ||
            !IsValid(component.decisionKind) || component.schemaVersion != CurrentAiSceneComponentSchemaVersion ||
            !IsValid(component.startupPolicy) || !component.requiredCapabilities.IsValid())
            return Failure(AIErrors::SceneComponentInvalid,
                           "AI controller components require valid controller, decision, schema, capability, and policy values.");
        return Result<void>::Success();
    }

    /** @copydoc ValidateAiSceneComponents */
    Result<void> ValidateAiSceneComponents(const std::span<const AiSceneComponentView> components) {
        ValidationSet<std::uint64_t> agents;
        ReserveValidationIndex(agents, components.size());
        for (const AiSceneComponentView component : components) {
            if (component.agent != nullptr) {
                if (const Result<void> valid = ValidateAiAgentComponent(*component.agent); valid.HasError())
                    return valid;
                if (!agents.insert(component.agent->agent.Value()).second)
                    return Failure(AIErrors::DescriptorConflict, "AI agent identities must be unique within one committed Scene snapshot.");
            }
            if (component.controller != nullptr) {
                if (const Result<void> valid = ValidateAiControllerComponent(*component.controller); valid.HasError())
                    return valid;
            }
        }
        return Result<void>::Success();
    }
}  // namespace Horo::AI
