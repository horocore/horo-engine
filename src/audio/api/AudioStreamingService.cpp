#include "Horo/Audio/AudioStreamingService.h"

#include "AudioStreamState.h"
#include "Horo/Audio/AudioErrors.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <limits>
#include <new>
#include <optional>
#include <utility>
#include <vector>

namespace Horo::Audio {
    struct AudioStreamingService::Slot final {
        std::unique_ptr<AudioStreamState> state;
        std::optional<JobHandle> fill;
        std::uint64_t generation{1};
        bool mayHaveCandidates{}; /**< Control-only hint avoids a scan on ordinary stream shutdown. */
        /** @brief Notify the job and decoder without joining or releasing any storage. */
        void Cancel();
        /** @brief Reaps a proved terminal job; returns whether its storage is still in use. */
        bool Reap();
        /** @brief Reconciles completed work before attaching a port or staging a replacement for a live predecessor. */
        bool CanAttach();
        /** @brief Tests whether this idle stream needs a prioritized lookahead fill. */
        bool NeedsFill() const;
        /** @brief Selects the highest-priority eligible slot, retaining stable ties. */
        static Slot *Select(std::span<Slot> slots);
    };

    namespace {
        /** @brief Saturating addition for telemetry that cannot wrap into misleading zero. */
        std::uint64_t SaturatingAdd(const std::uint64_t value, const std::uint64_t delta = 1) noexcept {
            return value > std::numeric_limits<std::uint64_t>::max() - delta ? std::numeric_limits<std::uint64_t>::max() : value + delta;
        }

        [[nodiscard]] bool Terminal(const JobState state) noexcept {
            using enum JobState;
            return state == Succeeded || state == Failed || state == Cancelled;
        }

        /** @brief Checks decoder bounds before ring sizing arithmetic. */
        [[nodiscard]] bool ValidDecoderSpec(const AudioStreamDecoderSpec &spec) noexcept {
            return spec.codec.IsValid() && ValidateAudioProcessingFormat(spec.outputFormat) && spec.maximumFramesPerDecode != 0 &&
                   spec.maximumFramesPerDecode <= MaximumAudioCallbackFrames && spec.requiredWorkingBytes <= (8U << 20U) &&
                   spec.frameCount <= (1ULL << 40U) && !spec.outputFormat.layout.orderedChannels.empty() &&
                   spec.outputFormat.layout.orderedChannels.size() <= MaximumAudioChannels;
        }

        /** @brief Checks buffering and package ceilings independently of decoder validity. */
        [[nodiscard]] bool ValidBufferPolicy(const AudioStreamRequest &request) noexcept {
            return request.ringFrames >= request.decoder.maximumFramesPerDecode * 2ULL &&
                   request.ringFrames <= MaximumAudioCallbackFrames * 64ULL && request.lookaheadFrames != 0 &&
                   request.lookaheadFrames <= request.ringFrames && request.maximumPackageBytes != 0 &&
                   request.maximumPackageBytes <= (128U << 20U) &&
                   (request.underrunPolicy == AudioStreamUnderrunPolicy::ContinueWithSilence ||
                    request.underrunPolicy == AudioStreamUnderrunPolicy::StopWithSilence);
        }

        /** @brief Validates admission and computes its bounded storage charge. */
        [[nodiscard]] bool ValidRequest(const AudioStreamRequest &request, std::size_t &chargedBytes) noexcept {
            const auto &spec = request.decoder;
            const std::size_t channels = spec.outputFormat.layout.orderedChannels.size();
            if (!request.asset.IsValid() || !ValidDecoderSpec(spec) || !ValidBufferPolicy(request))
                return false;
            const std::uint64_t samples = (static_cast<std::uint64_t>(request.ringFrames) + spec.maximumFramesPerDecode) * channels;
            const std::uint64_t bytes = samples * sizeof(AudioSample) + spec.requiredWorkingBytes + request.maximumPackageBytes;
            chargedBytes = static_cast<std::size_t>(bytes);
            return true;
        }

        /** @brief Requires the opened decoder to honor every admitted field. */
        bool MatchesSpec(const AudioStreamDecoderSpec &actual, const AudioStreamDecoderSpec &expected) {
            return actual.codec == expected.codec && actual.outputFormat == expected.outputFormat &&
                   actual.frameCount == expected.frameCount && actual.maximumFramesPerDecode == expected.maximumFramesPerDecode &&
                   actual.requiredWorkingBytes == expected.requiredWorkingBytes && actual.seekable == expected.seekable;
        }

