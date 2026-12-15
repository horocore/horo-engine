#pragma once

/** @file AudioRaycastOcclusion.h
 * @brief Control-thread segment queries and smoothed gain for the baseline acoustic provider.
 */

#include "Horo/Audio/AudioAcousticMaterial.h"
#include "Horo/Audio/AudioAcousticQuery.h"

#include <optional>
#include <thread>

namespace Horo::Audio {
    /** @brief The distinction between an unobstructed segment and a missing response is mandatory. */
    enum class AudioRaycastState : std::uint8_t {
        Missing,
        Clear,
        Blocked
    };

    /** @brief First blocking hit. A missing material is valid for an unclassified obstruction. */
    struct AudioRaycastHit final {
        AudioAcousticQueryId query;
        AudioRaycastState state{AudioRaycastState::Missing};
        std::optional<AudioAcousticMaterialReference> material;
    };

    /** @brief Borrowed application adapter. Geometry, masks and self-exclusion remain with the host. */
    class IAudioOcclusionQueryPhase {
    public:
        virtual ~IAudioOcclusionQueryPhase() = default;

        /** @brief Confirm the exact provider and physics query safe point without issuing a ray.
         * @param provider Admitted Audio provider identity.
         * @param generation Expected provider generation.
         * @param update Exact control update owning these segments.
         * @return True only inside the permitted non-real-time query phase.
         */
        [[nodiscard]] virtual bool IsCurrent(AudioAcousticProviderId provider, std::uint64_t generation,
                                             std::uint64_t update) const noexcept = 0;

        /** @brief Trace a bounded batch of listener-to-source segments in issue order.
         * @param queries Valid noncoincident segments. Neither span may be retained.
         * @param hits Same-length destination. Echo each exact query ID at its index. Leave unavailable entries empty.
         */
        virtual void Trace(std::span<const AudioAcousticQuery> queries, std::span<AudioRaycastHit> hits) noexcept = 0;
    };

    /** @brief Numeric control-side evidence. Only the linear gain needs to enter ordinary audio automation. */
    struct AudioOcclusionValue final {
        float occlusion{};
        float gain{1.0F};
        std::uint32_t remainingUpdates{};
        AudioRaycastHit hit;                                 /**< Latest accepted observation. Cleared immediately when fallback starts. */
        AudioAcousticQuery ray;                              /**< Exact accepted segment for overlays. Invalid during neutral recovery. */
        std::uint64_t ageUpdates{};                          /**< Control ticks since sampling. Zero when no segment is retained. */
        AudioAcousticStatus reason{AudioAcousticStatus::Ok}; /**< Ok for retained evidence, otherwise the neutral recovery cause. */
        std::uint64_t controlUpdate{};                       /**< Latest settled control tick, including neutral recovery without a ray. */
    };

    /** @brief Single control owner. No provider, world or callback borrow is retained across calls. */
    class AudioRaycastOcclusion final {
    public:
        /** @brief Construct on the non-rendering control thread.
         * @param owner Exact audio runtime.
         * @param blockedGain Linear fully occluded gain in [0,1]. Invalid profiles fail configuration.
         */
        explicit AudioRaycastOcclusion(AudioRuntimeId owner, float blockedGain = 0.25F) noexcept;
        AudioRaycastOcclusion(const AudioRaycastOcclusion &) = delete;
        AudioRaycastOcclusion &operator=(const AudioRaycastOcclusion &) = delete;

        /** @brief Admit or replace a provider. @param capabilities Must support occlusion. @return Ledger admission status. */
        [[nodiscard]] AudioAcousticStatus ConfigureProvider(const AudioAcousticProviderCapabilities &capabilities) noexcept;
        /** @brief Bind an exact generation. @param source Live source. @return Ledger admission status. */
        [[nodiscard]] AudioAcousticStatus BindSource(AudioAcousticSourceHandle source) noexcept;
        /** @brief Discard a source, its ramp and undispatched rays. @param source Live source. @return Ledger retirement status. */
        [[nodiscard]] AudioAcousticStatus RetireSource(AudioAcousticSourceHandle source) noexcept;

        /** @brief Settle the prior batch and select this update's segments outside rendering.
         * @param update Occlusion candidates and normal budget. The results span must be empty.
         * @param report Existing ledger diagnostics. Results correspond to the previous batch in issue order.
         * @return Ok or a structural rejection without consuming the previous observations.
         * @details Missing or malformed hits time out at this step. Coincident endpoints count against the budget
         * but resolve clear without invoking the adapter. Repeated equal targets do not restart ramps.
         */
        [[nodiscard]] AudioAcousticStatus Advance(const AudioAcousticUpdate &update, AudioAcousticReport &report) noexcept;

        /** @brief Dispatch once after Advance on the same thread. Only nonempty segment batches enter the approved query phase.
         * @param phase Synchronous host adapter. It must not reenter this owner.
         * @return ModeMismatch off-owner, QueryStale after dispatch, ProviderUnavailable for segments outside the phase, or Ok.
         */
        [[nodiscard]] AudioAcousticStatus QueryPhysics(IAudioOcclusionQueryPhase &phase) noexcept;

        /** @brief Copy the current smoothed control value for one exact source/listener pair.
         * @param source Live source generation.
         * @param listener Selected active listener.
         * @return No value before the first accepted observation or after ownership changes. Use unity in that case.
         */
        [[nodiscard]] std::optional<AudioOcclusionValue> Current(AudioAcousticSourceHandle source,
                                                                 AudioAcousticListenerHandle listener) const noexcept;

    private:
        struct Ramp final {
            AudioAcousticSourceHandle source;
            AudioOcclusionValue value;
            float target{};

            /** @brief Continue toward the current target with an exact final endpoint. */
            void Step(std::uint64_t updates) noexcept;
            /** @brief Retarget from the current level without extending an unchanged transition. */
            void Set(const AudioAcousticAppliedValue &applied, const AudioRaycastHit &hit) noexcept;
        };

        /** @brief Discard old-generation segments and gain without disturbing the current generation. */
        void Forget(std::uint32_t slot, std::uint32_t keepGeneration) noexcept;
        /** @brief Construct the accepted segments in ledger issue order. */
        void Prepare(std::span<const AudioAcousticQueryOutcome> decisions) noexcept;
        /** @brief Apply accepted evidence and neutral fallback from a settled ledger batch. */
        void Smooth(const AudioAcousticReport &report, std::uint64_t elapsed) noexcept;

        const std::thread::id ownerThread_{std::this_thread::get_id()};
        const float blockedGain_;
        AudioAcousticQueryLedger ledger_;
        AudioAcousticProviderCapabilities provider_;
        AudioAcousticListenerHandle listener_;
        std::uint64_t update_{};
        bool dispatched_{true};
        bool querying_{};
        std::array<AudioAcousticQuery, MaximumAudioAcousticSources> rays_{};
        std::size_t count_{};
        std::array<AudioRaycastHit, MaximumAudioAcousticSources> hits_{};
        std::array<AudioAcousticResult, MaximumAudioAcousticSources> results_{};
        std::array<Ramp, MaximumAudioAcousticSources> ramps_{};
    };
}  // namespace Horo::Audio
