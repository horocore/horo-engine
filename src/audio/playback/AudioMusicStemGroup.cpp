#include "Horo/Audio/AudioMusicStemGroup.h"

#include "Horo/Audio/AudioErrors.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <new>
#include <utility>
#include <vector>

namespace Horo::Audio {
    namespace {
        using Playback = AudioMusicPlaybackState;
        using Status = AudioMusicPlaybackStatus;

        /** @brief Validate the full gain range before changing any stream state. */
        bool ValidGain(const float gain) noexcept {
            return std::isfinite(gain) && gain >= 0.0F && gain <= 1.0F;
        }

        /** @brief Preserve mixer headroom while preventing overflow when narrowing the double accumulator. */
        AudioSample Narrow(const double sum) noexcept {
            constexpr double limit = std::numeric_limits<AudioSample>::max();
            const auto sample = static_cast<AudioSample>(std::clamp(sum, -limit, limit));
            return std::isnormal(sample) ? sample : 0.0F;
        }
    }  // namespace

    /** @brief Exclusive callback state. Destroy retained ports before releasing the streaming service. */
    struct AudioMusicStemGroup::State final {
        /** @brief One prepared region, its exclusive consumer and current realization mode. */
        struct Layer final {
            AudioMusicStem stem;
            AudioStreamRenderPort port;
            bool virtualized{};

            /** @brief Position the worker within this stem's own trim, retaining the shared phase. */
            bool Position(const std::uint32_t phase) noexcept {
                port.SuspendFills(false);
                return port.RequestPosition(stem.begin + phase, {true, stem.begin, stem.end});
            }
        };

        std::shared_ptr<AudioStreamingService> service;
        std::vector<Layer> layers;
        AudioMusicTimeline timeline;
        AudioChannelLayout stereo{MakeAudioSpeakerLayout(AudioSpeakerPreset::Stereo)};
        std::uint32_t loopLength{};
        std::uint64_t cursor{};
        Playback playback{Playback::Ready};
        bool reported{};
        alignas(64) std::array<AudioSample, MaximumAudioCallbackFrames> left{};
        alignas(64) std::array<AudioSample, MaximumAudioCallbackFrames> right{};
        std::array<AudioSample *, 2> planes{left.data(), right.data()};
        static constexpr std::uint32_t Chunk = 256;
        alignas(64) std::array<AudioSample, Chunk> inputLeft{};
        alignas(64) std::array<AudioSample, Chunk> inputRight{};
        std::array<double, Chunk> sumLeft{};
        std::array<double, Chunk> sumRight{};

        /** @brief Validate and retain every decoder before allowing the first worker reposition. */
        Result<void> Prepare(const std::span<const AudioMusicStem> stems) {
            layers.reserve(stems.size());
            if (stems.front().begin >= stems.front().end)
                return Result<void>::Failure(MakeError(AudioErrors::PlaybackRequestInvalid));
            loopLength = stems.front().end - stems.front().begin;
            for (const auto &stem : stems) {
                if (stem.begin >= stem.end || stem.end - stem.begin != loopLength || !ValidGain(stem.gain))
                    return Result<void>::Failure(MakeError(AudioErrors::PlaybackRequestInvalid));
                const auto facts = service->DecoderSpec(stem.stream);
                if (facts.HasError())
                    return Result<void>::Failure(facts.ErrorValue());
                const auto &spec = facts.Value();
                if (!spec.seekable || spec.outputFormat.sampleRate != timeline.sampleRate || spec.outputFormat.layout != stereo)
                    return Result<void>::Failure(MakeError(AudioErrors::OperationUnsupported));
                if (stem.end > spec.frameCount)
                    return Result<void>::Failure(MakeError(AudioErrors::PlaybackRequestInvalid));
                const auto snapshot = service->Snapshot(stem.stream);
                if (snapshot.HasError())
                    return Result<void>::Failure(snapshot.ErrorValue());
                if (snapshot.Value().failed || snapshot.Value().cancelled || snapshot.Value().stopped)
                    return Result<void>::Failure(MakeError(AudioErrors::VoiceAdmissionClosed));
                auto port = service->RetainedRenderPort(stem.stream);
                if (port.HasError())
                    return Result<void>::Failure(port.ErrorValue());
                layers.push_back({stem, std::move(port).Value()});
            }
            if (Seek(0) != Status::Ok)
                return Result<void>::Failure(MakeError(AudioErrors::VoiceAdmissionClosed));
            return Result<void>::Success();
        }

