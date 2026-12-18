#include "Horo/Cinematic/CompositeClipPlan.h"

#include "Horo/Cinematic/CinematicErrors.h"

#include <algorithm>
#include <utility>

namespace Horo::Cinematic {
    /** @copydoc CompositeClipPlan::Create */
    Result<CompositeClipPlan> CompositeClipPlan::Create(const SequenceAsset &root, SequenceCookTier tier,
                                                        std::span<const SequenceAsset> children,
                                                        std::span<const SequenceResolvedReference> media) {
        using Return = Result<CompositeClipPlan>;
        const auto cook = BuildSequenceGraphCookPlan(root, tier, children, media);
        if (cook.HasError())
            return Return::Failure(cook.ErrorValue());
        CompositeClipPlan plan(root.Data().durationFrames);
        if (auto expanded = plan.Expand(root, children, cook.Value().profile.limits, std::nullopt); expanded.HasError())
            return Return::Failure(expanded.ErrorValue());
        return Return::Success(std::move(plan));
    }

    /** @brief Every use of a child has an independent slot even if its asset and track identities coincide. */
    Result<void> CompositeClipPlan::Expand(const SequenceAsset &source, std::span<const SequenceAsset> children,
                                           const SequenceCookLimits &limits, std::optional<std::size_t> parent) {
        for (const auto &track : source.Data().tracks) {
            if (track.windows.empty())
                continue;
            const auto index = lanes_.size();
            if (index >= limits.maximumTracks || track.windows.size() > SequenceSchemaHardLimits::KeysPerTrack - windowCount_)
                return Result<void>::Failure(MakeError(CinematicErrors::SequenceCookTierExceeded));
            windowCount_ += track.windows.size();
            const auto &ref = track.references.front();
            lanes_.push_back({parent, track.id, ref, track.windows});
            if (ref.kind != SequenceReferenceKind::SubSequence)
                continue;
            const auto child = std::ranges::find_if(children, [&](const auto &asset) {
                return asset.Data().asset == ref.asset;
            });
            if (child == children.end())
                return Result<void>::Failure(MakeError(CinematicErrors::SequenceReferenceMissing));
            if (auto expanded = Expand(*child, children, limits, index); expanded.HasError())
                return expanded;
        }
        return Result<void>::Success();
    }

    /** @copydoc CompositeClipPlan::Sample */
    Result<void> CompositeClipPlan::Sample(std::uint64_t frame, std::span<CompositeClipSlot> output) const {
        if (frame >= duration_)
            return Result<void>::Failure(MakeError(CinematicErrors::SequenceSchemaMalformed));
        if (output.size() < Size())
            return Result<void>::Failure(MakeError(CinematicErrors::SequenceSchemaLimitExceeded));
        for (std::size_t i = 0; i < Size(); ++i) {
            const auto &lane = lanes_[i];
            output[i] = {lane.parent, std::nullopt};
            if (lane.parent && !output[*lane.parent].sample)
                continue;
            const auto time = lane.parent ? output[*lane.parent].sample->frame : frame;
            const auto upper = std::ranges::upper_bound(lane.windows, time, {}, &SubSequenceWindow::firstFrame);
            if (upper == lane.windows.begin())
                continue;
            const auto &window = *(upper - 1);
            if (time - window.firstFrame < window.duration)
                output[i].sample = SequenceClipSample{lane.track, lane.reference, window.Sample(time).Value(), window.audio};
        }
        return Result<void>::Success();
    }
}  // namespace Horo::Cinematic
