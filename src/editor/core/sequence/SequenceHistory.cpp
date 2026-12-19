#include "Horo/Cinematic/CinematicErrors.h"
#include "Horo/Editor/SequenceDocument.h"
#include "Horo/Editor/SequenceTimelineModel.h"

#include <algorithm>
#include <utility>

namespace Horo::Editor {
    namespace {
        using namespace Cinematic;

        /** @brief Choose the lowest unused stable track identity. */
        Result<void> AddTrack(SequenceAssetData &data, SequenceTrackType type) {
            if (data.tracks.size() >= SequenceSchemaHardLimits::Tracks)
                return Result<void>::Failure(MakeError(CinematicErrors::CurveLimitExceeded));
            std::uint64_t id = 1;
            while (std::ranges::any_of(data.tracks, [id](const auto &item) {
                return item.id.stableValue == id;
            }))
                ++id;
            data.tracks.push_back({{id, 1}, type, 0, {}, {}});
            return Result<void>::Success();
        }

        /** @brief Author one hard cut. Never replace a legacy lane whose positions are unknown. */
        Result<void> ChangeCamera(SequenceAssetData &data, const SequenceTimelineState &edit) {
            const auto index = CameraLaneIndex(data.tracks);
            if (index == data.tracks.size()) {
                if (edit.edit == SequenceEdit::DeleteCamera)
                    return Result<void>::Failure(MakeError(CinematicErrors::SequenceSchemaMalformed));
                if (const auto added = AddTrack(data, SequenceTrackType::CameraCut); added.HasError())
                    return added;
            }
            auto &lane = data.tracks[index];
            if (lane.cuts.size() != lane.keyframeCount || edit.playhead >= data.durationFrames)
                return Result<void>::Failure(MakeError(CinematicErrors::SequenceSchemaMalformed));
            auto at = std::ranges::lower_bound(lane.cuts, edit.playhead, {}, &SequenceCameraKey::frame);
            const bool exists = at != lane.cuts.end() && at->frame == edit.playhead;
            if (edit.edit == SequenceEdit::DeleteCamera) {
                if (!exists)
                    return Result<void>::Failure(MakeError(CinematicErrors::SequenceSchemaMalformed));
                lane.cuts.erase(at);
            } else if (exists) {
                at->object = edit.cameraObject;
            } else {
                lane.cuts.insert(at, {edit.playhead, edit.cameraObject});
            }
            lane.keyframeCount = static_cast<std::uint32_t>(lane.cuts.size());
            return Result<void>::Success();
        }

        /** @brief A live sample and Compact value edit both leave existing interpolation and handles intact. */
        Result<void> WriteKey(std::vector<ScalarCurveKey> &keys, std::vector<ScalarCurveKey>::iterator key, CurveTime time,
                              const SequenceTimelineState &edit) {
            if (edit.compact && (edit.interpolation != CurveInterpolation::Linear || edit.edit == SequenceEdit::RecordKey))
                return Result<void>::Failure(MakeError(CinematicErrors::SequenceCookTierExceeded));
            ScalarCurveKey replacement{time, edit.value, edit.interpolation};
            if (!edit.compact) {
                replacement.tangentIn = {edit.incomingFrames, edit.incoming};
                replacement.tangentOut = {edit.outgoingFrames, edit.outgoing};
            }
            if (key != keys.end() && key->time == time) {
                if (edit.edit == SequenceEdit::RecordKey || edit.compact)
                    key->value = edit.value;
                else
                    *key = replacement;
            } else if (keys.size() < MaximumScalarCurveKeys)
                keys.insert(key, replacement);
            else
                return Result<void>::Failure(MakeError(CinematicErrors::CurveLimitExceeded));
            return Result<void>::Success();
        }

        /** @brief Move the complete key, including its handles, shifting only keys crossed by the gesture. */
        Result<void> MoveKey(std::vector<ScalarCurveKey> &keys, std::vector<ScalarCurveKey>::iterator destination, CurveTime time,
                             std::uint64_t selectedFrame) {
            if (!std::in_range<CurveTime>(selectedFrame))
                return Result<void>::Failure(MakeError(CinematicErrors::CurveMalformed));
            if (destination != keys.end() && destination->time == time)
                return Result<void>::Failure(MakeError(CinematicErrors::SequenceSchemaDuplicate));
            const auto sourceTime = static_cast<CurveTime>(selectedFrame);
            const auto source = std::ranges::lower_bound(keys, sourceTime, {}, &ScalarCurveKey::time);
            if (source == keys.end() || source->time != sourceTime)
                return Result<void>::Failure(MakeError(CinematicErrors::CurveMalformed));
            source->time = time;
            if (source < destination)
                std::rotate(source, source + 1, destination);
            else
                std::rotate(destination, source, source + 1);
            return Result<void>::Success();
        }

