#include "Horo/VirtualTexture/TextureReference.h"

#include "TextureCompatibility.h"

#include <algorithm>
#include <string>
#include <string_view>

namespace Horo::VirtualTexture {
    namespace {
        constexpr std::array<std::uint8_t, 4> Header{'V', 'T', 'R', '1'};

        /** @brief Anchor diagnostics to the authored asset even when the resolver supplied a different source. */
        Error FieldError(const TextureReference &reference, const ErrorCodeDescriptor &descriptor, const std::string_view path,
                         const std::string_view reason) {
            const auto source = reference.asset.ToString();
            auto error = MakeError(descriptor, source + " " + std::string{reason});
            error.diagnostics.push_back({.code = DiagnosticCode{descriptor.code.Value()},
                                         .message = std::string{reason},
                                         .location = {.source = source},
                                         .path = std::string{path}});
            return error;
        }

        Error MissingSource(const TextureReference &reference) {
            return FieldError(reference, ImportErrors::InvalidSource, "/asset", "No matching texture source.");
        }

        /** @brief Keep the persisted enum domain closed in both directions. */
        Result<void> ValidateField(const TextureReference &reference) {
            using Return = Result<void>;
            if (!reference.asset.IsValid())
                return Return::Failure(
                    FieldError(reference, ImportErrors::InvalidSource, "/asset", "Select a nonzero virtual texture asset ID."));
            if (reference.semantic > Semantic::TangentNormal)
                return Return::Failure(FieldError(reference, ImportErrors::Unsupported, "/semantic", "Invalid VTR1 sampling semantic."));
            if (reference.address > AddressMode::Repeat)
                return Return::Failure(FieldError(reference, ImportErrors::Unsupported, "/address", "Invalid VTR1 address mode."));
            if (reference.mips > MipPolicy::FullChain)
                return Return::Failure(FieldError(reference, ImportErrors::Unsupported, "/mips", "Invalid VTR1 mip policy."));
            if (reference.required != TextureTier::Atlas && reference.required != TextureTier::Sparse)
                return Return::Failure(FieldError(reference, ImportErrors::Unsupported, "/required", "Select an atlas or sparse tier."));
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
        if (!source || source->asset != reference.asset)
            return Return::Failure(MissingSource(reference));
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
            return Result<void>::Failure(MissingSource(reference));
        if (admitted != reference.required)
            return Result<void>::Failure(FieldError(reference, ImportErrors::Unsupported, "/required", "Required tier is not admitted."));
        if (reference.semantic != image.settings.semantic)
            return Result<void>::Failure(
                FieldError(reference, ImportErrors::Unsupported, "/semantic", "Sampling semantic differs from the source."));
        if (reference.address != image.settings.address)
            return Result<void>::Failure(
                FieldError(reference, ImportErrors::Unsupported, "/address", "Address mode differs from the source."));
        if (reference.mips != image.settings.mips)
            return Result<void>::Failure(FieldError(reference, ImportErrors::Unsupported, "/mips", "Mip policy differs from the source."));
        return Result<void>::Success();
    }
}  // namespace Horo::VirtualTexture
