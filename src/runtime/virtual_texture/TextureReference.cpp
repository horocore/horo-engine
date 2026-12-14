#include "Horo/VirtualTexture/TextureReference.h"

#include "TextureCompatibility.h"

#include <algorithm>
#include <string>

namespace Horo::VirtualTexture {
    namespace {
        constexpr std::array<std::uint8_t, 4> Header{'V', 'T', 'R', '1'};

        /** @brief Keep the persisted enum domain closed in both directions. */
        Result<void> ValidateField(const TextureReference &reference) {
            if (!reference.asset.IsValid())
                return Result<void>::Failure(MakeError(ImportErrors::InvalidSource, "Select a nonzero virtual texture asset ID."));
            if (reference.semantic > Semantic::TangentNormal || reference.address > AddressMode::Repeat ||
                reference.mips > MipPolicy::FullChain ||
                (reference.required != TextureTier::Atlas && reference.required != TextureTier::Sparse))
                return Result<void>::Failure(
                    MakeError(ImportErrors::Unsupported,
                              reference.asset.ToString() + " Invalid VTR1 semantic, addressing, mip policy or required tier."));
            return Result<void>::Success();
        }
    }  // namespace

    /** @copydoc SerializeTextureReference */
    Result<SerializedTextureReference> SerializeTextureReference(const TextureReference &reference) {
        using Return = Result<SerializedTextureReference>;
        if (const auto valid = ValidateField(reference); valid.HasError())
            return Return::Failure(valid.ErrorValue());
        SerializedTextureReference bytes{};
        std::ranges::copy(Header, bytes.begin());
        std::ranges::copy(reference.asset.Bytes(), bytes.begin() + Header.size());
        bytes[20] = static_cast<std::uint8_t>(reference.semantic);
        bytes[21] = static_cast<std::uint8_t>(reference.address);
        bytes[22] = static_cast<std::uint8_t>(reference.mips);
        bytes[23] = static_cast<std::uint8_t>(reference.required);
        return Return::Success(bytes);
    }

    /** @copydoc DeserializeTextureReference */
    Result<TextureReference> DeserializeTextureReference(const std::span<const std::uint8_t> bytes) {
        using Return = Result<TextureReference>;
        if (bytes.size() != SerializedTextureReference{}.size())
            return Return::Failure(MakeError(ImportErrors::InvalidSource, "A VTR1 reference must contain exactly 24 bytes."));
        if (!std::ranges::equal(bytes.first(Header.size()), Header))
            return Return::Failure(MakeError(ImportErrors::Unsupported, "Expected virtual texture reference format VTR1."));
        std::array<std::uint8_t, 16> id{};
        std::ranges::copy(bytes.subspan(Header.size(), id.size()), id.begin());
        const TextureReference reference{Assets::AssetId::FromBytes(id), static_cast<Semantic>(bytes[20]),
                                         static_cast<AddressMode>(bytes[21]), static_cast<MipPolicy>(bytes[22]),
                                         static_cast<TextureTier>(bytes[23])};
        if (const auto valid = ValidateField(reference); valid.HasError())
            return Return::Failure(valid.ErrorValue());
        return Return::Success(reference);
    }

    /** @copydoc ResolveTextureReference */
    Result<ImportPlan> ResolveTextureReference(const TextureReference &reference, const ImportRequest *source,
                                               const std::uint64_t currentSourceRevision, const TargetProfile &profile,
                                               const TextureTier admitted) {
        using Return = Result<ImportPlan>;
        if (!source)
            return Return::Failure(MakeError(ImportErrors::InvalidSource, reference.asset.ToString() + " No matching texture source."));
        auto plan = ValidateImport(*source, currentSourceRevision, profile);
        if (plan.HasError())
            return plan;
        if (auto match = Detail::MatchTextureReference(reference, plan.Value(), admitted); match.HasError())
            return Return::Failure(match.ErrorValue());
        return plan;
    }

    /** @copydoc Detail::MatchTextureReference */
    Result<void> Detail::MatchTextureReference(const TextureReference &reference, const ImportPlan &image, const TextureTier admitted) {
        if (auto valid = ValidateField(reference); valid.HasError())
            return valid;
        if (image.asset != reference.asset)
            return Result<void>::Failure(
                MakeError(ImportErrors::InvalidSource, reference.asset.ToString() + " No matching texture source."));
        if (admitted != reference.required)
            return Result<void>::Failure(
                MakeError(ImportErrors::Unsupported, reference.asset.ToString() + " Required tier is not admitted."));
        if (reference.semantic != image.settings.semantic || reference.address != image.settings.address ||
            reference.mips != image.settings.mips)
            return Result<void>::Failure(
                MakeError(ImportErrors::Unsupported,
                          reference.asset.ToString() + " Sampling intent does not match the selected source settings."));
        return Result<void>::Success();
    }
}  // namespace Horo::VirtualTexture
