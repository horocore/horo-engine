#include "Horo/VirtualTexture/PageStore.h"

#include "PageManifest.h"

#include <algorithm>
#include <map>
#include <new>
#include <set>
#include <stdexcept>

namespace Horo::VirtualTexture {
    namespace Detail {
        /** @brief Limits construction of publishable generations to the verified cook path. */
        struct GenerationBuilder final {
            static std::shared_ptr<PageGeneration> Begin(PageEncoding encoding) {
                return std::make_shared<PageGeneration>(PageGeneration::Admission{}, encoding);
            }
        };
    }  // namespace Detail

    namespace {
        using CookResult = Result<PageGenerationLease>;

        /** @brief Keeps pack order independent of the worker and any cache hit order. */
        struct Inventory final {
            const Detail::ManifestInputs &inputs;
            const CancellationToken &cancellation;
            PageGeneration &generation;
            std::size_t remaining;
            std::set<Assets::AssetId> ids;
            std::vector<std::uint8_t> payload;
            std::vector<std::byte> encoded;
            std::vector<std::byte> verification;
            std::map<Sha256Digest, std::size_t> encodedPages{};

            /** @brief Copies a verified encoding into staging while retaining independent, non-overlapping pack ranges. */
            Result<PageReceipt> Reuse(const PageGeneration &owner, const PageRange &range) {
                auto receipt = range.receipt;
                const auto bytes = range.pack == owner.packs.size() ? std::span<const std::uint8_t>{payload} :
                    std::span<const std::uint8_t>{owner.packs[range.pack].envelope}.last(owner.packs[range.pack].payloadBytes);
                if (range.offset > bytes.size() || receipt.storedBytes > bytes.size() - range.offset ||
                    receipt.storedBytes > encoded.size())
                    return Result<PageReceipt>::Failure(MakeError(PageIntegrityFailed));
                const auto stored = std::as_bytes(bytes.subspan(range.offset, receipt.storedBytes));
                std::ranges::copy(stored, encoded.begin());
                receipt.settingsDigest = inputs.encoding.SettingsDigest();
                return Result<PageReceipt>::Success(receipt);
            }

            /** @brief Reuses only equal decoded content with the same in-process storage codec and byte extent. */
            Result<PageReceipt> Encode(const PageCoordinate coordinate, const std::span<const std::byte> raw) {
                if (cancellation.IsCancellationRequested())
                    return Result<PageReceipt>::Failure(MakeError(ExtractionCancelled));
                const auto digest = ComputeSha256(raw);
                const auto index = generation.pages.size();
                const auto [known, inserted] = encodedPages.try_emplace(digest, index);
                if (!inserted) {
                    ++generation.duplicatePages;
                    return Reuse(generation, generation.pages[known->second]);
                }
                const auto &prior = inputs.options.previous;
                if (prior && prior->manifest.id == inputs.source.asset && prior->encoding.Codec() == inputs.encoding.Codec() &&
                    prior->encoding.PageBytes() == raw.size() && index < prior->pages.size()) {
                    const auto &range = prior->pages[index];
                    if (range.coordinate == coordinate && range.receipt.decodedDigest == digest) {
                        ++generation.reusedPages;
                        return Reuse(*prior, range);
                    }
                }
                return inputs.encoding.Encode(raw, encoded, cancellation);
            }

            /** @brief Seals a pack without publishing a partial generation. */
            Result<void> Flush() {
                if (payload.empty())
                    return Result<void>::Success();
                const auto id = Detail::PackId(inputs.source.asset, generation.packs.size());
                if (!id.IsValid() || !ids.insert(id).second)
                    return Result<void>::Failure(MakeError(PageIntegrityFailed));
                auto artifact = Detail::SealArtifact(inputs, id, std::move(payload), remaining);
                if (artifact.HasError())
                    return Result<void>::Failure(artifact.ErrorValue());
                remaining -= artifact.Value().envelope.size();
                generation.packs.push_back(std::move(artifact).Value());
                payload.clear();
                return Result<void>::Success();
            }

            /** @brief Admits one verified page before advancing the canonical range table. */
            Result<void> Append(const PageCoordinate coordinate, const std::span<const std::byte> raw) {
                auto receipt = Encode(coordinate, raw);
                if (receipt.HasError())
                    return Result<void>::Failure(receipt.ErrorValue());
                const auto size = receipt.Value().storedBytes;
                const auto limit = std::min(inputs.options.limits.maximumArtifactBytes, remaining);
                if (payload.size() > limit || size > limit - payload.size())
                    return Result<void>::Failure(MakeError(ImportErrors::Capacity, "Reduce the number of pages per pack."));
                const auto stored = std::span{encoded}.first(size);
                if (auto checked = inputs.encoding.Decode(receipt.Value(), stored, verification); checked.HasError())
                    return checked;
                if (!std::ranges::equal(verification, raw))
                    return Result<void>::Failure(MakeError(PageIntegrityFailed));
                generation.pages.push_back({coordinate, generation.packs.size(), payload.size(), receipt.Value()});
                const auto bytes = std::as_bytes(stored);
                const auto offset = payload.size();
                payload.resize(offset + size);
                std::ranges::copy(bytes, std::as_writable_bytes(std::span{payload}.subspan(offset)).begin());
                return generation.pages.size() % inputs.options.pagesPerPack == 0 ? Flush() : Result<void>::Success();
            }
        };

