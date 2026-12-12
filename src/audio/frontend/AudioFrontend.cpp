#include "AudioFrontendState.h"

#include <array>
#include <atomic>
#include <exception>
#include <new>
#include <utility>

namespace Horo::Audio {
    namespace {
        /** @brief Preserves stable Audio failure identity at the control boundary. */
        Result<void> Failure(const ErrorCodeDescriptor &code) {
            return Result<void>::Failure(MakeError(code));
        }

        /** @brief Clears only the valid planar frames; padding belongs to the adapter. */
        void Silence(const AudioPlanarBlockView &block) noexcept {
            for (auto *plane : block.planes)
                for (std::uint32_t frame = 0; frame < block.validFrames; ++frame)
                    plane[frame] = 0.0F;
        }

        /** @brief Checks detached lane ownership before publishing any immutable generation. */
        bool ValidResources(const Internal::AudioFrontendResources &resources) noexcept {
            if (!resources.voice || !resources.mixer || !resources.plan)
                return false;
            if (resources.voice->Voice().owner != resources.scope.owner || resources.plan->Identity().owner != resources.scope.owner ||
                resources.plan->Identity().epoch != resources.scope.epoch)
                return false;
            return resources.streams ? resources.stream.IsValid() && resources.hostLease != nullptr : !resources.stream.IsValid();
        }

        /** @brief Validates explicitly selected output facts without probing or activating a peer. */
        bool ValidOutput(const Internal::AudioFrontendResources &resources, const Internal::AudioFrontendOutput &output) noexcept {
            return output.backend && output.clockDomain != 0 && output.backend->Owner() == resources.scope.owner &&
                   output.open.plannedEpoch.device.owner == resources.scope.owner && output.devices.backend == output.backend->Kind() &&
                   output.devices.owner == resources.scope.owner && ValidateAudioDeviceSnapshot(output.devices) &&
                   ValidateAudioDeviceFormatRequest(output.open.format) && IsAudioLatencyProfile(output.open.latency) &&
                   resources.plan->SampleRate() == output.open.format.preferred.sampleRate;
        }
    }  // namespace

    /** @copydoc AudioFrontend::State::Process */
    Backend::RenderResult AudioFrontend::State::Process(
        void *context,  // NOSONAR - Existing RenderPort ABI; immediately restored to pinned State below.
        const Backend::RenderInvocation &invocation) noexcept {
        using enum Backend::RenderPhase;
        using enum Backend::RenderDisposition;
        using enum AudioCallbackFaultCode;

        auto &state = *static_cast<State *>(context);
        // The backend supplies its preparation-validated retained block; never repeat address-range
        // validation or discover/convert a format on the callback.
        if (const auto &epoch = state.output->open.plannedEpoch;
            invocation.epoch != epoch || invocation.output.validFrames > state.maximumFrames)
            return {Fault, InvalidEpoch};
        Silence(invocation.output);
        if (invocation.phase == Priming)
            return {Ready, None};
        if (invocation.phase == Quiescing)
            return {Quiesced, None};
        if (invocation.phase != Rendering)
            return {Fault, InvalidEpoch};
        return state.RenderBlock(invocation);
    }

