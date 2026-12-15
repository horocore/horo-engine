#pragma once

/** @file SpatialObjectOutput.h
 * @brief Bounded spatial output preflight and borrowed PCM for an already admitted private endpoint.
 */

#include "Horo/Audio/AudioPlanarBlock.h"
#include "Horo/Audio/SpatialVoiceProvider.h"

#include <optional>
#include <vector>

namespace Horo::Audio {
    inline constexpr std::size_t MaximumSpatialObjectVoices = 128;

    /** @brief Host-verified capabilities for one endpoint. A zero dynamic capacity still admits the declared bed. */
    struct SpatialObjectCapabilities final {
        SpatialProviderId provider;
        AudioDeviceEpoch epoch;
        std::uint64_t revision{}; /**< Advance whenever available slots or other capability facts change. */
        AudioSpeakerPreset bed{AudioSpeakerPreset::Stereo};
        std::uint32_t sampleRate{};
        std::uint32_t maximumFrames{};
        std::uint32_t dynamicCapacity{};
        std::uint32_t contractVersion{1};
        bool operator==(const SpatialObjectCapabilities &) const noexcept = default;
    };

    /** @brief One mono voice requesting an object. Input to the endpoint is already at mix rate and gain.
     * @details RequireExact, ObjectOutput or requiredObjects == 1 makes the object mandatory. Only a stereo
     * panning requirement with zero required objects and explicit fallback permits rendering into the stereo bed.
     */
    struct SpatialObjectVoice final {
        AudioVoiceHandle voice;
        AudioPriority priority{};
        SpatialVoiceRequest request;
    };

    /** @brief Dynamic routes precede exhausted optional voices. The latter have an admitted core fallback plan. */
    struct SpatialObjectRoute final {
        AudioVoiceHandle voice;
        std::optional<SpatialVoicePlan> fallback; /**< Prepare off-thread, then mix stereo through the ordinary bed path. */
    };

    /** @brief One exact render-lane input in assigned dynamic slot order. No platform identity crosses the adapter. */
    struct SpatialObjectBuffer final {
        AudioVoiceHandle voice;
        Math::Vec3 listenerRelativeMetres; /**< +X right, +Y up, -Z forward. */
        std::span<const AudioSample> mono; /**< Exactly one sample per valid bed frame. */
    };

    /** @brief Read-only block borrowed until the host releases the source buffers at this boundary. */
    struct SpatialObjectPacket final {
        SpatialObjectCapabilities capabilities;
        std::array<std::span<const AudioSample>, MaximumAudioChannels> bed{}; /**< Canonical speaker order, active prefix only. */
        std::size_t bedChannels{};
        std::span<const SpatialObjectBuffer> objects; /**< Position in the span is the logical object slot for this plan. */
    };

    /** @brief A rejected block has no usable payload. The host silences it and reports the fault. */
    enum class SpatialObjectStatus : std::uint8_t {
        Ready,
        CapabilitiesChanged,
        InvalidBed,
        InvalidObject,
        NonFinite
    };

    /** @brief Immutable plan for a static speaker bed and optional moving objects. The host owns publication and retirement. */
    class SpatialObjectPlan final {
    public:
        /** @brief Preflight one complete output generation on control without contacting a native API.
         * @param capabilities Selected endpoint snapshot from the current host capability epoch.
         * @param voices Unique live mono voices. Mandatory objects rank first, then higher priority, then lower voice slot.
         * @return Complete plan or rejection. Insufficient mandatory capacity fails the entire candidate.
         * @throws std::bad_alloc If preparing control-side routing storage fails.
         */
        [[nodiscard]] static Result<SpatialObjectPlan> Preflight(const SpatialObjectCapabilities &capabilities,
                                                                 std::span<const SpatialObjectVoice> voices);

        /** @brief Inspect all assignments. @return Canonical dynamic prefix followed by explicit stereo fallbacks. */
        [[nodiscard]] std::span<const SpatialObjectRoute> Routes() const noexcept;
        /** @brief Count occupied slots. @return Exact number of dynamic inputs required per block. */
        [[nodiscard]] std::size_t ObjectCount() const noexcept;

        /** @brief Validate one callback block without allocation, selection, format conversion or native dispatch.
         * @param current Independently supplied live device and capability epoch.
         * @param bed Prepared canonical mixer output, including any preflighted fallback voices.
         * @param objects Already processed mono signals in exact dynamic route order, excluded from the bed.
         * @param packet Cleared on failure. Consume immediately at the private endpoint on success.
         * @return Ready or a fixed fault. Changes require new control preflight and an acknowledged graph swap.
         * @pre The host validates storage, alignment, lifetimes and voice generations before publication. No concurrent mutation.
         */
        [[nodiscard]] SpatialObjectStatus Project(const SpatialObjectCapabilities &current, const AudioPlanarBlockView &bed,
                                                  std::span<const SpatialObjectBuffer> objects, SpatialObjectPacket &packet) const noexcept;

    private:
        SpatialObjectPlan() = default;
        SpatialObjectCapabilities capabilities_;
        AudioChannelLayout layout_;
        std::vector<SpatialObjectRoute> routes_;
        std::size_t objectCount_{};
    };
}  // namespace Horo::Audio