        /** @brief Opens once and publishes cancellation access without changing decoder ownership. */
        Result<void> EnsureDecoder(AudioStreamState &state, const AudioStreamPackageSource &source, const CancellationToken &cancellation) {
            if (!state.decoder) {
                // Foundation's job boundary contains provider exceptions, including non-standard ones.
                auto opened = source.open(source.context, state.request.asset, state.request.decoder, state.request.maximumPackageBytes,
                                          cancellation);
                state.sourceOpenReturned = true;
                if (cancellation.IsCancellationRequested())
                    return JobCancelled();
                if (opened.HasError())
                    return Result<void>::Failure(std::move(opened).ErrorValue());
                auto candidate = std::make_unique<AudioStreamDecoder>(std::move(opened).Value());
                if (candidate->CursorFrame() != 0 || !MatchesSpec(candidate->Spec(), state.request.decoder))
                    return Result<void>::Failure(MakeError(AudioErrors::StreamReadFailed));
                state.decoder = std::move(candidate);
                state.publishedDecoder.store(state.decoder.get(), std::memory_order_seq_cst);
                // Together with Stop's SC pointer load and Foundation's SC cancellation operations,
                // both misses would require publish < check < request < load < publish in SC order.
                // Thus Stop cancels this decoder, or this check does so before provider Decode.
                if (cancellation.IsCancellationRequested()) {
                    state.decoder->Cancel();
                    return JobCancelled();
                }
            }
            return Result<void>::Success();
        }

        /** @brief Reset the ring on the sole worker while the callback remains in preparation silence. */
        Result<void> ApplyPosition(AudioStreamState &state, const std::uint64_t target, const CancellationToken &cancellation) {
            if (auto positioned = state.decoder->Seek(target); positioned.HasError())
                return positioned;
            if (cancellation.IsCancellationRequested() || state.stopped.load())
                return JobCancelled();
            state.transport.produced.store(0);
            const auto loop = state.transport.requestedLoop.load();
            state.workerLoop = {loop != 0, static_cast<std::uint32_t>(loop >> 32U), static_cast<std::uint32_t>(loop)};
            state.transport.seekTarget.store(std::numeric_limits<std::uint64_t>::max());
            return Result<void>::Success();
        }

        /** @brief Cap one decode at ring capacity and the exclusive loop boundary, wrapping only on the worker. */
        Result<std::uint32_t> DecodeFrames(AudioStreamState &state, const std::uint64_t written) {
            const std::uint64_t read = state.transport.consumed.load(std::memory_order_seq_cst);
            const auto buffered = written >= read ? std::min<std::uint64_t>(written - read, state.request.ringFrames) : 0;
            const auto freeFrames = static_cast<std::uint32_t>(state.request.ringFrames - buffered);
            auto frames = std::min(freeFrames, state.request.decoder.maximumFramesPerDecode);
            if (state.workerLoop.enabled) {
                if (state.decoder->CursorFrame() == state.workerLoop.end) {
                    if (auto wrapped = state.decoder->Seek(state.workerLoop.begin); wrapped.HasError())
                        return Result<std::uint32_t>::Failure(std::move(wrapped).ErrorValue());
                }
                frames = static_cast<std::uint32_t>(std::min<std::uint64_t>(frames, state.workerLoop.end - state.decoder->CursorFrame()));
            }
            return Result<std::uint32_t>::Success(frames);
        }

        /** @brief Decode, normalize and publish one admitted block, observing cancellation before sample publication. */
        Result<void> DecodePublish(AudioStreamState &state, const std::uint64_t written, const std::uint32_t frames,
                                   const CancellationToken &cancellation) {
            const auto started = std::chrono::steady_clock::now();
            auto decoded = state.decoder->Decode(state.decodeBuffer, state.scratch, frames);
            const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started).count();
            state.decodeNanoseconds.store(
                SaturatingAdd(state.decodeNanoseconds.load(), static_cast<std::uint64_t>(std::max<std::int64_t>(0, elapsed))));
            if (cancellation.IsCancellationRequested() || state.stopped.load(std::memory_order_seq_cst))
                return JobCancelled();
            if (decoded.HasError())
                return Result<void>::Failure(std::move(decoded).ErrorValue());

