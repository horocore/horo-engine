#pragma once

/** @file AudioAcousticBake.h
 * @brief Deterministic room-center reflection probes, incremental cooking and off-callback artifact validation.
 */

#include "Horo/Audio/AudioRoomTopology.h"
#include "Horo/Foundation/Sha256.h"

#include <vector>

namespace Horo::Audio {
    struct AudioAcousticRegionTag;
    using AudioAcousticRegionId = AudioStableIdentity<AudioAcousticRegionTag>;
    inline constexpr std::uint32_t AudioAcousticBakeVersion = 1;
    inline constexpr std::size_t MaximumAudioAcousticRegions = 256;

    /** @brief Exact content identity, independent of runtime scene handles and provider generations. */
    struct AudioAcousticBakeIdentity final {
        AudioAcousticProviderId provider;
        std::uint32_t providerVersion{};
        std::uint32_t formatVersion{};
        std::uint64_t platformProfile{};
        Sha256Digest digest;

        /** @brief Validate identity shape before checking payload bytes. @return True for the current format and nonzero fields. */
        [[nodiscard]] bool IsValid() const noexcept {
            return provider.IsValid() && providerVersion && formatVersion == AudioAcousticBakeVersion && platformProfile &&
                   digest != Sha256Digest{};
        }
        bool operator==(const AudioAcousticBakeIdentity &) const noexcept = default;
    };

    /** @brief One axis-aligned room volume. Face order is -X,+X,-Y,+Y,-Z,+Z. Materials may be absent. */
    struct AudioAcousticRegion final {
        AudioAcousticRegionId id;
        AudioRoomId room;
        std::array<std::int32_t, 3> minimumMillimetres{};
        std::array<std::int32_t, 3> maximumMillimetres{};
        std::array<std::optional<AudioAcousticMaterialReference>, 6> faces{};
    };

    /** @brief Versioned solver selection, platform resource limits and integer bake settings. */
    struct AudioAcousticBakeProfile final {
        AudioAcousticProviderId provider;
        std::uint32_t providerVersion{};
        std::uint64_t platformProfile{};
        std::uint32_t maximumRegions{MaximumAudioAcousticRegions};
        std::uint32_t maximumBytes{64U * 1024U};
        std::uint32_t speedMillimetresPerSecond{343000};
        std::uint16_t reflectionScale{AudioAcousticUnity}; /**< Energy scaling in basis points. */
    };

    /** @brief Round-trip arrival for one face from the region center. */
    struct AudioAcousticReflection final {
        std::uint32_t delayMicroseconds{};
        std::array<std::uint16_t, AudioAcousticBandHz.size()> energy{}; /**< Residual reflected energy in basis points. */
        bool operator==(const AudioAcousticReflection &) const noexcept = default;
    };

    /** @brief Decoded runtime probe in the same canonical face order as the input. */
    struct AudioAcousticProbe final {
        AudioAcousticRegionId region;
        AudioRoomId room;
        std::array<std::int64_t, 3> centerHalfMillimetres{};
        std::array<AudioAcousticReflection, 6> reflections{};
        bool operator==(const AudioAcousticProbe &) const noexcept = default;
    };

    /** @brief Canonical little-endian payload with separate content identity and transient reuse metric. */
    struct AudioAcousticBake final {
        AudioAcousticBakeIdentity identity;
        std::vector<std::uint8_t> bytes;
        std::size_t reusedRegions{};
    };

    /** @brief Build a deterministic reference bake outside rendering.
     * @param profile Stable provider and platform selection, resource ceilings and solver settings.
     * @param regions Nonempty set of uniquely identified boxes associated with stable rooms.
     * @param materials Exact generation-aware material snapshot.
     * @param previous Optional prior successful output. Corrupt or incompatible cache entries are ignored.
     * @return Canonical artifact, or a typed profile, capacity, geometry or material failure.
     */
    [[nodiscard]] Result<AudioAcousticBake> BakeAudioAcoustics(const AudioAcousticBakeProfile &profile,
                                                               std::span<const AudioAcousticRegion> regions,
                                                               const AudioAcousticMaterialTable &materials,
                                                               const AudioAcousticBake *previous = nullptr);

    /** @brief Check a complete provider artifact on control, without allocation.
     * @param bytes Bounded canonical artifact.
     * @param expected Exact trusted identity selected by the host for the active provider and platform.
     * @return False for incompatible, malformed, truncated or modified data.
     */
    [[nodiscard]] bool ValidateAudioAcousticBake(std::span<const std::uint8_t> bytes,
                                                 const AudioAcousticBakeIdentity &expected) noexcept;

    /** @brief Validate and copy one exact region probe outside rendering.
     * @param bytes Canonical artifact bytes.
     * @param expected Trusted content identity.
     * @param region Stable region in the selected artifact.
     * @return Empty for a missing region or rejected payload.
     */
    [[nodiscard]] std::optional<AudioAcousticProbe> ReadAudioAcousticProbe(std::span<const std::uint8_t> bytes,
                                                                           const AudioAcousticBakeIdentity &expected,
                                                                           AudioAcousticRegionId region);
}  // namespace Horo::Audio
