#include "Horo/Destruction/DestructionRestore.h"

#include "Horo/Destruction/DestructionErrors.h"

#include <algorithm>
#include <utility>

namespace Horo::Destruction {
    namespace {
        using Candidate = Result<DecodedDestructionSaveState>;

        /** @brief Bind even an intact object without a Physics checkpoint to its independently selected owner. */
        Result<void> ValidateBinding(const DecodedDestructionSaveState &saved, const DestructionRestoreBinding &expected) {
            const auto &fence = expected.fence;
            if (saved.fence.sceneIncarnation != fence.sceneIncarnation || saved.fence.epoch != fence.epoch ||
                saved.fence.authority != fence.authority || saved.state.target != expected.target)
                return Result<void>::Failure(MakeError(DestructionErrors::StaleGeneration));
            if (saved.fence.sceneRevision != fence.sceneRevision || saved.state.revision != expected.revision)
                return Result<void>::Failure(MakeError(DestructionErrors::StaleRevision));
            if (saved.fence.capabilityRevision != fence.capabilityRevision || saved.state.configuration != expected.configuration)
                return Result<void>::Failure(MakeError(DestructionErrors::StaleConfiguration));
            if (saved.state.effectiveFeatures != expected.effectiveFeatures)
                return Result<void>::Failure(MakeError(DestructionErrors::FeatureUnsatisfied));
            return Result<void>::Success();
        }

        /** @brief Require a complete one-to-one mapping so masks and partial support traversal retain their meaning. */
        bool Compatible(const DestructionRestoreInput &input, const DestructionCanonicalSeed &seed) {
            const auto &from = input.original;
            const auto &to = input.installed;
            if (from.canonicalChunks.size() != to.canonicalChunks.size())
                return false;
            if (from.content == to.content)
                return !input.migration && std::ranges::equal(from.canonicalChunks, to.canonicalChunks);
            if (!input.migration)
                return false;
            const auto &recipe = *input.migration;
            return recipe.version == 1 && recipe.seedVersion == seed.version && recipe.source == from.content &&
                   recipe.destination == to.content &&
                   std::ranges::equal(recipe.chunks, from.canonicalChunks, {}, &DestructionChunkRemap::source) &&
                   std::ranges::equal(recipe.chunks, to.canonicalChunks, {}, &DestructionChunkRemap::destination);
        }

        /** @brief Decoding already proved that every referenced ID exists in the sorted original table. */
        void Remap(std::span<DestructionChunkId> ids, const DestructionRestoreMigration &recipe) {
            for (auto &id : ids) {
                const auto row = std::ranges::lower_bound(recipe.chunks, id, {}, &DestructionChunkRemap::source);
                id = row->destination;
            }
        }

        /** @brief Motion must come from the same participant, record, epoch and exact remapped active set. */
        bool Paired(const std::optional<DestructionPhysicsCaptureReceipt> &saved, const DestructionPhysicsCaptureReceipt *prepared) {
            if (!saved || !prepared)
                return !saved && !prepared;
            return saved->participant == prepared->participant && saved->checkpoint == prepared->checkpoint &&
                   saved->epoch == prepared->epoch && saved->sceneIncarnation == prepared->sceneIncarnation &&
                   saved->target == prepared->target && saved->activeChunks == prepared->activeChunks;
        }
    }  // namespace

    /** @copydoc PrepareDestructionRestore */
    Result<DecodedDestructionSaveState> PrepareDestructionRestore(Runtime::CanonicalValueReader source,
                                                                  const DestructionRestoreInput &input,
                                                                  const DestructionCanonicalLimits &limits) {
        if (input.expected.fence.cancellation.IsCancellationRequested())
            return Candidate::Failure(MakeError(DestructionErrors::CancelledBeforeCommit));
        auto decoded = DecodeDestructionSaveState(std::move(source), input.original, limits);
        if (decoded.HasError())
            return decoded;
        auto candidate = std::move(decoded).Value();
        if (auto bound = ValidateBinding(candidate, input.expected); bound.HasError())
            return Candidate::Failure(std::move(bound).ErrorValue());
        if (!Compatible(input, candidate.state.seed))
            return Candidate::Failure(MakeError(DestructionErrors::ReplicationIncompatible));
        if (input.migration) {
            candidate.state.content = input.installed.content;
            Remap(candidate.state.supportAnchors, *input.migration);
            if (candidate.physics)
                Remap(candidate.physics->activeChunks, *input.migration);
            if (auto valid = ValidateCanonicalDestructionSnapshot(candidate.state, input.installed, limits); valid.HasError())
                return Candidate::Failure(std::move(valid).ErrorValue());
        }
        if (!Paired(candidate.physics, input.preparedPhysics))
            return Candidate::Failure(MakeError(DestructionErrors::StaleGeneration));
        if (input.expected.fence.cancellation.IsCancellationRequested())
            return Candidate::Failure(MakeError(DestructionErrors::CancelledBeforeCommit));
        return Candidate::Success(std::move(candidate));
    }
}  // namespace Horo::Destruction
