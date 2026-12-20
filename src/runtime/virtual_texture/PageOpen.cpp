#include "Horo/VirtualTexture/PageProvider.h"
#include "PageManifest.h"
#include "PageMetadata.h"
#include "PublicationRead.h"

#include <algorithm>
#include <limits>
#include <new>
#include <stdexcept>

namespace Horo::VirtualTexture {
    namespace {
        using OpenResult = Result<std::shared_ptr<PageProvider>>;
        using Generation = Result<PageGenerationLease>;

        /** @brief Reads only fixed-size records whose full extent has already been checked. */
        struct Reader final {
            std::span<const std::uint8_t> bytes;

            template <typename T> T Integer() noexcept {
                T value{};
                for (std::size_t i = 0; i < sizeof(T); ++i)
                    value |= static_cast<T>(bytes[i]) << (8 * i);
                bytes = bytes.subspan(sizeof(T));
                return value;
            }

            std::uint32_t U32() noexcept {
                return Integer<std::uint32_t>();
            }

            std::uint64_t U64() noexcept {
                return Integer<std::uint64_t>();
            }

            Sha256Digest Digest() noexcept {
                Sha256Digest digest;
                std::ranges::copy(bytes.first(digest.bytes.size()), digest.bytes.begin());
                bytes = bytes.subspan(digest.bytes.size());
                return digest;
            }
        };

        /** @brief Owns one checked envelope while its payload metadata is inspected. */
        struct Loaded final {
            std::vector<std::uint8_t> envelope;
            Assets::AssetCookArtifact artifact;
        };

        /** @brief Charges retained envelopes once and rejects replacement before trusting decoded fields. */
        struct Publication final {
            const Assets::IAssetProvider &provider;
            // A provider callback can change the host selection while the verified root is in flight.
            const PageOpenRequest request;
            const CancellationToken stop;
            std::size_t remaining;

            Result<Loaded> Load(const Assets::AssetId id, const Sha256Digest digest) {
                using Return = Result<Loaded>;
                if (stop.IsCancellationRequested())
                    return Return::Failure(MakeError(ExtractionCancelled));
                const auto limit = std::min(request.limits.maximumArtifactBytes, remaining);
                if (!limit)
                    return Return::Failure(MakeError(ImportErrors::Capacity));
                auto bytes = Detail::ReadPublication(provider, id, stop);
                if (bytes.HasError())
                    return Return::Failure(bytes.ErrorValue());
                if (bytes.Value().size() > limit)
                    return Return::Failure(MakeError(ImportErrors::Capacity));
                if (ComputeSha256(std::as_bytes(std::span{bytes.Value()})) != digest)
                    return Return::Failure(MakeError(ImportErrors::Stale));
                auto artifact = Assets::DecodeCookedArtifact(bytes.Value(), request.limits);
                if (artifact.HasError())
                    return Return::Failure(artifact.ErrorValue());
                const auto role = id == request.asset ? "core.vtx" : "core.vtx.pack";
                if (artifact.Value().id != id || artifact.Value().type.Value() != role || artifact.Value().target != request.profile.target)
                    return Return::Failure(MakeError(PageIntegrityFailed));
                remaining -= bytes.Value().size();
                return Return::Success({std::move(bytes).Value(), std::move(artifact).Value()});
            }
        };

        /** @brief Admits all pack declarations against the root and a lower bound on generation storage before pack I/O. */
        Result<void> ReadPackInventory(const Publication &publication, const Detail::ManifestInputs &inputs, Reader &reader,
                                       PageGeneration &generation, const std::size_t count) {
            const auto type = Assets::AssetTypeId::Parse("core.vtx.pack");
            if (type.HasError())
                return Result<void>::Failure(type.ErrorValue());
            auto remaining = publication.remaining;
            for (std::size_t i = 0; i < count; ++i) {
                if (publication.stop.IsCancellationRequested())
                    return Result<void>::Failure(MakeError(ExtractionCancelled));
                const auto id = Detail::PackId(inputs.source.asset, i);
                if (!id.IsValid() || id == inputs.source.asset || !std::ranges::equal(id.Bytes(), reader.bytes.first(16)))
                    return Result<void>::Failure(MakeError(PageIntegrityFailed));
                reader.bytes = reader.bytes.subspan(16);
                const auto key = Detail::ArtifactKey(inputs, id, type.Value());
                if (key.HasError())
                    return Result<void>::Failure(key.ErrorValue());
                if (key.Value().digest != reader.Digest())
                    return Result<void>::Failure(MakeError(PageIntegrityFailed));
                const auto digest = reader.Digest();
                const auto length = reader.U64();
                if (!length || length > std::min(remaining, inputs.options.limits.maximumArtifactBytes))
                    return Result<void>::Failure(MakeError(ImportErrors::Capacity));
                const auto bytes = static_cast<std::size_t>(length);
                remaining -= bytes;
                generation.packs.push_back({id, key.Value(), digest, {}, bytes});
            }
            return Result<void>::Success();
        }

