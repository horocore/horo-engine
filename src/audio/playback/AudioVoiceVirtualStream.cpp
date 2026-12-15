#include "AudioVoiceRenderState.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Horo::Audio {
    /** @copydoc AudioVoiceRenderRuntime::State::StreamControl */
    const ErrorCodeDescriptor *AudioVoiceRenderRuntime::State::StreamControl(const AudioVoiceControlRequest &request) noexcept {
        using enum AudioVoiceControl;
        using enum AudioVoiceState;
        if (!seekable)
            return &AudioErrors::OperationUnsupported;
        switch (request.control) {
            case StartVirtual:
                return EnterVirtualStream(Ready);
            case Virtualize:
                return EnterVirtualStream(Playing);
            case Realize:
                return RealizeStream();
            case Seek:
            case SetLoop:
                return PositionStream(request);
            default:
                return &AudioErrors::OperationUnsupported;
        }
    }

    /** @copydoc AudioVoiceRenderRuntime::State::EnterVirtualStream */
    const ErrorCodeDescriptor *AudioVoiceRenderRuntime::State::EnterVirtualStream(const AudioVoiceState expected) noexcept {
        using enum AudioVoiceState;
        if (callback.streamState != expected)
            return &AudioErrors::VoiceInvalidTransition;
        if (expected == Ready) {
            if (const auto *error = registry->TryTransition(voice, Scheduled))
                return error;
        }
        if (const auto *error = registry->TryTransition(voice, Virtual))
            return error;
        streamPlayback.virtualMode = true;
        callback.streamState = Virtual;
        stream->SuspendFills(true);
        return nullptr;
    }

    /** @copydoc AudioVoiceRenderRuntime::State::RealizeStream */
    const ErrorCodeDescriptor *AudioVoiceRenderRuntime::State::RealizeStream() noexcept {
        if (callback.streamState != AudioVoiceState::Virtual || streamPlayback.realizing)
            return &AudioErrors::VoiceInvalidTransition;
        // Virtualization may have suspended an earlier seek before its fill. Resume that work, then
        // force the existing catch-up reseek before consuming any PCM or EOF from the stale position.
        const bool pending = !stream->PositionReady();
        if (stream->IsStopped() || (!pending && !stream->RequestPosition(streamPlayback.cursor.frame, streamPlayback.loop)))
            return &AudioErrors::VoiceAdmissionClosed;
        stream->SuspendFills(false);
        streamPlayback.realizing = true;
        streamPlayback.catchupFrames = pending ? std::numeric_limits<std::uint64_t>::max() : 0;
        callback.buffered = 0;
        callback.sourceEnded = false;
        spatial->Reset();
        return nullptr;
    }

    /** @copydoc AudioVoiceRenderRuntime::State::PositionStream */
    const ErrorCodeDescriptor *AudioVoiceRenderRuntime::State::PositionStream(const AudioVoiceControlRequest &request) noexcept {
        using enum AudioVoiceControl;
        if (!CanPositionStream())
            return &AudioErrors::VoiceInvalidTransition;
        if (!ValidStreamPosition(request))
            return &AudioErrors::PlaybackRequestInvalid;
        const auto loop = request.control == SetLoop ? request.loop : streamPlayback.loop;
        auto frame = request.control == Seek ? request.seekFrame : streamPlayback.cursor.frame;
        if (loop.enabled && frame >= loop.end)
            frame = loop.begin;
        if (!streamPlayback.virtualMode && !stream->RequestPosition(frame, loop))
            return &AudioErrors::VoiceAdmissionClosed;
        // An explicit loop edit restarts the converter at an integer frame, unlike a continuous loop wrap.
        streamPlayback.ratePhase = {};
        streamPlayback.exactRate = !callback.active || callback.active->target.pitch == 1.0;
        streamPlayback.cursor = {.frame = frame};
        streamPlayback.loop = loop;
        callback.buffered = 0;
        callback.sourceEnded = false;
        spatial->Reset();
        return nullptr;
    }

    /** @copydoc AudioVoiceRenderRuntime::State::CanPositionStream */
    bool AudioVoiceRenderRuntime::State::CanPositionStream() const noexcept {
        using enum AudioVoiceState;
        const auto current = callback.streamState;
        return !streamPlayback.realizing && (current == Ready || current == Playing || current == Virtual || current == Paused);
    }

    /** @copydoc AudioVoiceRenderRuntime::State::ValidStreamPosition */
    bool AudioVoiceRenderRuntime::State::ValidStreamPosition(const AudioVoiceControlRequest &request) const noexcept {
        if (!sourceFrames)
            return false;
        if (request.control == AudioVoiceControl::Seek)
            return request.seekFrame <= *sourceFrames && (!streamPlayback.loop.enabled || request.seekFrame < streamPlayback.loop.end);
        const auto loop = request.loop;
        return loop.enabled ? loop.begin < loop.end && loop.end <= *sourceFrames : loop.begin == 0 && loop.end == 0;
    }

    /** @copydoc AudioVoiceRenderRuntime::State::AdvanceStream */
    void AudioVoiceRenderRuntime::State::AdvanceStream(const double sourceAdvance, const std::uint32_t outputFrames) noexcept {
        auto &position = streamPlayback.cursor;
        std::uint64_t whole{};
        if (streamPlayback.exactRate) {
            whole = streamPlayback.ratePhase.Advance(conversion, position.fraction, outputFrames);
        } else {
            // A spatial pitch ramp advances by its measured steps, not by the last target.
            const double advanced = position.fraction + sourceAdvance;
            whole = static_cast<std::uint64_t>(advanced);
            position.fraction = advanced - static_cast<double>(whole);
        }
        const auto frame = position.frame + std::min(whole, std::numeric_limits<std::uint64_t>::max() - position.frame);
        if (const auto loop = streamPlayback.loop; loop.enabled && frame >= loop.end)
            position.frame = loop.begin + (frame - loop.begin) % (loop.end - loop.begin);
        else if (sourceFrames && frame >= *sourceFrames)
            position = {.frame = *sourceFrames};
        else
            position.frame = frame;
        if (streamPlayback.realizing) {
            const auto prior = streamPlayback.catchupFrames;
            streamPlayback.catchupFrames =
                whole > std::numeric_limits<std::uint64_t>::max() - prior ? std::numeric_limits<std::uint64_t>::max() : prior + whole;
        }
    }

    /** @copydoc AudioVoiceRenderRuntime::State::FinishVirtualStream */
    AudioVoiceMixRenderResult AudioVoiceRenderRuntime::State::FinishVirtualStream() noexcept {
        (void)registry->TryTransition(voice, AudioVoiceState::Finished);
        stream->SuspendFills(true);
        callback.terminalReported = true;
        return {.terminal = true};
    }

    /** @copydoc AudioVoiceRenderRuntime::State::TryRealizeStream */
    AudioVoiceMixRenderResult AudioVoiceRenderRuntime::State::TryRealizeStream(const std::uint32_t frames, bool &rendered) noexcept {
        if (const auto &logical = streamPlayback; !logical.realizing || !stream->PositionReady())
            return {};
        // Catch up only admitted ring frames, not elapsed wall time or unbounded PCM. If worker
        // preparation fell farther behind, reseek the current logical phase and retain Virtual.
        if (streamPlayback.catchupFrames > MaximumAudioCallbackFrames * 64ULL) {
            if (stream->RequestPosition(streamPlayback.cursor.frame, streamPlayback.loop))
                streamPlayback.catchupFrames = 0;
            return {};
        }
        streamPlayback.catchupFrames -= stream->Discard(static_cast<std::uint32_t>(streamPlayback.catchupFrames));
        if (streamPlayback.catchupFrames != 0 || stream->AvailableFrames() == 0)
            return {};
        rendered = true;
        if (const auto *error = registry->TryTransition(voice, AudioVoiceState::Playing))
            return {.error = error};
        callback.streamState = AudioVoiceState::Playing;
        // Worker seeks and discarded ring frames cover only whole source frames. Virtual time can
        // advance during preparation, so restore the current subframe only at the physical handoff.
        spatial->RestoreStreamPhase(streamPlayback.ratePhase, streamPlayback.cursor.fraction, streamPlayback.exactRate);
        streamPlayback.virtualMode = false;
        streamPlayback.realizing = false;
        return RenderStream(frames);
    }

    /** @copydoc AudioVoiceRenderRuntime::State::RenderVirtualStream */
    AudioVoiceMixRenderResult AudioVoiceRenderRuntime::State::RenderVirtualStream(const std::uint32_t frames) noexcept {
        auto &logical = streamPlayback;
        if (!logical.loop.enabled && logical.cursor.frame == sourceFrames)
            return FinishVirtualStream();
        bool rendered{};
        const auto realized = TryRealizeStream(frames, rendered);
        if (rendered)
            return realized;
        const double step = static_cast<double>(conversion.inputRate) / conversion.outputRate * callback.active->target.pitch;
        for (std::uint32_t frame = 0; frame < frames; ++frame) {
            AdvanceStream(step, 1);
            if (!logical.loop.enabled && logical.cursor.frame == sourceFrames)
                return FinishVirtualStream();
        }
        return {};
    }

    /** @copydoc AudioVoiceRenderRuntime::State::RenderStream */
    AudioVoiceMixRenderResult AudioVoiceRenderRuntime::State::RenderStream(const std::uint32_t frames) noexcept {
        if (const auto *error = registry->CheckState(voice, callback.streamState))
            return {.error = error};
        if (IsTerminalAudioVoiceState(callback.streamState)) {
            const bool first = !callback.terminalReported;
            callback.terminalReported = true;
            return {.terminal = first};
        }
        // Paused voices and buffered playback can skip ring reads, so observe stop before dispatch.
        if (stream->IsStopped())
            return CancelStoppedStream(frames);
        if (callback.streamState == AudioVoiceState::Virtual)
            return RenderVirtualStream(frames);
        if (callback.streamState != AudioVoiceState::Playing)
            return {};
        const auto rendered = RenderStreamPcm(frames);
        return !sourceFrames && stream->IsStopped() ? CancelStoppedStream(frames) : rendered;
    }

    /** @copydoc AudioVoiceRenderRuntime::State::CancelStoppedStream */
    AudioVoiceMixRenderResult AudioVoiceRenderRuntime::State::CancelStoppedStream(const std::uint32_t frames) noexcept {
        if (callback.streamState != AudioVoiceState::Cancelled)
            (void)registry->TryCancel(voice);
        callback.streamState = AudioVoiceState::Cancelled;
        callback.buffered = 0;
        callback.sourceEnded = true;
        callback.terminalReported = true;
        for (auto &plane : scratch.output)
            std::fill_n(plane.samples.begin(), frames, 0.0F);
        return {.terminal = true};
    }

    /** @copydoc AudioVoiceRenderRuntime::State::RenderStreamPcm */
    AudioVoiceMixRenderResult AudioVoiceRenderRuntime::State::RenderStreamPcm(const std::uint32_t frames) noexcept {
        using enum AudioResamplerStatus;
        std::array<AudioSample *, 2> rawPointers{scratch.raw[0].samples.data(), scratch.raw[1].samples.data()};
        std::uint32_t produced{};
        // Linear conversion admits at most 64 input frames per output frame. Each full chunk covers
        // maximumFrames >= frames; 64 chunks plus two history/end-marker visits bound even high-ratio
        // conversion without the short-block truncation of a frames+1 visit budget.
        std::uint32_t visit{};
        while (visit < 66 && produced < frames) {
            ++visit;
            // Drain retained interpolation history before asking the stream to enforce its underrun policy.
            const auto progress = ConvertStreamBlock(frames, produced);
            if (progress.status == InvalidBuffer || progress.status == InvalidState)
                return {.error = &AudioErrors::ResamplerInvalid};
            produced += progress.produced;
            if (progress.status == Complete) {
                (void)registry->TryTransition(voice, AudioVoiceState::Finished);
                callback.streamState = AudioVoiceState::Finished;
                callback.terminalReported = true;
                return {.terminal = true};
            }
            if (produced < frames && progress.status == InputNeeded) {
                if (ReadStreamBlock({rawPointers.data(), conversion.channels}))
                    return {.terminal = true};
                if (callback.buffered == 0 && !callback.sourceEnded)
                    break;  // Silence is already prepared; starvation never waits for a fill job.
            }
        }
        return {};
    }

    /** @copydoc AudioVoiceRenderRuntime::State::ReadStreamBlock */
    bool AudioVoiceRenderRuntime::State::ReadStreamBlock(const std::span<AudioSample *const> rawPointers) noexcept {
        if (callback.buffered != 0 || callback.sourceEnded)
            return false;
        // Prefetch only published frames. An empty ring owes the converter one input frame, not the scratch capacity.
        const auto requested = std::clamp(stream->AvailableFrames(), 1U, descriptor.maximumFrames);
        const auto read = stream->Render(rawPointers, requested);
        callback.buffered = read.availableFrames;
        callback.sourceEnded = read.ended || read.stopped;
        if (!read.stopped)
            return false;
        (void)registry->TryCancel(voice);
        callback.streamState = AudioVoiceState::Cancelled;
        callback.terminalReported = true;
        return true;
    }

    /** @copydoc AudioVoiceRenderRuntime::State::ConvertStreamBlock */
    AudioResamplerProgress AudioVoiceRenderRuntime::State::ConvertStreamBlock(const std::uint32_t frames,
                                                                              const std::uint32_t produced) noexcept {
        std::array<std::span<const float>, 2> inputs{std::span<const float>{scratch.raw[0].samples}.first(callback.buffered),
                                                     std::span<const float>{scratch.raw[1].samples}.first(callback.buffered)};
        std::array<std::span<float>, 2> outputs{std::span{scratch.converted[0].samples}.first(frames - produced),
                                                std::span{scratch.converted[1].samples}.first(frames - produced)};
        const auto progress =
            spatial->Process({{inputs.data(), conversion.channels}, callback.buffered, callback.sourceEnded}, {outputs, frames - produced});
        if (progress.status == AudioResamplerStatus::InvalidBuffer || progress.status == AudioResamplerStatus::InvalidState)
            return progress;
        for (std::uint32_t channel = 0; channel < 2; ++channel)
            std::copy_n(scratch.converted[channel].samples.begin(), progress.produced, scratch.output[channel].samples.begin() + produced);
        AdvanceStream(progress.sourceAdvance, progress.produced);
        callback.buffered -= progress.consumed;
        for (std::uint32_t channel = 0; channel < conversion.channels; ++channel)
            std::move(scratch.raw[channel].samples.begin() + progress.consumed,
                      scratch.raw[channel].samples.begin() + progress.consumed + callback.buffered, scratch.raw[channel].samples.begin());
        return progress;
    }

}  // namespace Horo::Audio
