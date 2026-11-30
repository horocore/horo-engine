#include "DecisionCookState.h"

#include <algorithm>

namespace Horo::Application::DecisionCookDetail {
    namespace {
        bool SameRecord(const Assets::AssetRecord &left, const Assets::AssetRecord &right) {
            return left.id == right.id && left.type == right.type && left.sourcePath.String() == right.sourcePath.String() &&
                   left.metadataPath.String() == right.metadataPath.String();
        }

        Result<void> CaptureRecord(State &state, const Assets::AssetRecord &record, const CancellationToken &cancellation) {
            if (state.inputs.size() == state.limits.maximumAssets)
                return Result<void>::Failure(MakeError(DecisionCookErrors::Invalid));
            if (cancellation.IsCancellationRequested())
                return Result<void>::Failure(MakeError(DecisionCookErrors::Cancelled));
            const auto *file = state.files->Find(record.id);
            if (!file || !SameRecord(record, file->record))
                return Result<void>::Failure(MakeError(DecisionCookErrors::Stale));
            auto source = DecodeRegisteredDecisionGraphSource(*file, state.limits);
            if (source.HasError())
                return Result<void>::Failure(source.ErrorValue());
            state.inputs.emplace_back(record.id, record.type, file->sourceDigest, std::move(source).Value());
            return Result<void>::Success();
        }

        /** @brief Captures a real registry-backed schema and stages its canonical immutable cooked payload. */
        Result<void> CaptureSchema(State &state, const Assets::AssetRecord &record, const CancellationToken &cancellation) {
            if (cancellation.IsCancellationRequested())
                return Result<void>::Failure(MakeError(DecisionCookErrors::Cancelled));
            if (state.environment.schemas.size() >= AI::DecisionAssetValidationHardLimits::Schemas)
                return Result<void>::Failure(MakeError(AI::AIErrors::DecisionAssetLimitExceeded));
            const auto *file = state.files->Find(record.id);
            if (!file || !SameRecord(record, file->record))
                return Result<void>::Failure(MakeError(DecisionCookErrors::Stale));
            auto decoded = AI::BlackboardSchemaSourceCodec::Decode(file->bytes);
            if (decoded.HasError())
                return Result<void>::Failure(decoded.ErrorValue());
            auto schema = std::make_shared<const AI::BlackboardSchema>(std::move(decoded).Value().schema);
            if (std::ranges::any_of(state.environment.schemas, [&schema](const auto &existing) {
                return existing && existing->Identity() == schema->Identity() && existing->Version() == schema->Version();
            }))
                return Result<void>::Failure(MakeError(AI::AIErrors::DecisionAssetSchemaAmbiguous));
            auto payload = AI::BlackboardSchemaCodec::Encode(*schema);
            if (payload.HasError())
                return Result<void>::Failure(payload.ErrorValue());
            if (payload.Value().size() > state.maximumPreparedBytes - state.preparedDependencyBytes)
                return Result<void>::Failure(MakeError(AI::AIErrors::DecisionAssetLimitExceeded));
            state.preparedDependencyBytes += payload.Value().size();
            state.schemas.push_back({schema->Identity(), schema->Version(), record.id});
            state.environment.schemas.push_back(std::move(schema));
            state.prepared.push_back({record.id, record.type, file->sourceDigest, std::move(payload).Value(), {}});
            return Result<void>::Success();
        }

        /** @brief Compiles one registered query and stages an immutable compatible artifact. */
        Result<void> CaptureQuery(State &state, const Assets::AssetRecord &record) {
            const auto *file = state.files->Find(record.id);
            if (!file || !SameRecord(record, file->record))
                return Result<void>::Failure(MakeError(DecisionCookErrors::Stale));
            auto decoded = AI::EnvironmentQuerySourceCodec::Decode(file->bytes);
            if (decoded.HasError())
                return Result<void>::Failure(decoded.ErrorValue());
            const auto &query = decoded.Value();
            if (state.authoringValidation) {
                const auto result = query.ResultSchema();
                const auto *item = state.querySchema->Find(result.itemType);
                auto source = std::make_shared<const AI::EnvironmentQueryAsset>(std::move(decoded).Value());
                state.queries.emplace_back(source->Id(), result, item ? item->kind : AI::QueryItemKind::Count, record.id, source);
                return Result<void>::Success();
            }
            auto payload = AI::EnvironmentQueryCookedCodec::Encode(query, *state.querySchema);
            if (payload.HasError())
                return Result<void>::Failure(payload.ErrorValue());
            if (payload.Value().size() > state.maximumPreparedBytes - state.preparedDependencyBytes)
                return Result<void>::Failure(MakeError(AI::AIErrors::DecisionAssetLimitExceeded));
            state.preparedDependencyBytes += payload.Value().size();
            const auto &result = query.ResultSchema();
            const auto kind = state.querySchema->Find(result.itemType)->kind;
            state.queries.emplace_back(query.Id(), result, kind, record.id);
            state.prepared.emplace_back(record.id, record.type, file->sourceDigest, std::move(payload).Value(),
                                        std::vector<Assets::AssetId>{});
            return Result<void>::Success();
        }

