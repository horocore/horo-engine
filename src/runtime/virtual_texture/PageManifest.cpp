#include "PageManifest.h"

#include <algorithm>
#include <array>
#include <string_view>

namespace Horo::VirtualTexture::Detail {
    namespace {
        /** @brief Encodes wire integers independently of host byte order. */
        template <typename T> constexpr auto LittleEndian(T value) noexcept {
            std::array<std::uint8_t, sizeof(T)> result{};
            for (auto &byte : result) {
                byte = static_cast<std::uint8_t>(value & 0xffU);
                value >>= 8U;
            }
            return result;
        }

        /** @brief Appends fixed-width fields to an exactly sized manifest reservation. */
        struct Writer final {
            std::vector<std::uint8_t> bytes;

            void Append(std::span<const std::uint8_t> field) {
                bytes.insert(bytes.end(), field.begin(), field.end());
            }

            void U32(std::uint32_t value) {
                Append(LittleEndian(value));
            }

            void U64(std::uint64_t value) {
                Append(LittleEndian(value));
            }
        };
    }  // namespace

    /** @copydoc ArtifactKey */
    Result<Assets::AssetCookCacheKey> ArtifactKey(const ManifestInputs &inputs, Assets::AssetId id, const Assets::AssetTypeId &type) {
        const auto grouping = LittleEndian(inputs.options.pagesPerPack);
        const Assets::AssetCookCacheKeyInputs key{.assetId = id,
                                                  .assetType = type,
                                                  .sourceDigest = inputs.sourceDigest,
                                                  .metadataDigest = ComputeSha256(std::as_bytes(std::span{grouping})),
                                                  .metadataSchemaVersion = PageManifestVersion,
                                                  .settingsDigest = inputs.encoding.SettingsDigest(),
                                                  .settingsSchemaVersion = ImportSchemaVersion,
                                                  .cookerContributionId = "horo.vtx.pages",
                                                  .cookerVersion = "1",
                                                  .target = inputs.profile.target,
                                                  .artifactFormatVersion = Assets::AssetCookArtifact::CurrentFormatVersion};
        return Assets::BuildAssetCookCacheKeyV2(key, {}, inputs.options.dependencyFingerprint, inputs.options.limits.maximumAssets);
    }

    /** @copydoc ClassifyManifest */
    PageCacheCondition ClassifyManifest(const std::span<const std::uint8_t> envelope, const PageArtifact &expected) {
        const auto decoded = Assets::DecodeCookedArtifact(envelope, {.maximumArtifactBytes = expected.envelope.size()});
        if (decoded.HasError() || decoded.Value().id != expected.id || decoded.Value().type.Value() != "core.vtx" ||
            decoded.Value().cacheKeyDigest != expected.key.digest)
            return PageCacheCondition::Corrupt;
        const auto payload = std::span{decoded.Value().payload};
        constexpr auto version = LittleEndian(PageManifestVersion);
        if (payload.size() < Magic.size() + version.size() || !std::ranges::equal(payload.first(Magic.size()), Magic))
            return PageCacheCondition::Corrupt;
        return std::ranges::equal(payload.subspan(Magic.size(), version.size()), version) ? PageCacheCondition::Corrupt
                                                                                          : PageCacheCondition::IncompatibleManifest;
    }

    /** @copydoc ManifestBytes */
    Result<std::size_t> ManifestBytes(const std::size_t pages, const std::size_t packs, const std::size_t maximum) {
        if (maximum < HeaderBytes || packs > (maximum - HeaderBytes) / PackBytes ||
            pages > (maximum - HeaderBytes - packs * PackBytes) / RangeBytes)
            return Result<std::size_t>::Failure(MakeError(ImportErrors::Capacity, "The page manifest exceeds its artifact budget."));
        return Result<std::size_t>::Success(HeaderBytes + packs * PackBytes + pages * RangeBytes);
    }

    /** @copydoc PackId */
    Assets::AssetId PackId(const Assets::AssetId source, const std::uint64_t ordinal) noexcept {
        constexpr std::string_view domain = "horo.vtx.pack.v1";
        const auto index = LittleEndian(ordinal);
        const std::array<std::span<const std::byte>, 3> fragments{std::as_bytes(std::span{domain}),
                                                                  std::as_bytes(std::span{source.Bytes()}),
                                                                  std::as_bytes(std::span{index})};
        const auto digest = ComputeSha256Fragments(fragments);
        std::array<std::uint8_t, 16> bytes{};
        std::copy_n(digest.bytes.begin(), bytes.size(), bytes.begin());
        return Assets::AssetId::FromBytes(bytes);
    }

