#include "../registration/DecisionNodeValidation.h"
#include "Horo/AI/DecisionNodeRegistration.h"

#include <algorithm>
#include <exception>
#include <limits>
#include <memory>
#include <new>

namespace Horo::AI {
    namespace {
        template <typename T> Result<T> Failure(const ErrorCodeDescriptor &code) {
            return Result<T>::Failure(MakeError(code));
        }

        /** @brief Checks executable admission and the optional graph owner before binding callbacks. */
        bool CanBind(const DecisionNodeGeneration &generation, const AiTaskOperationContext *operation) noexcept {
            return generation.CanAdmit() && (!operation || !operation->IsCancellationRequested());
        }

        struct NodeInstance final {
            DecisionNodeId node;
            DecisionNodeRole role;
            DecisionNodeFactoryBinding factory;
            IBehaviorTreeExecutor *instance{};
            std::optional<AiTaskOperationContext> operation;
            bool aborted{};
        };

        struct CallbackRequirement final {
            DecisionNodeId node;
            DecisionNodeRole role;
        };

        std::vector<CallbackRequirement> RequiredCallbacks(const BehaviorTreeExecutionPlan &plan) {
            std::vector<CallbackRequirement> result;
            for (const auto &node : plan.Nodes()) {
                if (node.execution.operation == BehaviorTreeOperation::Task)
                    result.push_back({node.execution.id, DecisionNodeRole::Task});
                if (node.execution.operation == BehaviorTreeOperation::BlackboardCheck)
                    result.push_back({node.execution.id, DecisionNodeRole::Condition});
            }
            for (const auto &service : plan.Services())
                result.push_back({service.id, DecisionNodeRole::Service});
            return result;
        }

        bool MatchesRequirement(const DecisionPlanBlackboardBinding &binding, const DecisionBlackboardRequirement &required) {
            if (binding.kind != required.kind || binding.cardinality != required.cardinality)
                return false;
            if (required.access == BlackboardKeyAccess::ReadWrite && binding.access != BlackboardKeyAccess::ReadWrite)
                return false;
            if (required.presence == BlackboardKeyPresence::Required && binding.presence != BlackboardKeyPresence::Required)
                return false;
            return !required.requireDefault || binding.defaultValue.has_value();
        }

        Result<void> ValidateBoundRequirements(const DecisionAssetPlan &plan, const DecisionPlanNode &node,
                                               const DecisionNodeDescriptor &descriptor) {
            const auto bindings = plan.BindingsForNode(node.id);
            for (const auto &required : descriptor.requirements) {
                const auto found = std::ranges::find(bindings, required.key, &DecisionPlanBlackboardBinding::key);
                if (found == bindings.end())
                    return Failure<void>(AIErrors::DecisionAssetBindingMissing);
                if (!MatchesRequirement(*found, required))
                    return Failure<void>(AIErrors::DecisionAssetDescriptorIncompatible);
            }
            return Result<void>::Success();
        }

        /** @brief Prevents provider callbacks from recursively entering the same execution owner. */
        class CallbackScope final {
        public:
            explicit CallbackScope(bool &active) noexcept : active_(active) {
                active_ = true;
            }

            CallbackScope(const CallbackScope &) = delete;
            CallbackScope &operator=(const CallbackScope &) = delete;

            ~CallbackScope() {
                active_ = false;
            }

        private:
            bool &active_;
        };
    }  // namespace

    class RegisteredDecisionNodeExecutor final : public IBehaviorTreeExecutor {
    public:
        explicit RegisteredDecisionNodeExecutor(std::shared_ptr<const DecisionNodeGeneration> generation)
            : generation_(std::move(generation)) {}

        RegisteredDecisionNodeExecutor(const RegisteredDecisionNodeExecutor &) = delete;
        RegisteredDecisionNodeExecutor &operator=(const RegisteredDecisionNodeExecutor &) = delete;
        RegisteredDecisionNodeExecutor(RegisteredDecisionNodeExecutor &&) = delete;
        RegisteredDecisionNodeExecutor &operator=(RegisteredDecisionNodeExecutor &&) = delete;

        ~RegisteredDecisionNodeExecutor() override {
            if (std::this_thread::get_id() != generation_->owner_ || invoking_)
                std::terminate();
            CallbackScope scope(invoking_);
            for (auto &node : nodes_) {
                Retire(node, AiTaskCancellationReason::OwnerShutdown);
                node.factory.destroy(node.factory.userData, node.instance);
            }
        }