        /** @brief Apply one edit to a validated scalar lane. */
        Result<void> EditScalarKeys(std::vector<ScalarCurveKey> &keys, const SequenceTimelineState &edit) {
            const auto time = static_cast<CurveTime>(edit.playhead);
            const auto key = std::ranges::lower_bound(keys, time, {}, &ScalarCurveKey::time);
            switch (edit.edit) {
                case SequenceEdit::SetKey:
                case SequenceEdit::RecordKey:
                    return WriteKey(keys, key, time, edit);
                case SequenceEdit::MoveKey:
                    return MoveKey(keys, key, time, edit.selectedFrame);
                case SequenceEdit::DeleteKey:
                    if (key != keys.end() && key->time == time) {
                        keys.erase(key);
                        return Result<void>::Success();
                    }
                    break;
                default:
                    break;
            }
            return Result<void>::Failure(MakeError(CinematicErrors::CurveMalformed));
        }

        /** @brief Edit only explicit property data. Legacy count-only lanes remain intact. */
        Result<void> ChangeKey(SequenceAssetData &data, const SequenceTimelineState &edit) {
            if (edit.edit == SequenceEdit::AddProperty)
                return AddTrack(data, SequenceTrackType::Property);
            if (edit.edit == SequenceEdit::SetCamera || edit.edit == SequenceEdit::DeleteCamera)
                return ChangeCamera(data, edit);
            const auto track = std::ranges::find_if(data.tracks, [&](const auto &item) {
                return item.id.stableValue == edit.selectedTrack && (item.type == SequenceTrackType::Property || item.binding.object);
            });
            if (track == data.tracks.end() || edit.playhead >= data.durationFrames || !std::in_range<CurveTime>(edit.playhead) ||
                (track->keys.empty() && track->keyframeCount != 0))
                return Result<void>::Failure(MakeError(CinematicErrors::CurveMalformed));
            if (auto changed = EditScalarKeys(track->keys, edit); changed.HasError())
                return changed;
            track->keyframeCount = static_cast<std::uint32_t>(track->keys.size());
            return Result<void>::Success();
        }

        std::size_t RetainedBytes(const SequenceDocument &document) {
            const auto &data = document.asset.Data();
            auto bytes = sizeof(document) + data.name.capacity() + data.tracks.capacity() * sizeof(SequenceTrackSchema);
            for (const auto &track : data.tracks)
                bytes += track.cuts.capacity() * sizeof(SequenceCameraKey) + track.windows.capacity() * sizeof(SubSequenceWindow) +
                         track.keys.capacity() * sizeof(ScalarCurveKey) + track.references.capacity() * sizeof(SequenceAssetReference);
            return bytes;
        }
    }  // namespace

    /** @copydoc SequenceHistory::Apply */
    Result<SequenceHistory::Snapshot> SequenceHistory::Apply(const Snapshot &source, std::span<const SequenceTimelineState> edits) {
        using Return = Result<Snapshot>;
        if (!source || edits.empty() || edits.size() > 1024 || (!history_.empty() && history_[cursor_] != source))
            return Return::Failure(MakeError(CinematicErrors::CurveMalformed));
        auto data = source->asset.Data();
        for (const auto &edit : edits) {
            if (auto result = ChangeKey(data, edit); result.HasError())
                return Return::Failure(result.ErrorValue());
        }
        return Publish(source, std::move(data), edits.size() == 1 && edits.front().edit == SequenceEdit::RecordKey);
    }

