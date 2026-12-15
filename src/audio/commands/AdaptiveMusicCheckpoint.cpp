#include "Horo/Audio/AdaptiveMusicCheckpoint.h"

#include "AdaptiveMusicPolicy.h"

#include <algorithm>
#include <limits>

namespace Horo::Audio {
    namespace {
        using Status = AdaptiveMusicCheckpointStatus;

        /** @brief Resolve the exact authored state and its common trimmed duration in a validated definition. */
        std::uint32_t Duration(const AdaptiveMusicDefinition &definition, const AdaptiveMusicBinding &binding) noexcept {
            const auto *state = MusicPolicy::Find(definition.states, binding.state);
            if (!state || state->segment != binding.segment || binding.definitionRevision != definition.revision ||
                !binding.contentRevision)
                return 0;
            const auto &stem = MusicPolicy::Find(definition.segments, state->segment)->stems.front();
            return stem.end - stem.begin;
        }

        /** @brief Preserve the effective values at capture and supply defaults for newly introduced parameters at migration. */
        bool Snapshot(const AdaptiveMusicDefinition &definition, const std::span<const AdaptiveMusicValue> values,
                      AdaptiveMusicCheckpoint &candidate) noexcept {
            if (!MusicPolicy::ValidValues(definition, values))
                return false;
            for (const auto &axis : definition.parameters) {
                const auto *value = MusicPolicy::Find(values, axis.id);
                candidate.values[candidate.valueCount++] = {axis.id, value ? value->value : axis.defaultValue};
            }
            std::ranges::sort(std::span{candidate.values}.first(candidate.valueCount), {}, &AdaptiveMusicValue::id);
            return true;
        }

        /** @brief Require an explicit, exact source and destination mapping on every revision change. */
        bool ResolveBinding(const AdaptiveMusicDefinition &definition, const AdaptiveMusicCheckpoint &checkpoint,
                            const AdaptiveMusicRestoreContext &context, AdaptiveMusicBinding &binding) noexcept {
            const auto &source = checkpoint.binding;
            if (source.definitionRevision == definition.revision && source.contentRevision == context.media.contentRevision) {
                if (context.migration)
                    return false;
                binding = source;
            } else {
                if (!context.migration || context.migration->source != source)
                    return false;
                binding = context.migration->destination;
            }
            return binding.definitionRevision == definition.revision && binding.segment == context.media.segment &&
                   binding.contentRevision == context.media.contentRevision;
        }

        /** @brief Check the exclusive section end and representability of the reconstructed logical cursor. */
        bool ValidPosition(const std::uint64_t ordinal, const std::uint32_t frame, const std::uint32_t duration) noexcept {
            return frame < duration && ordinal <= (std::numeric_limits<std::uint64_t>::max() - frame) / duration;
        }

        /** @brief Resolve stable marker identity before considering an exact frame or explicit restart. */
        Status Position(const AdaptiveMusicCheckpoint &checkpoint, const AdaptiveMusicRestoreContext &context, const std::uint32_t duration,
                        AdaptiveMusicCheckpoint &candidate) noexcept {
            const bool sameMedia = checkpoint.binding.contentRevision == candidate.binding.contentRevision &&
                                   checkpoint.binding.segment == candidate.binding.segment;
            const auto &marker = context.media.marker;
            if (sameMedia && !ValidPosition(checkpoint.loopOrdinal, checkpoint.frame, duration))
                return Status::InvalidPosition;
            if (checkpoint.marker != 0) {
                if (!marker || marker->id != checkpoint.marker)
                    return Status::MissingMarker;
                if (marker->frame >= duration || (sameMedia && checkpoint.frame != marker->frame))
                    return Status::InvalidPosition;
                candidate.marker = marker->id;
                candidate.frame = marker->frame;
            } else if (sameMedia) {
                candidate.frame = checkpoint.frame;
            } else {
                return Status::MissingMarker;
            }
            if (!sameMedia && !ValidPosition(checkpoint.loopOrdinal, candidate.frame, duration))
                return Status::InvalidPosition;
            if (candidate.frame != 0 && !context.exactSeekAvailable)
                return Status::SeekUnsupported;
            candidate.loopOrdinal = checkpoint.loopOrdinal;
            return context.migration ? Status::Migrated : Status::Restored;
        }
    }  // namespace