        /** @brief Visits each mip in canonical order using the exact preflighted page extent. */
        Result<void> PackPages(Inventory &inventory, std::span<const std::byte> raw, const PageLayout &layout) {
            const auto &source = inventory.inputs.source;
            const auto edge = source.settings.pageSize;
            auto width = source.width;
            auto height = source.height;
            for (std::uint32_t mip = 0; mip < layout.mipCount; ++mip) {
                for (std::uint32_t y = 0; y <= (height - 1) / edge; ++y) {
                    for (std::uint32_t x = 0; x <= (width - 1) / edge; ++x) {
                        if (raw.size() < layout.pageBytes)
                            return Result<void>::Failure(MakeError(PageIntegrityFailed));
                        auto appended = inventory.Append({mip, x, y}, raw.first(layout.pageBytes));
                        if (appended.HasError())
                            return appended;
                        raw = raw.subspan(layout.pageBytes);
                    }
                }
                width = std::max(1U, width / 2);
                height = std::max(1U, height / 2);
            }
            if (!raw.empty())
                return Result<void>::Failure(MakeError(PageIntegrityFailed));
            return inventory.Flush();
        }

        /** @brief Verifies existing entries against canonical bytes before treating them as a hit. */
        Result<void> Store(const Assets::AssetCookCache &cache, const PageArtifact &artifact, const CancellationToken &cancellation) {
            const auto existing = cache.Load(artifact.key, cancellation);
            if (existing.HasError())
                return Result<void>::Failure(existing.ErrorValue());
            if (!existing.Value())
                return cache.Store(artifact.key, artifact.envelope, cancellation);
            if (*existing.Value() != artifact.envelope)
                return Result<void>::Failure(MakeError(PageIntegrityFailed, "Cached page artifact differs from canonical cook output."));
            return Result<void>::Success();
        }

        /** @brief Writes complete immutable packs before the manifest, for both normal and recovery cooks. */
        Result<void> StoreGeneration(const Assets::AssetCookCache &cache, const PageGeneration &generation,
                                     const CancellationToken &cancellation) {
            for (const auto &pack : generation.packs)
                if (auto stored = Store(cache, pack, cancellation); stored.HasError())
                    return stored;
            return Store(cache, generation.manifest, cancellation);
        }

        /** @brief Compares against canonical bytes before consulting any untrusted manifest fields. */
        Result<PageCacheRecovery> Inspect(const PageGeneration &expected, const Assets::AssetCookCache &cache,
                                          const CancellationToken &cancellation) {
            using Return = Result<PageCacheRecovery>;
            for (std::size_t index = 0; index <= expected.packs.size(); ++index) {
                if (cancellation.IsCancellationRequested())
                    return Return::Failure(MakeError(ExtractionCancelled));
                const auto &artifact = index ? expected.packs[index - 1] : expected.manifest;
                const auto bytes = cache.Load(artifact.key, cancellation);
                if (bytes.HasError())
                    return Return::Failure(bytes.ErrorValue());
                if (cancellation.IsCancellationRequested())
                    return Return::Failure(MakeError(ExtractionCancelled));
                if (!bytes.Value())
                    return Return::Success({PageCacheCondition::Missing, artifact.id});
                if (*bytes.Value() != artifact.envelope) {
                    const auto reason = index ? PageCacheCondition::Corrupt : Detail::ClassifyManifest(*bytes.Value(), artifact);
                    return Return::Success({reason, artifact.id});
                }
            }
            return Return::Success(PageCacheRecovery{});
        }

