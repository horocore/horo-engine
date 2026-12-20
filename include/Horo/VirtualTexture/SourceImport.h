#pragma once

/**
 * @file SourceImport.h
 * @brief Portable validation of one decoded virtual texture and its immutable cook profile.
 */

#include "Horo/Assets/AssetId.h"
#include "Horo/Foundation/AssetCookTargetId.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace Horo::VirtualTexture {
    /** @brief Version of the single-image import contract. */
    inline constexpr std::uint32_t ImportSchemaVersion = 1;

    /** @brief Tightly packed, unsigned normalized source channels in row-major order. */
    enum class PixelFormat : std::uint8_t {
        R8,
        Rgba8
    };
    /** @brief Filtering intent, with straight linear alpha for color and XYZ stored in RGB for normals. */
    enum class Semantic : std::uint8_t {
        Mask = 0,
        LinearColor = 1,
        SrgbColor = 2,
        TangentNormal = 3
    };
    /** @brief Sampling rule for out-of-image texels, including partial pages. */
    enum class AddressMode : std::uint8_t {
        Clamp = 0,
        Repeat = 1
    };
    /** @brief Either retain just level zero or halve each dimension down to one texel. */
    enum class MipPolicy : std::uint8_t {
        BaseOnly = 0,
        FullChain = 1
    };
    /** @brief Explicit page encoding request, never substituted by the importer. */
    enum class Compression : std::uint8_t {
        Raw,
        Lossless
    };

    /** @brief Authored settings independent of the host and the selected platform. */
    struct ImportSettings final {
        std::uint32_t version{ImportSchemaVersion};
        std::uint32_t pageSize{128}; /**< Interior edge in texels, excluding the border. */
        std::uint32_t border{4};     /**< Texels on each side. */
        MipPolicy mips{MipPolicy::FullChain};
        Compression compression{Compression::Raw};
        Semantic semantic{Semantic::LinearColor};
        AddressMode address{AddressMode::Clamp};
        bool operator==(const ImportSettings &) const = default;
    };

    /** @brief Pixel layouts the target can consume after decoding. The default retains both schema-1 layouts. */
    enum class PageFormats : std::uint8_t {
        R8AndRgba8 = 0,
        R8Only = 1,
        Rgba8Only = 2
    };

    /** @brief One host-selected, versioned configuration snapshot with hard input and output limits. */
    struct TargetProfile final {
        AssetCookTargetId target;
        std::uint64_t revision{};
        std::uint32_t maxDimension{};
        std::uint64_t maxSourceBytes{};
        std::uint64_t maxPages{}; /**< Includes all mip levels. */
        bool supportsLossless{};
        PageFormats formats{PageFormats::R8AndRgba8}; /**< No implicit channel conversion or fallback. */
        bool operator==(const TargetProfile &) const = default;
    };

    /** @brief Borrowed decoded source with the source and profile revisions captured at request time. */
    struct ImportRequest final {
        Assets::AssetId asset;
        std::uint64_t sourceRevision{};
        AssetCookTargetId target;
        std::uint64_t profileRevision{};
        ImportSettings settings;
        std::uint32_t width{};
        std::uint32_t height{};
        PixelFormat format{PixelFormat::Rgba8};
        std::span<const std::byte> pixels;
    };

    /** @brief Owned geometry and provenance. No source pixels or host references survive validation. */
    struct ImportPlan final {
        Assets::AssetId asset;
        std::uint64_t sourceRevision{};
        TargetProfile profile;
        ImportSettings settings;
        std::uint32_t width{};
        std::uint32_t height{};
        PixelFormat format{};
        std::uint32_t mipCount{};
        std::uint64_t pageCount{};
        bool operator==(const ImportPlan &) const = default;
    };

    namespace ImportErrors {
        /** @brief Invalid identity, shape, pixel extent or semantic. */
        extern const ErrorCodeDescriptor InvalidSource;
        /** @brief Unrecognized settings or incompatible target capabilities. */
        extern const ErrorCodeDescriptor Unsupported;
        /** @brief Source or target configuration has been replaced. */
        extern const ErrorCodeDescriptor Stale;
        /** @brief Source or derived page inventory exceeds the configured budget. */
        extern const ErrorCodeDescriptor Capacity;
    }  // namespace ImportErrors

    /**
     * @brief Checks one source snapshot without reading pixels, performing I/O or publishing a generation.
     * @param request Immutable input valid for this call.
     * @param currentSourceRevision Current tracked revision supplied by the owner.
     * @param profile Immutable target configuration in effect at admission.
     * @return Detached plan or a failure identifying the source and rejected field.
     */
    [[nodiscard]] Result<ImportPlan> ValidateImport(const ImportRequest &request, std::uint64_t currentSourceRevision,
                                                    const TargetProfile &profile);
}  // namespace Horo::VirtualTexture
