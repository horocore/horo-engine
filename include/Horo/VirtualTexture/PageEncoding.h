#pragma once

/**
 * @file PageEncoding.h
 * @brief Bounded, CPU-only target encoding of a single extracted virtual texture page.
 */

#include "Horo/Foundation/Sha256.h"
#include "Horo/VirtualTexture/PageExtraction.h"

namespace Horo::VirtualTexture {
    namespace Detail {
        struct GenerationBuilder;
    }

    /** @brief Stable stored representation, independent of graphics API formats. */
    enum class PageCodec : std::uint8_t {
        Raw = 1,
        Deflate = 2
    };

    /** @brief Owned evidence for one successfully encoded page. */
    struct PageReceipt final {
        Sha256Digest settingsDigest; /**< Exact selected encoding and cook settings. */
        Sha256Digest storedDigest;   /**< Hash over the encoded prefix alone. */
        Sha256Digest decodedDigest;  /**< Hash over the complete raw page. */
        std::size_t storedBytes{};
    };

    /** @brief Validated, immutable encoding decision for pages of one source and target configuration. */
    class PageEncoding final {
    public:
        /**
         * @brief Validates the input and selects an exact encoding without fallback.
         * @param request Source and authored settings borrowed for this call.
         * @param currentSourceRevision Current tracked revision at admission.
         * @param profile Selected target capabilities and limits.
         * @return Owned decision or an actionable source, settings or revision error.
         */
        [[nodiscard]] static Result<PageEncoding> Resolve(const ImportRequest &request, std::uint64_t currentSourceRevision,
                                                          const TargetProfile &profile);

        /** @brief Returns the selected storage codec. */
        [[nodiscard]] PageCodec Codec() const noexcept {
            return codec_;
        }

        /** @brief Returns the exact size of a raw page including its border. */
        [[nodiscard]] std::size_t PageBytes() const noexcept {
            return pageBytes_;
        }

        /** @brief Returns the maximum space required to encode one page. */
        [[nodiscard]] std::size_t MaximumStoredBytes() const noexcept {
            return maximumStoredBytes_;
        }

        /** @brief Returns the effective settings digest for the host-owned Assets cook key. */
        [[nodiscard]] Sha256Digest SettingsDigest() const noexcept {
            return settingsDigest_;
        }

        /**
         * @brief Encodes one page into host-owned staging without retaining views.
         * @param page Exact raw page from ExtractPages.
         * @param storage Disjoint staging buffer sized for MaximumStoredBytes().
         * @param cancellation Stop signal checked before and after the bounded codec call.
         * @return Receipt identifying the valid prefix or failure. Discard staging on failure.
         */
        [[nodiscard]] Result<PageReceipt> Encode(std::span<const std::byte> page, std::span<std::byte> storage,
                                                 const CancellationToken &cancellation = {}) const;

        /**
         * @brief Checks the recipe and stored digest before decoding, then verifies the raw digest.
         * @param receipt Expected evidence from a trusted generation.
         * @param stored Exact encoded bytes.
         * @param page Disjoint staging buffer of exactly PageBytes() bytes.
         * @return Success only for an exact, verified page. Discard staging on failure.
         */
        [[nodiscard]] Result<void> Decode(const PageReceipt &receipt, std::span<const std::byte> stored, std::span<std::byte> page) const;

    private:
        friend struct Detail::GenerationBuilder;
        /** @brief Uses metadata and page size already checked by the source or manifest validator. */
        static PageEncoding FromValidated(const ImportRequest &request, const TargetProfile &profile, std::size_t bytes);

        PageEncoding(PageCodec codec, std::size_t pageBytes, std::size_t maximum, Sha256Digest settings) noexcept
            : codec_(codec), pageBytes_(pageBytes), maximumStoredBytes_(maximum), settingsDigest_(settings) {}

        PageCodec codec_;
        std::size_t pageBytes_;
        std::size_t maximumStoredBytes_;
        Sha256Digest settingsDigest_;
    };

    /** @brief The selected page encoder failed before producing a complete stream. */
    extern const ErrorCodeDescriptor PageEncodingFailed;
    /** @brief Encoded or decoded bytes do not match the current page contract. */
    extern const ErrorCodeDescriptor PageIntegrityFailed;
}  // namespace Horo::VirtualTexture