        Result<void> Bind(const DecisionAssetPlan &plan, AiCapabilitySet capabilities,
                          std::span<const DecisionNodeConfiguration> configuration, const AiTaskOperationContext *operation) {
            if (configuration.size() > plan.Nodes().size())
                return Failure<void>(AIErrors::DecisionAssetSchemaInvalid);
            if (auto valid = ValidateConfiguration(plan, configuration); valid.HasError())
                return valid;
            CallbackScope scope(invoking_);
            const auto providerCount = std::ranges::count_if(plan.Nodes(), [](const auto &node) {
                return node.intrinsic == DecisionControlKind::Unspecified;
            });
            nodes_.reserve(static_cast<std::size_t>(providerCount));
            for (const auto &node : plan.Nodes()) {
                if (node.intrinsic != DecisionControlKind::Unspecified)
                    continue;
                const auto resolved = Resolve(node, capabilities);
                if (resolved.HasError())
                    return Result<void>::Failure(resolved.ErrorValue());
                if (auto bound = BindNode(plan, node, resolved.Value(), configuration, nullptr, nullptr, operation); bound.HasError())
                    return bound;
            }
            return Result<void>::Success();
        }

        Result<void> BindExecutable(const BehaviorTreeExecutionPlan &execution, AiCapabilitySet capabilities,
                                    std::span<const DecisionNodeConfiguration> configuration, IDecisionQueryTaskBinder *queryTasks,
                                    const AiTaskOperationContext *operation) {
            const auto &plan = execution.Bindings();
            if (auto valid = ValidateConfiguration(plan, configuration); valid.HasError())
                return valid;
            const auto callbacks = RequiredCallbacks(execution);
            CallbackScope scope(invoking_);
            nodes_.reserve(callbacks.size());
            for (const auto &required : callbacks) {
                const auto node = std::ranges::find(plan.Nodes(), required.node, &DecisionPlanNode::id);
                if (node == plan.Nodes().end())
                    return Failure<void>(AIErrors::DecisionAssetDescriptorMissing);
                auto resolved = Resolve(*node, capabilities);
                if (resolved.HasError())
                    return Result<void>::Failure(resolved.ErrorValue());
                if (generation_->contracts_[resolved.Value()].role != required.role)
                    return Failure<void>(AIErrors::DecisionAssetSchemaInvalid);
                if (auto bound = BindNode(plan, *node, resolved.Value(), configuration, &execution, queryTasks, operation);
                    bound.HasError())
                    return bound;
            }
            return Result<void>::Success();
        }

        void Pump() noexcept override {
            if (!OwnerAvailable())
                return;
            CallbackScope scope(invoking_);
            for (auto &node : nodes_) {
                if (generation_->CanAdmit())
                    node.instance->Pump();
                else
                    Retire(node, AiTaskCancellationReason::AgentGenerationRetired);
            }
        }

        Result<AiTaskState> Start(const BehaviorTreeEvaluationContext &context, const AiTaskOperationContext &operation) noexcept override {
            if (!Callable())
                return Failure<AiTaskState>(AIErrors::RuntimeUnavailable);
            auto *node = Find(context.node, DecisionNodeRole::Task);
            if (!node || node->operation)
                return Failure<AiTaskState>(AIErrors::TaskTransitionInvalid);
            if (!context.continuation.BindProvider(generation_))
                return Result<AiTaskState>::Success(AiTaskState::Cancelled);
            CallbackScope scope(invoking_);
            node->operation = operation;
            node->aborted = false;
            return AdmitTaskResult(node->instance->Start(context, operation));
        }

        Result<AiTaskState> Resume(const BehaviorTreeEvaluationContext &context,
                                   const AiTaskOperationContext &operation) noexcept override {
            if (!Callable())
                return Failure<AiTaskState>(AIErrors::RuntimeUnavailable);
            auto *node = FindOperation(operation);
            if (!node || node->node != context.node || node->aborted)
                return Failure<AiTaskState>(AIErrors::TaskContextInvalid);
            CallbackScope scope(invoking_);
            return AdmitTaskResult(node->instance->Resume(context, operation));
        }

        void Abort(const AiTaskOperationContext &operation, AiTaskCancellationReason reason) noexcept override {
            if (!OwnerAvailable())
                return;
            auto *node = FindOperation(operation);
            if (!node || node->aborted)
                return;
            CallbackScope scope(invoking_);
            node->aborted = true;
            node->instance->Abort(operation, reason);
        }

