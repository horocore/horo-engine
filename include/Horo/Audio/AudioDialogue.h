#pragma once

/** @file AudioDialogue.h
 * @brief Control-owned dialogue sequencing, voice admission and numeric playback observations.
 */

#include "Horo/Audio/AudioAccessibilityMix.h"
#include "Horo/Audio/AudioVoiceAdmission.h"
#include "Horo/Audio/AudioVoiceRenderRuntime.h"

namespace Horo::Audio {
    /** @brief One admitted dialogue session and resolved media catalog for a scene and clock generation. */
    struct AudioDialogueContext final {
        AudioCommandScope scope;
        AudioBusId voiceBus; /**< Ordinary voice bus. Its post-fader tap can drive existing sidechain ducking. */
        std::uint64_t session{};
        std::uint64_t localeRevision{};
        std::uint64_t contentRevision{};
        std::uint64_t clockGeneration{};
        std::uint64_t discontinuityRevision{};
        std::uint32_t sampleRate{};
    };

    /** @brief Explicit orchestration policy for a second line. */
    enum class AudioDialoguePolicy : std::uint8_t {
        RejectBusy,
        Queue,
        InterruptLowerPriority
    };

    /** @brief A host-resolved clip and its exact prepared Ready voice, without display strings. */
    struct AudioDialogueLine final {
        Accessibility::CaptionCueId cue;
        AudioClipId clip;
        std::uint64_t localeRevision{};
        std::uint64_t contentRevision{};
        AudioVoiceHandle voice;
        AudioPriority priority{128};
        AudioDialoguePolicy policy{};
        bool interruptible{true};
    };

    /** @brief Only Start and Interrupt carry commands. An interruption reserves the replacement until explicit promotion. */
    enum class AudioDialogueAction : std::uint8_t {
        Start,
        Interrupt,
        Queued,
        Busy,
        PriorityRejected,
        ConcurrencyRejected,
        Stale
    };

    /** @brief Host-owned transport work. Publish the route before its start and retain commands for staging retries. */
    struct AudioDialogueDecision final {
        AudioDialogueAction action{AudioDialogueAction::Stale};
        std::optional<AudioCommand> command;
        std::optional<AudioVoiceRenderRequest> route;
        std::optional<AudioVoiceAdmissionReason> admission;
    };

    /** @brief A numeric marker from the resolved voice timing track. */
    struct AudioDialoguePhoneme final {
        std::uint32_t sequence{}; /**< Strictly increasing occurrence within one voice. */
        std::uint32_t id{};       /**< Nonzero host-resolved phoneme identity. */
    };

    /** @brief Numeric event type. A terminal may arrive before the first rendered sample. */
    enum class AudioDialogueTimingKind : std::uint8_t {
        Started,
        Phoneme,
        Terminal
    };

    /** @brief An actual voice boundary correlated with its original semantic cue. */
    struct AudioDialogueTiming final {
        AudioDialogueTimingKind kind{};
        Accessibility::CaptionCueId cue;
        AudioClipId clip;
        AudioVoiceHandle voice;
        AudioSampleClock clock;
        std::optional<AudioDialoguePhoneme> phoneme;
        std::optional<AudioVoiceTerminalReason> terminal;
    };

    /** @brief One exclusive control owner, one active line and one queued successor.
     * @details The host resolves media, retains the matching voices and independently delivers semantic
     * captions. Use the canonical registry only at a quiescent boundary. No operation calls a presenter,
     * advances narrative state or releases media. Session, media or clock changes require a fresh lane.
     */
    class AudioDialogueLane final {
    public:
        /** @brief Bind immutable session facts. @param context Admitted dialogue context. */
        explicit AudioDialogueLane(const AudioDialogueContext &context) noexcept : context_(context) {}

        AudioDialogueLane(const AudioDialogueLane &) = delete;
        AudioDialogueLane &operator=(const AudioDialogueLane &) = delete;

        /** @brief Reserve a strictly increasing cue sequence, without interrupting an unrelated voice.
         * @param line Resolved line and policy. @param registry Exclusive voice authority.
         * @param admission Complete current reservations and restrictions before admitting this candidate.
         * @return Explicit decision or typed validation error. Rejection never consumes the cue sequence.
         */
        [[nodiscard]] Result<AudioDialogueDecision> Submit(const AudioDialogueLine &line, const AudioVoiceStateMachine &registry,
                                                           const AudioVoiceAdmissionRequest &admission);
        /** @brief Revalidate the queued voice after the prior terminal observation and reservation retirement.
         * @param registry Exclusive voice authority. @param admission Fresh physical and concurrency projections.
         * @return Start or typed failure/rejection. Rejection retains the queued line for retry or cancellation.
         */
        [[nodiscard]] Result<AudioDialogueDecision> Promote(const AudioVoiceStateMachine &registry,
                                                            const AudioVoiceAdmissionRequest &admission);
        /** @brief Cancel the exact queued occurrence. @param cue Session and sequence to retire.
         * @return A host-owned cancellation command for the reserved Ready voice or empty for a stale cue.
         */
        [[nodiscard]] std::optional<AudioCommand> CancelQueued(Accessibility::CaptionCueId cue) noexcept;
        /** @brief Reconcile one actual start, authored phoneme or terminal result, without generating a caption.
         * @param snapshot Canonical voice evidence. @param clock Exact observed sample boundary.
         * @param phoneme Optional marker after a confirmed start. @return Numeric evidence, or empty on stale or duplicate input.
         */
        [[nodiscard]] std::optional<AudioDialogueTiming> Observe(const AudioVoiceSnapshot &snapshot, const AudioSampleClock &clock,
                                                                 std::optional<AudioDialoguePhoneme> phoneme = {}) noexcept;

    private:
        AudioDialogueContext context_;
        std::optional<AudioDialogueLine> active_;
        std::optional<AudioDialogueLine> queued_;
        std::uint64_t lastSequence_{};
        std::uint64_t lastFrame_{};
        std::uint32_t lastPhoneme_{};
        bool started_{};

        /** @brief Evaluate current ownership and commit a start or a targeted interruption. */
        Result<AudioDialogueDecision> Admit(const AudioDialogueLine &line, const AudioVoiceStateMachine &registry,
                                            const AudioVoiceAdmissionRequest &admission);
    };
}  // namespace Horo::Audio
