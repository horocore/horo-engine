#include "Horo/Audio/AudioSaveAdapter.h"

#include "AudioSaveRecord.h"
#include "Horo/Runtime/Save/SaveErrors.h"

#include <algorithm>
#include <new>
#include <thread>
#include <utility>

namespace Horo::Audio {
    namespace {
        using namespace Runtime;
        using CaptureResult = Result<CanonicalCaptureDisposition>;

        bool MatchesBarrier(const AudioSaveSnapshot &audio, const RuntimeSaveCaptureProvenance &world) noexcept {
            return audio.epoch == world.epoch && audio.sceneIncarnation == world.sceneIncarnation &&
                   audio.sceneRevision == world.sceneRevision;
        }

        class AudioCapture final : public ICanonicalStateAdapter {
        public:
            AudioCapture(SaveParticipantId participant, SaveRecordId record, AudioSaveSource source)
                : participant_(std::move(participant)), record_(std::move(record)), source_(std::move(source)) {}

            CaptureResult Capture(const CanonicalCaptureContext &context, ICanonicalCaptureSink &sink) const override {
                if (owner_ != std::this_thread::get_id() || context.participant != participant_ ||
                    context.schemaVersion.Value() != AudioSaveVersion || context.scope != SaveParticipantScope::RuntimeScene)
                    return CaptureResult::Failure(MakeError(SaveErrors::CaptureRegistryStale));
                const auto &remaining = context.admission;
                const auto budget =
                    std::min({remaining.operationPayloadBytes, remaining.participantPayloadBytes, remaining.maximumCopiedRecordBytes});
                if (!budget || !remaining.operationRecords || !remaining.participantRecords || !remaining.operationSegments)
                    return CaptureResult::Failure(MakeError(SaveErrors::CaptureBudgetExceeded));
                const auto observed = source_();
                if (observed.HasError())
                    return CaptureResult::Failure(observed.ErrorValue());
                if (!MatchesBarrier(observed.Value(), context.provenance))
                    return CaptureResult::Failure(MakeError(SaveErrors::CaptureContextInvalid));
                const auto encoded = Detail::EncodeAudioSaveRecord(observed.Value().state);
                if (encoded.HasError())
                    return CaptureResult::Failure(encoded.ErrorValue());
                if (encoded.Value().Bytes().size() > budget)
                    return CaptureResult::Failure(MakeError(SaveErrors::CaptureBudgetExceeded));
                if (auto written = sink.WriteCopied(record_, encoded.Value().Bytes()); written.HasError())
                    return CaptureResult::Failure(written.ErrorValue());
                return CaptureResult::Success(CanonicalCaptureDisposition::Captured);
            }

        private:
            SaveParticipantId participant_;
            SaveRecordId record_;
            AudioSaveSource source_;
            std::thread::id owner_{std::this_thread::get_id()};
        };

        /** @brief Stable compaction preserves mixer application order and never touches uncounted slots. */
        template <class T, std::size_t N>
        std::size_t Filter(std::array<T, N> &rows, std::uint32_t &count, const IAudioSaveContent &content) {
            const auto admitted = std::span{rows}.first(count);
            const auto removed = std::ranges::remove_if(admitted, [&](const auto &row) {
                return !content.Available(row);
            });
            count -= static_cast<std::uint32_t>(removed.size());
            return removed.size();
        }

        template <class T> std::size_t Filter(std::optional<T> &item, const IAudioSaveContent &content) {
            if (!item || content.Available(*item))
                return 0;
            item.reset();
            return 1;
        }
    }  // namespace

    /** @copydoc BindAudioSaveCapture */
    Result<AudioSaveParticipant> BindAudioSaveCapture(Runtime::SaveParticipantId participant, Runtime::SaveRecordId record,
                                                      AudioSaveSource source) {
        using Binding = Result<AudioSaveParticipant>;
        if (!participant.IsValid() || !record.IsValid() || !source)
            return Binding::Failure(MakeError(Runtime::SaveErrors::ParticipantAdapterMissing));
        try {
            Runtime::CanonicalStateParticipantDescriptor descriptor{participant,
                                                                    Runtime::ParticipantSchemaVersion::Create(AudioSaveVersion).Value(),
                                                                    Runtime::SaveParticipantScope::RuntimeScene,
                                                                    Runtime::SaveParticipantRole::Capture,
                                                                    false,
                                                                    {Detail::MaximumAudioRecordBytes, 1, 1},
                                                                    {},
                                                                    {record}};
            if (const auto valid = Runtime::ValidateCanonicalStateParticipantDescriptor(descriptor); valid.HasError())
                return Binding::Failure(valid.ErrorValue());
            return Binding::Success({std::move(descriptor), std::make_shared<AudioCapture>(participant, record, std::move(source))});
        } catch (const std::bad_alloc &) {
            return Binding::Failure(MakeError(Runtime::SaveErrors::CaptureAllocationFailed));
        }
    }

    /** @copydoc PrepareAudioPlayback */
    Result<AudioPlaybackPlan> PrepareAudioPlayback(const AudioSaveState &logical, AudioRestoreOutput output, MissingAudioPolicy policy,
                                                   const IAudioSaveContent *content) {
        using Plan = Result<AudioPlaybackPlan>;
        if (ValidateAudioSaveState(logical) != AudioRestoreStatus::Ready || output > AudioRestoreOutput::Available ||
            policy > MissingAudioPolicy::SkipUnavailable)
            return Plan::Failure(MakeError(Runtime::SaveErrors::RestoreParticipantInvalid));
        if (output == AudioRestoreOutput::Deferred)
            return Plan::Success({});
        if (!content)
            return Plan::Failure(MakeError(Runtime::SaveErrors::RestoreContextInvalid));
        AudioPlaybackPlan plan{logical};
        auto &playback = *plan.playback;
        plan.skipped = Filter(playback.music, *content);
        plan.skipped += Filter(playback.dialogue, *content);
        plan.skipped += Filter(playback.ambience, playback.ambienceCount, *content);
        plan.skipped += Filter(playback.snapshots, playback.snapshotCount, *content);
        if (plan.skipped && policy == MissingAudioPolicy::Reject)
            return Plan::Failure(MakeError(Runtime::SaveErrors::RestoreParticipantInvalid, "Required audio content is unavailable."));
        return Plan::Success(std::move(plan));
    }
}  // namespace Horo::Audio
