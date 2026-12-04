#include "Horo/AI/EnvironmentQueryGameplayRegistry.h"

#include "BuiltinQueryDescriptorIds.h"
#include "Horo/AI/AIErrors.h"

#include <algorithm>
#include <utility>

namespace Horo::AI {
    using namespace Detail::PointQuery;

    QueryItemTypeId BuiltinQueryPointItemType() noexcept {
        return QueryItemTypeId::Create(PointItem).Value();
    }

    bool IsGameplayPointTest(const QueryTestDescriptor &descriptor) noexcept {
        return descriptor.inputItemType.Value() == PointItem && descriptor.origin.kind == QueryDescriptorSourceKind::Native &&
               descriptor.origin != BuiltinOrigin();
    }

    Result<GameplayQueryTestRegistry> GameplayQueryTestRegistry::Capture(const QuerySchemaRegistry &schema,
                                                                         const std::span<const GameplayQueryPointBinding> bindings,
                                                                         std::shared_ptr<const void> generation,
                                                                         CancellationToken retirement, NativeGameplayQueryAdmission native,
                                                                         const std::span<const QueryTestId> deterministic) {
        using Registry = Result<GameplayQueryTestRegistry>;
        if (bindings.size() > EnvironmentQuerySchemaLimits::Tests || deterministic.size() > bindings.size())
            return Registry::Failure(MakeError(AIErrors::EnvironmentQueryLimitExceeded));
        if (!generation || retirement.IsCancellationRequested())
            return Registry::Failure(MakeError(AIErrors::EnvironmentQueryContextStale));
        GameplayQueryTestRegistry captured;
        captured.generation_ = std::move(generation);
        captured.retirement_ = std::move(retirement);
        captured.native_ = std::move(native);
        captured.bindings_.reserve(bindings.size());
        for (const auto &binding : bindings) {
            const auto *descriptor = schema.Find(binding.test);
            if (!descriptor || descriptor->origin == BuiltinOrigin() || descriptor->origin != binding.origin ||
                descriptor->inputItemType.Value() != PointItem || !binding.evaluate)
                return Registry::Failure(MakeError(AIErrors::EnvironmentQueryDescriptorUnavailable));
            if ((!binding.requiredFilter && !binding.score) || binding.workUnits == 0 ||
                binding.workUnits > EnvironmentQuerySchemaLimits::MaximumResults * 16U)
                return Registry::Failure(MakeError(AIErrors::EnvironmentQuerySchemaInvalid));
            captured.bindings_.push_back(binding);
        }
        std::ranges::sort(captured.bindings_, {}, &GameplayQueryPointBinding::test);
        if (std::ranges::adjacent_find(captured.bindings_, {}, &GameplayQueryPointBinding::test) != captured.bindings_.end())
            return Registry::Failure(MakeError(AIErrors::EnvironmentQueryIdentityConflict));
        captured.deterministic_.assign(deterministic.begin(), deterministic.end());
        std::ranges::sort(captured.deterministic_);
        if (std::ranges::adjacent_find(captured.deterministic_) != captured.deterministic_.end())
            return Registry::Failure(MakeError(AIErrors::EnvironmentQueryIdentityConflict));
        for (const auto test : captured.deterministic_) {
            const auto *binding = captured.Find(test);
            if (!binding || binding->state)
                return Registry::Failure(MakeError(AIErrors::EnvironmentQueryStageUnsupported));
        }
        return Registry::Success(std::move(captured));
    }

    bool GameplayQueryTestRegistry::IsCurrent() const noexcept {
        return generation_ && !retirement_.IsCancellationRequested() &&
               (!native_.current || native_.current->load(std::memory_order_acquire));
    }

    bool GameplayQueryTestRegistry::CanEvaluate() const noexcept {
        return IsCurrent() && (!native_.active || native_.active->load(std::memory_order_acquire));
    }

    const GameplayQueryPointBinding *GameplayQueryTestRegistry::Find(const QueryTestId test) const noexcept {
        const auto found = std::ranges::lower_bound(bindings_, test, {}, &GameplayQueryPointBinding::test);
        return found != bindings_.end() && found->test == test ? &*found : nullptr;
    }

    bool GameplayQueryTestRegistry::Contains(const QueryTestId test) const noexcept {
        return Find(test) != nullptr;
    }

    bool GameplayQueryTestRegistry::UsesTests(const EnvironmentQueryPlan &plan) const noexcept {
        return std::ranges::any_of(plan.Stages(), [this](const auto &stage) {
            return Find(stage.test) != nullptr;
        });
    }

    bool GameplayQueryTestRegistry::SupportsDeterministic(const EnvironmentQueryPlan &plan) const noexcept {
        return std::ranges::all_of(plan.Stages(), [this](const auto &stage) {
            return !Contains(stage.test) || std::ranges::binary_search(deterministic_, stage.test);
        });
    }
}  // namespace Horo::AI