        /** @brief Loads only preflighted packs and verifies each envelope against its declaration. */
        Result<void> LoadPacks(Publication &publication, const Sha256Digest &sourceDigest, PageGeneration &generation) {
            for (auto &pack : generation.packs) {
                auto loaded = publication.Load(pack.id, pack.digest);
                if (loaded.HasError())
                    return Result<void>::Failure(loaded.ErrorValue());
                const auto &artifact = loaded.Value().artifact;
                if (artifact.sourceDigest != sourceDigest || artifact.cacheKeyDigest != pack.key.digest ||
                    artifact.payload.size() != pack.payloadBytes)
                    return Result<void>::Failure(MakeError(PageIntegrityFailed));
                pack.envelope = std::move(loaded).Value().envelope;
            }
            return Result<void>::Success();
        }

        /** @brief Verifies the exact canonical partition, including the final byte of every pack. */
        Result<void> ReadPageInventory(const Detail::ManifestInputs &inputs, Reader &reader, PageGeneration &generation,
                                       const ImportPlan &plan, const CancellationToken &stop) {
            std::size_t offset{};
            return Detail::VisitPages(inputs.source, plan.mipCount, [&](const PageCoordinate expected) {
                if (stop.IsCancellationRequested())
                    return Result<void>::Failure(MakeError(ExtractionCancelled));
                const PageCoordinate coordinate{reader.U32(), reader.U32(), reader.U32()};
                const auto index = generation.pages.size();
                const auto ordinal = index / inputs.options.pagesPerPack;
                if (coordinate != expected || reader.U64() != ordinal || reader.U64() != offset)
                    return Result<void>::Failure(MakeError(PageIntegrityFailed));
                const auto length = reader.U64();
                const auto &pack = generation.packs[ordinal];
                if (!length || length > pack.payloadBytes - offset || length > inputs.encoding.MaximumStoredBytes() ||
                    (inputs.encoding.Codec() == PageCodec::Raw && length != inputs.encoding.PageBytes()))
                    return Result<void>::Failure(MakeError(PageIntegrityFailed));
                const PageReceipt receipt{inputs.encoding.SettingsDigest(), reader.Digest(), reader.Digest(),
                                          static_cast<std::size_t>(length)};
                generation.pages.push_back({coordinate, ordinal, offset, receipt});
                offset += receipt.storedBytes;
                if ((index + 1) % inputs.options.pagesPerPack == 0 || index + 1 == plan.pageCount) {
                    if (offset != pack.payloadBytes)
                        return Result<void>::Failure(MakeError(PageIntegrityFailed));
                    offset = 0;
                }
                return Result<void>::Success();
            });
        }

        /** @brief Verifies each admitted range using one reusable decoded page. */
        Result<void> VerifyPages(const PageGeneration &generation, const CancellationToken &stop) {
            std::vector<std::byte> page(generation.encoding.PageBytes());
            for (const auto &range : generation.pages) {
                if (stop.IsCancellationRequested())
                    return Result<void>::Failure(MakeError(ExtractionCancelled));
                const auto &pack = generation.packs[range.pack];
                const auto payload = std::as_bytes(std::span{pack.envelope}).last(pack.payloadBytes);
                const auto stored = payload.subspan(range.offset, range.receipt.storedBytes);
                if (auto decoded = generation.encoding.Decode(range.receipt, stored, page); decoded.HasError())
                    return decoded;
            }
            return Result<void>::Success();
        }

        /** @brief Decodes the fixed prefix without narrowing unchecked enum fields or trusting wire counts. */
        struct Header final {
            ImportRequest source;
            PageCookOptions options;
            std::uint64_t pageBytes{};
            std::uint64_t packs{};
            std::uint64_t pages{};
            Sha256Digest settings{};

