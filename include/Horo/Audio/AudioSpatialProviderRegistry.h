#pragma once

/** @file AudioSpatialProviderRegistry.h
 * @brief Control-owned spatial and acoustic admission for a single output epoch.
 */

#include "Horo/Audio/AudioAcousticQuery.h"
#include "Horo/Audio/HrtfVoice.h"

#include <optional>
#include <variant>

namespace Horo::Audio {
    /** @brief Exact listener profile and hard query requirements for one spatial voice class. */
    struct AudioSpatialProfile final {
        SpatialVoiceRequest voice;
        std::uint64_t bankProfile{};
        std::uint64_t bankRevision{};
        HrtfQuality quality{HrtfQuality::Compact32};
        std::uint32_t smoothingFrames{64};
        std::uint64_t productLimit{};
        std::uint64_t maximumCoefficientBytes{};
        /** Exact identity and generation, required features, minimum capacities and longest acceptable interval. */
        std::optional<AudioAcousticProviderCapabilities> requiredAcoustics;
    };

    /** @brief Trusted control contributions. Acoustic jobs require an owning activation lease. */
    struct AudioSpatialRegistration final {
        std::uint64_t generation{};
        AudioDeviceEpoch epoch;
        std::shared_ptr<const HrtfBank> bank;
        std::optional<AudioAcousticProviderCapabilities> acoustics;
        std::shared_ptr<const void> acousticOwner;
    };

    /** @brief Selection evidence retained across preparations of the same generation. */
    enum class SpatialFallbackReason : std::uint8_t {
        None,
        Unavailable,
        BankMismatch,
        PreparationFailed
    };
    /** @brief Pending indicates closed admission with live pins. Retry after detachment and join. */
    enum class SpatialRemoval : std::uint8_t {
        Stale,
        Pending,
        Removed
    };

    struct SpatialProviderSnapshot;

    /** @brief Pin on control before dispatch. Release on control after joining all work using this lease. */
    class AcousticProviderLease final {
    public:
        AcousticProviderLease(AcousticProviderLease &&) noexcept = default;
        /** @brief Borrow provider metadata for the non-RT query ledger. @return Null on loss or after move. */
        [[nodiscard]] const AudioAcousticProviderCapabilities *Capabilities() const noexcept;

    private:
        friend class AudioSpatialProviderRegistry;
        explicit AcousticProviderLease(std::shared_ptr<const SpatialProviderSnapshot> snapshot);
        std::shared_ptr<const SpatialProviderSnapshot> snapshot_;
    };

    /**
     * @brief Exclusive prepared callback state. Move and destroy only on control while detached.
     * @details A revoked or wrong processor rejects before touching buffers. The host silences rejected output.
     */
    class PreparedSpatialVoice final {
    public:
        PreparedSpatialVoice(PreparedSpatialVoice &&) noexcept = default;
        /** @brief Inspect the resolved processor. @return Actual provider identity, invalid after move. */
        [[nodiscard]] SpatialProviderId Selected() const noexcept;
        /** @brief Inspect the selection. @return Reason the preferred implementation was bypassed. */
        [[nodiscard]] SpatialFallbackReason Fallback() const noexcept;
        /** @brief Update core targeting without allocation.
         * @param target Prepared stereo matrix. @param smoothingFrames Ramp duration. @param resetHistory Discard history.
         * @return True when applied.
         */
        [[nodiscard]] bool ApplyPreparedTarget(const AudioStereoSpatialTarget &target, std::uint32_t smoothingFrames,
                                               bool resetHistory) noexcept;
        /** @brief Render core stereo. @param input Borrowed source. @param output Destination. @return Progress or fault. */
        [[nodiscard]] SpatialVoiceResult ProcessStereo(AudioResamplerInput input, AudioResamplerOutput output) noexcept;
        /** @brief Render a binaural block. @param input Mono source. @param output Stereo destination.
         * @param direction Listener-relative angles. @return Acceptance and sanitization counts.
         */
        [[nodiscard]] HrtfResult ProcessHrtf(const AudioPlanarBlockView &input, AudioPlanarBlockView &output,
                                             HrtfDirection direction) noexcept;

    private:
        friend class AudioSpatialProviderRegistry;
        using Processor = std::variant<CoreStereoSpatialRenderer, HrtfVoice>;
        PreparedSpatialVoice(std::shared_ptr<const SpatialProviderSnapshot> snapshot, Processor processor);
        std::shared_ptr<const SpatialProviderSnapshot> snapshot_;
        Processor processor_;
    };

    /** @brief Serialize all registry and lease lifetime operations on control. Use one registry per output epoch. */
    class AudioSpatialProviderRegistry final {
    public:
        /** @brief Bind host identity. @param epoch Current output epoch, independently supplied by the host. */
        explicit AudioSpatialProviderRegistry(AudioDeviceEpoch epoch) noexcept;
        AudioSpatialProviderRegistry(const AudioSpatialProviderRegistry &) = delete;
        AudioSpatialProviderRegistry &operator=(const AudioSpatialProviderRegistry &) = delete;
        ~AudioSpatialProviderRegistry();

        /** @brief Preflight both paths and prepare the first voice before publication.
         * @param registration Offered generation and activation pins. @param profile Required capabilities and budgets.
         * @return First voice or typed failure preserving the current selection. Detach all leases before replacement.
         */
        [[nodiscard]] Result<PreparedSpatialVoice> Register(const AudioSpatialRegistration &registration,
                                                            const AudioSpatialProfile &profile);
        /** @brief Prepare another voice. @param generation Expected publication. @return Exclusive state or error. */
        [[nodiscard]] Result<PreparedSpatialVoice> Prepare(std::uint64_t generation) const;
        /** @brief Admit an off-thread query job. @param generation Expected publication. @return Job lease or error. */
        [[nodiscard]] Result<AcousticProviderLease> PinAcoustics(std::uint64_t generation) const;
        /** @brief Revoke a generation. @param generation Exact publication to close. @return Drain status. */
        [[nodiscard]] SpatialRemoval Remove(std::uint64_t generation) noexcept;

    private:
        [[nodiscard]] static Result<PreparedSpatialVoice> Build(const std::shared_ptr<SpatialProviderSnapshot> &snapshot);
        AudioDeviceEpoch epoch_;
        std::uint64_t lastGeneration_{};
        std::shared_ptr<SpatialProviderSnapshot> current_;
    };
}  // namespace Horo::Audio