    /** @copydoc AudioFrontend::State::RenderBlock */
    Backend::RenderResult AudioFrontend::State::RenderBlock(const Backend::RenderInvocation &invocation) noexcept {
        auto &owned = *resources;
        AudioCommandRecord record;
        std::optional<AudioCommandRecord> swap;
        std::array<std::pair<std::uint64_t, const ErrorCodeDescriptor *>, MaximumAudioFrontendOperations> completed;
        std::size_t completedCount = 0;
        for (std::uint32_t count = 0; count < MaximumAudioFrontendOperations; ++count) {
            if (playback.deferred) {
                record = *playback.deferred;
                playback.deferred.reset();
            } else if (!owned.staging.TryConsume(record)) {
                break;
            }
            if (std::holds_alternative<AudioSwapGraphCommand>(record.command.payload)) {
                swap = record;
                if (record.sequence == pendingGraph.sequence)
                    renderedGraph = pendingGraph.identity;
            } else {
                const ErrorCodeDescriptor *error{};
                if (!Dispatch(record, invocation.sampleFrame, error))
                    break;
                completed[completedCount++] = {record.sequence, error};
            }
        }
        const auto voice = owned.voice->Render(invocation.output.validFrames);
        std::array<MixerVoiceInput, 1> input{voice.input};
        // PublishReload proves identical ordered bus IDs, layouts and routes. Only the original pinned voice may follow it.
        if (input.front().graphGeneration == voiceGraph)
            input.front().graphGeneration = renderedGraph.generation;
        const std::span<const MixerVoiceInput> inputs =
            voice.input.voice.IsValid() ? std::span<const MixerVoiceInput>{input} : std::span<const MixerVoiceInput>{};
        const auto mixed = owned.mixer->Render(owned.scope, swap.has_value() ? &*swap : nullptr, inputs, invocation.output);
        // A swap or fault invalidates the last window even before the replacement has collected 100 ms of samples.
        if (mixed.meter || swap || mixed.status != MixerRenderStatus::Rendered)
            meter.Publish(renderedGraph, mixed);
        owned.voice->EndBlock();
        for (std::size_t index = 0; index < completedCount; ++index)
            CompleteOperation(completed[index].first, completed[index].second);
        if (voice.error != nullptr)
            callbackFailure
                .store(voice.error,
                       std::memory_order_release);  // NOSONAR - Publishes a static failure descriptor to the control mailbox acquire.
        if (mixed.status != MixerRenderStatus::Rendered && mixed.status != MixerRenderStatus::Quiesced)
            return {Backend::RenderDisposition::Fault, AudioCallbackFaultCode::BackendFailure};
        return {Backend::RenderDisposition::Rendered, AudioCallbackFaultCode::None};
    }

    /** @copydoc AudioFrontend::State::CompleteOperation */
    void AudioFrontend::State::CompleteOperation(const std::uint64_t sequence, const ErrorCodeDescriptor *error) noexcept {
        for (auto &receipt : receipts) {
            if (receipt.sequence.load(std::memory_order_acquire) != sequence)  // NOSONAR - Acquires initialized receipt input.
                continue;
            if (error == &AudioErrors::OperationCancelled && receipt.timing.generation != 0) {
                receipt.status.store(OperationStatus::Cancelled, std::memory_order_release);  // NOSONAR - Releases the cancelled slot.
                return;
            }
            receipt.error = error;
            receipt.status.store(error == nullptr ? OperationStatus::Applied : OperationStatus::Rejected,
                                 std::memory_order_release);  // NOSONAR - Publishes the error after final mixed-input use to the drain
                                                              // status acquire.
            return;
        }
        if (error != nullptr)
            callbackFailure
                .store(error,
                       std::memory_order_release);  // NOSONAR - Publishes a static failure descriptor to the control mailbox acquire.
    }

    /** @copydoc AudioFrontend::AudioFrontend */
    AudioFrontend::AudioFrontend(std::unique_ptr<State> state) noexcept : state_(std::move(state)) {}

    /** @copydoc AudioFrontend::~AudioFrontend */
    AudioFrontend::~AudioFrontend() {
        using enum AudioFrontendPhase;

        if (!state_->resources.has_value())
            return;  // Factory rejected before ownership transfer; the caller retains its candidate.
        if (!state_->opened && !state_->started && !state_->pending.has_value() && state_->detached && state_->phase != Retained &&
            state_->phase != Closed) {
            state_->closing = true;
            (void)state_->Release();
        }
        if (state_->phase != Closed) {
            // Same fatal lifetime guard as AudioStreamingService: a host must retain and pump the
            // island or terminate. Never silently leak a playing device or free unjoined callbacks.
            std::terminate();
        }
    }

