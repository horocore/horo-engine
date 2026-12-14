#include "Horo/Audio/AudioMusicPlaylist.h"

#include "Horo/Audio/AudioErrors.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <new>
#include <utility>
#include <vector>

namespace Horo::Audio {
    namespace {
        using Status = AudioMusicPlaybackStatus;
        using Playback = AudioMusicPlaybackState;

        /** @brief Validated 32-bit region length and pass count fit exactly in a 64-bit cursor. */
        std::uint64_t Duration(const AudioMusicSection &section) noexcept {
            return static_cast<std::uint64_t>(section.end - section.begin) * section.passes;
        }

        /** @brief An incoming overlap must leave at least one frame and cannot intersect the next outgoing overlap. */
        bool ValidSections(const std::span<const AudioMusicSection> sections) noexcept {
            if (sections.empty() || sections.size() > MaximumAudioMusicSections || sections.back().crossfadeFrames != 0)
                return false;
            std::uint64_t incoming{};
            for (const auto &section : sections) {
                if (section.kind > AudioMusicSectionKind::Outro || section.begin >= section.end || !section.passes ||
                    (section.kind != AudioMusicSectionKind::Loop && section.passes != 1))
                    return false;
                const auto frames = Duration(section);
                if (incoming >= frames || incoming + section.crossfadeFrames > frames)
                    return false;
                incoming = section.crossfadeFrames;
            }
            return true;
        }

        /** @brief Only the sole consumer advances the stream between availability and consumption. */
        bool Read(const AudioStreamRenderPort &port, AudioSample *left, AudioSample *right, const std::uint32_t frames) noexcept {
            const std::array planes{left, right};
            const auto result = port.Render(planes, frames);
            return !result.stopped && result.availableFrames == frames;
        }
    }  // namespace

    /** @brief Stable scratch and exclusive ports. Declaration order releases ports before the service. */
    struct AudioMusicPlaylist::State final {
        /** @brief One immutable region and its sole consumer pin. */
        struct Entry final {
            AudioMusicSection section;
            AudioStreamRenderPort port;
        };

        std::shared_ptr<AudioStreamingService> service;
        std::vector<Entry> entries;
        AudioMusicTimeline timeline;
        AudioChannelLayout stereo{MakeAudioSpeakerLayout(AudioSpeakerPreset::Stereo)};
        AudioMusicCursor cursor;
        Playback playback{Playback::Ready};
        bool reported{};
        alignas(64) std::array<AudioSample, MaximumAudioCallbackFrames> left{};
        alignas(64) std::array<AudioSample, MaximumAudioCallbackFrames> right{};
        std::array<AudioSample *, 2> planes{left.data(), right.data()};
        alignas(64) std::array<AudioSample, 256> incomingLeft{};
        alignas(64) std::array<AudioSample, 256> incomingRight{};

        /** @brief Validate actual admitted media and pin each stream before requesting any worker seeks. */
        Result<void> Prepare(const std::span<const AudioMusicSection> sections) {
            entries.reserve(sections.size());
            for (const auto &section : sections) {
                const auto facts = service->DecoderSpec(section.stream);
                if (facts.HasError())
                    return Result<void>::Failure(facts.ErrorValue());
                const auto &spec = facts.Value();
                if (!spec.seekable || spec.outputFormat.sampleRate != timeline.sampleRate || spec.outputFormat.layout != stereo)
                    return Result<void>::Failure(MakeError(AudioErrors::OperationUnsupported));
                if (section.end > spec.frameCount)
                    return Result<void>::Failure(MakeError(AudioErrors::PlaybackRequestInvalid));
                auto port = service->RetainedRenderPort(section.stream);
                if (port.HasError())
                    return Result<void>::Failure(port.ErrorValue());
                if (port.Value().IsStopped() || !port.Value().PositionReady())
                    return Result<void>::Failure(MakeError(AudioErrors::VoiceAdmissionClosed));
                entries.push_back({section, std::move(port).Value()});
            }
            if (Seek({}) != Status::Ok)
                return Result<void>::Failure(MakeError(AudioErrors::VoiceAdmissionClosed));
            return Result<void>::Success();
        }

