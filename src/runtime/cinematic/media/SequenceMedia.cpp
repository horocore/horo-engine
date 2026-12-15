#include "Horo/Cinematic/SequenceMedia.h"

#include "Horo/Cinematic/CinematicErrors.h"

#include <limits>
#include <optional>

namespace Horo::Cinematic {
    namespace {
        /** @brief Split whole seconds before scaling the remainder so fractional rates stay exact without a wide integer. */
        std::optional<std::uint64_t> ClipTime(const SequenceClipSample &sample, const SequenceMediaBinding &binding,
                                              SequenceReferenceKind kind) noexcept {
            if (!binding.track.IsValid() || !binding.asset.IsValid() || binding.track != sample.track ||
                binding.asset != sample.reference.asset || sample.reference.kind != kind || !binding.rate.numerator ||
                !binding.rate.denominator)
                return {};
            constexpr std::uint64_t billion = 1'000'000'000;
            const auto scaled = static_cast<std::uint64_t>(sample.frame) * binding.rate.denominator;
            const auto seconds = scaled / binding.rate.numerator;
            const auto fraction = scaled % binding.rate.numerator * billion / binding.rate.numerator;
            if (seconds > (std::numeric_limits<std::uint64_t>::max() - fraction) / billion)
                return {};
            return seconds * billion + fraction;
        }
    }  // namespace

    /** @copydoc PrerollSequenceAudio */
    Result<Audio::AudioCommandAdmission> PrerollSequenceAudio(const SequenceClipSample &sample, const SequenceMediaBinding &binding,
                                                              Audio::AudioFrontend &frontend, const Audio::AudioCinematicClip &clip,
                                                              std::uint64_t occurrence, const Audio::AudioClockCorrelationSnapshot &clock) {
        const auto offset = ClipTime(sample, binding, SequenceReferenceKind::AudioClip);
        if (!offset || clip.lane.track != binding.track.stableValue ||
            *offset > std::numeric_limits<std::uint64_t>::max() - clip.startNanoseconds)
            return Result<Audio::AudioCommandAdmission>::Failure(MakeError(CinematicErrors::SequenceSchemaMalformed));
        return frontend.PrerollClip(clip, clip.startNanoseconds + *offset, occurrence, clock);
    }

    /** @copydoc SeekSequenceAnimation */
    Animation::GraphActionCommandOutcome SeekSequenceAnimation(const SequenceClipSample &sample, const SequenceMediaBinding &binding,
                                                               Animation::AnimationGraphInstance &graph,
                                                               Animation::GraphActionHandle action) {
        const auto offset = ClipTime(sample, binding, SequenceReferenceKind::AnimationClip);
        if (!offset || *offset > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
            return {Animation::GraphActionFailure::BindingMismatch};
        return graph.SeekTimelineAction(action, {static_cast<std::int64_t>(*offset)});
    }
}  // namespace Horo::Cinematic
