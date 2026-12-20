#include "Horo/Application/VirtualTexturePublication.h"

#include <algorithm>
#include <map>
#include <new>
#include <stdexcept>

namespace Horo::Application {
    namespace {
        using namespace VirtualTexture;
        using Inventory = Assets::AssetCookGenerationContents;
        using Publication = Result<Assets::AssetCookGeneration>;

        /** @brief Rejects a stale base or an unrelated artifact occupying any derived pack identity. */
        Result<Inventory> Replace(const VirtualTexturePublication &host, Inventory base, const PageGenerationLease &previous,
                                  const PageGeneration &candidate, const CancellationToken &cancellation) {
            using Return = Result<Inventory>;
            if (candidate.packs.size() >= host.limits.maximumAssets)
                return Return::Failure(MakeError(ImportErrors::Capacity));
            std::map<Assets::AssetId, const PageArtifact *> expected;
            if (previous) {
                if (previous->manifest.id != candidate.manifest.id || previous->packs.size() >= host.limits.maximumAssets)
                    return Return::Failure(MakeError(ImportErrors::Stale));
                expected.emplace(previous->manifest.id, &previous->manifest);
                for (const auto &pack : previous->packs)
                    expected.emplace(pack.id, &pack);
            }

            std::map<Assets::AssetId, std::pair<Assets::AssetCookManifestEntry, std::vector<std::uint8_t>>> merged;
            std::size_t remaining = host.maximumGenerationBytes;
            for (std::size_t i = 0; i < base.entries.size(); ++i) {
                if (cancellation.IsCancellationRequested())
                    return Return::Failure(MakeError(ExtractionCancelled));
                auto &entry = base.entries[i];
                auto &bytes = base.artifacts[i];
                if (const auto old = expected.find(entry.assetId); old != expected.end()) {
                    if (entry.artifactHash != old->second->digest || bytes != old->second->envelope)
                        return Return::Failure(MakeError(ImportErrors::Stale, "The selected texture has changed."));
                    expected.erase(old);
                    continue;
                }
                if (bytes.size() > remaining)
                    return Return::Failure(MakeError(ImportErrors::Capacity));
                remaining -= bytes.size();
                entry.artifactFile = entry.assetId.ToString() + ".cooked";
                const auto id = entry.assetId;
                merged.try_emplace(id, std::move(entry), std::move(bytes));
            }
            if (!expected.empty())
                return Return::Failure(MakeError(ImportErrors::Stale, "A previously selected texture artifact is missing."));

            const auto append = [&](const PageArtifact &artifact) -> Result<void> {
                if (cancellation.IsCancellationRequested())
                    return Result<void>::Failure(MakeError(ExtractionCancelled));
                if (merged.contains(artifact.id))
                    return Result<void>::Failure(MakeError(ImportErrors::Stale, "Another artifact owns this texture identity."));
                if (merged.size() >= host.limits.maximumAssets || artifact.envelope.size() > remaining)
                    return Result<void>::Failure(MakeError(ImportErrors::Capacity));
                const auto decoded = Assets::DecodeCookedArtifact(artifact.envelope, host.limits);
                if (decoded.HasError())
                    return Result<void>::Failure(decoded.ErrorValue());
                if (decoded.Value().target != host.target || decoded.Value().id != artifact.id ||
                    decoded.Value().cacheKeyDigest != artifact.key.digest ||
                    ComputeSha256(std::as_bytes(std::span{artifact.envelope})) != artifact.digest)
                    return Result<void>::Failure(MakeError(PageIntegrityFailed));
                remaining -= artifact.envelope.size();
                Assets::AssetCookManifestEntry entry{artifact.id, decoded.Value().type, artifact.id.ToString() + ".cooked",
                                                     artifact.digest};
                merged.try_emplace(artifact.id, std::move(entry), artifact.envelope);
                return Result<void>::Success();
            };
            if (auto added = append(candidate.manifest); added.HasError())
                return Return::Failure(added.ErrorValue());
            for (const auto &pack : candidate.packs)
                if (auto added = append(pack); added.HasError())
                    return Return::Failure(added.ErrorValue());

            Inventory inventory;
            inventory.entries.reserve(merged.size());
            inventory.artifacts.reserve(merged.size());
            for (auto &[id, pair] : merged) {
                inventory.entries.push_back(std::move(pair.first));
                inventory.artifacts.push_back(std::move(pair.second));
            }
            return Return::Success(std::move(inventory));
        }

        /** @brief Captures the exact current inventory under the same writer lease used for publication. */
        Result<Inventory> Prepare(const VirtualTexturePublication &host, const PageGenerationLease &previous,
                                  const PageGeneration &candidate, const CancellationToken &cancellation) {
            using Return = Result<Inventory>;
            const auto &policy = host.policy;
            if (policy.afterWriterAcquired) {
                if (auto current = policy.afterWriterAcquired(); current.HasError())
                    return Return::Failure(current.ErrorValue());
            }
            const auto recovered =
                Assets::RecoverCookPublication(host.targetRoot, host.target, host.maximumGenerationBytes, host.limits, policy);
            if (recovered.HasError())
                return Return::Failure(recovered.ErrorValue());
            if (!recovered.Value())
                return Replace(host, {}, previous, candidate, cancellation);
            auto base = Assets::ReadCookGenerationContents(*policy.files, *recovered.Value(), host.maximumGenerationBytes, host.limits);
            if (base.HasError())
                return Return::Failure(base.ErrorValue());
            return Replace(host, std::move(base).Value(), previous, candidate, cancellation);
        }
    }  // namespace

    /** @copydoc PublishVirtualTexture */
    Result<Assets::AssetCookGeneration> PublishVirtualTexture(const VirtualTexturePublication &host, const PageGenerationLease &previous,
                                                              const PageGenerationLease &candidate, const CancellationToken &cancellation) {
        if (!candidate || !host.policy.files || !host.policy.writerLease || !host.policy.beforeCommit || !host.target.IsValid() ||
            !host.maximumGenerationBytes)
            return Publication::Failure(MakeError(ImportErrors::InvalidSource, "Supply the candidate, writer and freshness guard."));
        if (cancellation.IsCancellationRequested())
            return Publication::Failure(MakeError(ExtractionCancelled));

        // Host callbacks can release or rebind the caller's leases while this publication is in progress.
        const auto admittedPrevious = previous;
        const auto admittedCandidate = candidate;
        Inventory inventory;
        Assets::AssetCookPublicationPolicy policy;
        try {
            auto prepared = Prepare(host, admittedPrevious, *admittedCandidate, cancellation);
            if (prepared.HasError())
                return Publication::Failure(prepared.ErrorValue());
            inventory = std::move(prepared).Value();
            policy = host.policy;
            policy.beforeCommit = [&] {
                if (cancellation.IsCancellationRequested())
                    return Result<void>::Failure(MakeError(ExtractionCancelled));
                auto admitted = host.policy.beforeCommit();
                if (admitted.HasValue() && cancellation.IsCancellationRequested())
                    return Result<void>::Failure(MakeError(ExtractionCancelled));
                return admitted;
            };
        } catch (const std::bad_alloc &) {
            return Publication::Failure(MakeError(ImportErrors::Capacity));
        } catch (const std::length_error &) {
            return Publication::Failure(MakeError(ImportErrors::Capacity));
        }
        // Keep all fallible adapter work before the host's commit boundary.
        return Assets::PublishCookGeneration(host.targetRoot, host.target, inventory.entries, inventory.artifacts, host.limits, policy);
    }
}  // namespace Horo::Application