        /** @brief Close fill admission without releasing any worker or callback storage. */
        void End(const Playback state) noexcept {
            playback = state;
            for (auto &entry : entries)
                entry.port.SuspendFills(true);
        }

        /** @brief Each retained stream belongs to the same transport, including paused and pending sections. */
        bool HasStoppedStream() const noexcept {
            return std::ranges::any_of(entries, [](const Entry &entry) {
                return entry.port.IsStopped();
            });
        }

        /** @brief Position both sides of any overlap and rewind later sections for backwards seeks. */
        Status Seek(const AudioMusicCursor target) noexcept {
            if (target.section >= entries.size() || target.frame >= Duration(entries[target.section].section))
                return Status::Invalid;
            if (HasStoppedStream()) {
                End(Playback::Cancelled);
                return Status::Cancelled;
            }
            for (const auto &entry : entries) {
                if (!entry.port.PositionReady())
                    return Status::Busy;
            }
            const auto &active = entries[target.section].section;
            const auto fadeStart = Duration(active) - active.crossfadeFrames;
            const auto overlap = target.frame > fadeStart ? target.frame - fadeStart : 0;
            for (std::size_t index = 0; index < entries.size(); ++index) {
                auto &[section, port] = entries[index];
                port.SuspendFills(index < target.section);
                if (index < target.section)
                    continue;
                std::uint64_t frame{};
                if (index == target.section)
                    frame = target.frame;
                else if (index == target.section + 1)
                    frame = overlap;
                const auto source = section.begin + frame % (section.end - section.begin);
                const auto loop = section.passes > 1 ? AudioVoiceLoop{true, section.begin, section.end} : AudioVoiceLoop{};
                if (!port.RequestPosition(source, loop)) {
                    End(Playback::Cancelled);
                    return Status::Cancelled;
                }
            }
            cursor = target;
            return Status::Ok;
        }

        /** @brief Advance only on PCM actually consumed. A completed overlap already owns the incoming prefix. */
        void Advance(const AudioMusicSection &section, const std::uint32_t frames) noexcept {
            cursor.frame += frames;
            if (cursor.frame < Duration(section))
                return;
            entries[cursor.section].port.SuspendFills(true);
            if (cursor.section + 1 == entries.size()) {
                playback = Playback::Finished;
                return;
            }
            cursor = {cursor.section + 1, section.crossfadeFrames};
        }

        /** @brief Mix by absolute overlap position, independent of how callback blocks partition the fade. */
        void Blend(const std::uint32_t offset, const std::uint32_t frames, const std::uint64_t fadeStart,
                   const std::uint32_t length) noexcept {
            for (std::uint32_t index = 0; index < frames; ++index) {
                const auto gain = static_cast<float>(cursor.frame - fadeStart + index + 1) / static_cast<float>(length);
                left[offset + index] = std::lerp(left[offset + index], incomingLeft[index], gain);
                right[offset + index] = std::lerp(right[offset + index], incomingRight[index], gain);
            }
        }

        /** @brief Consume one positive chunk up to the nearest section, overlap, media or output boundary. */
        Status RenderChunk(std::uint32_t &produced, const std::uint32_t requested) noexcept {
            auto &[section, port] = entries[cursor.section];
            const auto end = Duration(section);
            const auto fadeStart = end - section.crossfadeFrames;
            const bool fading = cursor.frame >= fadeStart;
            const auto *incoming = fading ? &entries[cursor.section + 1].port : nullptr;
            if (port.IsStopped() || (incoming && incoming->IsStopped()))
                return Status::Cancelled;
            const auto remaining = (fading ? end : fadeStart) - cursor.frame;
            auto count = static_cast<std::uint32_t>(std::min<std::uint64_t>(remaining, requested - produced));
            count = std::min(count, port.AvailableFrames());
            if (incoming)
                count = std::min({count, incoming->AvailableFrames(), static_cast<std::uint32_t>(incomingLeft.size())});
            if (count == 0)
                return Status::Waiting;
            if (!Read(port, left.data() + produced, right.data() + produced, count))
                return Status::Cancelled;
            if (incoming) {
                if (!Read(*incoming, incomingLeft.data(), incomingRight.data(), count))
                    return Status::Cancelled;
                Blend(produced, count, fadeStart, section.crossfadeFrames);
            }
            produced += count;
            Advance(section, count);
            return Status::Ok;
        }
    };