        void Cleanup(const AiTaskOperationContext &operation, const AiTaskTerminalResult &result) noexcept override {
            if (!OwnerAvailable())
                return;
            auto *node = FindOperation(operation);
            if (!node)
                return;
            CallbackScope scope(invoking_);
            node->operation.reset();
            node->instance->Cleanup(operation, result);
        }

        Result<bool> Check(const BehaviorTreeEvaluationContext &context) noexcept override {
            if (!Callable())
                return Failure<bool>(AIErrors::RuntimeUnavailable);
            auto *node = Find(context.node, DecisionNodeRole::Condition);
            if (!node)
                return Failure<bool>(AIErrors::DecisionAssetDescriptorMissing);
            CallbackScope scope(invoking_);
            return AdmitResult(node->instance->Check(context));
        }

        Result<void> Service(const BehaviorTreeEvaluationContext &context) noexcept override {
            if (!Callable())
                return Failure<void>(AIErrors::RuntimeUnavailable);
            auto *node = Find(context.node, DecisionNodeRole::Service);
            if (!node)
                return Failure<void>(AIErrors::DecisionAssetDescriptorMissing);
            CallbackScope scope(invoking_);
            return AdmitResult(node->instance->Service(context));
        }

    private:
        /** @brief Routes withdrawn task results through the behavior tree's abort and cleanup path. */
        Result<AiTaskState> AdmitTaskResult(Result<AiTaskState> result) const noexcept {
            if (!generation_->CanAdmit())
                return Result<AiTaskState>::Success(AiTaskState::Cancelled);
            return result;
        }

        /** @brief Rejects callback results when their generation is withdrawn during the call. */
        template <typename T> Result<T> AdmitResult(Result<T> result) const noexcept {
            if (!generation_->CanAdmit())
                return Failure<T>(AIErrors::RuntimeUnavailable);
            return result;
        }

        static Result<void> ValidateConfiguration(const DecisionAssetPlan &plan, std::span<const DecisionNodeConfiguration> configuration) {
            if (configuration.size() > plan.Nodes().size())
                return Failure<void>(AIErrors::DecisionAssetLimitExceeded);
            std::vector<DecisionNodeId> seen;
            for (const auto &entry : configuration) {
                if (const auto node = std::ranges::find(plan.Nodes(), entry.node, &DecisionPlanNode::id);
                    node == plan.Nodes().end() || node->intrinsic != DecisionControlKind::Unspecified)
                    return Failure<void>(AIErrors::DecisionAssetSchemaInvalid);
                if (std::ranges::find(seen, entry.node) != seen.end())
                    return Failure<void>(AIErrors::DescriptorConflict);
                seen.push_back(entry.node);
            }
            return Result<void>::Success();
        }

        Result<std::size_t> Resolve(const DecisionPlanNode &node, AiCapabilitySet capabilities) const {
            const auto &contracts = generation_->contracts_;
            const auto found = std::ranges::find(contracts, node.type, [](const auto &contract) {
                return contract.descriptor.type;
            });
            if (found == contracts.end())
                return Failure<std::size_t>(AIErrors::DecisionAssetDescriptorMissing);
            if (found->descriptor.origin != node.origin)
                return Failure<std::size_t>(AIErrors::DecisionAssetDescriptorIncompatible);
            if ((capabilities.bits & found->capabilities.bits) != found->capabilities.bits)
                return Failure<std::size_t>(AIErrors::CapabilityUnavailable);
            const auto index = static_cast<std::size_t>(found - contracts.begin());
            if (!generation_->factories_[index].create)
                return Failure<std::size_t>(AIErrors::DecisionAssetDescriptorMissing);
            return Result<std::size_t>::Success(index);
        }

