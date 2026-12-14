#pragma once

/** @file CoreStereoSpatialRenderer.h
 * @brief Backend-neutral streaming stereo distance, directivity, panning and bounded Doppler processing.
 */
#include "Horo/Audio/AudioResampler.h"
#include "Horo/Audio/AudioSpatialModel.h"

#include <array>
#include <optional>

namespace Horo::Audio {
    /** @brief Stable per-voice outcome for host-owned callback fault reporting. */
    enum class SpatialVoiceFault : std::uint8_t {
        None,
        InvalidBuffer,
        InvalidState,
        NonFiniteSignal
    };

    /** @brief Allocation-free provider result. Progress counts retain stream consumption even on a signal fault. */
    struct SpatialVoiceResult final {
        SpatialVoiceFault fault{SpatialVoiceFault::None};
        AudioResamplerProgress progress;
    };

    /** @brief Curves normalized to unity at minimum distance and zero at maximum distance. */
    enum class AudioDistanceCurve : std::uint8_t {
        Linear,
        Inverse,
        InverseSquare
    };

    /** @brief Explicit per-source stereo policy; distances use metres and cone angles are full radians. */
    struct AudioStereoSpatialSettings final {
        AudioDistanceCurve curve{AudioDistanceCurve::Linear};
        float minimumDistance{1.0F};
        float maximumDistance{40.0F};
        float innerConeRadians{2.0F * Math::Pi};
        float outerConeRadians{2.0F * Math::Pi};
        float outerConeGain{1.0F};         /**< [0,1]; linear angular transition between cone half-angles. */
        float spread{};                    /**< [0,1]; reduces directional pan toward center, including stereo sub-source positions. */
        float width{1.0F};                 /**< [0,1]; stereo sub-source pan separation; zero folds stereo to center. */
        float speedOfSound{343.0F};        /**< Finite positive metres/second. Radial velocities clamp to 90 percent of this. */
        float dopplerScale{1.0F};          /**< Finite [0,4] radial-velocity scale. */
        std::uint32_t smoothingFrames{64}; /**< [0,16384] output-sample gain/pan/pitch ramp on each accepted update. */
    };

    /** @brief Immutable control-computed matrix and clip pitch; useful for deterministic reference-scene inspection. */
    struct AudioStereoSpatialTarget final {
        std::array<float, 4> matrix{}; /**< Row-major stereo output by mono/stereo input. */
        double pitch{1.0};             /**< Authored pitch times Doppler, clamped to [0.125,8]. */
        float attenuation{1.0F};       /**< Distance times cone gain, excluding authored voice gain. */
        float pan{};                   /**< Listener-local right projection in [-1,1], before width/spread. */
    };

    /**
     * @brief Evaluate copied scene motion on control, without scene queries or backend selection.
     * @param source Immutable extracted source; gain must be finite in [0,16], pitch positive and at most 8.
     * @param listener Selected listener in the source scene context for 3D, ignored for 2D.
     * Weight is applied by the owning listener mix.
     * @param settings Source policy.
     * @param channels Exactly one canonical Mono plane or two ordered Stereo planes.
     * @return Prepared target or ResamplerInvalid; no state or activation side effects.
     * @details Right is local +X, cone forward is local -Z. Coincident sources center with unity cone gain.
     * First/discontinuous source or listener motion suppresses Doppler, even with explicit nonzero velocity.
     * 2D preserves mono equal-power centering or stereo identity and ignores spatial settings/motion.
     */
    [[nodiscard]] Result<AudioStereoSpatialTarget> PrepareAudioStereoSpatialTarget(const AudioSpatialSource &source,
                                                                                   const AudioSpatialListener *listener,
                                                                                   const AudioStereoSpatialSettings &settings,
                                                                                   std::uint32_t channels);