            Result<ImportPlan> Read(Reader &reader, const PageOpenRequest &request) {
                using Return = Result<ImportPlan>;
                if (reader.bytes.size() < Detail::HeaderBytes ||
                    !std::ranges::equal(reader.bytes.first(Detail::Magic.size()), Detail::Magic))
                    return Return::Failure(MakeError(PageIntegrityFailed));
                reader.bytes = reader.bytes.subspan(Detail::Magic.size());
                if (reader.U32() != PageManifestVersion)
                    return Return::Failure(MakeError(ImportErrors::Unsupported));
                source.asset = request.asset;
                source.target = request.profile.target;
                source.width = reader.U32();
                source.height = reader.U32();
                source.settings.pageSize = reader.U32();
                source.settings.border = reader.U32();
                const auto semantic = reader.U32();
                const auto address = reader.U32();
                const auto mips = reader.U32();
                const auto codec = reader.U32();
                if (semantic > static_cast<std::uint32_t>(Semantic::TangentNormal) ||
                    address > static_cast<std::uint32_t>(AddressMode::Repeat) || mips > static_cast<std::uint32_t>(MipPolicy::FullChain) ||
                    (codec != static_cast<std::uint32_t>(PageCodec::Raw) && codec != static_cast<std::uint32_t>(PageCodec::Deflate)))
                    return Return::Failure(MakeError(ImportErrors::Unsupported));
                source.settings.semantic = static_cast<Semantic>(semantic);
                source.format = source.settings.semantic == Semantic::Mask ? PixelFormat::R8 : PixelFormat::Rgba8;
                source.settings.address = static_cast<AddressMode>(address);
                source.settings.mips = static_cast<MipPolicy>(mips);
                source.settings.compression = static_cast<PageCodec>(codec) == PageCodec::Raw ? Compression::Raw : Compression::Lossless;
                options.pagesPerPack = reader.U32();
                options.limits = request.limits;
                source.sourceRevision = reader.U64();
                source.profileRevision = reader.U64();
                pageBytes = reader.U64();
                packs = reader.U64();
                pages = reader.U64();
                settings = reader.Digest();
                options.dependencyFingerprint = reader.Digest();
                if (options.dependencyFingerprint != request.dependencyFingerprint)
                    return Return::Failure(MakeError(ImportErrors::Stale));
                auto plan = Detail::ValidateMetadata(source, source.sourceRevision, request.profile);
                if (plan.HasError())
                    return plan;
                if (pages != plan.Value().pageCount || pageBytes != Detail::PageBytes(plan.Value()) || !options.pagesPerPack ||
                    packs != 1 + (pages - 1) / options.pagesPerPack)
                    return Return::Failure(MakeError(PageIntegrityFailed));
                if (packs >= request.limits.maximumAssets || pages > std::numeric_limits<std::size_t>::max())
                    return Return::Failure(MakeError(ImportErrors::Capacity));
                const auto total = Detail::HeaderBytes + reader.bytes.size();
                const auto size = Detail::ManifestBytes(static_cast<std::size_t>(pages), static_cast<std::size_t>(packs), total);
                if (size.HasError() || size.Value() != total)
                    return Return::Failure(MakeError(PageIntegrityFailed));
                return plan;
            }
        };

