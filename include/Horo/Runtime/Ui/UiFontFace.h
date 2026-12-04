#pragma once

/** @file UiFontFace.h
 * @brief Immutable font bytes and source identity for shaping and glyph realization.
 */
#include "Horo/Assets/AssetId.h"
#include "Horo/Foundation/Result.h"
#include "Horo/Runtime/Ui/UiIdentity.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace Horo::Runtime::Ui {
    inline constexpr std::size_t MaximumUiFontFaceBytes = 64U * 1024U * 1024U;

    struct UiTextLayoutFaceIdentityTag;
    /** @brief Stable face identity carried from the shaping/font domain to text layout. */
    using UiTextFaceId = UiStableId<UiTextLayoutFaceIdentityTag>;

    struct UiFontFaceRevisionTag;
    /** @brief Exact immutable font source generation supplied by the load-time asset owner. */
    using UiFontFaceRevision = UiRevision<UiFontFaceRevisionTag>;

    /** @brief Identifies one immutable cooked font face payload and collection face. */
    struct UiFontFaceDescriptor final {
        UiFontFaceId id;                 /**< Stable authored face identity. */
        std::uint32_t collectionIndex{}; /**< Zero-based face index in the immutable font container. */
        Assets::AssetId sourceAsset;     /**< Optional source provenance; required together with revision for renderer admission. */
        UiFontFaceRevision revision;     /**< Exact source generation; absent only for shaping-only callers. */
        /** @brief Checks stable identity representation. @return True when the face identity is valid. */
        [[nodiscard]] bool IsValid() const noexcept;
        [[nodiscard]] auto operator<=>(const UiFontFaceDescriptor &) const noexcept = default;
    };

    /**
     * @brief Owns one immutable backend-neutral font face byte payload.
     * @details The payload is copied at creation. Runtime callers provide cooked bytes; this contract performs no file or
     * platform-font discovery and exposes no shaping-library handles.
     */
    class UiFontFace final {
    public:
        /**
         * @brief Validates and copies one cooked font face.
         * @param descriptor Stable face identity and collection index.
         * @param bytes Complete bounded OpenType-compatible payload.
         * @return Immutable face or UiErrors::TextFontInvalid.
         */
        [[nodiscard]] static Result<UiFontFace> Create(const UiFontFaceDescriptor &descriptor, std::span<const std::uint8_t> bytes);
        /** @brief Releases the immutable face payload. */
        ~UiFontFace();
        /** @brief Retains the immutable face payload. @param other Face to retain. */
        UiFontFace(const UiFontFace &other) noexcept;
        /** @brief Replaces this face by retained immutable payload. @param other Face to retain. @return This face. */
        UiFontFace &operator=(const UiFontFace &other) noexcept;
        /** @brief Transfers one immutable face payload. @param other Face to move. */
        UiFontFace(UiFontFace &&other) noexcept;
        /** @brief Replaces this face by transferred payload. @param other Face to move. @return This face. */
        UiFontFace &operator=(UiFontFace &&other) noexcept;

        /** @brief Returns the stable authored face identity. @return Stable face identity, or invalid when this is empty. */
        [[nodiscard]] UiFontFaceId Id() const noexcept;
        /** @brief Returns copied load-time asset provenance, or invalid for shaping-only faces. @return Source asset. */
        [[nodiscard]] Assets::AssetId SourceAsset() const noexcept;
        /** @brief Returns copied immutable source generation, or invalid for shaping-only faces. @return Source revision. */
        [[nodiscard]] UiFontFaceRevision Revision() const noexcept;
        /** @brief Returns the selected collection face index. @return Zero-based collection index. */
        [[nodiscard]] std::uint32_t CollectionIndex() const noexcept;
        /** @brief Returns the validated design-unit scale. @return Units per em, or zero when this is empty. */
        [[nodiscard]] std::uint32_t UnitsPerEm() const noexcept;
        /** @brief Checks that immutable face storage is present. @return True when this face can be used for shaping. */
        [[nodiscard]] bool IsValid() const noexcept;
        /** @brief Compares actual immutable font payload ownership, not equal-looking source declarations.
         * @param other Face retained by the atlas raster producer. @return Same non-empty generation object.
         */
        [[nodiscard]] bool SharesGeneration(const UiFontFace &other) const noexcept;

    private:
        struct Storage;
        explicit UiFontFace(std::shared_ptr<const Storage> storage) noexcept;
        std::shared_ptr<const Storage> storage_;
        friend class UiTextShaper;
    };
}  // namespace Horo::Runtime::Ui