    /** @copydoc AudioFrontend::Start */
    Result<void> AudioFrontend::Start(const AudioMonotonicTimestamp deadline) {
        if (state_->phase != AudioFrontendPhase::Prepared || state_->closing)
            return Failure(AudioErrors::RuntimeInactive);
        const auto begun = state_->Begin(State::Operation::Open, state_->output->open, deadline);
        if (begun.HasValue()) {
            state_->phase = AudioFrontendPhase::Opening;
            state_->failure.reset();
        } else {
            state_->failure = begun.ErrorValue();
        }
        return begun;
    }

    /** @copydoc AudioFrontend::Pump */
    Result<void> AudioFrontend::Pump(const AudioMonotonicTimestamp deadline) {
        if (state_->phase == AudioFrontendPhase::Closed)
            return Result<void>::Success();
        if (state_->phase == AudioFrontendPhase::Retained)
            return state_->failure.has_value() ? Result<void>::Failure(*state_->failure) : Failure(AudioErrors::RuntimeInactive);
        if (state_->resources->streams)
            state_->resources->streams->Pump();
        if (state_->ReconcileOutput().HasError())
            Close();
        if (state_->closing) {
            const auto advanced = state_->AdvanceClose(deadline);
            return advanced.HasError() || !state_->failure.has_value() ? advanced : Result<void>::Failure(*state_->failure);
        }
        return state_->AdvanceActive(deadline);
    }

    /** @copydoc AudioFrontend::State::ReconcileOutput */
    Result<void> AudioFrontend::State::ReconcileOutput() {
        const auto polled = Poll();
        const auto drained = Drain();
        if (polled.HasValue() && drained.HasValue())
            return Result<void>::Success();
        if (!failure.has_value())
            failure = polled.HasError() ? polled.ErrorValue() : drained.ErrorValue();
        return Result<void>::Failure(*failure);
    }

    /** @copydoc AudioFrontend::State::AdvanceActive */
    Result<void> AudioFrontend::State::AdvanceActive(const AudioMonotonicTimestamp deadline) {
        if (opened && !started && !pending.has_value()) {
            if (const auto begun =
                    Begin(State::Operation::Start, Backend::Start{output->open.plannedEpoch, {this, &State::Process}}, deadline);
                begun.HasError()) {
                failure = begun.ErrorValue();
                closing = true;
                resources->voice->Close();
                resources->mixer->Close();
                phase = AudioFrontendPhase::Closing;
                return begun;
            }
            phase = AudioFrontendPhase::Starting;
        }
        (void)resources->staging.Pump(64);
        (void)resources->voice->Reconcile();
        reconciledGraph = resources->mixer->Reconcile().generation;
        if (const auto *error =
                callbackFailure.exchange(nullptr, std::memory_order_acq_rel))  // NOSONAR - Acquires the published static descriptor and
                                                                               // atomically clears the mailbox.
            return Failure(*error);
        return Result<void>::Success();
    }

    /** @copydoc AudioFrontend::PublishMixerReload */
    AudioCommandAdmission AudioFrontend::PublishMixerReload(std::unique_ptr<MixerRenderPlan> &plan, const MixerPlanIdentity &current,
                                                            const std::uint64_t sourceGeneration, const std::uint32_t fadeFrames) noexcept {
        if (state_->phase != AudioFrontendPhase::Active || state_->closing)
            return {AudioCommandStagingStatus::Inactive};
        auto &owned = *state_->resources;
        const auto admitted = owned.mixer->PublishReload(plan, current, owned.staging, sourceGeneration, fadeFrames);
        if (admitted.status == AudioCommandStagingStatus::Ok)
            state_->pendingGraph = {admitted.sequence, current};
        return admitted;
    }

    /** @copydoc AudioFrontend::ReadMixerMeter */
    bool AudioFrontend::ReadMixerMeter(const MixerPlanIdentity &identity, MixerMeterReading &output) const noexcept {
        if (state_->phase != AudioFrontendPhase::Active || identity.generation == 0 || identity.generation != state_->reconciledGraph)
            return false;
        const auto &page = state_->meter.Latest();
        if (page.identity != identity || !page.reading)
            return false;
        output = *page.reading;
        return true;
    }