        Result<void> CaptureLocalPolicy(State &state, const Assets::AssetRecord &record) {
            if (!state.localPolicy)
                return Result<void>::Failure(MakeError(AI::AIErrors::CapabilityUnavailable));
            const auto *file = state.files->Find(record.id);
            if (!file || !SameRecord(record, file->record))
                return Result<void>::Failure(MakeError(DecisionCookErrors::Stale));
            if (file->bytes.size() > state.maximumPreparedBytes - state.preparedDependencyBytes)
                return Result<void>::Failure(MakeError(AI::AIErrors::DecisionAssetLimitExceeded));
            const auto &admission = *state.localPolicy;
            const auto model = AI::LocalLearnedPolicy::DecodeCooked(file->bytes, file->sourceDigest, admission.target, admission.tasks,
                                                                    admission.blackboard);
            if (model.HasError())
                return Result<void>::Failure(model.ErrorValue());
            state.preparedDependencyBytes += file->bytes.size();
            state.prepared.push_back({record.id, record.type, file->sourceDigest, file->bytes, {}});
            return Result<void>::Success();
        }
    }  // namespace

    Result<void> Verify(const State &state, const CancellationToken &cancellation) {
        if (cancellation.IsCancellationRequested())
            return Result<void>::Failure(MakeError(DecisionCookErrors::Cancelled));
        if (!state.inputs.empty() && (!state.environment.nodes || !state.environment.nodes->CanUse()))
            return Result<void>::Failure(MakeError(DecisionCookErrors::Stale));
        return state.files->VerifyUnchanged(cancellation);
    }

    Result<void> Capture(State &state, const Assets::AssetRegistrySnapshot &registry, const CancellationToken &cancellation) {
        if (registry.Records().size() > 16384)
            return Result<void>::Failure(MakeError(DecisionCookErrors::Invalid));
        for (const auto &record : registry.Records()) {
            if (cancellation.IsCancellationRequested())
                return Result<void>::Failure(MakeError(DecisionCookErrors::Cancelled));
            if (!state.authoringValidation && record.type.Value() == AI::LocalPolicyAssetType) {
                if (auto captured = CaptureLocalPolicy(state, record); captured.HasError())
                    return captured;
                continue;
            }
            if (state.querySchema && record.type.Value() == AI::EnvironmentQuerySourceAssetType) {
                if (auto captured = CaptureQuery(state, record); captured.HasError())
                    return captured;
                continue;
            }
            if (record.type.Value() == AI::BlackboardSchemaAssetType) {
                if (auto captured = CaptureSchema(state, record, cancellation); captured.HasError())
                    return captured;
                continue;
            }
            if (record.type.Value() != DecisionBehaviorTreeSourceType && record.type.Value() != DecisionStateMachineSourceType &&
                record.type.Value() != DecisionUtilitySourceType)
                continue;
            if (auto captured = CaptureRecord(state, record, cancellation); captured.HasError())
                return captured;
        }
        if (state.inputs.empty() && state.schemas.empty() && state.queries.empty() && state.prepared.empty())
            return Result<void>::Failure(MakeError(DecisionCookErrors::Invalid));
        std::ranges::sort(state.inputs, {}, [](const auto &input) {
            return input.graph.asset;
        });
        if (std::ranges::adjacent_find(state.inputs, {}, [](const auto &input) {
            return input.graph.asset;
        }) != state.inputs.end())
            return Result<void>::Failure(MakeError(AI::AIErrors::DecisionAssetSubtreeAmbiguous));
        std::ranges::sort(state.queries, {}, &QueryArtifact::query);
        if (std::ranges::adjacent_find(state.queries, {}, &QueryArtifact::query) != state.queries.end())
            return Result<void>::Failure(MakeError(AI::AIErrors::EnvironmentQueryIdentityConflict));
        return state.authoringValidation ? state.files->VerifyUnchanged(cancellation) : Verify(state, cancellation);
    }
}  // namespace Horo::Application::DecisionCookDetail
