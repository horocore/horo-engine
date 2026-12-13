#pragma once

/** @file AdaptiveMusicDocument.h
 * @brief Owner-thread score edits and isolated transport decisions for adaptive music tools.
 */

#include "Horo/Audio/AdaptiveMusicDefinition.h"
#include "Horo/Editor/EditorSurfaceIdentity.h"

#include <memory>
#include <optional>
#include <variant>

namespace Horo::Editor {
    /** @brief Replace one existing authored record by stable ID, including its conditions or synchronized stems. */
    using AdaptiveMusicEdit =
        std::variant<Audio::AdaptiveMusicState, Audio::AdaptiveMusicSegment, Audio::AdaptiveMusicParameter, Audio::AdaptiveMusicRule>;

    /** @brief A borrowed simulation window. No requests are submitted to a live transport. */
    struct AdaptiveMusicSimulation final {
        Audio::AdaptiveMusicRequest request;
        std::span<const Audio::AdaptiveMusicValue> values;
        Audio::AudioMusicTimeline timeline;
        Audio::AudioSampleClock clock;
        std::uint64_t fromFrame{};
        std::span<const Audio::AudioMusicBoundary> boundaries;
        std::span<const Audio::AudioCommand> commands;
    };

    /** @brief Detached rule and boundary evidence for the exact document instance and clock observation. */
    struct AdaptiveMusicPreview final {
        DocumentInstanceId instance;
        std::uint64_t revision{};
        Audio::AudioSampleClock clock;
        Audio::AdaptiveMusicSelection selection;
        std::optional<Audio::AudioMusicTransitionResult> transition;
    };

    /** @brief Own a validated score with bounded semantic history, independent of playback and file persistence. */
    class AdaptiveMusicDocument final {
    public:
        /** @brief Capture an asset document and score.
         * @param identity Host-owned asset key and live instance. @param source Valid authored definition.
         * @return An independent owner or null for invalid identity or source.
         */
        [[nodiscard]] static std::unique_ptr<AdaptiveMusicDocument> Open(DocumentIdentity identity,
                                                                         const Audio::AdaptiveMusicDefinition &source);
        /** @brief Release the score and retained edits. */
        ~AdaptiveMusicDocument();
        AdaptiveMusicDocument(const AdaptiveMusicDocument &) = delete;
        AdaptiveMusicDocument &operator=(const AdaptiveMusicDocument &) = delete;

        /** @brief Borrow the current score until the next successful edit or replay. */
        [[nodiscard]] const Audio::AdaptiveMusicDefinition &Source() const noexcept;
        /** @brief Validate and commit an exact replacement.
         * @param instance Expected document instance. @param revision Expected source revision.
         * @param edit One existing record. @return Valid on publication, otherwise a typed rejection.
         */
        [[nodiscard]] Audio::AdaptiveMusicStatus Apply(DocumentInstanceId instance, std::uint64_t revision, const AdaptiveMusicEdit &edit);
        /** @brief Restore the preceding record at a fresh revision.
         * @param instance Expected document instance. @param revision Expected source revision. @return Valid or rejection.
         */
        [[nodiscard]] Audio::AdaptiveMusicStatus Undo(DocumentInstanceId instance, std::uint64_t revision);
        /** @brief Reapply the next retained edit at a fresh revision.
         * @param instance Expected document instance. @param revision Expected source revision. @return Valid or rejection.
         */
        [[nodiscard]] Audio::AdaptiveMusicStatus Redo(DocumentInstanceId instance, std::uint64_t revision);
        /** @brief Evaluate with the production selector and a disposable scheduler.
         * @param instance Expected document instance. @param simulation Revision-pinned policy inputs and exact clock.
         * @return Selection and optional timing decision. A rejected selection never schedules.
         */
        [[nodiscard]] AdaptiveMusicPreview Preview(DocumentInstanceId instance, const AdaptiveMusicSimulation &simulation) const noexcept;

    private:
        struct State;
        /** @brief Adopt an already validated score and empty edit history. */
        explicit AdaptiveMusicDocument(std::unique_ptr<State> state) noexcept;
        std::unique_ptr<State> state_;
    };
}  // namespace Horo::Editor
