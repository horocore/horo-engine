#pragma once

/** @file AudioFrontendState.h
 * @brief Target-private pinned callback storage and explicit output lifecycle facts.
 */

#include "Horo/Audio/Internal/AudioFrontendComposition.h"

#include <array>
#include <atomic>

namespace Horo::Audio {
    struct AudioFrontend::State final {
        enum class Operation : std::uint8_t {
            Open,
            Start,
            Quiesce,
            Stop,
            Close
        };
        std::optional<Internal::AudioFrontendResources> resources;
        std::optional<Internal::AudioFrontendOutput> output;
        AudioFrontendPhase phase{AudioFrontendPhase::Prepared};
        std::optional<Backend::OperationId> pending;
        Operation operation{Operation::Open};
        std::optional<Error> failure;
        bool closing{};
        bool opened{};
        bool started{};
        bool rendering{};
        bool ready{};
        bool quiesced{};
        bool detached{true};
        std::uint32_t maximumFrames{};
        AudioVoiceHandle voiceIdentity;
        std::optional<AudioVoiceSnapshot> terminalVoice;
        std::optional<AudioOpenedOutputTiming> outputTiming; /**< Control-owned admitted Open facts for this epoch. */
        AudioTimingFrames mixerDspLatency;
        std::uint64_t voiceGraph{};      /**< Immutable routing generation pinned during voice preparation. */
        MixerPlanIdentity renderedGraph; /**< Callback-owned after startup. */
        std::uint64_t reconciledGraph{}; /**< Control-owned completed generation. */

        // Written before staging.Pump publishes the swap. Reconcile fences reuse until the callback has consumed it.
        struct PendingGraph final {
            std::uint64_t sequence{};
            MixerPlanIdentity identity;
        } pendingGraph;

        /** @brief Single callback writer and serialized owner reader exchange complete meter windows. */
        struct MeterMailbox final {
            struct Page final {
                MixerPlanIdentity identity;
                std::optional<MixerMeterReading> reading;
            };

            static_assert(std::atomic<std::uint32_t>::is_always_lock_free);
            static constexpr std::uint32_t Published = 4;
            std::array<Page, 3> pages{};
            std::uint32_t writer{1};
            std::atomic<std::uint32_t> exchange{2};
            std::uint32_t reader{};

            /** @brief Release the completed page and reuse only a skipped or reader-released page. */
            void Publish(const MixerPlanIdentity &identity, const MixerRenderResult &result) noexcept {
                const bool valid = result.status == MixerRenderStatus::Rendered && result.generation == identity.generation;
                pages[writer] = {identity, valid ? result.meter : std::nullopt};
                writer = exchange.exchange(writer | Published) & ~Published;
            }

            /** @brief Only the owner clears Published. A racing writer can only replace it with a newer complete page. */
            const Page &Latest() noexcept {
                if (exchange.load() & Published)
                    reader = exchange.exchange(reader) & ~Published;
                return pages[reader];
            }
        } meter;

        AudioTimingFrames resamplerLookAhead;
        std::atomic<const ErrorCodeDescriptor *> callbackFailure{};
        enum class OperationStatus : std::uint8_t {
            Pending,
            Applied,
            Rejected,
            Cancelled
        };
        static_assert(std::atomic<OperationStatus>::is_always_lock_free);

        /** @brief Nonzero generation identifies cinematic receipts, with exact block-aligned targets. */
        struct Timing final {
            std::uint64_t generation{};
            std::uint64_t target{};
            AudioCinematicIntent intent{AudioCinematicIntent::Play};
        };

        /** @brief Control-only scheduling facts, apart from the generation acquired at callback dispatch. */
        struct Cinematic final {
            AudioCinematicLane lane;
            AudioClockExpectation clock;
            std::atomic<std::uint64_t> generation{};
            std::uint64_t occurrence{};
            std::uint64_t observedFrame{}; /**< Device clock remains monotonic across producer seeks. */
            std::uint64_t target{};
            std::uint64_t barrier{}; /**< Pending hold or preroll receipt. */
            bool needsHold{};        /**< Generation advanced but the hold has not been admitted or applied. */
            bool needsPreroll{};
            bool cut{};
        } cinematic;