        /** @brief Stop further preparation while keeping every pin until detached destruction. */
        void End(const Playback terminal) noexcept {
            playback = terminal;
            for (auto &layer : layers)
                layer.port.SuspendFills(true);
        }

        /** @brief Every retained layer remains required during a pause, virtualization or worker seek. */
        bool HasStoppedLayer() const noexcept {
            return std::ranges::any_of(layers, [](const Layer &layer) {
                return layer.port.IsStopped();
            });
        }

        /** @brief Check all ports before submitting any work. Virtual layers rejoin at the current cursor on realization. */
        Status Seek(const std::uint32_t phase) noexcept {
            if (phase >= loopLength)
                return Status::Invalid;
            if (HasStoppedLayer())
                return Status::Cancelled;
            for (const auto &layer : layers) {
                if (!layer.port.PositionReady())
                    return Status::Busy;
            }
            for (auto &layer : layers)
                if (!layer.virtualized && !layer.Position(phase))
                    return Status::Cancelled;
            cursor = phase;
            return Status::Ok;
        }

        /** @brief Read only after every physical layer has published this exact prefix. */
        bool Mix(const std::uint32_t offset, const std::uint32_t frames) noexcept {
            std::fill_n(sumLeft.begin(), frames, 0.0);
            std::fill_n(sumRight.begin(), frames, 0.0);
            const std::array inputs{inputLeft.data(), inputRight.data()};
            for (const auto &layer : layers) {
                if (layer.virtualized)
                    continue;
                const auto result = layer.port.Render(inputs, frames);
                if (result.stopped || result.availableFrames != frames)
                    return false;
                const double gain = layer.stem.gain;
                for (std::uint32_t index = 0; index < frames; ++index) {
                    sumLeft[index] += inputLeft[index] * gain;
                    sumRight[index] += inputRight[index] * gain;
                }
            }
            for (std::uint32_t index = 0; index < frames; ++index) {
                left[offset + index] = Narrow(sumLeft[index]);
                right[offset + index] = Narrow(sumRight[index]);
            }
            return true;
        }

        /** @brief One preflight bounds the entire quantum. Worker publications during mixing wait for the next callback. */
        Status Process(const std::uint32_t frames, std::uint32_t &produced) noexcept {
            if (playback >= Playback::Finished)
                return Status::Ok;
            auto common = frames;
            for (const auto &layer : layers) {
                if (layer.port.IsStopped())
                    return Status::Cancelled;
                if (!layer.virtualized)
                    common = std::min(common, layer.port.AvailableFrames());
            }
            if (playback != Playback::Playing)
                return Status::Ok;
            while (produced < common) {
                const auto count = std::min(Chunk, common - produced);
                if (!Mix(produced, count))
                    return Status::Cancelled;
                produced += count;
                cursor += count;
            }
            return produced == frames ? Status::Ok : Status::Waiting;
        }
    };

    /** @copydoc AudioMusicStemGroup::Create */
    Result<AudioMusicStemGroup> AudioMusicStemGroup::Create(std::shared_ptr<AudioStreamingService> service,
                                                            const AudioMusicTimeline &timeline,
                                                            const std::span<const AudioMusicStem> stems) {
        using Output = Result<AudioMusicStemGroup>;
        if (!service || !timeline.IsValid() || stems.empty() || stems.size() > MaximumAudioMusicStems)
            return Output::Failure(MakeError(AudioErrors::PlaybackRequestInvalid));
        try {
            auto state = std::make_unique<State>();
            state->service = std::move(service);
            state->timeline = timeline;
            if (const auto prepared = state->Prepare(stems); prepared.HasError())
                return Output::Failure(prepared.ErrorValue());
            return Output::Success(AudioMusicStemGroup{std::move(state)});
        } catch (const std::bad_alloc &) {
            return Output::Failure(MakeError(AudioErrors::MemoryAllocationFailed));
        }
    }