            auto progress = decoded.Value();
            if (state.workerLoop.enabled)
                progress.endOfStream = false;
            const std::size_t channels = state.request.decoder.outputFormat.layout.orderedChannels.size();
            const auto samples = std::span{state.decodeBuffer}.first(static_cast<std::size_t>(progress.frames) * channels);
            if (!AudioStreamState::ValidSamples(samples))
                return Result<void>::Failure(MakeError(AudioErrors::StreamReadFailed));
            state.PublishBlock(written, progress, samples);
            return Result<void>::Success();
        }

        /** @brief Performs one cancellable bounded worker fill. */
        [[nodiscard]] Result<void> Fill(AudioStreamState &state, const AudioStreamPackageSource &source,
                                        const CancellationToken &cancellation) {
            if (cancellation.IsCancellationRequested() || state.stopped.load(std::memory_order_seq_cst))
                return JobCancelled();
            if (auto ready = EnsureDecoder(state, source, cancellation); ready.HasError())
                return ready;
            const auto target = state.transport.seekTarget.load();
            const bool repositioning = target != std::numeric_limits<std::uint64_t>::max();
            if (repositioning) {
                if (auto positioned = ApplyPosition(state, target, cancellation); positioned.HasError())
                    return positioned;
            }
            const std::uint64_t written = state.transport.produced.load(std::memory_order_seq_cst) & CursorMask;
            const auto admitted = DecodeFrames(state, written);
            if (admitted.HasError())
                return Result<void>::Failure(admitted.ErrorValue());
            if (admitted.Value() == 0)
                return Result<void>::Success();
            auto published = DecodePublish(state, written, admitted.Value(), cancellation);
            // Only the fill that applied the seek may acknowledge it, after publishing target PCM or EOF.
            if (repositioning && published.HasValue())
                state.transport.positionReady.store(true);
            return published;
        }

        /** @brief Checks service storage and join bounds before allocation. */
        bool ValidLimits(const AudioStreamingLimits &limits) noexcept {
            return limits.maximumStreams != 0 && limits.maximumStreams <= 65'536 && limits.maximumConcurrentFills != 0 &&
                   limits.maximumConcurrentFills <= limits.maximumStreams && limits.maximumBytes != 0 &&
                   limits.maximumBytes <= (256U << 20U) && limits.joinTimeoutMilliseconds != 0;
        }

        /** @brief Distinguishes a live producer wait from the package scheduler's current state. */
        AudioStreamStarvationCause SourceWaitCause(const AudioStreamState &state, const bool filling) noexcept {
            using enum AudioStreamStarvationCause;
            if (state.IsLivePcm())
                return AwaitingLiveInput;
            if (state.transport.fillsSuspended.load())
                return Suspended;
            if (state.schedulerRejected)
                return SchedulerRejected;
            return filling ? WorkerPending : AwaitingPump;
        }