    /**
     * @brief Exclusive-owner prepared streaming PCM processor; one instance belongs to one source/listener pair.
     * @details Create/target preparation/destruction run off callback. Process consumes copied targets and borrowed PCM,
     * without allocation, locks, scene access or backend selection. Callers retain the unconsumed input and end marker,
     * drain until Complete, and route stereo output through their ordinary bus. Canonical input is Mono or ordered
     * Stereo; no layout conversion is implied. This explicit baseline uses unfiltered Linear resampling for continuous
     * Doppler; it makes no anti-aliasing guarantee. Source-to-mix rate conversion and pitch occur exactly once here.
     * The host owns voice lifecycle, loops, listener selection, publication and provider resolution. This processor
     * neither registers a provider nor claims HRTF/ambisonic/native capability. No concurrent operations are permitted.
     */
    class CoreStereoSpatialRenderer final {
    public:
        /** @brief Prepare bounded Linear conversion off callback.
         * @param descriptor Explicit ClipToMix/Linear rates, mono/stereo count, unity pitch/speed and frame bound.
         * @param maximumCoefficientBytes Caller-reserved coefficient-bank byte ceiling.
         * @return Complete owner or typed resampler admission/preparation failure. @throws std::bad_alloc On allocation.
         */
        [[nodiscard]] static Result<CoreStereoSpatialRenderer> Create(const AudioResamplerDescriptor &descriptor,
                                                                      std::uint64_t maximumCoefficientBytes);
        CoreStereoSpatialRenderer(CoreStereoSpatialRenderer &&) noexcept = default;
        CoreStereoSpatialRenderer &operator=(CoreStereoSpatialRenderer &&) noexcept = default;
        CoreStereoSpatialRenderer(const CoreStereoSpatialRenderer &) = delete;
        CoreStereoSpatialRenderer &operator=(const CoreStereoSpatialRenderer &) = delete;
        /**
         * @brief Prepare and apply one copied scene update at an exclusive control/quiescent boundary.
         * @param source Source snapshot.
         * @param listener Selected listener sharing the exact source scene context for 3D, ignored for 2D.
         * @param settings Spatial policy.
         * @return Success or typed rejection; failure leaves phase, target and ramps unchanged.
         * @details New identities reset stream history and initialize gains immediately. Changed teleport revisions
         * or discontinuous motion snap pitch to authored pitch and retain gain smoothing. Ordinary updates ramp
         * gains/pitch by produced output samples; splitting processing blocks cannot restart a ramp.
         */
        [[nodiscard]] Result<void> Update(const AudioSpatialSource &source, const AudioSpatialListener *listener,
                                          const AudioStereoSpatialSettings &settings);
        /** @brief Adopt a control-prepared numeric target on the exclusive render lane, without geometry evaluation or allocation.
         * @param target Copied finite matrix and admitted pitch from PrepareAudioStereoSpatialTarget.
         * @param smoothingFrames Bounded gain/pitch ramp, at most 16384 output samples.
         * @param resetHistory Explicit source/stream discontinuity; ordinary route changes must preserve history.
         * @return True on admission; rejection preserves all converter, matrix and ramp state.
         * @pre The caller validates source/listener generations and owns this processor exclusively.
         */
        [[nodiscard]] bool ApplyPreparedTarget(const AudioStereoSpatialTarget &target, std::uint32_t smoothingFrames,
                                               bool resetHistory) noexcept;
        /** @brief Read the last admitted target on the exclusive owner. @return Copied target. */
        [[nodiscard]] AudioStereoSpatialTarget Target() const noexcept;
        /** @brief Copies the prepared input look-ahead limit on the exclusive owner.
         * @return Input frames, or no value after transfer of the converter.
         */
        [[nodiscard]] std::optional<std::uint32_t> InputLookAheadFrames() const noexcept;
        /** @brief Stream PCM into stereo with exact consumed/produced counts and bounded tail.
         * @param input Borrowed mono/stereo input; same buffer requirements as AudioResampler::Process.
         * @param output Two distinct aligned output planes bounded by the prepared maximumOutputFrames.
         * @return Progress; rejected calls do not modify output or state, and unwritten output remains untouched.
         * @pre Update must succeed before processing. Input and output must not overlap this owner or each other.
         */
        [[nodiscard]] AudioResamplerProgress Process(AudioResamplerInput input, AudioResamplerOutput output) noexcept;
        /**
         * @brief Render a complete provider block from prevalidated metadata without querying the host.
         * @param input Canonical source planes in the admitted order, with the same consumption rules as Process.
         * @param output Two aligned stereo planes. Every admitted frame after the produced prefix is silenced.
         * @return Fixed progress and fault facts for host reporting. Invalid buffers remain untouched. State and
         * signal faults silence the entire admitted block. The host owns reset, recovery and any fallback.
         * @pre ApplyPreparedTarget or Update supplies the voice metadata before rendering. One exclusive owner.
         */
        [[nodiscard]] SpatialVoiceResult ProcessSpatial(AudioResamplerInput input, AudioResamplerOutput output) noexcept;
        /** @brief Clear stream history and finish ramps at the retained target; caller owns discontinuity presentation. */
        void Reset() noexcept;

    private:
        friend class SpatialVoicePlan;
        friend class AudioVoiceRenderRuntime;
        /** @brief Resume the logical stream clock after worker catch-up and before the first physical sample.
         * @param phase Neutral pitch clock from the same voice.
         * @param fraction Current logical source frame fraction.
         * @param exactRate Whether the stream still uses its neutral pitch clock.
         */
        void RestoreStreamPhase(const Detail::AudioRatePhase &phase, double fraction, bool exactRate) noexcept;
        /** @brief Bind a control-prepared converter to its exact descriptor. */
        explicit CoreStereoSpatialRenderer(AudioResampler converter, const AudioResamplerDescriptor &descriptor) noexcept;
        /** @brief Advance one gain ramp and write one already resampled stereo frame.
         * @param output Admitted borrowed destination.
         * @param progress Exact frame cursor and sanitization counter, advanced by one frame.
         */
        void EmitStereo(AudioResamplerOutput output, AudioResamplerProgress &progress) noexcept;
        /** @brief Stage at most one admitted source frame without consuming it.
         * @param input Validated borrowed source.
         * @param consumed Number of frames already consumed in this call.
         * @return One when a source frame was staged, otherwise zero.
         */
        [[nodiscard]] std::uint32_t StageInputFrame(AudioResamplerInput input, std::uint32_t consumed) noexcept;
        AudioResampler converter_;
        AudioResamplerDescriptor descriptor_;
        AudioStereoSpatialTarget target_;
        std::array<float, 4> matrix_{};
        std::uint32_t remaining_{};
        AudioSpatialIdentity source_;
        AudioSpatialIdentity listener_;
        std::uint64_t sourceRevision_{};
        std::uint64_t listenerRevision_{};
        bool initialized_{};

        struct alignas(64) SampleCell final {
            std::array<float, 16> samples{};
        };

        std::array<SampleCell, 2> inputCells_{};
        std::array<SampleCell, 2> outputCells_{};
    };
}  // namespace Horo::Audio
