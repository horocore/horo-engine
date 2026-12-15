#include "Horo/Cinematic/CinematicErrors.h"
#include "Horo/Editor/SequenceDocument.h"

#include <algorithm>
#include <utility>

namespace Horo::Editor {
    namespace {
        using namespace Cinematic;

        Result<void> ChangeKey(SequenceAssetData &data, const SequenceTimelineState &edit) {
            const auto track = std::ranges::find_if(data.tracks, [&](const auto &item) {
                return item.id.stableValue == edit.selectedTrack && item.type == SequenceTrackType::Property;
            });
            if (track == data.tracks.end() || edit.playhead >= data.durationFrames || !std::in_range<CurveTime>(edit.playhead) ||
                (track->keys.empty() && track->keyframeCount != 0))
                return Result<void>::Failure(MakeError(CinematicErrors::CurveMalformed));
            auto &keys = track->keys;
            const auto time = static_cast<CurveTime>(edit.playhead);
            auto key = std::ranges::lower_bound(keys, time, {}, &ScalarCurveKey::time);
            if (edit.edit == SequenceEdit::SetKey) {
                ScalarCurveKey replacement{time,
                                           edit.value,
                                           edit.cubic ? CurveInterpolation::CubicBezier : CurveInterpolation::Linear,
                                           {0, edit.incoming},
                                           {0, edit.outgoing}};
                if (key != keys.end() && key->time == time)
                    *key = replacement;
                else if (keys.size() < MaximumScalarCurveKeys)
                    keys.insert(key, replacement);
                else
                    return Result<void>::Failure(MakeError(CinematicErrors::CurveLimitExceeded));
            } else if (edit.edit == SequenceEdit::DeleteKey && key != keys.end() && key->time == time) {
                keys.erase(key);
            } else if (edit.edit == SequenceEdit::MoveKey && std::in_range<CurveTime>(edit.selectedFrame)) {
                if (key != keys.end() && key->time == time)
                    return Result<void>::Failure(MakeError(CinematicErrors::SequenceSchemaDuplicate));
                const auto old = std::ranges::find(keys, static_cast<CurveTime>(edit.selectedFrame), &ScalarCurveKey::time);
                if (old == keys.end())
                    return Result<void>::Failure(MakeError(CinematicErrors::CurveMalformed));
                auto moved = *old;
                moved.time = time;
                keys.erase(old);
                keys.insert(std::ranges::lower_bound(keys, time, {}, &ScalarCurveKey::time), moved);
            } else {
                return Result<void>::Failure(MakeError(CinematicErrors::CurveMalformed));
            }
            track->keyframeCount = static_cast<std::uint32_t>(keys.size());
            return Result<void>::Success();
        }

        std::size_t RetainedBytes(const SequenceDocument &document) {
            const auto &data = document.asset.Data();
            auto bytes = sizeof(document) + data.name.capacity() + data.tracks.capacity() * sizeof(SequenceTrackSchema);
            for (const auto &track : data.tracks)
                bytes += track.keys.capacity() * sizeof(ScalarCurveKey) + track.references.capacity() * sizeof(SequenceAssetReference);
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
        auto asset = SequenceAsset::Create(std::move(data));
        if (asset.HasError())
            return Return::Failure(asset.ErrorValue());
        auto next =
            std::make_shared<const SequenceDocument>(SequenceDocument{source->identity, std::move(asset).Value(), source->revision});
        constexpr std::size_t capacity = 32;
        constexpr std::size_t budget = 32 * 1024 * 1024;
        if (RetainedBytes(*source) + RetainedBytes(*next) > budget)
            return Return::Failure(MakeError(CinematicErrors::CurveLimitExceeded));
        history_.reserve(capacity + 1);
        if (history_.empty())
            history_.push_back(source);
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