        /** @brief Keeps the candidate private until the last range and its decoded digest pass. */
        Generation Restore(Publication &publication, const PageProviderLimits limits) {
            const auto &request = publication.request;
            auto loaded = publication.Load(request.asset, request.generation);
            if (loaded.HasError())
                return Generation::Failure(loaded.ErrorValue());
            auto &root = loaded.Value();
            Reader reader{root.artifact.payload};
            Header header;
            const auto plan = header.Read(reader, request);
            if (plan.HasError())
                return Generation::Failure(plan.ErrorValue());
            if (header.pageBytes > limits.maximumPageBytes)
                return Generation::Failure(MakeError(ImportErrors::Capacity));
            const auto encoding =
                Detail::GenerationBuilder::Restore(header.source, request.profile, static_cast<std::size_t>(header.pageBytes));
            if (encoding.SettingsDigest() != header.settings)
                return Generation::Failure(MakeError(ImportErrors::Stale));
            const Detail::ManifestInputs inputs{header.source, request.profile, header.options, encoding, root.artifact.sourceDigest};
            const auto key = Detail::ArtifactKey(inputs, request.asset, root.artifact.type);
            if (key.HasError())
                return Generation::Failure(key.ErrorValue());
            if (root.artifact.cacheKeyDigest != key.Value().digest)
                return Generation::Failure(MakeError(PageIntegrityFailed));
            auto candidate = Detail::GenerationBuilder::Begin(plan.Value(), encoding);
            candidate->manifest = {request.asset, key.Value(), request.generation, std::move(root.envelope), root.artifact.payload.size()};
            const auto count = static_cast<std::size_t>(header.packs);
            candidate->packs.reserve(count);
            candidate->pages.reserve(static_cast<std::size_t>(header.pages));
            if (auto packs = ReadPackInventory(publication, inputs, reader, *candidate, count); packs.HasError())
                return Generation::Failure(packs.ErrorValue());
            if (auto pages = ReadPageInventory(inputs, reader, *candidate, plan.Value(), publication.stop); pages.HasError())
                return Generation::Failure(pages.ErrorValue());
            if (!reader.bytes.empty())
                return Generation::Failure(MakeError(PageIntegrityFailed));
            if (auto loadedPacks = LoadPacks(publication, inputs.sourceDigest, *candidate); loadedPacks.HasError())
                return Generation::Failure(loadedPacks.ErrorValue());
            if (auto verified = VerifyPages(*candidate, publication.stop); verified.HasError())
                return Generation::Failure(verified.ErrorValue());
            return Generation::Success(std::move(candidate));
        }

        /** @brief Require a read slot and enough inventory capacity for the root and at least one pack. */
        bool HasPublicationCapacity(const PageOpenRequest &request, const PageProviderLimits &limits) noexcept {
            return limits.maximumOutstanding > 0 && limits.maximumAssetBytes > 0 && request.limits.maximumAssets >= 2 &&
                   request.maximumGenerationBytes > Detail::MinimumManifestBytes &&
                   request.limits.maximumArtifactBytes >= Detail::MinimumManifestBytes;
        }
    }  // namespace

    /** @copydoc Detail::ValidateSelection */
    Result<void> Detail::ValidateSelection(const PageOpenRequest &request, const PageProviderLimits limits) {
        if (!request.asset.IsValid() || request.generation == Sha256Digest{} || request.dependencyFingerprint == Sha256Digest{})
            return Result<void>::Failure(MakeError(ImportErrors::InvalidSource));
        if (!Configured(request.profile))
            return Result<void>::Failure(MakeError(ImportErrors::Unsupported, "Supply a complete target profile before activation."));
        const std::size_t minimumChannels = request.profile.formats == PageFormats::Rgba8Only ? 4 : 1;
        if (request.profile.maxSourceBytes < minimumChannels ||
            limits.maximumPageBytes < minimumChannels * MinimumPageEdge * MinimumPageEdge)
            return Result<void>::Failure(
                MakeError(ImportErrors::Capacity, "Budget at least one source texel and one decoded page in an admitted format."));
        if (!HasPublicationCapacity(request, limits))
            return Result<void>::Failure(MakeError(ImportErrors::Capacity));
        return Result<void>::Success();
    }

    /** @copydoc PageProvider::Open */
    Result<std::shared_ptr<PageProvider>> PageProvider::Open(const Assets::IAssetProvider &published, const PageOpenRequest &request,
                                                             const PageProviderLimits limits, const CancellationToken &cancellation) {
        if (cancellation.IsCancellationRequested())
            return OpenResult::Failure(MakeError(ExtractionCancelled));
        if (const auto checked = Detail::ValidateSelection(request, limits); checked.HasError())
            return OpenResult::Failure(checked.ErrorValue());
        try {
            Publication publication{published, request, cancellation, request.maximumGenerationBytes};
            auto generation = Restore(publication, limits);
            if (generation.HasError())
                return OpenResult::Failure(generation.ErrorValue());
            return Admit(std::move(generation).Value(), limits, publication.stop, nullptr);
        } catch (const std::bad_alloc &) {
            return OpenResult::Failure(MakeError(ImportErrors::Capacity));
        } catch (const std::length_error &) {
            return OpenResult::Failure(MakeError(ImportErrors::Capacity));
        }
    }
}  // namespace Horo::VirtualTexture