        /** @brief Only the callback touches a future FIFO head and the applied cinematic playback state. */
        struct Playback final {
            std::optional<AudioCommandRecord> deferred;
            bool started{};
            bool paused{};
        } playback;

        /** @brief Sequence release publishes immutable slot input; terminal release publishes its error after last block use. */
        struct Receipt final {
            std::atomic<std::uint64_t> sequence{};
            std::atomic<OperationStatus> status{OperationStatus::Pending};
            const ErrorCodeDescriptor *error{};
            Timing timing;
        };

        std::array<Receipt, MaximumAudioFrontendOperations> receipts;

        /** @brief Submit one operation and retain its timing before publication by Pump. */
        Result<AudioCommandAdmission> Stage(const AudioVoiceControlRequest &control, Timing timing);
        /** @brief Defer future heads, cancel replaced generations and dispatch due work on the callback. */
        bool Dispatch(AudioCommandRecord &record, std::uint64_t frame, const ErrorCodeDescriptor *&error) noexcept;
        /** @brief Apply one admitted cinematic operation while preserving the original FIFO sequence. */
        const ErrorCodeDescriptor *ApplyCinematic(AudioCommandRecord &record, AudioCinematicIntent intent) noexcept;
        /** @brief Advance the owner-side hold/preroll protocol only on a matching drained receipt. */
        void ReconcileCinematic(std::uint64_t sequence, AudioCinematicIntent intent, OperationStatus status) noexcept;
        /** @brief Fixed callback entry; resource owners and format are pinned before Start. */
        static Backend::RenderResult Process(void *context, const Backend::RenderInvocation &invocation) noexcept;
        /** @brief Executes bounded production command dispatch and mixing for an admitted rendering block. */
        Backend::RenderResult RenderBlock(const Backend::RenderInvocation &invocation) noexcept;
        /** @brief Reconciles output facts while preserving the first lifecycle failure. */
        Result<void> ReconcileOutput();
        /** @brief Advances startup and ordinary control publication while admission remains open. */
        Result<void> AdvanceActive(AudioMonotonicTimestamp deadline);
        /** @brief Validates the exact epoch on start/quiesce/stop terminal facts. */
        Result<void> ApplyPlaybackCompletion(const Backend::Completion &completion);
        /** @brief Reconciles remaining FIFO records and publishes cancellation only after native detachment. */
        Result<void> DrainCancelled();
        /** @brief Stages one asynchronous operation; rejection retains all ownership. */
        Result<void> Begin(Operation next, const Backend::Request &request, AudioMonotonicTimestamp deadline);
        /** @brief Reconciles an exact retained completion before acknowledging its backend slot. */
        Result<void> Poll();
        /** @brief Applies one completed output operation without acknowledging its backend slot. */
        Result<void> ApplyCompletion(const Backend::Completion &completion);
        /** @brief Preserves an output failure and its explicit callback/resource disposition. */
        Result<void> ApplyFailure(const Backend::Failed &failed);
        /** @brief Rejects an unexpected native outcome while preserving the entire ownership island. */
        Result<void> InvalidCompletion();
        /** @brief Validates negotiated output against both host intent and the prepared graph. */
        Result<void> AdmitOpened(const Backend::Opened &value);
        /** @brief Validates lifecycle facts and commits readiness only on matching epochs. */
        Result<void> Drain();
        /** @brief Copies an explicitly estimated playback delay after the exact render epoch commits. */
        void ObservePlaybackLatency() noexcept;
        /** @brief Validates and retains one backend fact independently of Start completion ordering. */
        Result<void> Observe(const Backend::Event &event);
        /** @brief Advances teardown only after preceding exact completion proofs. */
        Result<void> AdvanceClose(AudioMonotonicTimestamp deadline);
        /** @brief Releases callback owners, then stream jobs, only after native Stop proof. */
        Result<void> Release();
        /** @brief Publishes a callback result after the block's last borrowed-input use. */
        void CompleteOperation(std::uint64_t sequence, const ErrorCodeDescriptor *error) noexcept;
    };

    static_assert(std::atomic<const ErrorCodeDescriptor *>::is_always_lock_free);
    static_assert(std::atomic<std::uint64_t>::is_always_lock_free);

}  // namespace Horo::Audio