    /** @copydoc CaptureAdaptiveMusic */
    AdaptiveMusicCheckpointStatus CaptureAdaptiveMusic(const AdaptiveMusicDefinition &definition, const AdaptiveMusicStateId state,
                                                       const AdaptiveMusicMedia &media, const std::uint64_t logicalFrame,
                                                       const std::span<const AdaptiveMusicValue> values,
                                                       const AdaptiveMusicResumePolicy policy, AdaptiveMusicCheckpoint &output) noexcept {
        if (ValidateAdaptiveMusicDefinition(definition) != AdaptiveMusicStatus::Valid)
            return Status::InvalidDefinition;
        if (policy > AdaptiveMusicResumePolicy::AllowSegmentRestart)
            return Status::InvalidCheckpoint;
        AdaptiveMusicCheckpoint candidate{};
        candidate.definition = definition.id;
        candidate.binding = {definition.revision, state, media.segment, media.contentRevision};
        candidate.policy = policy;
        const auto duration = Duration(definition, candidate.binding);
        if (!duration)
            return Status::InvalidPosition;
        candidate.loopOrdinal = logicalFrame / duration;
        candidate.frame = static_cast<std::uint32_t>(logicalFrame % duration);
        if (media.marker) {
            if (!media.marker->id || media.marker->frame != candidate.frame)
                return Status::InvalidPosition;
            candidate.marker = media.marker->id;
        }
        if (!Snapshot(definition, values, candidate))
            return Status::InvalidParameters;
        output = candidate;
        return Status::Captured;
    }

    /** @copydoc RestoreAdaptiveMusic */
    AdaptiveMusicCheckpointStatus RestoreAdaptiveMusic(const AdaptiveMusicDefinition &definition, const AdaptiveMusicCheckpoint &checkpoint,
                                                       const AdaptiveMusicRestoreContext &context, AdaptiveMusicResume &output) noexcept {
        if (ValidateAdaptiveMusicDefinition(definition) != AdaptiveMusicStatus::Valid)
            return Status::InvalidDefinition;
        if (!context.timeline.IsValid() || context.timeline.definitionRevision != definition.revision)
            return Status::InvalidTimeline;
        const auto &binding = checkpoint.binding;
        if (checkpoint.definition != definition.id || !binding.state.IsValid() || !binding.segment.IsValid() ||
            !binding.definitionRevision || !binding.contentRevision || checkpoint.policy > AdaptiveMusicResumePolicy::AllowSegmentRestart ||
            checkpoint.valueCount > checkpoint.values.size())
            return Status::InvalidCheckpoint;

        AdaptiveMusicResume candidate{};
        auto &progress = candidate.progress;
        progress.definition = definition.id;
        progress.policy = checkpoint.policy;
        if (!ResolveBinding(definition, checkpoint, context, progress.binding))
            return Status::IncompatibleRevision;
        const auto duration = Duration(definition, progress.binding);
        if (!duration)
            return Status::InvalidPosition;
        if ((binding.definitionRevision == definition.revision && checkpoint.valueCount != definition.parameters.size()) ||
            !Snapshot(definition, std::span{checkpoint.values}.first(checkpoint.valueCount), progress))
            return Status::InvalidParameters;
        if (context.migration) {
            // With a replaced definition the old trim is unknown, but even its shortest possible
            // duration must fit the exclusive end and reconstruct a representable source cursor.
            if (checkpoint.frame == std::numeric_limits<std::uint32_t>::max())
                return Status::InvalidPosition;
            const auto sourceDuration =
                binding.definitionRevision == definition.revision ? Duration(definition, binding) : checkpoint.frame + 1;
            if (!ValidPosition(checkpoint.loopOrdinal, checkpoint.frame, sourceDuration))
                return Status::InvalidPosition;
        }
        auto status = Position(checkpoint, context, duration, progress);
        if (status != Status::Restored && status != Status::Migrated) {
            if (checkpoint.policy != AdaptiveMusicResumePolicy::AllowSegmentRestart ||
                (status != Status::MissingMarker && status != Status::SeekUnsupported))
                return status;
            progress.frame = 0;
            progress.marker = 0;
            status = Status::Restarted;
        }
        candidate.timeline = context.timeline;
        candidate.seekRequired = progress.frame != 0;
        output = candidate;
        return status;
    }
}  // namespace Horo::Audio