        /** @brief Owns a compiled query task using the same operation and teardown routing as native nodes. */
        Result<void> BindQueryTask(const BehaviorTreeExecutionPlan *execution, IDecisionQueryTaskBinder *binder,
                                   const DecisionNodeConfiguration *configuration) {
            if (!execution || !binder)
                return Failure<void>(AIErrors::CapabilityUnavailable);
            if (!configuration)
                return Failure<void>(AIErrors::DecisionAssetSchemaInvalid);
            auto bound = binder->BindQueryTask(*execution, *configuration);
            if (bound.HasError())
                return Result<void>::Failure(bound.ErrorValue());
            auto task = std::move(bound).Value();
            if (!task)
                return Failure<void>(AIErrors::RuntimeUnavailable);
            static constexpr DecisionNodeFactoryBinding owner{.destroy = [](void *, IBehaviorTreeExecutor *instance) noexcept {
                delete instance;
            }};
            nodes_.push_back({.node = configuration->node, .role = DecisionNodeRole::Task, .factory = owner, .instance = task.get()});
            static_cast<void>(task.release());
            return Result<void>::Success();
        }

        Result<void> BindNode(const DecisionAssetPlan &plan, const DecisionPlanNode &node, std::size_t index,
                              std::span<const DecisionNodeConfiguration> configuration, const BehaviorTreeExecutionPlan *execution,
                              IDecisionQueryTaskBinder *queryTasks, const AiTaskOperationContext *operation) {
            const auto &contract = generation_->contracts_[index];
            if (auto matched = ValidateBoundRequirements(plan, node, contract.descriptor); matched.HasError())
                return matched;
            const auto found = std::ranges::find(configuration, node.id, &DecisionNodeConfiguration::node);
            const std::span<const BehaviorTreeProperty> values =
                found == configuration.end() ? std::span<const BehaviorTreeProperty>{} : found->properties;
            auto properties = Detail::BindDecisionProperties(contract, values);
            if (properties.HasError())
                return Result<void>::Failure(properties.ErrorValue());
            if (!CanBind(*generation_, operation))
                return Failure<void>(AIErrors::RuntimeUnavailable);
            const auto &bound = properties.Value();
            if (std::ranges::find(bound, BehaviorTreePropertyKind::QueryOutput, &BehaviorTreeProperty::kind) != bound.end()) {
                if (contract.role != DecisionNodeRole::Task)
                    return Failure<void>(AIErrors::DecisionAssetSchemaInvalid);
                auto task = BindQueryTask(execution, queryTasks, found == configuration.end() ? nullptr : std::to_address(found));
                return CanBind(*generation_, operation) ? std::move(task) : Failure<void>(AIErrors::RuntimeUnavailable);
            }
            const auto factory = generation_->factories_[index];
            auto *instance = factory.create(factory.userData, properties.Value());
            if (!instance)
                return Failure<void>(AIErrors::RuntimeUnavailable);
            nodes_.push_back({.node = node.id, .role = contract.role, .factory = factory, .instance = instance});
            return CanBind(*generation_, operation) ? Result<void>::Success() : Failure<void>(AIErrors::RuntimeUnavailable);
        }

        bool OwnerAvailable() const noexcept {
            return std::this_thread::get_id() == generation_->owner_ && !invoking_;
        }

        bool Callable() const noexcept {
            return OwnerAvailable() && generation_->CanAdmit();
        }

        NodeInstance *Find(DecisionNodeId id, DecisionNodeRole role) noexcept {
            const auto found = std::ranges::find(nodes_, id, &NodeInstance::node);
            return found != nodes_.end() && found->role == role ? std::to_address(found) : nullptr;
        }

        NodeInstance *FindOperation(const AiTaskOperationContext &operation) noexcept {
            for (auto &node : nodes_) {
                if (!node.operation)
                    continue;
                const auto &owned = *node.operation;
                if (owned.task == operation.task && owned.agent == operation.agent && owned.taskDefinition == operation.taskDefinition)
                    return &node;
            }
            return nullptr;
        }

        static void Retire(NodeInstance &node, AiTaskCancellationReason reason) noexcept {
            if (!node.operation)
                return;
            const auto operation = std::move(*node.operation);
            node.operation.reset();
            if (!node.aborted)
                node.instance->Abort(operation, reason);
            node.instance->Cleanup(operation, {.state = AiTaskState::Cancelled, .failure = {}, .cancellationReason = reason});
            node.aborted = true;
        }

        std::shared_ptr<const DecisionNodeGeneration> generation_;
        std::vector<NodeInstance> nodes_;
        bool invoking_{};
    };

    std::uint64_t DecisionNodeGeneration::ExecutorStorageBytes(std::size_t providers) noexcept {
        if (providers > DecisionAssetValidationHardLimits::NodesPerAsset)
            return std::numeric_limits<std::uint64_t>::max();
        return sizeof(RegisteredDecisionNodeExecutor) + providers * sizeof(NodeInstance);
    }

