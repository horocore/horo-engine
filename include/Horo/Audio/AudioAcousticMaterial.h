#pragma once

/** @file AudioAcousticMaterial.h
 * @brief Optional acoustic contribution keyed by an existing world material asset.
 */

#include "Horo/Assets/AssetId.h"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Horo::Audio {
    /** @brief Exact identity copied from the world query. The host resolves the material type and generation. */
    struct AudioAcousticMaterialReference final {
        Assets::AssetId asset;
        std::uint64_t assetGeneration{};
        bool operator==(const AudioAcousticMaterialReference &) const noexcept = default;
    };

    /** @brief Octave center frequencies in canonical v1 payload order. */
    inline constexpr std::array<std::uint16_t, 6> AudioAcousticBandHz{125, 250, 500, 1'000, 2'000, 4'000};
    /** @brief Full incident energy in basis points. */
    inline constexpr std::uint16_t AudioAcousticUnity = 10'000;

    /** @brief Energy fractions, independent of incidence angle. The unassigned remainder is reflected.
     * @details Defaults add no material loss to the provider's geometric response. These are not amplitude gains.
     */
    struct AudioAcousticBand final {
        std::uint16_t absorption{};
        std::uint16_t transmission{AudioAcousticUnity};
        bool operator==(const AudioAcousticBand &) const noexcept = default;
    };

    using AudioAcousticProperties = std::array<AudioAcousticBand, AudioAcousticBandHz.size()>;

    /** @brief v1 magic and version, persistent UUID bytes, then little-endian absorption/transmission pairs. */
    using CookedAudioAcousticMaterial = std::array<std::uint8_t, 4 + 16 + 4 * AudioAcousticBandHz.size()>;

    /** @brief Encode one optional Audio contribution without serializing runtime generations or Physics state.
     * @param asset Persistent world material ID. @param properties Band energies in AudioAcousticBandHz order.
     * @return Canonical payload or an identity/schema failure.
     */
    [[nodiscard]] Result<CookedAudioAcousticMaterial> CookAudioAcousticMaterial(Assets::AssetId asset,
                                                                                const AudioAcousticProperties &properties);

    /** @brief Borrowed only during preparation. Omit assets without a contribution. */
    struct AudioAcousticMaterialBinding final {
        AudioAcousticMaterialReference material;
        std::span<const std::uint8_t> payload;
    };

    /** @brief Absent contributions are neutral. Invalid or stale references must be discarded. */
    enum class AudioAcousticMaterialStatus : std::uint8_t {
        Contributed,
        Defaulted,
        InvalidReference,
        StaleGeneration
    };

    /** @brief Owned provider response. Invalid and stale results carry no usable coefficients. */
    struct AudioAcousticMaterialResult final {
        AudioAcousticMaterialStatus status{AudioAcousticMaterialStatus::InvalidReference};
        std::optional<AudioAcousticProperties> properties;
    };

    /** @brief Immutable provider snapshot. The host retains its lifetime through all off-callback queries. */
    class AudioAcousticMaterialTable final {
    public:
        /** @brief Validate complete contributions and build one sorted snapshot on control.
         * @param bindings At most one binding per persistent material, in any order.
         * @param maximumEntries Host resource limit checked before allocation.
         * @return Prepared table or typed failure with no partial publication.
         */
        [[nodiscard]] static Result<AudioAcousticMaterialTable> Prepare(std::span<const AudioAcousticMaterialBinding> bindings,
                                                                        std::size_t maximumEntries);
        /** @brief Resolve a world query on the provider lane, without allocation or access to a material registry.
         * @param material Optional hit identity. Missing identity selects neutral properties.
         * @return Copied band energies or an explicit invalid/stale identity result.
         */
        [[nodiscard]] AudioAcousticMaterialResult Lookup(std::optional<AudioAcousticMaterialReference> material) const noexcept;

    private:
        struct Entry final {
            AudioAcousticMaterialReference material;
            AudioAcousticProperties properties;
        };

        AudioAcousticMaterialTable() = default;
        std::vector<Entry> entries_;
    };
}  // namespace Horo::Audio