        /** @brief Project current control observations; this does not infer historical callback causality. */
        AudioStreamStarvationCause StarvationCause(const AudioStreamState &state, const bool filling, const std::uint64_t buffered,
                                                   const bool ended, const bool ready, const bool stopped) noexcept {
            using enum AudioStreamStarvationCause;
            if (state.failed)
                return Failed;
            if (state.cancelled)
                return Cancelled;
            if (stopped)
                return Stopped;
            if (!ready)
                return Positioning;
            if (buffered != 0 || ended)
                return None;
            return SourceWaitCause(state, filling);
        }
    }  // namespace

    /** @copydoc AudioStreamState::RecordLiveCapacityRejection */
    void AudioStreamState::RecordLiveCapacityRejection(const std::uint64_t frames) noexcept {
        liveCapacityRejectedFrames = SaturatingAdd(liveCapacityRejectedFrames, frames);
    }

    /** @copydoc AudioStreamingService::AudioStreamingService */
    AudioStreamingService::AudioStreamingService(ConstructionKey, JobSystem &jobs, AudioStreamPackageSource source,
                                                 const AudioStreamingLimits limits)
        : jobs_(jobs), source_(std::move(source)), limits_(limits), slots_(limits.maximumStreams) {}

    /** @copydoc AudioStreamingService::Create */
    Result<std::unique_ptr<AudioStreamingService>> AudioStreamingService::Create(JobSystem &jobs, AudioStreamPackageSource source,
                                                                                 const AudioStreamingLimits limits) {
        if (!source.context.IsValid() || source.open == nullptr || (source.ownerLease && source.ownerLease.use_count() == 0))
            return Result<std::unique_ptr<AudioStreamingService>>::Failure(MakeError(AudioErrors::StreamCapacityExceeded));
        return CreateService(jobs, std::move(source), limits);
    }

    /** @copydoc AudioStreamingService::CreateService */
    Result<std::unique_ptr<AudioStreamingService>> AudioStreamingService::CreateService(JobSystem &jobs, AudioStreamPackageSource source,
                                                                                        const AudioStreamingLimits limits) {
        if (!ValidLimits(limits))
            return Result<std::unique_ptr<AudioStreamingService>>::Failure(MakeError(AudioErrors::StreamCapacityExceeded));
        try {
            return Result<std::unique_ptr<AudioStreamingService>>::Success(
                std::make_unique<AudioStreamingService>(ConstructionKey{}, jobs, std::move(source), limits));
        } catch (const std::bad_alloc &) {
            return Result<std::unique_ptr<AudioStreamingService>>::Failure(MakeError(AudioErrors::StreamCapacityExceeded));
        }
    }

    /** @copydoc AudioStreamingService::~AudioStreamingService */
    AudioStreamingService::~AudioStreamingService() {
        if (Shutdown().HasError())
            std::terminate();  // A live worker may still retain callback-visible storage.
    }

    /** @copydoc AudioStreamingService::Admit */
    Result<AudioStreamHandle> AudioStreamingService::Admit(const AudioStreamRequest &request) {
        return AdmitWithSource(request, source_);
    }

    /** @copydoc AudioStreamingService::AdmitLivePcm */
    Result<AudioStreamHandle> AudioStreamingService::AdmitLivePcm(const AudioLivePcmRequest &request) {
        using Output = Result<AudioStreamHandle>;
        if (closed_ || request.ringFrames == 0 || request.ringFrames > MaximumAudioCallbackFrames * 64ULL ||
            !ValidateAudioProcessingFormat(request.format)) {
            invalidRequests_ = SaturatingAdd(invalidRequests_);
            return Output::Failure(MakeError(AudioErrors::StreamCapacityExceeded));
        }
        const auto bytes = request.ringFrames * request.format.layout.orderedChannels.size() * sizeof(AudioSample);
        try {
            const AudioStreamRequest storage{.decoder = {.outputFormat = request.format}, .ringFrames = request.ringFrames};
            return Reserve(storage, {}, bytes);
        } catch (const std::bad_alloc &) {
            budgetRejections_ = SaturatingAdd(budgetRejections_);
            return Output::Failure(MakeError(AudioErrors::StreamCapacityExceeded));
        }
    }

    /** @copydoc AudioStreamingService::StageReplacement */
    Result<AudioStreamHandle> AudioStreamingService::StageReplacement(const AudioStreamHandle previous, AudioStreamPackageSource source,
                                                                      const AudioStreamRequest &request) {
        const auto *old = Find(previous);
        if (!old || !slots_[previous.slot - 1].CanAttach())
            return Result<AudioStreamHandle>::Failure(MakeError(AudioErrors::HandleStale));
        if (old->request.asset != request.asset || old->request.decoder.outputFormat != request.decoder.outputFormat ||
            !source.context.IsValid() || source.open == nullptr || !source.ownerLease || source.ownerLease.use_count() == 0)
            return Result<AudioStreamHandle>::Failure(MakeError(AudioErrors::CookPayloadInvalid));
        auto admitted = AdmitWithSource(request, std::move(source));
        if (admitted.HasValue()) {
            auto *candidate = Find(admitted.Value());
            candidate->replacementOf = previous;
            candidate->staged = true;
            slots_[previous.slot - 1].mayHaveCandidates = true;
        }
        return admitted;
    }

    /** @copydoc AudioStreamingService::CommitReplacement */
    Result<void> AudioStreamingService::CommitReplacement(const AudioStreamHandle previous, const AudioStreamHandle candidate) {
        if (!Find(previous) || !slots_[previous.slot - 1].CanAttach())
            return Result<void>::Failure(MakeError(AudioErrors::HandleStale));
        auto *state = Find(candidate);
        if (!state || !state->staged || state->replacementOf != previous)
            return Result<void>::Failure(MakeError(AudioErrors::HandleStale));
        (void)slots_[candidate.slot - 1].Reap();
        const auto snapshot = Snapshot(candidate).Value();
        if (snapshot.failure)
            return Result<void>::Failure(*snapshot.failure);
        if (snapshot.failed || snapshot.cancelled || snapshot.stopped ||
            (snapshot.bufferedFrames < state->request.lookaheadFrames && !snapshot.sourceEnded) || snapshot.bufferedFrames == 0)
            return Result<void>::Failure(MakeError(AudioErrors::RuntimeInactive));
        state->staged = false;
        state->replacementOf = {};
        CancelStagedReplacements(previous);
        return Result<void>::Success();
    }

    /** @copydoc AudioStreamingService::CancelStagedReplacements */
    void AudioStreamingService::CancelStagedReplacements(const AudioStreamHandle previous) {
        if (!std::exchange(slots_[previous.slot - 1].mayHaveCandidates, false))
            return;
        // A staged candidate can never itself own replacements. Published ports remain independent.
        for (auto &slot : slots_) {
            if (!slot.state || !slot.state->staged || slot.state->replacementOf != previous)
                continue;
            slot.state->replacementOf = {};
            slot.Cancel();
        }
    }

    /** @copydoc AudioStreamingService::AdmitWithSource */
    Result<AudioStreamHandle> AudioStreamingService::AdmitWithSource(const AudioStreamRequest &request, AudioStreamPackageSource source) {
        std::size_t bytes = 0;
        if (closed_ || !source.open || !ValidRequest(request, bytes)) {
            invalidRequests_ = SaturatingAdd(invalidRequests_);
            return Result<AudioStreamHandle>::Failure(MakeError(AudioErrors::StreamCapacityExceeded));
        }
        return Reserve(request, std::move(source), bytes);
    }

    /** @copydoc AudioStreamingService::Reserve */
    Result<AudioStreamHandle> AudioStreamingService::Reserve(const AudioStreamRequest &request, AudioStreamPackageSource source,
                                                             const std::size_t bytes) {
        const auto available = limits_.maximumBytes - reservedBytes_;
        if (bytes > available) {
            budgetRejections_ = SaturatingAdd(budgetRejections_);
            return Result<AudioStreamHandle>::Failure(AudioErrors::BudgetFailure(AudioErrors::StreamCapacityExceeded,
                                                                                 DiagnosticCode{"audio.budget.stream_bytes"}, bytes,
                                                                                 available));
        }
        for (std::uint32_t index = 0; index < limits_.maximumStreams; ++index) {
            auto &slot = slots_[index];
            if (slot.state != nullptr || slot.generation == 0)
                continue;
            try {
                slot.state = std::make_unique<AudioStreamState>(request, std::move(source), bytes);
            } catch (const std::bad_alloc &) {
                budgetRejections_ = SaturatingAdd(budgetRejections_);
                return Result<AudioStreamHandle>::Failure(MakeError(AudioErrors::StreamCapacityExceeded));
            }
            reservedBytes_ += bytes;
            return Result<AudioStreamHandle>::Success({index + 1, slot.generation});
        }
        budgetRejections_ = SaturatingAdd(budgetRejections_);
        return Result<AudioStreamHandle>::Failure(
            AudioErrors::BudgetFailure(AudioErrors::StreamCapacityExceeded, DiagnosticCode{"audio.budget.stream_slots"}, 1, 0));
    }

    AudioStreamState *AudioStreamingService::Find(const AudioStreamHandle handle) noexcept {
        if (!handle.IsValid() || handle.slot > limits_.maximumStreams)
            return nullptr;
        const auto &slot = slots_[handle.slot - 1];
        return slot.generation == handle.generation ? slot.state.get() : nullptr;
    }

    const AudioStreamState *AudioStreamingService::Find(const AudioStreamHandle handle) const noexcept {
        if (!handle.IsValid() || handle.slot > limits_.maximumStreams)
            return nullptr;
        const auto &slot = slots_[handle.slot - 1];
        return slot.generation == handle.generation ? slot.state.get() : nullptr;
    }

    /** @copydoc AudioStreamingService::RenderPort */
    Result<AudioStreamRenderPort> AudioStreamingService::RenderPort(const AudioStreamHandle handle) {
        return IssueRenderPort(handle, false);
    }

    /** @copydoc AudioStreamingService::RetainedRenderPort */
    Result<AudioStreamRenderPort> AudioStreamingService::RetainedRenderPort(const AudioStreamHandle handle) {
        return IssueRenderPort(handle, true);
    }

    /** @copydoc AudioStreamingService::IssueRenderPort */
    Result<AudioStreamRenderPort> AudioStreamingService::IssueRenderPort(const AudioStreamHandle handle, const bool retained) {
        auto *state = Find(handle);
        if (state == nullptr)
            return Result<AudioStreamRenderPort>::Failure(MakeError(AudioErrors::HandleStale));
        // A late first attachment must not pin a generation after worker failure, cancellation or shutdown.
        if (closed_ || state->portIssued || !slots_[handle.slot - 1].CanAttach())
            return Result<AudioStreamRenderPort>::Failure(MakeError(AudioErrors::VoiceAdmissionClosed));
        // Suspension belongs to the previous consumer. Keep a detached stream idle until admission succeeds.
        state->transport.fillsSuspended.store(false);
        state->portIssued = true;
        state->retainedPort = retained;
        return Result<AudioStreamRenderPort>::Success(AudioStreamRenderPort(state, retained));
    }

    /** @copydoc AudioStreamingService::DecoderSpec */
    Result<AudioStreamDecoderSpec> AudioStreamingService::DecoderSpec(const AudioStreamHandle handle) const {
        const auto *state = Find(handle);
        if (state == nullptr)
            return Result<AudioStreamDecoderSpec>::Failure(MakeError(AudioErrors::HandleStale));
        if (state->IsLivePcm())
            return Result<AudioStreamDecoderSpec>::Failure(MakeError(AudioErrors::OperationUnsupported));
        return Result<AudioStreamDecoderSpec>::Success(state->request.decoder);
    }

    /** @copydoc AudioStreamingService::Slot::Reap */
    bool AudioStreamingService::Slot::Reap() {
        if (!fill)
            return false;
        const auto job = fill->Snapshot();
        if (!job) {
            state->failed = true;
            return true;  // Retain the handle and storage when completion cannot be proved.
        }
        if (!Terminal(job->state))
            return true;
        if (job->terminalResult && job->terminalResult->error) {
            if (job->state == JobState::Cancelled)
                state->cancelled = true;
            else {
                state->failed = true;
                const auto &failure = *job->terminalResult->error;
                state->failure = state->sourceOpenReturned ? failure : WrapError(AudioErrors::StreamReadFailed, failure);
            }
        }
        fill.reset();
        return false;
    }

    /** @copydoc AudioStreamingService::Slot::CanAttach */
    bool AudioStreamingService::Slot::CanAttach() {
        (void)Reap();
        return state && !state->staged && !state->failed && !state->cancelled && !state->stopped.load() &&
               !state->cancellation.Token().IsCancellationRequested();
    }

    /** @copydoc AudioStreamingService::Slot::NeedsFill */
    bool AudioStreamingService::Slot::NeedsFill() const {
        if (!state || fill || state->IsLivePcm() || !state->FillAdmitted())
            return false;
        if (state->transport.seekTarget.load() != std::numeric_limits<std::uint64_t>::max())
            return true;
        if (const auto publication = state->transport.produced.load(std::memory_order_seq_cst); (publication & EndMarker) != 0)
            return false;
        const auto read = state->transport.consumed.load(std::memory_order_seq_cst);
        const auto written = state->transport.produced.load(std::memory_order_seq_cst) & CursorMask;
        const auto buffered = written >= read ? written - read : 0;
        return buffered < state->request.lookaheadFrames && buffered < state->request.ringFrames;
    }

    /** @copydoc AudioStreamingService::Slot::Select */
    AudioStreamingService::Slot *AudioStreamingService::Slot::Select(const std::span<Slot> slots) {
        Slot *selected = nullptr;
        for (auto &slot : slots) {
            if (!slot.NeedsFill())
                continue;
            if (selected == nullptr || slot.state->request.priority > selected->state->request.priority)
                selected = &slot;
        }
        return selected;
    }

    /** @copydoc AudioStreamingService::Pump */
    void AudioStreamingService::Pump() {
        if (closed_)
            return;
        std::uint32_t active = 0;
        bool orphanedCandidates{};
        for (std::uint32_t index = 0; index < limits_.maximumStreams; ++index) {
            auto &slot = slots_[index];
            if (slot.state && slot.state->stopped.load(std::memory_order_seq_cst) &&
                !slot.state->cancellation.Token().IsCancellationRequested())
                (void)Stop({index + 1, slot.generation});
            if (slot.Reap())
                ++active;
            if (slot.mayHaveCandidates && slot.state && (slot.state->failed || slot.state->cancelled)) {
                slot.mayHaveCandidates = false;
                orphanedCandidates = true;
            }
        }
        // Reap all predecessors first. One bounded sweep handles concurrent failures regardless of slot order.
        if (orphanedCandidates) {
            for (auto &slot : slots_) {
                if (!slot.state || !slot.state->staged || !slot.state->replacementOf.IsValid())
                    continue;
                const auto *previous = Find(slot.state->replacementOf);
                if (!previous || previous->failed || previous->cancelled) {
                    slot.state->replacementOf = {};
                    slot.Cancel();
                }
            }
        }
        while (active < limits_.maximumConcurrentFills) {
            Slot *selected = Slot::Select(slots_);
            if (selected == nullptr)
                return;  // No eligible work remains in this pump.
            auto *state = selected->state.get();
            JobDescriptor descriptor;
            descriptor.parentCancellation = state->cancellation.Token();
            // The slot owns the immutable provider through terminal completion and decoder destruction.
            // A separate lease in the job functor could outlive Wait and release the provider on a worker.
            auto submitted = jobs_.SubmitResult(descriptor, [state](const CancellationToken &token) {
                return Fill(*state, state->source, token);
            });
            if (submitted.HasError()) {
                state->fillSubmissionRejections = SaturatingAdd(state->fillSubmissionRejections);
                state->schedulerRejected = true;
                break;  // Scheduler overload is retried by the next control pump.
            }
            state->schedulerRejected = false;
            selected->fill.emplace(std::move(submitted).Value());
            ++active;
        }
    }

    /** @copydoc AudioStreamingService::Stop */
    Result<void> AudioStreamingService::Stop(const AudioStreamHandle handle) {
        auto *state = Find(handle);
        if (state == nullptr)
            return Result<void>::Failure(MakeError(AudioErrors::HandleStale));
        slots_[handle.slot - 1].Cancel();
        // Shutdown already visits every slot, including unpublished candidates.
        if (!closed_)
            CancelStagedReplacements(handle);
        return Result<void>::Success();
    }

    /** @copydoc AudioStreamingService::Slot::Cancel */
    void AudioStreamingService::Slot::Cancel() {
        state->stopped.store(true, std::memory_order_seq_cst);
        state->cancellation.RequestCancellation();
        if (auto *decoder = state->publishedDecoder.load(std::memory_order_seq_cst); decoder != nullptr)
            decoder->Cancel();
        if (fill)
            (void)fill->RequestCancel();
    }

    /** @copydoc AudioStreamingService::Retire */
    Result<void> AudioStreamingService::Retire(const AudioStreamHandle handle) {
        const auto *state = Find(handle);
        if (state == nullptr)
            return Result<void>::Failure(MakeError(AudioErrors::HandleStale));
        if (state->retainedPort)
            return Result<void>::Failure(MakeError(AudioErrors::VoiceAdmissionClosed));
        (void)Stop(handle);
        auto &slot = slots_[handle.slot - 1];
        if (slot.fill) {
            const auto joined =
                slot.fill->Wait({WaitPolicy::OwnerThreadBlockAllowed, Duration::FromMilliseconds(limits_.joinTimeoutMilliseconds)});
            if (const auto snapshot = slot.fill->Snapshot(); !snapshot || !Terminal(snapshot->state))
                return joined.HasError() ? joined : Result<void>::Failure(MakeError(AudioErrors::RuntimeInactive));
            slot.fill.reset();
        }
        reservedBytes_ -= state->chargedBytes;
        if (state->IsLivePcm())
            slot.state->ScrubLivePcm();
        slot.state.reset();
        if (slot.generation == std::numeric_limits<std::uint64_t>::max())
            slot.generation = 0;
        else
            ++slot.generation;
        return Result<void>::Success();
    }

    /** @copydoc AudioStreamingService::Snapshot(AudioStreamHandle) const */
    Result<AudioStreamSnapshot> AudioStreamingService::Snapshot(const AudioStreamHandle handle) const {
        const auto *state = Find(handle);
        if (state == nullptr)
            return Result<AudioStreamSnapshot>::Failure(MakeError(AudioErrors::HandleStale));
        const auto read = state->transport.consumed.load(std::memory_order_seq_cst);
        const auto publication = state->transport.produced.load(std::memory_order_seq_cst);
        const auto written = publication & CursorMask;
        const auto ready = state->transport.positionReady.load();
        const bool stopped = state->stopped.load(std::memory_order_seq_cst);
        const bool playable = ready && !(stopped && state->IsLivePcm());
        const auto buffered = playable && written >= read ? std::min<std::uint64_t>(written - read, state->request.ringFrames) : 0;
        return Result<AudioStreamSnapshot>::Success(
            {static_cast<std::uint32_t>(buffered), state->underrunFrames.load(std::memory_order_seq_cst),
             state->underrunCallbacks.load(std::memory_order_seq_cst), ready && (publication & EndMarker) != 0, state->failed,
             state->cancelled, stopped, state->failure, state->chargedBytes, state->request.ringFrames, state->decodeNanoseconds.load(),
             state->fillSubmissionRejections,
             StarvationCause(*state, slots_[handle.slot - 1].fill.has_value(), buffered, (publication & EndMarker) != 0, ready, stopped),
             state->liveCapacityRejectedFrames});
    }

    /** @copydoc AudioStreamingService::Snapshot() const */
    AudioStreamingSnapshot AudioStreamingService::Snapshot() const noexcept {
        const auto active = static_cast<std::uint32_t>(std::ranges::count_if(slots_, [](const auto &slot) {
            return slot.state != nullptr;
        }));
        return {reservedBytes_, limits_.maximumBytes, active, invalidRequests_, budgetRejections_};
    }

    /** @copydoc AudioStreamingService::TakeUnderrunReport */
    Result<std::optional<AudioStreamUnderrunReport>> AudioStreamingService::TakeUnderrunReport(const AudioStreamHandle handle,
                                                                                               const std::uint64_t sampleFrame,
                                                                                               const std::uint64_t minimumIntervalFrames) {
        auto *state = Find(handle);
        if (state == nullptr)
            return Result<std::optional<AudioStreamUnderrunReport>>::Failure(MakeError(AudioErrors::HandleStale));
        if (minimumIntervalFrames == 0)
            return Result<std::optional<AudioStreamUnderrunReport>>::Failure(MakeError(AudioErrors::StreamCapacityExceeded));
        const auto frames = state->underrunFrames.load(std::memory_order_seq_cst);
        const auto callbacks = state->underrunCallbacks.load(std::memory_order_seq_cst);
        return Result<std::optional<AudioStreamUnderrunReport>>::Success(
            state->reporting.Take(frames, callbacks, sampleFrame, minimumIntervalFrames, Snapshot(handle).Value().starvationCause));
    }

    /** @copydoc AudioStreamingService::Shutdown */
    Result<void> AudioStreamingService::Shutdown() {
        if (shutdownComplete_)
            return Result<void>::Success();
        closed_ = true;
        for (std::uint32_t index = 0; index < limits_.maximumStreams; ++index) {
            if (slots_[index].state)
                (void)Stop({index + 1, slots_[index].generation});
        }
        for (std::uint32_t index = 0; index < limits_.maximumStreams; ++index) {
            if (slots_[index].state) {
                const auto retired = Retire({index + 1, slots_[index].generation});
                if (retired.HasError())
                    return retired;
            }
        }
        shutdownComplete_ = true;
        source_ = {};  // Every decoder has released its session and every worker has joined.
        return Result<void>::Success();
    }
}  // namespace Horo::Audio
