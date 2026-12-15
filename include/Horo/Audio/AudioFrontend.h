#pragma once

/** @file AudioFrontend.h
 * @brief Audio-owned bounded playback and output lifecycle shared by runtime and editor preview.
 */

#include "Horo/Audio/AudioCinematic.h"
#include "Horo/Audio/AudioCommandStaging.h"
#include "Horo/Audio/AudioDeviceNegotiation.h"
#include "Horo/Audio/AudioDeviceTiming.h"
#include "Horo/Audio/AudioVoiceControls.h"
#include "Horo/Audio/AudioVoiceStateMachine.h"

#include <memory>
#include <optional>

namespace Horo::Audio {
    class CompiledSoundGenerator;
    class MixerRenderPlan;
    struct MixerPlanIdentity;
    struct MixerMeterReading;

    namespace Internal {
        struct AudioFrontendComposition;
    }

    /** @brief Control-owned lifecycle; queue admission never implies audible application. */
    enum class AudioFrontendPhase : std::uint8_t {
        Prepared,
        Opening,
        Starting,
        Active,
        Closing,
        Closed,
        Retained
    };

    inline constexpr std::size_t MaximumAudioFrontendOperations = 64;
    /** @brief Observed command application; independent of voice lifetime/native detachment. */
    enum class AudioFrontendOperationDisposition : std::uint8_t {
        Applied,
        Rejected,
        Cancelled
    };

    /** @brief One retained terminal transport result, identified across replacement runtimes. */
    struct AudioFrontendOperationResult final {
        AudioRuntimeId owner;
        std::uint64_t acceptedSequence{};
        AudioFrontendOperationDisposition disposition{AudioFrontendOperationDisposition::Cancelled};
        const ErrorCodeDescriptor *error{}; /**< Static Audio failure identity; populated only for Rejected. */
    };

    /** @brief Backend evidence admitted for one exact open; frame counts are expressed at their paired rates. */
    struct AudioOpenedOutputTiming final {
        AudioDeviceTimingReport observations; /**< Original quality, source, epoch and timestamps. */
        std::uint32_t processingSampleRate{};
        std::uint32_t processingCallbackFrames{};
        std::uint32_t nativeSampleRate{};
        std::optional<std::uint32_t> nativePeriodFrames; /**< API-reported size when available; independent of hardware latency. */
        AudioFormatDeviationReason callbackPeriodDeviation{AudioFormatDeviationReason::None};
    };

    /** @brief Requested policy and independently negotiated output timing for the current frontend. */
    struct AudioFrontendOutputTiming final {
        AudioLatencyProfile requestedProfile{AudioLatencyProfile::Balanced};
        std::uint32_t requestedSampleRate{};
        AudioDevicePeriodRequest requestedPeriod;
        std::optional<AudioOpenedOutputTiming> opened;      /**< Empty before valid Open and after output admission closes. */
        AudioTimingFrames mixerDspLatency;                  /**< Declared algorithmic delay of the admitted mix path. */
        AudioTimingFrames resamplerLookAhead;               /**< Admitted input read-ahead bound, separate from device latency. */
        std::optional<AudioTimingFrames> decodedQueueDepth; /**< Current queued decoded frames, absent for resident playback. */
    };

    /** @brief Owned status with the original failure retained through cleanup. */
    struct AudioFrontendSnapshot final {
        AudioFrontendPhase phase{AudioFrontendPhase::Prepared};
        AudioRuntimeId owner;
        AudioVoiceHandle voice;
        AudioDeviceEpoch device;
        std::optional<Error> failure;
        std::size_t pendingOperations{};
        std::size_t retainedOperationResults{};
        std::optional<AudioVoiceSnapshot>
            terminalVoice{}; /**< Stable voice outcome after detached retirement; independent of transport results. */
        AudioFrontendOutputTiming outputTiming;
        std::uint64_t mixerGeneration{}; /**< Last reconciled graph while active, zero before the first rendered block. */
    };

    /**
     * @brief Owns one prepared playback lane, ordinary command transport, mixer and selected output.
     * @details Owner-thread tooling/control operations only. The host constructs this through the
     * non-installed composition contract; no device or backend is selected implicitly. Native
     * callbacks execute existing VoiceRenderRuntime and MixerGraphRuntime with bounded FIFO dispatch.
     * Close is asynchronous: the owner must continue Pump until Closed before releasing host
     * dependencies. Failed/unproved native detachment retains the complete ownership island under
     * ADR-062. Destroying an attached or incompletely retired owner terminates rather than leaking
     * a playing device or freeing unjoined callback memory (the existing StreamingService contract).
     * No authored source, editor widget or mutable scene pointer enters the callback.
     */
    class AudioFrontend final {
    public:
        /** @brief Destroys a closed or never-attached owner on control.
         * @pre Host has pumped Close to Closed; a never-started candidate may retire directly.
         */
        ~AudioFrontend();
        AudioFrontend(const AudioFrontend &) = delete;
        AudioFrontend &operator=(const AudioFrontend &) = delete;
        AudioFrontend(AudioFrontend &&) = delete;
        AudioFrontend &operator=(AudioFrontend &&) = delete;

        /** @brief Resolve one atomic producer request against a pinned program on control.
         * @param plan Compiled program. @param scope Exact voice owner and scene. @param request Stable request identity.
         * @param values Parameter and gate targets. @param target Exact clock boundary.
         * @param batch Retain through dispatch and acknowledgement using MakeScheduledAudioBatchCommand.
         * @return True only after validating every value and assigning the complete batch.
         */
        [[nodiscard]] static bool PrepareGeneratorBatch(const CompiledSoundGenerator &plan, const AudioCommandScope &scope,
                                                        const AudioGeneratorRequest &request, std::span<const AudioGeneratorValue> values,
                                                        AudioCommandTarget target, ScheduledAudioCommandBatch &batch) noexcept;