    /** @copydoc SequenceHistory::Record */
    Result<SequenceHistory::Snapshot> SequenceHistory::Record(const Snapshot &source, const SequenceTimelineState &state,
                                                              std::span<const Sample> samples) {
        using Return = Result<Snapshot>;
        if (!source || !state.recording || state.compact || samples.empty() || samples.size() > SequenceSchemaHardLimits::Tracks ||
            (!history_.empty() && history_[cursor_] != source))
            return Return::Failure(MakeError(CinematicErrors::CurveMalformed));
        auto data = source->asset.Data();
        for (const auto &[binding, value] : samples) {
            if (!binding.object)
                return Return::Failure(MakeError(CinematicErrors::CurveMalformed));
            auto lane = std::ranges::find(data.tracks, binding, &SequenceTrackSchema::binding);
            if (lane == data.tracks.end()) {
                const auto type =
                    binding.channel == SequenceChannel::LightIntensity ? SequenceTrackType::Property : SequenceTrackType::Transform;
                if (auto added = AddTrack(data, type); added.HasError())
                    return Return::Failure(added.ErrorValue());
                lane = data.tracks.end() - 1;
                lane->binding = binding;
            }
            const SequenceTimelineState edit{.playhead = state.playhead,
                                             .selectedTrack = lane->id.stableValue,
                                             .value = value,
                                             .edit = SequenceEdit::RecordKey};
            if (auto changed = ChangeKey(data, edit); changed.HasError())
                return Return::Failure(changed.ErrorValue());
        }
        return Publish(source, std::move(data), true);
    }

    Result<SequenceHistory::Snapshot> SequenceHistory::Publish(const Snapshot &source, SequenceAssetData data, bool record) {
        using Return = Result<Snapshot>;
        auto asset = SequenceAsset::Create(std::move(data));
        if (asset.HasError())
            return Return::Failure(asset.ErrorValue());
        if (const auto encoded = SerializeSequenceAsset(asset.Value()); encoded.HasError())
            return Return::Failure(encoded.ErrorValue());
        auto next =
            std::make_shared<const SequenceDocument>(SequenceDocument{source->identity, std::move(asset).Value(), source->revision});
        return Commit(source, std::move(next), record);
    }

    /** @copydoc SequenceHistory::Reload */
    Result<SequenceHistory::Snapshot> SequenceHistory::Reload(const Snapshot &source, const std::filesystem::path &path) {
        using Return = Result<Snapshot>;
        if (!source || (!history_.empty() && history_[cursor_] != source))
            return Return::Failure(MakeError(CinematicErrors::CurveMalformed));
        auto loaded = SequenceDocument::Open(source->identity, path);
        if (loaded.HasError())
            return Return::Failure(loaded.ErrorValue());
        if (loaded.Value().asset.Data().asset != source->asset.Data().asset)
            return Return::Failure(MakeError(CinematicErrors::SequenceSchemaMalformed));
        auto result = Commit(source, std::make_shared<const SequenceDocument>(std::move(loaded).Value()), false);
        if (result.HasValue())
            MarkSaved(result.Value());
        return result;
    }

    /** @brief Store one bounded gesture. Recording replaces its last sample snapshot without losing the pre-recording state. */
    Result<SequenceHistory::Snapshot> SequenceHistory::Commit(const Snapshot &source, Snapshot next, bool record) {
        using Return = Result<Snapshot>;
        constexpr std::size_t capacity = 32;
        constexpr std::size_t budget = 32 * 1024 * 1024;
        const bool merge = record && recording_ && cursor_ > 0;
        const auto &previous = merge ? history_[cursor_ - 1] : source;
        if (RetainedBytes(*previous) + RetainedBytes(*next) > budget)
            return Return::Failure(MakeError(CinematicErrors::CurveLimitExceeded));
        history_.reserve(capacity + 1);
        if (history_.empty())
            history_.push_back(source);
        recording_ = record;
        if (merge)
            --cursor_;
        if (saved_ > cursor_)
            saved_ = std::dynamic_extent;
        history_.resize(cursor_ + 1);
        history_.push_back(next);
        std::size_t bytes{};
        for (const auto &item : history_)
            bytes += RetainedBytes(*item);
        while (history_.size() > capacity || bytes > budget) {
            bytes -= RetainedBytes(*history_.front());
            history_.erase(history_.begin());
            if (saved_ != std::dynamic_extent)
                saved_ = saved_ == 0 ? std::dynamic_extent : saved_ - 1;
        }
        cursor_ = history_.size() - 1;
        return Return::Success(std::move(next));
    }

    /** @copydoc SequenceHistory::Step */
    SequenceHistory::Snapshot SequenceHistory::Step(const Snapshot &current, const bool redo) {
        EndRecording();
        if (history_.empty() || history_[cursor_] != current || (redo ? cursor_ + 1 == history_.size() : cursor_ == 0))
            return current;
        const auto index = redo ? cursor_ + 1 : cursor_ - 1;
        auto &target = history_[index];
        if (target->revision != current->revision)
            target = std::make_shared<const SequenceDocument>(SequenceDocument{current->identity, target->asset, current->revision});
        cursor_ = index;
        return target;
    }
}  // namespace Horo::Editor
