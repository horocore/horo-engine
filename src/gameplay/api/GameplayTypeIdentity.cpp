#include "GameplayIdentityValidation.h"
#include "Horo/Gameplay/BehaviorTypeId.h"
#include "Horo/Gameplay/ComponentTypeId.h"
#include "Horo/Gameplay/GameplayTypeIdentityErrors.h"

namespace Horo::Gameplay::GameplayErrors {
    namespace {
        const ErrorDomainId GameplayDomain{"horo.gameplay"};
    }

    const ErrorCodeDescriptor InvalidBehaviorTypeId{
        .domain = GameplayDomain,
        .code = ErrorCode{"gameplay.behavior_type_id_invalid"},
        .defaultSeverity = ErrorSeverity::Error,
        .summary = "The behavior type ID is invalid.",
        .remediationHint = "Use a lowercase game.<module>.<behavior> identifier.",
        .retryable = false,
        .userActionable = true,
    };
    const ErrorCodeDescriptor InvalidComponentTypeId{
        .domain = GameplayDomain,
        .code = ErrorCode{"gameplay.component_type_id_invalid"},
        .defaultSeverity = ErrorSeverity::Error,
        .summary = "The gameplay component type ID is invalid.",
        .remediationHint = "Use a lowercase game.<module>.<component> identifier.",
        .retryable = false,
        .userActionable = true,
    };
}  // namespace Horo::Gameplay::GameplayErrors

namespace Horo::Gameplay {
    /** @copydoc BehaviorTypeId::Parse */
    Result<BehaviorTypeId> BehaviorTypeId::Parse(const std::string_view value) {
        if (!Detail::IsNamespacedGameplayId(value, MaximumBehaviorTypeIdBytes))
            return Result<BehaviorTypeId>::Failure(MakeError(GameplayErrors::InvalidBehaviorTypeId));
        return Result<BehaviorTypeId>::Success(BehaviorTypeId{std::string{value}});
    }

    /** @copydoc BehaviorTypeId::Value */
    const std::string &BehaviorTypeId::Value() const noexcept {
        return value_;
    }

    /** @copydoc BehaviorTypeId::IsValid */
    bool BehaviorTypeId::IsValid() const noexcept {
        return !value_.empty();
    }

    /** @copydoc ComponentTypeId::Parse */
    Result<ComponentTypeId> ComponentTypeId::Parse(const std::string_view value) {
        if (!Detail::IsNamespacedGameplayId(value, MaximumComponentTypeIdBytes))
            return Result<ComponentTypeId>::Failure(MakeError(GameplayErrors::InvalidComponentTypeId));
        return Result<ComponentTypeId>::Success(ComponentTypeId{std::string{value}});
    }

    /** @copydoc ComponentTypeId::Value */
    const std::string &ComponentTypeId::Value() const noexcept {
        return value_;
    }

    /** @copydoc ComponentTypeId::IsValid */
    bool ComponentTypeId::IsValid() const noexcept {
        return !value_.empty();
    }
}  // namespace Horo::Gameplay
