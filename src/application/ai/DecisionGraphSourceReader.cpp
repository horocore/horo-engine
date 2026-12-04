#include "Horo/Application/DecisionGraphSourceReader.h"

#include "Horo/AI/DecisionPlanCodec.h"
#include "Horo/Application/DecisionCookErrors.h"
#include "Horo/Assets/AssetCookInputSnapshot.h"

#include <array>

namespace Horo::Application {
    namespace {
        void RebaseRequirements(std::vector<AI::DecisionBlackboardRequirement> &requirements, const SourceLocation &location) {
            for (auto &requirement : requirements)
                requirement.source = location;
        }

        void RebaseAction(std::optional<AI::StateMachineProviderAction> &action, const SourceLocation &location) {
            if (!action)
                return;
            action->binding.source = location;
            RebaseRequirements(action->binding.requirements, location);
        }

        Result<void> RebaseTree(AI::DecisionGraphSource &source, const SourceLocation &location) {
            const auto &tree = std::get<std::shared_ptr<const AI::BehaviorTreeAsset>>(source.body);
            auto data = tree->Data();
            for (auto &node : data.nodes) {
                node.source = location;
                RebaseRequirements(node.requirements, location);
            }
            auto captured = AI::BehaviorTreeAsset::Capture(std::move(data));
            if (captured.HasError())
                return Result<void>::Failure(captured.ErrorValue());
            source.body = std::make_shared<const AI::BehaviorTreeAsset>(std::move(captured).Value());
            return Result<void>::Success();
        }

        void RebaseMachine(AI::StateMachineAssetDescriptor &machine, const SourceLocation &location) {
            for (auto &state : machine.states) {
                state.source = location;
                RebaseAction(state.entryProvider, location);
                RebaseAction(state.updateProvider, location);
                RebaseAction(state.exitProvider, location);
            }
            for (auto &transition : machine.transitions) {
                transition.location = location;
                RebaseRequirements(transition.requirements, location);
            }
        }

        /** @brief Rebase the typed Utility root and provider diagnostics to the authoritative source path. */
        void RebaseUtility(AI::UtilityDecisionSource &utility, const SourceLocation &location) {
            RebaseRequirements(utility.requirements, location);
            for (auto &option : utility.options) {
                option.provider.source = location;
                RebaseRequirements(option.provider.requirements, location);
            }
        }

    }  // namespace

    /** @copydoc DecodeRegisteredDecisionGraphSource */
    Result<AI::DecisionGraphSource> DecodeRegisteredDecisionGraphSource(const Assets::AssetCookPinnedSource &file,
                                                                        AI::DecisionCompilationLimits limits) {
        AI::DecisionGraphAssetId root;
        auto decoded = AI::DecisionPlanCodec::DecodeSource(file.bytes, root, {.compilation = limits});
        if (decoded.HasError())
            return Result<AI::DecisionGraphSource>::Failure(decoded.ErrorValue());
        if (decoded.Value().size() != 1 || decoded.Value().front().asset != root)
            return Result<AI::DecisionGraphSource>::Failure(MakeError(DecisionCookErrors::Invalid));
        auto graphs = std::move(decoded).Value();
        auto source = std::move(graphs.front());
        constexpr std::array types{DecisionBehaviorTreeSourceType, DecisionStateMachineSourceType, DecisionUtilitySourceType};
        const bool tree = source.body.index() == 0;
        if (file.record.type.Value() != types[source.body.index()])
            return Result<AI::DecisionGraphSource>::Failure(MakeError(DecisionCookErrors::Invalid));
        source.location = {std::string{file.record.sourcePath.String()}, 0, 0};
        if (tree) {
            if (auto rebased = RebaseTree(source, source.location); rebased.HasError())
                return Result<AI::DecisionGraphSource>::Failure(rebased.ErrorValue());
        } else if (auto *machine = std::get_if<AI::StateMachineAssetDescriptor>(&source.body))
            RebaseMachine(*machine, source.location);
        else
            RebaseUtility(std::get<AI::UtilityDecisionSource>(source.body), source.location);
        return Result<AI::DecisionGraphSource>::Success(std::move(source));
    }

}  // namespace Horo::Application
