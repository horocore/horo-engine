#include "Horo/Gameplay/NativeDecisionNode.h"

namespace {
    using namespace Horo;
    using namespace Horo::AI;

    constexpr std::uint64_t GuardProvider = 83001;
    constexpr std::uint64_t PatrolQuery = 83008;
    constexpr std::uint64_t PatrolQueryResult = 83009;
    constexpr std::uint64_t PointItemType = 5210473793146978305;
    constexpr std::uint64_t PatrolPointKey = 2;

    /** @brief Declares the authored patrol point query, whose execution belongs to the Scene query binder. */
    class ChoosePatrolPoint final : public IBehaviorTreeExecutor {
    public:
        static DecisionNodeContract DescribeDecisionNode() {
            DecisionNodeContract contract;
            contract.descriptor.origin = {DecisionDescriptorSourceKind::Native, DecisionProviderId::Create(GuardProvider).Value(), 1};
            const auto key = BlackboardKeyId::Create(PatrolPointKey).Value();
            contract.descriptor.requirements = {
                {.key = key, .kind = BlackboardValueKind::WorldCoordinate, .access = BlackboardKeyAccess::ReadWrite}};
            const BehaviorTreeQueryOutput output{QueryId::Create(PatrolQuery).Value(),
                                                 QueryResultSchemaId::Create(PatrolQueryResult).Value(),
                                                 1,
                                                 QueryItemTypeId::Create(PointItemType).Value(),
                                                 key,
                                                 30};
            contract.properties.emplace_back(BehaviorTreePropertyId::Create(1).Value(), "Patrol query output",
                                             BehaviorTreePropertyKind::QueryOutput, output);
            return contract;
        }

        explicit ChoosePatrolPoint(std::span<const BehaviorTreeProperty>) {}

        Result<AiTaskState> Start(const BehaviorTreeEvaluationContext &, const AiTaskOperationContext &) noexcept override {
            return Result<AiTaskState>::Failure(MakeError(AIErrors::TaskContextInvalid));
        }

        Result<AiTaskState> Resume(const BehaviorTreeEvaluationContext &, const AiTaskOperationContext &) noexcept override {
            return Result<AiTaskState>::Failure(MakeError(AIErrors::TaskContextInvalid));
        }

        void Abort(const AiTaskOperationContext &, AiTaskCancellationReason) noexcept override {}

        void Cleanup(const AiTaskOperationContext &, const AiTaskTerminalResult &) noexcept override {}

        Result<bool> Check(const BehaviorTreeEvaluationContext &) noexcept override {
            return Result<bool>::Failure(MakeError(AIErrors::TaskContextInvalid));
        }

        Result<void> Service(const BehaviorTreeEvaluationContext &) noexcept override {
            return Result<void>::Failure(MakeError(AIErrors::TaskContextInvalid));
        }
    };
}  // namespace

HORO_AI_NODE(ChoosePatrolPoint, "83018")