    /** @copydoc AudioMusicStemGroup::AudioMusicStemGroup */
    AudioMusicStemGroup::AudioMusicStemGroup(std::unique_ptr<State> state) noexcept : state_(std::move(state)) {}

    /** @copydoc AudioMusicStemGroup::AudioMusicStemGroup */
    AudioMusicStemGroup::AudioMusicStemGroup(AudioMusicStemGroup &&other) noexcept = default;
    /** @copydoc AudioMusicStemGroup::~AudioMusicStemGroup */
    AudioMusicStemGroup::~AudioMusicStemGroup() = default;

    /** @copydoc AudioMusicStemGroup::Apply */
    AudioMusicPlaybackStatus AudioMusicStemGroup::Apply(const AudioMusicTimeline &timeline, const AudioMusicOperation operation,
                                                        const std::uint32_t phase) noexcept {
        if (!state_ || timeline != state_->timeline)
            return Status::Stale;
        using enum AudioMusicOperation;
        auto &playback = state_->playback;
        if (playback >= Playback::Finished || operation > Stop || (operation != Seek && phase != 0))
            return Status::Invalid;
        if (operation == Seek) {
            const auto status = state_->Seek(phase);
            if (status == Status::Cancelled)
                state_->End(Playback::Cancelled);
            return status;
        }
        if (state_->HasStoppedLayer()) {
            state_->End(Playback::Cancelled);
            return Status::Cancelled;
        }
        if (operation == Stop)
            state_->End(Playback::Stopped);
        else if ((operation == Start && playback == Playback::Ready) || (operation == Resume && playback == Playback::Paused))
            playback = Playback::Playing;
        else if (operation == Pause && playback == Playback::Playing)
            playback = Playback::Paused;
        else
            return Status::Invalid;
        return Status::Ok;
    }

    /** @copydoc AudioMusicStemGroup::SetStem */
    AudioMusicPlaybackStatus AudioMusicStemGroup::SetStem(const AudioMusicTimeline &timeline, const AudioStreamHandle stream,
                                                          const float gain, const bool virtualized) noexcept {
        if (!state_ || timeline != state_->timeline)
            return Status::Stale;
        if (state_->playback >= Playback::Finished || !ValidGain(gain))
            return Status::Invalid;
        for (auto &layer : state_->layers) {
            if (layer.stem.stream != stream)
                continue;
            if (state_->HasStoppedLayer()) {
                state_->End(Playback::Cancelled);
                return Status::Cancelled;
            }
            if (layer.virtualized != virtualized) {
                if (!layer.port.PositionReady())
                    return Status::Busy;
                if (virtualized)
                    layer.port.SuspendFills(true);
                else if (!layer.Position(static_cast<std::uint32_t>(state_->cursor % state_->loopLength))) {
                    state_->End(Playback::Cancelled);
                    return Status::Cancelled;
                }
                layer.virtualized = virtualized;
            }
            layer.stem.gain = gain;
            return Status::Ok;
        }
        return Status::Stale;
    }

    /** @copydoc AudioMusicStemGroup::Render */
    AudioMusicRenderResult AudioMusicStemGroup::Render(const std::uint32_t frames) noexcept {
        if (!state_ || frames == 0 || frames > MaximumAudioCallbackFrames ||
            state_->cursor > std::numeric_limits<std::uint64_t>::max() - frames)
            return {};
        auto &state = *state_;
        std::uint32_t produced{};
        const auto status = state.Process(frames, produced);
        if (status == Status::Cancelled)
            state.End(Playback::Cancelled);
        for (auto *plane : state.planes)
            std::fill(plane + produced, plane + frames, 0.0F);
        const bool terminal = state.playback >= Playback::Finished && !state.reported;
        state.reported = state.reported || terminal;
        return {{ViewAudioChannelLayout(state.stereo), state.timeline.sampleRate, state.planes, frames, frames},
                status,
                state.playback,
                {0, state.cursor},
                produced,
                terminal};
    }
}  // namespace Horo::Audio
