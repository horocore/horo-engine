#pragma once

/**
 * @file AudioStreamingService.h
 * @brief Bounded worker-filled audio streams and allocation-free callback consumption.
 */

#include "Horo/Assets/AssetId.h"
#include "Horo/Audio/AudioStreamDecoder.h"
#include "Horo/Audio/AudioVoiceControls.h"
#include "Horo/Foundation/JobSystem.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace Horo::Audio {
    struct AudioStreamState;

    /**
     * @brief Package-backed source opened only by a host worker job.
     * @details Open resolves its private state with context.Get<T>() and returns a typed error on mismatch before I/O.
     * A successful open must return a decoder at frame zero. The worker applies any requested seek after validation.
     * The host retains the object and provider code until shutdown completes; context itself grants no ownership.
     */
    struct AudioStreamPackageSource final {
        using OpenFunction = Result<AudioStreamDecoder> (*)(const BorrowedCallbackContext &context, Assets::AssetId asset,
                                                            const AudioStreamDecoderSpec &expected, std::size_t maximumPackageBytes,
                                                            const CancellationToken &cancellation);
        BorrowedCallbackContext context{};      /**< Type-checked borrowed host provider, retained until service shutdown. */
        OpenFunction open{};                    /**< Opens immutable cooked media; must observe cancellation during bounded I/O. */
        std::shared_ptr<const void> ownerLease; /**< Pins external provider code through every fill and decoder release. */
    };

    /** @brief Fixed process admission limits; all stream storage is charged before publication. */
    struct AudioStreamingLimits final {
        std::uint32_t maximumStreams{16};
        std::uint32_t maximumConcurrentFills{4};
        std::size_t maximumBytes{64U << 20U};
        std::uint32_t joinTimeoutMilliseconds{5'000}; /**< Host control-lane cancellation drain deadline. */
    };

    /** @brief Starvation policy selected before a stream becomes callback-visible. */
    enum class AudioStreamUnderrunPolicy : std::uint8_t {
        ContinueWithSilence,
        StopWithSilence,
    };

    /** @brief One immutable package generation and its prefetch reservation. */
    struct AudioStreamRequest final {
        Assets::AssetId asset;
        AudioStreamDecoderSpec decoder;
        std::uint32_t ringFrames{};        /**< Capacity, at least two decode blocks. */
        std::uint32_t lookaheadFrames{};   /**< Pump fills until this many frames are ready. */
        std::size_t maximumPackageBytes{}; /**< Worst-case retained package generation, charged globally. */
        std::uint8_t priority{};           /**< Higher values are scheduled first, ties by slot. */
        AudioStreamUnderrunPolicy underrunPolicy{AudioStreamUnderrunPolicy::ContinueWithSilence};
    };

    /** @brief Fixed storage and exact processing format for one host-admitted live PCM producer. */
    struct AudioLivePcmRequest final {
        AudioProcessingFormat format;
        std::uint32_t ringFrames{};
    };

    /** @brief Source-neutral facts used by a prepared playback voice. */
    struct AudioStreamPlaybackFacts final {
        AudioProcessingFormat format;
        std::optional<std::uint64_t> frameCount; /**< Absent for a live stream. */
        bool seekable{};
    };

    /** @brief Service-local generation-checked stream identity. */
    struct AudioStreamHandle final {
        std::uint32_t slot{};
        std::uint64_t generation{};

        [[nodiscard]] bool IsValid() const noexcept {
            return slot != 0 && generation != 0;
        }

        auto operator<=>(const AudioStreamHandle &) const noexcept = default;
    };

    /** @brief Fixed callback result; diagnostics are projected by control outside the callback. */
    struct AudioStreamRenderResult final {
        std::uint32_t availableFrames{};
        std::uint32_t silentFrames{};
        bool ended{};
        bool stopped{};
    };

    /**
     * @brief Borrowed callback endpoint for one admitted stream generation.
     * @details The host must detach every callback using this port before calling Retire or Shutdown.
     * Each stream generation admits one port and one callback consumer at a time. Reattaching after
     * a retained port is released resumes suspended fills without resetting the stream position.
     * Render only reads prepublished ring samples and writes the supplied planar ADR-063 planes. The service requires
     * lock-free pointer, bool and 64-bit atomics on the target; unsupported targets fail compilation.
     */
    class AudioStreamRenderPort final {
    public:
        AudioStreamRenderPort(const AudioStreamRenderPort &) = delete;
        AudioStreamRenderPort &operator=(const AudioStreamRenderPort &) = delete;

        /** @brief Release an optional retained-port pin on detached control only; never destroy on callback. */
        ~AudioStreamRenderPort();

        AudioStreamRenderPort(AudioStreamRenderPort &&other) noexcept
            : state_(std::exchange(other.state_, nullptr)), retained_(std::exchange(other.retained_, false)) {}

        AudioStreamRenderPort &operator=(AudioStreamRenderPort &&) = delete;
        /**
         * @brief Consumes up to the requested frame count without allocation, locks, decoding or I/O.
         * @param planes Exclusive writable planes in the stream's declared channel order.
         * @param frames Number of frames writable in every plane, within the admitted callback limit.
         * @return Available and positive-zero silent frame counts with terminal state.
         * @pre Plane count and capacities match the admitted format; the host retains output storage.
         */
        [[nodiscard]] AudioStreamRenderResult Render(std::span<AudioSample *const> planes, std::uint32_t frames) const noexcept;

        /** @brief Request one worker-side reposition without decoding, waiting or allocating on callback.
         * @param frame Exact source frame in [0, admitted frameCount]; requires a seekable decoder.
         * @param loop Exclusive worker loop; disabled endpoints are zero, enabled end is within the source.
         * @return True if accepted; false for moved/stopped/nonseekable/out-of-range or outstanding work.
         * @details The sole callback consumer stops reading the ring before publishing this request.
         * Render emits uncounted preparation silence until PositionReady; control must continue Pump.
         * Pending work retains the port, ring, decoder and package lease through normal cancellation/join.
         */
        [[nodiscard]] bool RequestPosition(std::uint64_t frame, AudioVoiceLoop loop = {}) const noexcept;
        /** @brief Read worker acknowledgement, not a guarantee of buffered PCM.
         * @return True when no reposition is outstanding; a worker failure remains pending until control reconciles it.
         */
        [[nodiscard]] bool PositionReady() const noexcept;
        /** @brief Suspend future fills while retaining the ring and any already-running bounded fill.
         * @param suspended True for a virtual voice not awaiting realization; false before worker preparation.
         * @pre Sole callback owner; this is not cancellation or permission to reclaim storage.
         */
        void SuspendFills(bool suspended) const noexcept;
        /** @brief Observe control/underrun stop without consuming PCM.
         * @return True after stop or for a moved port. Worker failures remain control-owned snapshot facts.
         */
        [[nodiscard]] bool IsStopped() const noexcept;
        /** @brief Discard at most the currently published frames without reading PCM or recording an underrun.
         * @param frames Maximum bounded ring frames to consume.
         * @return Exact frames discarded; zero during reposition, on stop or for a moved port.
         * @pre Sole callback consumption, serialized with Render and RequestPosition.
         */
        [[nodiscard]] std::uint32_t Discard(std::uint32_t frames) const noexcept;
        /** @brief Read acquired available ring frames on the sole consumer, without advancing it.
         * @return Bounded available count, zero during positioning, stop or after move.
         */
        [[nodiscard]] std::uint32_t AvailableFrames() const noexcept;

    private:
        friend class AudioStreamingService;

        explicit AudioStreamRenderPort(AudioStreamState *state, bool retained = false) noexcept : state_(state), retained_(retained) {}

        AudioStreamState *state_{};
        bool retained_{}; /**< Control-only pin bookkeeping; Render never reads this flag. */
    };

    /** @brief Control-observed reason an empty ring cannot currently supply media; never callback policy. */
    enum class AudioStreamStarvationCause : std::uint8_t {
        None,
        AwaitingPump,
        WorkerPending,
        SchedulerRejected,
        Positioning,
        Suspended,
        Failed,
        Cancelled,
        Stopped,
        AwaitingLiveInput,
    };

    /** @brief Control-owner view of worker and callback facts. */
    struct AudioStreamSnapshot final {
        std::uint32_t bufferedFrames{};
        std::uint64_t underrunFrames{};
        std::uint64_t underrunCallbacks{};
        bool sourceEnded{};
        bool failed{};
        bool cancelled{};
        bool stopped{};
        std::optional<Error> failure; /**< Original worker failure, retained on control until retirement. */
        std::size_t reservedBytes{};  /**< Ring, decode scratch and worst-case package charge, not allocator RSS. */
        std::uint32_t capacityFrames{};
        std::uint64_t decodeNanoseconds{};        /**< Saturating cumulative worker Decode time; excludes open/seek and scheduler wait. */
        std::uint64_t fillSubmissionRejections{}; /**< Scheduler overload; no media was dropped or published. */
        AudioStreamStarvationCause starvationCause{}; /**< Current control observation, not retrospective callback causality. */
        /** @brief Saturating live input frames refused for capacity. Each rejected attempt counts the entire block, including retries. */
        std::uint64_t liveCapacityRejectedFrames{};
    };

    /** @brief Control-owned aggregate reservations and admission rejection counters, retained across stream retirement. */
    struct AudioStreamingSnapshot final {
        std::size_t reservedBytes{};
        std::size_t maximumBytes{};
        std::uint32_t activeStreams{};
        std::uint64_t invalidRequests{};
        std::uint64_t budgetRejections{}; /**< Bytes or stream slots exhausted; distinct from callback starvation. */
    };

    /** @brief Control-only rate-limited starvation fact for diagnostics and telemetry. */
    struct AudioStreamUnderrunReport final {
        std::uint64_t missingFrames{};
        std::uint64_t callbackCount{};
        std::uint64_t observedSampleFrame{};
        AudioStreamStarvationCause cause{}; /**< Current control observation at reporting time. */
    };

    /**
     * @brief Owns bounded stream jobs, decoder sessions and rings on the audio control lane.
     * @details The injected JobSystem and package source outlive this service. Pump never waits and
     * schedules at most one fill per stream. All service methods require its single control owner
     * lane. Stop requests cancellation; Retire and Shutdown join workers only after the host has
     * detached callback ports. No method except Render is callback-safe. The host must complete
     * Shutdown while the injected JobSystem and package source remain alive.
     */
    class AudioStreamingService final {
        /** @brief Unforgeable factory authority; only Create can originate a key. */
        class ConstructionKey final {
            friend class AudioStreamingService;
            ConstructionKey() = default;

        public:
            ConstructionKey(const ConstructionKey &) = default;
        };

    public:
        /**
         * @brief Validates limits and reserves fixed stream slots without starting work.
         * @param jobs Process-owned worker scheduler.
         * @param source Host-approved package source with lifetime beyond this service.
         * @param limits Global stream count, concurrent fill and byte budgets.
         * @return Service or a typed invalid/capacity error.
         */
        [[nodiscard]] static Result<std::unique_ptr<AudioStreamingService>> Create(JobSystem &jobs, AudioStreamPackageSource source,
                                                                                   AudioStreamingLimits limits = {});

        /** @brief Creates a streaming service without a package provider.
         * @param jobs Process-owned scheduler, retained for the service lifetime.
         * @param limits Shared stream and byte limits.
         * @return Empty live PCM service or a typed capacity failure. No work is scheduled.
         */
        [[nodiscard]] static Result<std::unique_ptr<AudioStreamingService>> CreateLive(JobSystem &jobs, AudioStreamingLimits limits = {});

        /**
         * @brief Factory-only allocation seam for std::make_unique, not a host admission bypass.
         * @param key Private construction authority originated only after Create validates inputs.
         * @param jobs Process-owned worker scheduler retained by reference.
         * @param source Validated source transferred with its provider/code lease.
         * @param limits Validated finite stream storage and join budgets.
         * @throws std::bad_alloc When fixed slot allocation fails; Create translates this failure.
         * @pre The factory has validated the source mode and limits. No worker is started during construction.
         */
        AudioStreamingService(ConstructionKey key, JobSystem &jobs, AudioStreamPackageSource source, AudioStreamingLimits limits);

        AudioStreamingService(const AudioStreamingService &) = delete;
        AudioStreamingService &operator=(const AudioStreamingService &) = delete;
        ~AudioStreamingService();

        /**
         * @brief Preallocates and admits one package stream on the control lane.
         * @param request Borrowed exact decoder facts and bounded prefetch policy; admission retains an independent owned copy.
         * @return Generation-checked identity or typed invalid/capacity error; no worker starts yet.
         * @details Copies descriptors inside the allocation-failure boundary; does not consume caller storage.
         * Allocation failure publishes neither a stream nor a byte reservation and preserves the caller's request.
         */
        [[nodiscard]] Result<AudioStreamHandle> Admit(const AudioStreamRequest &request);

        /** @brief Prepares one nonseekable live source on the control lane.
         * @param request Fixed format and buffer capacity, charged against the ordinary service budget.
         * @return Fresh stream handle or a typed invalid or capacity failure.
         */
        [[nodiscard]] Result<AudioStreamHandle> AdmitLivePcm(const AudioLivePcmRequest &request);

        /** @brief Copies a complete interleaved block from the sole live producer without waiting.
         * @param handle Exact live generation. This operation runs on the stream service control lane.
         * @param samples Finite PCM in the admitted channel order, already timed and ordered by the host.
         * @return Success or typed stale, invalid, stopped or capacity failure. A rejected block publishes no samples.
         * @details The host owns admission and timing. Stop discards the generation and prevents subsequent writes.
         */
        [[nodiscard]] Result<void> SubmitLivePcm(AudioStreamHandle handle, std::span<const AudioSample> samples);

        /** @brief Stops one exact live source from a control-side revoke or teardown path.
         * @param handle Generation to stop.
         * @return True for a live slot, including one already stopped. False for stale or package handles.
         * @details The ordinary detached Retire path releases storage. This operation never waits or allocates.
         */
        bool RevokeLivePcm(AudioStreamHandle handle) noexcept;
        /**
         * @brief Prepares a separate unpublished replacement using a pinned new package generation.
         * @param previous Live last-known-good stream, never stopped or modified by staging.
         * @param source Immutable replacement binding with its provider/code owner lease.
         * @param request Same asset and processing format; new duration/codec and buffering are validated independently.
         * @return Candidate identity or typed compatibility/capacity failure. Pump prepares it under ordinary budgets.
         * @details Candidate ports are unavailable until CommitReplacement. Retire cancels an abandoned candidate.
         * Pump cancels unpublished candidates on predecessor worker failure or cancellation. Retire each candidate explicitly.
         * Old voices retain their old port and payload; voice control owns fade/restart and eventual detached retirement.
         */
        [[nodiscard]] Result<AudioStreamHandle> StageReplacement(AudioStreamHandle previous, AudioStreamPackageSource source,
                                                                 const AudioStreamRequest &request);
        /**
         * @brief Makes a verified, prefetched replacement eligible for a new callback port on control.
         * @param previous Still-live, non-stopped exact predecessor identity; completed worker failures are reconciled before admission.
         * @param candidate Candidate returned by StageReplacement for this predecessor.
         * @return Success only after lookahead or a complete short stream is available; failures preserve the predecessor.
         * @details The first successful commit cancels other staged candidates for this exact predecessor. The caller
         * still retires each cancelled candidate to join its worker and release its lease. Failed attempts leave siblings
         * eligible. Existing ports keep their media. The voice owner explicitly publishes a new port.
         */
        [[nodiscard]] Result<void> CommitReplacement(AudioStreamHandle previous, AudioStreamHandle candidate);
        /** @brief Borrows the sole callback endpoint. @param handle Live stream identity.
         * @return Port or typed stale/closed failure. Stopped streams cannot acquire a new port.
         */
        [[nodiscard]] Result<AudioStreamRenderPort> RenderPort(AudioStreamHandle handle);
        /** @brief Borrow the sole port with a control-owned retirement pin.
         * @param handle Live exact stream generation.
         * @return Port or typed stale/closed failure. Stopped streams cannot acquire a new retirement pin.
         * @details Retire/Shutdown retain storage while this port exists. The service must outlive the port.
         * Move/destruction occur only on detached control;
         * destruction releases the pin without joining jobs or freeing ring storage. The host may then Retire.
         * Existing RenderPort callers retain their explicit host-detachment contract.
         */
        [[nodiscard]] Result<AudioStreamRenderPort> RetainedRenderPort(AudioStreamHandle handle);
        /** @brief Copy actual admitted decoder facts on control, never caller-trusted replacement metadata.
         * @param handle Exact package stream identity. @return Owned facts or typed stale or unsupported-source failure.
         */
        [[nodiscard]] Result<AudioStreamDecoderSpec> DecoderSpec(AudioStreamHandle handle) const;
        /** @brief Returns generation-scoped playback facts for a package or live source.
         * @param handle Exact live stream identity.
         * @return Owned format and duration facts, or a typed stale or allocation failure.
         */
        [[nodiscard]] Result<AudioStreamPlaybackFacts> PlaybackFacts(AudioStreamHandle handle) const;
        /** @brief Reaps completed fills and admits priority-ordered lookahead jobs without waiting. */
        void Pump();
        /** @brief Close fill and port admission and cancel unpublished replacements of this generation.
         * @param handle Live identity. @return Success or stale-handle error.
         * @details Published replacements continue independently. The caller still retires each cancelled candidate.
         */
        [[nodiscard]] Result<void> Stop(AudioStreamHandle handle);
        /**
         * @brief Joins cancelled worker work and releases one stream after its callback port is detached.
         * @param handle Live identity with callback quiescence established by the host.
         * @return Success, stale-handle error or bounded worker-join interruption. On join interruption
         * the stream remains retained and may be retried; callback memory is never reclaimed.
         */
        [[nodiscard]] Result<void> Retire(AudioStreamHandle handle);
        /** @brief Reads bounded counters and terminal facts on control. @param handle Live identity. @return Snapshot or stale-handle
         * error. */
        [[nodiscard]] Result<AudioStreamSnapshot> Snapshot(AudioStreamHandle handle) const;
        /** @brief Read global control-owned reservations and saturating rejection counts.
         * @return Aggregate facts without logging, formatting or changing stream state.
         */
        [[nodiscard]] AudioStreamingSnapshot Snapshot() const noexcept;
        /**
         * @brief Takes a coalesced underrun fact on control, never on the callback.
         * @param handle Live stream identity.
         * @param sampleFrame Current authoritative Audio sample-frame clock value.
         * @param minimumIntervalFrames Positive diagnostic interval in sample frames.
         * @return New cumulative-delta report when due, empty when none is due, or a typed invalid error.
         */
        [[nodiscard]] Result<std::optional<AudioStreamUnderrunReport>> TakeUnderrunReport(AudioStreamHandle handle,
                                                                                          std::uint64_t sampleFrame,
                                                                                          std::uint64_t minimumIntervalFrames);
        /**
         * @brief Stops admission, cancels and joins all jobs after backend callback detachment.
         * @details Releases the source lease only after every stream retires. Failed shutdown retains it for retry.
         * @pre The host has proved every borrowed render port quiescent.
         * @return Success or bounded join interruption. The host must retry or follow the process-fatal
         * retention policy before destroying an incompletely shut down service.
         */
        [[nodiscard]] Result<void> Shutdown();

    private:
        /** @brief Allocates service storage after the caller has selected its source mode. */
        [[nodiscard]] static Result<std::unique_ptr<AudioStreamingService>> CreateService(JobSystem &jobs, AudioStreamPackageSource source,
                                                                                          AudioStreamingLimits limits);
        struct Slot;
        [[nodiscard]] AudioStreamState *Find(AudioStreamHandle handle) noexcept;
        [[nodiscard]] const AudioStreamState *Find(AudioStreamHandle handle) const noexcept;
        /** @brief Issue the sole callback port after one shared liveness/duplicate check, with optional control retirement pin. */
        [[nodiscard]] Result<AudioStreamRenderPort> IssueRenderPort(AudioStreamHandle handle, bool retained);
        /** @brief Cancel candidates that can no longer publish. @param previous Verified current predecessor. */
        void CancelStagedReplacements(AudioStreamHandle previous);
        friend class AudioCodecProvider;
        /** @brief Shared validated admission with an immutable per-stream package binding. */
        [[nodiscard]] Result<AudioStreamHandle> AdmitWithSource(const AudioStreamRequest &request, AudioStreamPackageSource source);
        /** @brief Charges one prevalidated stream reservation and publishes its slot after allocation. */
        [[nodiscard]] Result<AudioStreamHandle> Reserve(const AudioStreamRequest &request, AudioStreamPackageSource source,
                                                        std::size_t bytes);

        JobSystem &jobs_;
        AudioStreamPackageSource source_;
        AudioStreamingLimits limits_;
        std::vector<Slot> slots_;
        std::size_t reservedBytes_{};
        std::uint64_t invalidRequests_{};
        std::uint64_t budgetRejections_{};
        bool closed_{};
        bool shutdownComplete_{};
    };
}  // namespace Horo::Audio