    Result<std::unique_ptr<IBehaviorTreeExecutor>> DecisionNodeGeneration::CreateExecutor(
        std::shared_ptr<const DecisionNodeGeneration> self, const DecisionAssetPlan &plan, AiCapabilitySet capabilities,
        const std::span<const DecisionNodeConfiguration> configuration) const {
        return CreateExecutor(std::move(self), plan, capabilities, configuration, nullptr);
    }

    Result<std::unique_ptr<IBehaviorTreeExecutor>> DecisionNodeGeneration::CreateExecutor(
        std::shared_ptr<const DecisionNodeGeneration> self, const DecisionAssetPlan &plan, AiCapabilitySet capabilities,
        const std::span<const DecisionNodeConfiguration> configuration, const AiTaskOperationContext *operation) const {
        using Output = Result<std::unique_ptr<IBehaviorTreeExecutor>>;
        if (self.get() != this || !CanBind(*this, operation) || !capabilities.IsValid())
            return Output::Failure(MakeError(AIErrors::RuntimeUnavailable));
        try {
            auto result = std::make_unique<RegisteredDecisionNodeExecutor>(std::move(self));
            if (auto bound = result->Bind(plan, capabilities, configuration, operation); bound.HasError())
                return Output::Failure(bound.ErrorValue());
            if (!CanBind(*this, operation))
                return Output::Failure(MakeError(AIErrors::RuntimeUnavailable));
            return Output::Success(std::move(result));
        } catch (const std::bad_alloc &) {
            return Output::Failure(MakeError(AIErrors::DecisionAssetStorageUnavailable));
        } catch (...) {
            return Output::Failure(MakeError(AIErrors::RuntimeUnavailable));
        }
    }

    Result<std::unique_ptr<IBehaviorTreeExecutor>> DecisionNodeGeneration::CreateExecutor(
        std::shared_ptr<const DecisionNodeGeneration> self, const BehaviorTreeExecutionPlan &plan, AiCapabilitySet capabilities,
        std::span<const DecisionNodeConfiguration> configuration) const {
        return CreateExecutor(std::move(self), plan, capabilities, configuration, nullptr);
    }

    /** @copydoc DecisionNodeGeneration::CreateExecutor(std::shared_ptr<const DecisionNodeGeneration>,const BehaviorTreeExecutionPlan
     * &,AiCapabilitySet,std::span<const DecisionNodeConfiguration>,IDecisionQueryTaskBinder *) */
    Result<std::unique_ptr<IBehaviorTreeExecutor>> DecisionNodeGeneration::CreateExecutor(
        std::shared_ptr<const DecisionNodeGeneration> self, const BehaviorTreeExecutionPlan &plan, AiCapabilitySet capabilities,
        std::span<const DecisionNodeConfiguration> configuration, IDecisionQueryTaskBinder *queryTasks) const {
        return CreateExecutor(std::move(self), plan, capabilities, configuration, queryTasks, nullptr);
    }

    Result<std::unique_ptr<IBehaviorTreeExecutor>> DecisionNodeGeneration::CreateExecutor(
        std::shared_ptr<const DecisionNodeGeneration> self, const BehaviorTreeExecutionPlan &plan, AiCapabilitySet capabilities,
        std::span<const DecisionNodeConfiguration> configuration, IDecisionQueryTaskBinder *queryTasks,
        const AiTaskOperationContext *operation) const {
        using Output = Result<std::unique_ptr<IBehaviorTreeExecutor>>;
        if (self.get() != this || !CanBind(*this, operation) || !capabilities.IsValid())
            return Output::Failure(MakeError(AIErrors::RuntimeUnavailable));
        try {
            auto result = std::make_unique<RegisteredDecisionNodeExecutor>(std::move(self));
            if (auto bound = result->BindExecutable(plan, capabilities, configuration, queryTasks, operation); bound.HasError())
                return Output::Failure(bound.ErrorValue());
            if (!CanBind(*this, operation))
                return Output::Failure(MakeError(AIErrors::RuntimeUnavailable));
            return Output::Success(std::move(result));
        } catch (const std::bad_alloc &) {
            return Output::Failure(MakeError(AIErrors::DecisionAssetStorageUnavailable));
        } catch (...) {
            return Output::Failure(MakeError(AIErrors::RuntimeUnavailable));
        }
    }
}  // namespace Horo::AI