    /** @copydoc SealArtifact */
    Result<PageArtifact> SealArtifact(const ManifestInputs &inputs, const Assets::AssetId id, std::vector<std::uint8_t> payload,
                                      const std::size_t remaining) {
        using Return = Result<PageArtifact>;
        auto type = Assets::AssetTypeId::Parse(id == inputs.source.asset ? "core.vtx" : "core.vtx.pack");
        if (type.HasError())
            return Return::Failure(type.ErrorValue());
        auto key = ArtifactKey(inputs, id, type.Value());
        if (key.HasError())
            return Return::Failure(key.ErrorValue());
        auto limits = inputs.options.limits;
        limits.maximumArtifactBytes = std::min(limits.maximumArtifactBytes, remaining);
        const auto size = payload.size();
        const auto digest = ComputeSha256(std::as_bytes(std::span{payload}));
        const Assets::AssetCookArtifact artifact{id,
                                                 std::move(type).Value(),
                                                 inputs.profile.target,
                                                 key.Value().digest,
                                                 inputs.sourceDigest,
                                                 digest,
                                                 std::move(payload)};
        auto encoded = Assets::EncodeCookedArtifact(artifact, limits);
        if (encoded.HasError())
            return Return::Failure(encoded.ErrorValue());
        auto verified = Assets::DecodeCookedArtifact(encoded.Value(), limits);
        if (verified.HasError())
            return Return::Failure(verified.ErrorValue());
        const auto &decoded = verified.Value();
        if (decoded.id != id || decoded.type != artifact.type || decoded.target != artifact.target ||
            decoded.cacheKeyDigest != key.Value().digest || decoded.sourceDigest != inputs.sourceDigest || decoded.payloadDigest != digest)
            return Return::Failure(MakeError(PageIntegrityFailed));
        const auto envelopeDigest = ComputeSha256(std::as_bytes(std::span{encoded.Value()}));
        return Return::Success({id, key.Value(), envelopeDigest, std::move(encoded).Value(), size});
    }

    /** @copydoc SealManifest */
    Result<PageArtifact> SealManifest(const ManifestInputs &inputs, const PageGeneration &generation, const std::size_t remaining) {
        const auto size = ManifestBytes(generation.pages.size(), generation.packs.size(), remaining);
        if (size.HasError())
            return Result<PageArtifact>::Failure(size.ErrorValue());
        Writer writer;
        writer.bytes.reserve(size.Value());
        writer.bytes.insert(writer.bytes.end(), Magic.begin(), Magic.end());
        const auto &source = inputs.source;
        writer.U32(PageManifestVersion);
        writer.U32(source.width);
        writer.U32(source.height);
        writer.U32(source.settings.pageSize);
        writer.U32(source.settings.border);
        writer.U32(static_cast<std::uint32_t>(source.settings.semantic));
        writer.U32(static_cast<std::uint32_t>(source.settings.address));
        writer.U32(static_cast<std::uint32_t>(source.settings.mips));
        writer.U32(static_cast<std::uint32_t>(inputs.encoding.Codec()));
        writer.U32(inputs.options.pagesPerPack);
        writer.U64(source.sourceRevision);
        writer.U64(inputs.profile.revision);
        writer.U64(inputs.encoding.PageBytes());
        writer.U64(generation.packs.size());
        writer.U64(generation.pages.size());
        writer.Append(inputs.encoding.SettingsDigest().bytes);
        writer.Append(inputs.options.dependencyFingerprint.bytes);
        for (const auto &pack : generation.packs) {
            writer.Append(pack.id.Bytes());
            writer.Append(pack.key.digest.bytes);
            writer.Append(pack.digest.bytes);
            writer.U64(pack.payloadBytes);
        }
        for (const auto &range : generation.pages) {
            writer.U32(range.coordinate.mip);
            writer.U32(range.coordinate.x);
            writer.U32(range.coordinate.y);
            writer.U64(range.pack);
            writer.U64(range.offset);
            writer.U64(range.receipt.storedBytes);
            writer.Append(range.receipt.storedDigest.bytes);
            writer.Append(range.receipt.decodedDigest.bytes);
        }
        if (writer.bytes.size() != size.Value())
            return Result<PageArtifact>::Failure(MakeError(PageIntegrityFailed));
        return SealArtifact(inputs, source.asset, std::move(writer.bytes), remaining);
    }
}  // namespace Horo::VirtualTexture::Detail
