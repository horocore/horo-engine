#pragma once

/** @file AdaptiveMusicCheckpoint.h
 * @brief Owned semantic progress and detached resume preparation for adaptive music.
 */

#include "Horo/Audio/AdaptiveMusicDefinition.h"

#include <array>
#include <optional>

namespace Horo::Audio {
    /** @brief Stable authoring and decoded content identity for one state. */
    struct AdaptiveMusicBinding final {
        std::uint64_t definitionRevision{};
        AdaptiveMusicStateId state;
        AdaptiveMusicSegmentId segment;
        std::uint64_t contentRevision{}; /**< Covers all resolved layers, decoded rate, trims and marker map. */
        bool operator==(const AdaptiveMusicBinding &) const = default;
    };

    /** @brief The owning game or package explicitly authorizes fallback when exact positioning is unavailable. */
    enum class AdaptiveMusicResumePolicy : std::uint8_t {
        Exact,
        AllowSegmentRestart
    };

    /**
     * @brief Fixed, detached save-barrier evidence. Only semantic fields belong in an archive.
     *
     * The owner serializes the first valueCount entries by stable parameter ID, never raw struct
     * bytes. Progress is relative to the common trimmed segment. Loop ordinal is orchestration
     * evidence. It does not identify a device clock, stream, voice, or a queued transition.
     */
    struct AdaptiveMusicCheckpoint final {
        AdaptiveMusicDefinitionId definition;
        AdaptiveMusicBinding binding;
        std::uint64_t loopOrdinal{};
        std::uint32_t frame{};  /**< Next decoded frame relative to the segment start. */
        std::uint64_t marker{}; /**< Stable marker at this exact frame, or zero for frame-only progress. */
        AdaptiveMusicResumePolicy policy{};
        std::uint32_t valueCount{};
        std::array<AdaptiveMusicValue, MaximumAdaptiveMusicParameters> values{};
    };

    /** @brief Host-resolved marker from the current segment and decoded content revision. */
    struct AdaptiveMusicMarker final {
        std::uint64_t id{};
        std::uint32_t frame{};
    };

    /** @brief Current resolved immutable resource facts supplied by the owning orchestrator. */
    struct AdaptiveMusicMedia final {
        AdaptiveMusicSegmentId segment;
        std::uint64_t contentRevision{};
        std::optional<AdaptiveMusicMarker> marker; /**< When present at capture, must coincide with the next content frame. */
    };

    /** @brief Explicitly authorized semantic remap within one definition. Parameters and markers retain stable IDs. */
    struct AdaptiveMusicMigration final {
        AdaptiveMusicBinding source;
        AdaptiveMusicBinding destination;
    };

    /** @brief Fresh host context. The caller owns transport preparation and media leases. */
    struct AdaptiveMusicRestoreContext final {
        AudioMusicTimeline timeline;
        AdaptiveMusicMedia media;
        bool exactSeekAvailable{};
        std::optional<AdaptiveMusicMigration> migration;
    };

    /** @brief Transient plan only. The timeline is never part of the durable checkpoint. */
    struct AdaptiveMusicResume final {
        AudioMusicTimeline timeline;
        AdaptiveMusicCheckpoint progress;
        bool seekRequired{}; /**< Apply Seek to progress.frame before Start on a fresh stem group. */
    };

    /** @brief Only Captured, Restored, Migrated and Restarted commit an output. */
    enum class AdaptiveMusicCheckpointStatus : std::uint8_t {
        InvalidDefinition,
        InvalidCheckpoint,
        InvalidParameters,
        InvalidPosition,
        InvalidTimeline,
        IncompatibleRevision,
        MissingMarker,
        SeekUnsupported,
        Captured,
        Restored,
        Migrated,
        Restarted
    };

    /** @brief Snapshot the committed state at an owner-controlled safe point.
     * @param definition Authoritative definition and revision.
     * @param state Committed musical state, never a speculative transition destination.
     * @param media Prepared section identity and optional marker at the exact cursor.
     * @param logicalFrame Next content frame across all traversals of this section.
     * @param values Committed overrides. Missing defaults are materialized in stable ID order.
     * @param policy Owner-selected behavior for missing positions or unsupported seek.
     * @param output Assigned only on success.
     * @return Captured or a typed rejection. No input view survives capture.
     */
    [[nodiscard]] AdaptiveMusicCheckpointStatus CaptureAdaptiveMusic(const AdaptiveMusicDefinition &definition, AdaptiveMusicStateId state,
                                                                     const AdaptiveMusicMedia &media, std::uint64_t logicalFrame,
                                                                     std::span<const AdaptiveMusicValue> values,
                                                                     AdaptiveMusicResumePolicy policy,
                                                                     AdaptiveMusicCheckpoint &output) noexcept;

    /** @brief Prepare a resume candidate without touching live playback.
     * @param definition Current resolved definition. Changes require an explicit matching migration.
     * @param checkpoint Owned semantic snapshot from the save participant.
     * @param context Newly admitted timeline, media, positioning support and optional migration.
     * @param output Assigned only on success. Use ordinary transport Seek when required, acknowledge
     * worker readiness, then submit Start. Publication and cancellation remain host responsibilities.
     * @return Restored, Migrated, Restarted or a typed rejection. An old frame cannot cross content revisions.
     */
    [[nodiscard]] AdaptiveMusicCheckpointStatus RestoreAdaptiveMusic(const AdaptiveMusicDefinition &definition,
                                                                     const AdaptiveMusicCheckpoint &checkpoint,
                                                                     const AdaptiveMusicRestoreContext &context,
                                                                     AdaptiveMusicResume &output) noexcept;
}  // namespace Horo::Audio