    /** @copydoc AudioFrontend::Transport */
    Result<AudioCommandAdmission> AudioFrontend::Transport(const AudioVoiceControlRequest &control) {
        if (state_->phase != AudioFrontendPhase::Active || state_->closing)
            return Result<AudioCommandAdmission>::Failure(MakeError(AudioErrors::RuntimeInactive));
        if (control.voice != state_->resources->voice->Voice() || !ValidateAudioVoiceControlRequest(control))
            return Result<AudioCommandAdmission>::Failure(MakeError(AudioErrors::PlaybackRequestInvalid));
        if (state_->cinematic.lane.session != 0)
            return Result<AudioCommandAdmission>::Failure(MakeError(AudioErrors::OperationUnsupported));
        return state_->Stage(control, {});
    }

    /** @copydoc AudioFrontend::State::Stage */
    Result<AudioCommandAdmission> AudioFrontend::State::Stage(const AudioVoiceControlRequest &control, const Timing timing) {
        for (auto &receipt : receipts) {
            if (receipt.sequence.load(std::memory_order_acquire) != 0)  // NOSONAR - Owner alone observes/recycles released slots.
                continue;
            const auto admitted = resources->staging.Submit({resources->scope, control});
            if (admitted.status == AudioCommandStagingStatus::Ok) {
                receipt.error = nullptr;
                receipt.timing = timing;
                receipt.status.store(State::OperationStatus::Pending,
                                     std::memory_order_relaxed);  // NOSONAR - Owner resets status before sequence release; the callback
                                                                  // cannot consume this record yet.
                receipt.sequence.store(admitted.sequence, std::memory_order_release);  // NOSONAR - Publishes initialized receipt input
                                                                                       // before the owner pumps command staging.
            }
            return Result<AudioCommandAdmission>::Success(admitted);
        }
        return Result<AudioCommandAdmission>::Success({AudioCommandStagingStatus::Busy, 0, 0});
    }

    /** @copydoc AudioFrontend::DrainTransportResults */
    std::size_t AudioFrontend::DrainTransportResults(const std::span<AudioFrontendOperationResult> output) noexcept {
        std::size_t count = 0;
        for (auto &receipt : state_->receipts) {
            if (count == output.size())
                break;
            const auto sequence = receipt.sequence.load(
                std::memory_order_acquire);  // NOSONAR - Acquires initialized admission identity; only this owner recycles the receipt.
            const auto status = receipt.status.load(
                std::memory_order_acquire);  // NOSONAR - Acquires callback terminal publication before reading the non-atomic error.
            if (sequence == 0 || status == State::OperationStatus::Pending)
                continue;
            AudioFrontendOperationDisposition disposition = AudioFrontendOperationDisposition::Cancelled;
            if (status == State::OperationStatus::Applied)
                disposition = AudioFrontendOperationDisposition::Applied;
            else if (status == State::OperationStatus::Rejected)
                disposition = AudioFrontendOperationDisposition::Rejected;
            state_->ReconcileCinematic(sequence, receipt.timing.intent, status);
            output[count++] = {state_->resources->scope.owner, sequence, disposition, receipt.error};
            receipt.sequence.store(0, std::memory_order_release);  // NOSONAR - Releases reuse only after terminal acquire proves the
                                                                   // callback has finished this receipt.
        }
        return count;
    }

    /** @copydoc AudioFrontend::Close */
    void AudioFrontend::Close() noexcept {
        using enum AudioFrontendPhase;

        if (state_->phase == Closed)
            return;
        state_->closing = true;
        state_->resources->voice->Close();
        state_->resources->mixer->Close();
        if (state_->phase != Retained)
            state_->phase = Closing;
    }