        /** @brief Bounds all inventories before reserving host staging or calling a cache authority. */
        CookResult Cook(const ImportRequest &request, const std::uint64_t currentSourceRevision, const TargetProfile &profile,
                        const PageCookOptions &options, const Assets::AssetCookCache &cache, const CancellationToken &cancellation) {
            if (cancellation.IsCancellationRequested())
                return CookResult::Failure(MakeError(ExtractionCancelled));
            const auto measured = MeasurePages(request, currentSourceRevision, profile);
            if (measured.HasError())
                return CookResult::Failure(measured.ErrorValue());
            const auto &layout = measured.Value();
            if (!options.pagesPerPack || options.dependencyFingerprint == Sha256Digest{})
                return CookResult::Failure(MakeError(ImportErrors::InvalidSource, "Specify pack grouping and dependency evidence."));
            if (request.pixels.size() > options.limits.maximumSourceBytes || layout.outputBytes > options.maximumRawBytes)
                return CookResult::Failure(MakeError(ImportErrors::Capacity, "Source or extracted pages exceed the cook budget."));
            const auto pages = static_cast<std::size_t>(layout.pageCount);
            const auto packs = 1 + (pages - 1) / options.pagesPerPack;
            if (packs >= options.limits.maximumAssets)
                return CookResult::Failure(MakeError(ImportErrors::Capacity, "Allow one manifest and all page packs."));
            const auto rootBytes = Detail::ManifestBytes(pages, packs, std::min(options.limits.maximumArtifactBytes,
                                                                               options.maximumArtifactBytes));
            if (rootBytes.HasError())
                return CookResult::Failure(rootBytes.ErrorValue());
            auto plan = PageEncoding::Resolve(request, currentSourceRevision, profile);
            if (plan.HasError())
                return CookResult::Failure(plan.ErrorValue());

            auto result = Detail::GenerationBuilder::Begin(plan.Value());
            result->pages.reserve(pages);
            result->packs.reserve(packs);
            const Detail::ManifestInputs inputs{request, profile, options, result->encoding, ComputeSha256(request.pixels)};
            {
                std::vector<std::byte> raw(layout.outputBytes);
                std::vector<std::byte> scratch(layout.scratchBytes);
                const auto extracted = ExtractPages(request, currentSourceRevision, profile, raw, scratch, cancellation);
                if (extracted.HasError())
                    return CookResult::Failure(extracted.ErrorValue());
                Inventory inventory{inputs, cancellation, *result, options.maximumArtifactBytes - rootBytes.Value(),
                                    {request.asset}, {}, std::vector<std::byte>(inputs.encoding.MaximumStoredBytes()),
                                    std::vector<std::byte>(layout.pageBytes)};
                if (auto packed = PackPages(inventory, raw, layout); packed.HasError())
                    return CookResult::Failure(packed.ErrorValue());
                auto root = Detail::SealManifest(inputs, *result, inventory.remaining + rootBytes.Value());
                if (root.HasError())
                    return CookResult::Failure(root.ErrorValue());
                result->manifest = std::move(root).Value();
            }

            if (auto stored = StoreGeneration(cache, *result, cancellation); stored.HasError())
                return CookResult::Failure(stored.ErrorValue());
            if (cancellation.IsCancellationRequested())
                return CookResult::Failure(MakeError(ExtractionCancelled));
            return CookResult::Success(std::move(result));
        }
    }  // namespace

    /** @copydoc RecoverPageCache */
    Result<PageCacheRecovery> RecoverPageCache(const PageGeneration &expected, const Assets::AssetCookCache &current,
                                               const Assets::AssetCookCache &replacement, const CancellationToken &cancellation) {
        using Return = Result<PageCacheRecovery>;
        if (&current == &replacement)
            return Return::Failure(MakeError(ImportErrors::InvalidSource, "Supply a separate staging cache for recovery."));
        try {
            auto original = Inspect(expected, current, cancellation);
            if (original.HasError() || original.Value().condition == PageCacheCondition::Verified)
                return original;
            if (auto stored = StoreGeneration(replacement, expected, cancellation); stored.HasError())
                return Return::Failure(stored.ErrorValue());
            auto staged = Inspect(expected, replacement, cancellation);
            if (staged.HasError())
                return Return::Failure(staged.ErrorValue());
            if (staged.Value().condition != PageCacheCondition::Verified)
                return Return::Failure(MakeError(PageIntegrityFailed, "Staging cache failed read-back. Keep the prior selection."));
            return original;
        } catch (const std::bad_alloc &) {
            return Return::Failure(MakeError(ImportErrors::Capacity));
        } catch (const std::length_error &) {
            return Return::Failure(MakeError(ImportErrors::Capacity));
        }
    }

    /** @copydoc CookPageGeneration */
    Result<PageGenerationLease> CookPageGeneration(const ImportRequest &request, const std::uint64_t currentSourceRevision,
                                                   const TargetProfile &profile, const PageCookOptions &options,
                                                   const Assets::AssetCookCache &cache, const CancellationToken &cancellation) {
        try {
            return Cook(request, currentSourceRevision, profile, options, cache, cancellation);
        } catch (const std::bad_alloc &) {
            return CookResult::Failure(MakeError(ImportErrors::Capacity));
        } catch (const std::length_error &) {
            return CookResult::Failure(MakeError(ImportErrors::Capacity));
        }
    }
}  // namespace Horo::VirtualTexture
