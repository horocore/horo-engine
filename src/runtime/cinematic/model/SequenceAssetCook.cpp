#include "Horo/Cinematic/CinematicErrors.h"
#include "Horo/Cinematic/SequenceAsset.h"

#include <algorithm>
#include <format>
#include <limits>
#include <string>
#include <utility>

namespace Horo::Cinematic {
    namespace {
        template <typename T> [[nodiscard]] Result<T> Failed(const ErrorCodeDescriptor &descriptor, std::string message = {}) {
            return Result<T>::Failure(MakeError(descriptor, std::move(message)));
        }

        [[nodiscard]] const ErrorCodeDescriptor &ReferenceError(const SequenceReferenceAvailability availability) {
            using enum SequenceReferenceAvailability;
            switch (availability) {
                case Missing:
                    return CinematicErrors::SequenceReferenceMissing;
                case Moved:
                    return CinematicErrors::SequenceReferenceMoved;
                case Unloadable:
                    return CinematicErrors::SequenceReferenceUnloadable;
                case TypeMismatch:
                    return CinematicErrors::SequenceReferenceTypeMismatch;
                case Cycle:
                    return CinematicErrors::SequenceReferenceCycle;
                case Available:
                case Count:
                    break;
            }
            return CinematicErrors::SequenceSchemaMalformed;
        }

        [[nodiscard]] Result<const SequenceResolvedReference *> ResolveReference(
            const SequenceAssetReference &required, const std::span<const SequenceResolvedReference> resolved) {
            const SequenceResolvedReference *match{};
            for (const SequenceResolvedReference &candidate : resolved) {
                if (candidate.asset != required.asset)
                    continue;
                if (match != nullptr)
                    return Failed<const SequenceResolvedReference *>(CinematicErrors::SequenceSchemaDuplicate,
                                                                     std::format("Cook snapshot contains duplicate evidence for asset {}.",
                                                                                 required.asset.ToString()));
                match = &candidate;
            }
            if (match == nullptr)
                return Failed<const SequenceResolvedReference *>(CinematicErrors::SequenceReferenceMissing,
                                                                 std::format("Track dependency {} is absent from the cook snapshot.",
                                                                             required.asset.ToString()));
            if (match->kind != required.kind || match->availability == SequenceReferenceAvailability::TypeMismatch)
                return Failed<
                    const SequenceResolvedReference *>(CinematicErrors::SequenceReferenceTypeMismatch,
                                                       std::format("Track dependency {} has a different asset type in the cook snapshot.",
                                                                   required.asset.ToString()));
            if (match->availability != SequenceReferenceAvailability::Available)
                return Failed<
                    const SequenceResolvedReference *>(ReferenceError(match->availability),
                                                       std::format("Track dependency {} is not available in the exact cook snapshot.",
                                                                   required.asset.ToString()));
            return Result<const SequenceResolvedReference *>::Success(match);
        }

        [[nodiscard]] Result<void> AccumulateCookReference(const SequenceTrackSchema &track, const SequenceAssetReference &dependency,
                                                           const SequenceCookLimits &limits,
                                                           const std::span<const SequenceResolvedReference> references,
                                                           SequenceCookPlan &plan) {
            if (plan.referenceCount == std::numeric_limits<std::uint32_t>::max())
                return Result<void>::Failure(MakeError(CinematicErrors::SequenceCookTierExceeded));
            ++plan.referenceCount;
            if (plan.referenceCount > limits.maximumReferences)
                return Result<void>::Failure(
                    MakeError(CinematicErrors::SequenceCookTierExceeded,
                              std::format("Sequence dependency count exceeds the selected tier limit of {}.", limits.maximumReferences)));
            auto resolved = ResolveReference(dependency, references);
            if (resolved.HasError()) {
                Error contextual = resolved.ErrorValue();
                contextual.message = std::format("Track {}: {}", track.id.stableValue, contextual.message);
                return Result<void>::Failure(std::move(contextual));
            }
            if (dependency.kind != SequenceReferenceKind::SubSequence)
                return Result<void>::Success();
            const std::uint32_t childDepth = resolved.Value()->rootInclusiveNestingDepth;
            if (childDepth == 0 || childDepth >= std::numeric_limits<std::uint32_t>::max())
                return Result<void>::Failure(
                    MakeError(CinematicErrors::SequenceSchemaMalformed, "Sub-sequence dependency has an invalid nesting depth."));
            plan.rootInclusiveNestingDepth = std::max(plan.rootInclusiveNestingDepth, childDepth + 1U);
            if (plan.rootInclusiveNestingDepth > limits.maximumNestingDepth)
                return Result<void>::Failure(
                    MakeError(CinematicErrors::SequenceCookTierExceeded,
                              std::format("Sub-sequence rooted at track {} reaches depth {}; the selected tier permits {}.",
                                          track.id.stableValue, plan.rootInclusiveNestingDepth, limits.maximumNestingDepth)));
            return Result<void>::Success();
        }