    /** @copydoc AudioFrontend::Snapshot */
    AudioFrontendSnapshot AudioFrontend::Snapshot() const {
        const auto &open = state_->output->open;
        const bool outputAdmitted = state_->phase == AudioFrontendPhase::Starting || state_->phase == AudioFrontendPhase::Active;
        AudioFrontendSnapshot snapshot{state_->phase, state_->resources->scope.owner, state_->voiceIdentity, open.plannedEpoch,
                                       state_->failure};
        if (state_->phase == AudioFrontendPhase::Active)
            snapshot.mixerGeneration = state_->reconciledGraph;
        snapshot.terminalVoice = state_->terminalVoice;
        snapshot.outputTiming = {open.latency,
                                 open.format.preferred.sampleRate,
                                 open.format.period,
                                 outputAdmitted ? state_->outputTiming : std::nullopt,
                                 state_->mixerDspLatency,
                                 state_->resamplerLookAhead};
        if (outputAdmitted && state_->resources->streams) {
            const auto stream = state_->resources->streams->Snapshot(state_->resources->stream);
            if (stream.HasValue())
                snapshot.outputTiming.decodedQueueDepth =
                    AudioTimingFrames{stream.Value().bufferedFrames, state_->resamplerLookAhead.sampleRate};
        }
        for (const auto &receipt : state_->receipts) {
            if (receipt.sequence.load(std::memory_order_acquire) == 0)  // NOSONAR - Owner observes initialized admission identity.
                continue;
            const auto status = receipt.status.load(std::memory_order_acquire);  // NOSONAR - Acquires callback terminal status.
            if (status == State::OperationStatus::Pending)
                ++snapshot.pendingOperations;
            else
                ++snapshot.retainedOperationResults;
        }
        return snapshot;
    }

    /** @copydoc Internal::AudioFrontendComposition::Create */
    Result<std::unique_ptr<AudioFrontend>> Internal::AudioFrontendComposition::Create(AudioFrontendResources &resources,
                                                                                      AudioFrontendOutput &output) {
        if (!ValidResources(resources) || !ValidOutput(resources, output))
            return Result<std::unique_ptr<AudioFrontend>>::Failure(MakeError(AudioErrors::PlaybackRequestInvalid));
        bool masterMatches = false;
        for (const auto &bus : resources.plan->Buses())
            if (bus.role == MixerBusRole::MasterOutput)
                masterMatches = bus.layout == output.open.format.preferred.layout;
        if (!masterMatches)
            return Result<std::unique_ptr<AudioFrontend>>::Failure(MakeError(AudioErrors::DeviceFormatUnsupported));
        try {
            auto state = std::make_unique<AudioFrontend::State>();
            // make_unique is outside the friend factory and cannot access the private constructor.
            std::unique_ptr<AudioFrontend> owner{new AudioFrontend(std::move(state))};  // NOSONAR - Friend-only construction.
            owner->state_->maximumFrames = resources.plan->MaximumFrames();
            owner->state_->voiceGraph = resources.plan->Identity().generation;
            owner->state_->renderedGraph = resources.plan->Identity();
            owner->state_->mixerDspLatency = {resources.plan->DspLatencyFrames(), resources.plan->SampleRate()};
            owner->state_->resamplerLookAhead = resources.voice->ResamplerLookAhead();
            owner->state_->voiceIdentity = resources.voice->Voice();
            const auto published = resources.voice->Publish(resources.initialVoice, *resources.plan, resources.staging);
            if (published.HasError())
                return Result<std::unique_ptr<AudioFrontend>>::Failure(published.ErrorValue());
            if (published.Value().status != AudioCommandStagingStatus::Ok)
                return Result<std::unique_ptr<AudioFrontend>>::Failure(MakeError(AudioErrors::QueueSaturated));
            if (const auto identity = resources.plan->Identity();
                resources.mixer->Publish(resources.plan, identity, resources.staging).status != AudioCommandStagingStatus::Ok)
                return Result<std::unique_ptr<AudioFrontend>>::Failure(MakeError(AudioErrors::QueueSaturated));
            owner->state_->resources.emplace(std::move(resources));
            owner->state_->output.emplace(std::move(output));
            return Result<std::unique_ptr<AudioFrontend>>::Success(std::move(owner));
        } catch (const std::bad_alloc &) {
            return Result<std::unique_ptr<AudioFrontend>>::Failure(MakeError(AudioErrors::MemoryAllocationFailed));
        }
    }
}  // namespace Horo::Audio
