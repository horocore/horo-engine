#pragma once

/** @file MixerPanelSession.h
 * @brief Owner-thread mixer controls and private audition state for one editor document instance.
 */
#include "Horo/Audio/AudioFrontend.h"
#include "Horo/Audio/MixerGraphCompiler.h"
#include "Horo/Editor/MixerAssetDocument.h"

namespace Horo::Editor {
    /** @brief Non-persistent choices for one captured bus tree. An absent solo permits every preview source. */
    struct MixerPanelSelection final {
        Audio::AudioBusId selected;
        std::optional<Audio::AudioBusId> solo;
        bool metersVisible{};
    };

    /** @brief Keeps solo filtering on editor preview sources separate from authored mixer defaults. */
    class MixerPanelSession final {
    public:
        /** @brief Pin this panel to a specific document instance, including its reopen generation. */
        explicit MixerPanelSession(const MixerDocumentSnapshot &source) : document_(source.Identity()), revision_(source.Revision()) {}

        /** @brief Resolve enabled upstream routes once per selection. Older revisions and invalid choices preserve the prior view. */
        [[nodiscard]] bool Select(const MixerDocumentSnapshot &source, MixerPanelSelection selection);
        /** @brief Return no presentation data after a revision or session change. */
        [[nodiscard]] const MixerPanelSelection *Selection(const MixerDocumentSnapshot &source) const noexcept;
        /** @brief Check an editor preview source before starting it. No solo state enters the game mixer. */
        [[nodiscard]] bool Audition(const MixerDocumentSnapshot &source, Audio::AudioBusId input) const noexcept;

        /** @brief Copy only a visible, selected meter from the same document revision and acknowledged graph.
         * @param source Current document capture for the displayed selection.
         * @param frontend Audio owner associated with this preview.
         * @param identity Exact graph identity supplied during publication.
         * @param output Unchanged for unavailable, hidden or stale readings.
         * @return True when the selected bus has a completed measurement.
         */
        [[nodiscard]] bool ReadMeter(const MixerDocumentSnapshot &source, const Audio::AudioFrontend &frontend,
                                     const Audio::MixerPlanIdentity &identity, Audio::MixerMeterReading &output) const noexcept;

        /** @brief Compile the current document and stage a compatible edit through the ordinary frontend.
         * An accepted newer revision retires older presentation and audition choices.
         * @param document Live document. A closed, reopened or stale revision cannot publish.
         * @param frontend Active output owner.
         * @param identity Host-pinned destination graph with the expected document revision.
         * @param profile Admitted processing profile.
         * @param sourceGeneration Last reconciled graph used to author the edit.
         * @param fadeFrames Gain transition in output frames.
         * @param factory Optional prepared effect provider.
         * @return Preparation failure or frontend admission. A busy submission can retry the same edit.
         */
        [[nodiscard]] Result<Audio::AudioCommandAdmission> Publish(const MixerAssetDocument &document, Audio::AudioFrontend &frontend,
                                                                   const Audio::MixerPlanIdentity &identity,
                                                                   const Audio::MixerCompileProfile &profile,
                                                                   std::uint64_t sourceGeneration, std::uint32_t fadeFrames,
                                                                   Audio::IMixerDSPFactory *factory = nullptr);

    private:
        DocumentIdentity document_;
        std::optional<MixerPanelSelection> selection_;
        std::uint64_t revision_{};
        std::vector<Audio::AudioBusId> inputs_;
    };
}  // namespace Horo::Editor
