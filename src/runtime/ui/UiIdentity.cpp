#include "Horo/Runtime/Ui/UiIdentity.h"

#include "Horo/Runtime/Ui/UiCanvasAssetReference.h"

#include <algorithm>

namespace Horo::Runtime::Ui {
    namespace {
        constexpr std::string_view HexDigits{"0123456789abcdef"};

        /** @brief Decodes one digit after the complete text has passed canonical spelling checks. */
        std::uint8_t DecodeHexDigit(const char digit) noexcept {
            return static_cast<std::uint8_t>(HexDigits.find(digit));
        }
    }  // namespace

    /** @copydoc FormatUiStableId */
    std::string FormatUiStableId(const SerializedUiId &identity) {
        std::string encoded;
        encoded.reserve(identity.size() * 2);
        for (const auto byte : identity) {
            encoded.push_back(HexDigits[byte >> 4U]);
            encoded.push_back(HexDigits[byte & 0x0fU]);
        }
        return encoded;
    }

    /** @copydoc ParseUiStableId */
    Result<SerializedUiId> ParseUiStableId(const std::string_view text) {
        SerializedUiId bytes{};
        if (text.size() != bytes.size() * 2 || !std::ranges::all_of(text, [](const char value) {
            return HexDigits.find(value) != std::string_view::npos;
        }))
            return Result<SerializedUiId>::Failure(
                MakeError(UiErrors::DocumentSerializationInvalid, "Runtime UI identity is not canonical lowercase hexadecimal."));
        for (std::size_t index = 0; index < bytes.size(); ++index)
            bytes[index] = static_cast<std::uint8_t>((DecodeHexDigit(text[index * 2]) << 4U) | DecodeHexDigit(text[index * 2 + 1]));
        return Result<SerializedUiId>::Success(bytes);
    }

    /** @copydoc ValidateUiCanvasAssetReference */
    Result<void> ValidateUiCanvasAssetReference(const UiCanvasAssetReference &reference) {
        if (!reference.asset.IsValid() || !reference.document.IsValid() || !reference.canvas.IsValid() ||
            !reference.minimumRevision.IsValid())
            return Result<void>::Failure(MakeError(UiErrors::CanvasReferenceInvalid));
        return Result<void>::Success();
    }

    /** @copydoc UiOwnershipGeneration::Create */
    Result<UiOwnershipGeneration> UiOwnershipGeneration::Create(const std::uint64_t value) {
        if (value == 0)
            return Result<UiOwnershipGeneration>::Failure(MakeError(UiErrors::OwnershipGenerationInvalid));
        return Result<UiOwnershipGeneration>::Success(UiOwnershipGeneration{value});
    }
}  // namespace Horo::Runtime::Ui