    /** @copydoc AudioMusicPlaylist::Create */
    Result<AudioMusicPlaylist> AudioMusicPlaylist::Create(std::shared_ptr<AudioStreamingService> service,
                                                          const AudioMusicTimeline &timeline,
                                                          const std::span<const AudioMusicSection> sections) {
        if (!service || !timeline.IsValid() || !ValidSections(sections))
            return Result<AudioMusicPlaylist>::Failure(MakeError(AudioErrors::PlaybackRequestInvalid));
        try {
            auto state = std::make_unique<State>();
            state->service = std::move(service);
            state->timeline = timeline;
            if (const auto prepared = state->Prepare(sections); prepared.HasError())
                return Result<AudioMusicPlaylist>::Failure(prepared.ErrorValue());
            return Result<AudioMusicPlaylist>::Success(AudioMusicPlaylist{std::move(state)});
        } catch (const std::bad_alloc &) {
            return Result<AudioMusicPlaylist>::Failure(MakeError(AudioErrors::MemoryAllocationFailed));
        }
    }

    /** @copydoc AudioMusicPlaylist::AudioMusicPlaylist */
    AudioMusicPlaylist::AudioMusicPlaylist(std::unique_ptr<State> state) noexcept : state_(std::move(state)) {}

    /** @copydoc AudioMusicPlaylist::AudioMusicPlaylist */
    AudioMusicPlaylist::AudioMusicPlaylist(AudioMusicPlaylist &&other) noexcept = default;
    /** @copydoc AudioMusicPlaylist::~AudioMusicPlaylist */
    AudioMusicPlaylist::~AudioMusicPlaylist() = default;

    /** @copydoc AudioMusicPlaylist::Apply */
    AudioMusicPlaybackStatus AudioMusicPlaylist::Apply(const AudioMusicTimeline &timeline, const AudioMusicOperation operation,
                                                       const AudioMusicCursor target) noexcept {
        if (!state_ || timeline != state_->timeline)
            return Status::Stale;
        auto &playback = state_->playback;
        using enum AudioMusicOperation;
        if (playback >= Playback::Finished || operation > Stop || (operation != Seek && target != AudioMusicCursor{}))
            return Status::Invalid;
        if (operation == Seek)
            return state_->Seek(target);
        if (state_->HasStoppedStream()) {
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

    /** @copydoc AudioMusicPlaylist::Render */
    AudioMusicRenderResult AudioMusicPlaylist::Render(const std::uint32_t frames) noexcept {
        if (!state_ || frames == 0 || frames > MaximumAudioCallbackFrames)
            return {};
        auto &state = *state_;
        std::uint32_t produced{};
        auto status = Status::Ok;
        if (state.playback < Playback::Finished && state.HasStoppedStream())
            status = Status::Cancelled;
        while (state.playback == Playback::Playing && status == Status::Ok && produced < frames)
            status = state.RenderChunk(produced, frames);
        if (status == Status::Cancelled)
            state.End(Playback::Cancelled);
        for (auto *plane : state.planes)
            std::fill(plane + produced, plane + frames, 0.0F);
        const bool terminal = state.playback >= Playback::Finished && !state.reported;
        state.reported = state.reported || terminal;
        return {{ViewAudioChannelLayout(state.stereo), state.timeline.sampleRate, state.planes, frames, frames},
                status,
                state.playback,
                state.cursor,
                produced,
                terminal};
    }
}  // namespace Horo::Audio