        /** @brief Starts explicit selected-output acquisition.
         * @param deadline Host monotonic deadline, in the composition's clock domain.
         * @return Success or preserved startup failure; no implicit fallback.
         */
        [[nodiscard]] Result<void> Start(AudioMonotonicTimestamp deadline);
        /** @brief Polls one bounded output operation, drains facts and publishes queued work.
         * @param deadline Current host deadline for the next lifecycle operation.
         * @return Success or original output/stream error; cleanup remains queryable and retryable.
         */
        [[nodiscard]] Result<void> Pump(AudioMonotonicTimestamp deadline);
        /** @brief Reserve this prepared resident lane for cinematic commands before Start.
         * @param lane Host-verified media and sequence identity of the prepared voice.
         * @param clock Initial expected device clock and producer generation.
         * @return Success, stale identity or unsupported source. Raw Transport is then disabled for this lane.
         */
        [[nodiscard]] Result<void> BindCinematic(const AudioCinematicLane &lane, const AudioClockExpectation &clock);
        /** @brief Map one resolved key for an Audio-owned offline plan without changing live playback.
         * @param request Authored sequence time and media offsets.
         * @param correlation Bounded sequence-to-output mapping owned by the Audio adapter.
         * @param expected Exact admitted clock identities.
         * @param sourceRate Prepared resident media sample rate, independent of the output rate.
         * @return Owned event or a typed rejection. The offline owner retains media and validates the export generation.
         */
        [[nodiscard]] static Result<AudioCinematicEvent> PrepareCinematicEvent(const AudioCinematicRequest &request,
                                                                               const AudioClockCorrelationSnapshot &correlation,
                                                                               const AudioClockExpectation &expected,
                                                                               std::uint32_t sourceRate);
        /** @brief Schedule a held clip at an absolute timeline position following a confirmed seek or scrub.
         * @param clip Resolved key. @param timelineNanoseconds Random-access timeline position.
         * @param occurrence Ordered receipt identity. @param correlation Current monotonic producer clock.
         * @return Audio-owned preroll admission, or a typed stale, invalid or unsupported position. */
        [[nodiscard]] Result<AudioCommandAdmission> PrerollClip(const AudioCinematicClip &clip, std::uint64_t timelineNanoseconds,
                                                                std::uint64_t occurrence, const AudioClockCorrelationSnapshot &correlation);
        /** @brief Schedule one stable-ordered key through ordinary frontend staging and receipts.
         * @param request Resolved lane intent. A Seek or Scrub advances the producer generation and holds at the next boundary.
         * @param correlation Exact current epoch with a nondecreasing device frame across seeks. Regular events require a callback boundary
         * within this horizon.
         * @return Admission only. A validated hold invalidates the old generation even on saturation. Retry it before
         * continuing. Drain an applied hold, then an applied preroll, before Play. Late regular commands never run.
         */
        [[nodiscard]] Result<AudioCommandAdmission> ScheduleCinematic(const AudioCinematicRequest &request,
                                                                      const AudioClockCorrelationSnapshot &correlation);
        /** @brief Admits one typed control for this lane's exact voice.
         * @param control Typed operation copied at admission; foreign voices and inactive output fail.
         * @return Exact admission or explicit retry/rejection. Application occurs on the callback.
         */
        [[nodiscard]] Result<AudioCommandAdmission> Transport(const AudioVoiceControlRequest &control);

        /** @brief Stage a compatible gain/mute revision on the active output without restarting playback.
         * @param plan Compiled candidate. Ownership transfers only on successful admission.
         * @param current Independently pinned document and runtime identity for the candidate.
         * @param sourceGeneration Reconciled graph against which the edit was authored.
         * @param fadeFrames Transition length in output frames.
         * @return Staging disposition. Pump and inspect Snapshot().mixerGeneration for completed adoption.
         */
        [[nodiscard]] AudioCommandAdmission PublishMixerReload(std::unique_ptr<MixerRenderPlan> &plan, const MixerPlanIdentity &current,
                                                               std::uint64_t sourceGeneration, std::uint32_t fadeFrames) noexcept;

        /** @brief Copy the latest complete 100 ms window for a reconciled mixer generation on the control thread.
         * @param identity Pinned graph, including runtime, epoch and document revision. Retired graphs are rejected.
         * @param output Unchanged on failure. Slow readers skip intermediate windows without blocking the callback.
         * @return True when a matching measurement exists. A reload starts with an empty measurement history.
         */
        [[nodiscard]] bool ReadMixerMeter(const MixerPlanIdentity &identity, MixerMeterReading &output) const noexcept;
        /** @brief Copies and acknowledges completed operations on control, without allocation.
         * @param output Caller storage; at most 64 results are copied per call.
         * @return Number of results copied. Results remain retained on saturation; native resources
         * may retire independently. Applied means completed callback-block dispatch, not voice end.
         */
        [[nodiscard]] std::size_t DrainTransportResults(std::span<AudioFrontendOperationResult> output) noexcept;
        /** @brief Closes admission and requests ordered output teardown; repeated requests are harmless. */
        void Close() noexcept;
        /** @brief Returns owned control facts, never a native handle or mutable registry borrow. */
        [[nodiscard]] AudioFrontendSnapshot Snapshot() const;

    private:
        struct State;
        friend struct Internal::AudioFrontendComposition;
        /** @brief Publishes complete detached factory-owned state without activating output. */
        explicit AudioFrontend(std::unique_ptr<State> state) noexcept;
        std::unique_ptr<State> state_;
    };
}  // namespace Horo::Audio
