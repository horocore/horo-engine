#pragma once

/** @file AudioClipDocument.h
 * @brief Revision-fenced resident clip annotations, waveform selection and production preview commands.
 */

#include "Horo/Audio/AudioSourceImporter.h"
#include "Horo/Audio/AudioVoiceControls.h"
#include "Horo/Editor/EditorSurfaceIdentity.h"

#include <memory>
#include <optional>
#include <variant>

namespace Horo::Editor {
    /** @brief Exact reversible edit of one ordered row. Omit before for insertion or after for deletion. */
    template <typename Record> struct ClipRowEdit final {
        std::size_t index{};
        std::optional<Record> before;
        std::optional<Record> after;
    };

    /** @brief Semantic commands preserve the identity of an existing row. */
    using ClipAnnotationEdit = std::variant<ClipRowEdit<Audio::AudioMarker>, ClipRowEdit<Audio::AudioLoopRegion>>;

    /** @brief Select the finest imported envelope covering a half-open range within a display point budget.
     * @param analysis Cooked or imported analysis retained by the caller.
     * @param begin First visible frame. @param end Exclusive end. @param maximumPoints Visible point ceiling.
     * @return Borrowed complete windows intersecting the range, or empty when unavailable.
     */
    [[nodiscard]] std::span<const Audio::AudioWaveformPoint> ClipWaveform(const Audio::AudioAnalysisMetadata &analysis, std::uint64_t begin,
                                                                          std::uint64_t end, std::size_t maximumPoints) noexcept;

    /** @brief Marker and loop IDs are local to their own annotation table. */
    enum class ClipPreviewAction : std::uint8_t {
        SeekMarker,
        RepeatLoop
    };

    /** @brief A control-thread authoring owner. The host retains media, persistence and playback authority. */
    class AudioClipDocument final {
    public:
        /** @brief Validate a resident clip without opening a device.
         * @param identity Host asset document. @param revision Nonzero initial revision.
         * @param source Resident media and authored annotations. @return Owned document or typed error.
         */
        [[nodiscard]] static Result<std::unique_ptr<AudioClipDocument>> Open(DocumentIdentity identity, std::uint64_t revision,
                                                                             const Audio::AudioClipAssetSchema &source);
        /** @brief Release annotations and semantic history. */
        ~AudioClipDocument();
        AudioClipDocument(const AudioClipDocument &) = delete;
        AudioClipDocument &operator=(const AudioClipDocument &) = delete;

        /** @brief Borrow the clip until the next successful edit. */
        [[nodiscard]] const Audio::AudioClipAssetSchema &Source() const noexcept;
        /** @brief Read the current source revision. */
        [[nodiscard]] std::uint64_t Revision() const noexcept;
        /** @brief Validate and commit a single annotation change.
         * @param instance Expected instance. @param revision Expected revision. @param edit Exact row change.
         * @return Success at a fresh revision or rejection without mutation.
         */
        [[nodiscard]] Result<void> Apply(DocumentInstanceId instance, std::uint64_t revision, const ClipAnnotationEdit &edit);
        /** @brief Restore the preceding row. @param instance Expected instance. @param revision Expected revision.
         * @return Success or stale or unavailable history.
         */
        [[nodiscard]] Result<void> Undo(DocumentInstanceId instance, std::uint64_t revision);
        /** @brief Replay the next row. @param instance Expected instance. @param revision Expected revision.
         * @return Success or stale or unavailable history.
         */
        [[nodiscard]] Result<void> Redo(DocumentInstanceId instance, std::uint64_t revision);
        /** @brief Preview an unmarked source frame without changing annotations, revision or undo history.
         * @param instance Expected document instance. @param revision Expected source revision.
         * @param voice Host preview voice. The transport validates its live generation and active loop.
         * @param frame Decoded source frame in the half-open clip range.
         * @return Validated seek intent, or empty for a stale document, invalid voice or unrepresentable frame.
         */
        [[nodiscard]] std::optional<Audio::AudioVoiceControlRequest> Scrub(DocumentInstanceId instance, std::uint64_t revision,
                                                                           Audio::AudioVoiceHandle voice,
                                                                           std::uint64_t frame) const noexcept;
        /** @brief Resolve a marker or loop to the same source-frame intent consumed by AudioFrontend.
         * @param instance Expected instance. @param revision Expected source revision. @param voice Current host preview voice.
         * @param action Operation to perform. @param id Stable annotation in the selected table.
         * @return Validated command or null for a stale, missing or unrepresentable target.
         */
        [[nodiscard]] std::optional<Audio::AudioVoiceControlRequest> Preview(DocumentInstanceId instance, std::uint64_t revision,
                                                                             Audio::AudioVoiceHandle voice, ClipPreviewAction action,
                                                                             Audio::AudioAssetElementId id) const noexcept;

    private:
        struct State;
        /** @brief Adopt validated state. */
        explicit AudioClipDocument(std::unique_ptr<State> state) noexcept;
        std::unique_ptr<State> state_;
    };
}  // namespace Horo::Editor