        [[nodiscard]] Result<void> AccumulateCookTrack(const SequenceTrackSchema &track, const SequenceCookLimits &limits,
                                                       const std::span<const SequenceResolvedReference> references,
                                                       SequenceCookPlan &plan) {
            if (track.keyframeCount > limits.maximumKeysPerTrack)
                return Result<void>::Failure(MakeError(CinematicErrors::SequenceCookTierExceeded,
                                                       std::format("Track {} has {} keys; the selected tier permits {}.",
                                                                   track.id.stableValue, track.keyframeCount, limits.maximumKeysPerTrack)));
            plan.keyframeCount += track.keyframeCount;
            for (const SequenceAssetReference &dependency : track.references) {
                if (auto accumulated = AccumulateCookReference(track, dependency, limits, references, plan); accumulated.HasError())
                    return accumulated;
            }
            return Result<void>::Success();
        }
    }  // namespace

    /** @copydoc GetSequenceCookProfile */
    Result<SequenceCookProfile> GetSequenceCookProfile(const SequenceCookTier tier) {
        using enum SequenceCookTier;
        switch (tier) {
            case Compact:
                return Result<SequenceCookProfile>::Success({tier, {32, 4'096, 1, 256}});
            case Standard:
                return Result<SequenceCookProfile>::Success({tier, {256, 16'384, 4, 2'048}});
            case Large:
                return Result<SequenceCookProfile>::Success({tier, {1'024, 65'536, 8, 4'096}});
            case Count:
                break;
        }
        return Failed<SequenceCookProfile>(CinematicErrors::SequenceSchemaMalformed, "Unknown sequence cook tier.");
    }

    /** @copydoc BuildSequenceCookPlan */
    Result<SequenceCookPlan> BuildSequenceCookPlan(const SequenceAsset &asset, const SequenceCookProfile &profile,
                                                   const std::span<const SequenceResolvedReference> references) {
        if (auto canonical = GetSequenceCookProfile(profile.tier); canonical.HasError() || canonical.Value() != profile)
            return Failed<SequenceCookPlan>(CinematicErrors::SequenceSchemaMalformed, "Sequence cook profile is not canonical.");

        const SequenceAssetData &data = asset.Data();
        if (data.tracks.size() > profile.limits.maximumTracks)
            return Failed<SequenceCookPlan>(CinematicErrors::SequenceCookTierExceeded,
                                            std::format("Sequence '{}' has {} tracks; the selected tier permits {}.", data.name,
                                                        data.tracks.size(), profile.limits.maximumTracks));

        SequenceCookPlan plan{profile, static_cast<std::uint32_t>(data.tracks.size()), 0, 0, 1};
        for (const SequenceTrackSchema &track : data.tracks) {
            if (auto accumulated = AccumulateCookTrack(track, profile.limits, references, plan); accumulated.HasError())
                return Result<SequenceCookPlan>::Failure(accumulated.ErrorValue());
        }
        return Result<SequenceCookPlan>::Success(plan);
    }
}  // namespace Horo::Cinematic

namespace Horo::Cinematic {
    namespace {
        struct SequenceGraph {
            SequenceCookProfile profile;
            std::span<const SequenceAsset> children;
            std::vector<SequenceResolvedReference> resolved;
            std::vector<bool> visiting;
            std::size_t edges{};

            Result<SequenceCookPlan> Visit(const SequenceAsset &asset, std::uint32_t depth) {
                using Return = Result<SequenceCookPlan>;
                if (depth > profile.limits.maximumNestingDepth)
                    return Failed<SequenceCookPlan>(CinematicErrors::SequenceCookTierExceeded, "Sub-sequence depth exceeded.");
                for (const auto &track : asset.Data().tracks) {
                    for (const auto &dependency : track.references) {
                        if (++edges > SequenceSchemaHardLimits::References)
                            return Failed<SequenceCookPlan>(CinematicErrors::SequenceSchemaLimitExceeded,
                                                            "Sequence graph edge limit exceeded.");
                        if (dependency.kind != SequenceReferenceKind::SubSequence)
                            continue;
                        const auto found = std::ranges::find(resolved, dependency.asset, &SequenceResolvedReference::asset);
                        const auto index = static_cast<std::size_t>(found - resolved.begin());
                        if (index >= children.size() + 1)
                            return Failed<SequenceCookPlan>(CinematicErrors::SequenceReferenceMissing, dependency.asset.ToString());
                        if (visiting[index])
                            return Failed<SequenceCookPlan>(CinematicErrors::SequenceReferenceCycle,
                                                            std::format("Track {} re-enters sequence {}.", track.id.stableValue,
                                                                        dependency.asset.ToString()));
                        const auto childFrames = children[index - 1].Data().durationFrames;
                        if (std::ranges::any_of(track.windows, [childFrames](const auto &window) {
                            return window.childDuration != childFrames;
                        }))
                            return Failed<SequenceCookPlan>(CinematicErrors::SequenceSchemaMalformed,
                                                            std::format("Track {} has stale child duration.", track.id.stableValue));
                        if (found->rootInclusiveNestingDepth != 0)
                            continue;
                        visiting[index] = true;
                        auto child = Visit(children[index - 1], depth + 1);
                        if (child.HasError())
                            return Return::Failure(child.ErrorValue());
                        visiting[index] = false;
                        found->rootInclusiveNestingDepth = child.Value().rootInclusiveNestingDepth;
                    }
                }
                return BuildSequenceCookPlan(asset, profile, resolved);
            }
        };
    }  // namespace

    /** @copydoc BuildSequenceGraphCookPlan */
    Result<SequenceCookPlan> BuildSequenceGraphCookPlan(const SequenceAsset &root, const SequenceCookTier tier,
                                                        std::span<const SequenceAsset> children,
                                                        std::span<const SequenceResolvedReference> media) {
        auto profile = GetSequenceCookProfile(tier);
        if (profile.HasError())
            return Result<SequenceCookPlan>::Failure(profile.ErrorValue());
        constexpr auto limit = SequenceSchemaHardLimits::References;
        if (children.size() > limit || media.size() > limit - children.size())
            return Failed<SequenceCookPlan>(CinematicErrors::SequenceSchemaLimitExceeded);
        SequenceGraph graph{profile.Value(), children, {}, std::vector<bool>(children.size() + 1)};
        graph.visiting.front() = true;
        graph.resolved.reserve(1 + children.size() + media.size());
        for (std::size_t index = 0; index <= children.size(); ++index) {
            const auto id = index == 0 ? root.Data().asset : children[index - 1].Data().asset;
            if (std::ranges::find(graph.resolved, id, &SequenceResolvedReference::asset) != graph.resolved.end())
                return Failed<SequenceCookPlan>(CinematicErrors::SequenceSchemaDuplicate, id.ToString());
            graph.resolved.push_back({id, SequenceReferenceKind::SubSequence, SequenceReferenceAvailability::Available, 0});
        }
        graph.resolved.insert(graph.resolved.end(), media.begin(), media.end());
        return graph.Visit(root, 1);
    }

    /** @copydoc SequenceAsset::SampleClips */
    Result<std::size_t> SequenceAsset::SampleClips(std::uint64_t frame, std::span<SequenceClipSample> output) const {
        if (frame >= Data().durationFrames)
            return Failed<std::size_t>(CinematicErrors::SequenceSchemaMalformed);
        const auto required = std::ranges::count_if(Data().tracks, [](const auto &track) {
            return !track.windows.empty();
        });
        if (static_cast<std::size_t>(required) > output.size())
            return Failed<std::size_t>(CinematicErrors::SequenceSchemaLimitExceeded);
        std::size_t written{};
        for (const auto &track : Data().tracks) {
            if (track.windows.empty())
                continue;
            const auto upper = std::ranges::upper_bound(track.windows, frame, {}, &SubSequenceWindow::firstFrame);
            if (upper == track.windows.begin())
                continue;
            const auto &window = *(upper - 1);
            if (frame - window.firstFrame < window.duration)
                output[written++] = {track.id, track.references.front(), window.Sample(frame).Value(), window.audio};
        }
        return Result<std::size_t>::Success(written);
    }

    /** @copydoc SubSequenceWindow::Sample */
    Result<std::uint32_t> SubSequenceWindow::Sample(const std::uint64_t parentFrame) const {
        if (!duration || !childDuration || !speed.numerator || !speed.denominator || parentFrame < firstFrame ||
            parentFrame - firstFrame >= duration)
            return Failed<std::uint32_t>(CinematicErrors::SequenceSchemaMalformed, "Invalid nested playback window or frame.");
        const auto elapsed = parentFrame - firstFrame;
        // Both factors fit in 32 bits. Match the first and last visible samples when stretching.
        const auto scaled =
            syncToParent ? elapsed * (childDuration - 1) / std::max(1U, duration - 1) : elapsed * speed.numerator / speed.denominator;
        // The audio owner applies pitch before wrapping at the resident source boundary.
        if (audio && audio->loop) {
            if (scaled > std::numeric_limits<std::uint32_t>::max())
                return Failed<std::uint32_t>(CinematicErrors::SequenceSchemaLimitExceeded);
            return Result<std::uint32_t>::Success(static_cast<std::uint32_t>(scaled));
        }
        return Result<std::uint32_t>::Success(static_cast<std::uint32_t>(std::min<std::uint64_t>(scaled, childDuration - 1)));
    }
}  // namespace Horo::Cinematic
