#pragma once

/** @file AudioMiddlewareBanks.h
 * @brief Control-only activation of complete cooked middleware bank and event generations.
 */

#include "AudioMiddlewareEventBridge.h"

#include <memory>

namespace Horo::Audio::Internal {
    struct MiddlewareBankTag;
    struct MiddlewareLanguageTag;
    using MiddlewareBankId = AudioAssetIdentity<MiddlewareBankTag>;
    using MiddlewareLanguageId = AudioStableIdentity<MiddlewareLanguageTag>;
    using MiddlewareDigest = std::array<std::uint8_t, 32>;
    inline constexpr std::size_t MaximumMiddlewareBanks = 32;

    /** @brief Exact target and version family pinned by host composition before bank resolution. */
    struct MiddlewareBankProfile final {
        AudioContributionId adapter;
        std::uint32_t adapterVersion{};
        std::uint32_t sdkVersion{};
        std::uint32_t bankFormat{};
        std::uint32_t platform{};
        std::uint32_t architecture{};
        std::uint32_t licenseClass{};
        bool operator==(const MiddlewareBankProfile &) const = default;
    };

    /** @brief StreamedMedia names a package asset whose lease pins the prepared stream provider and resident buffers. */
    enum class MiddlewareBankRole : std::uint8_t {
        Initialization,
        Events,
        StreamedMedia
    };

    /** @brief Artifact identity shared by the cooked manifest and independently verified host receipt. */
    struct MiddlewareBankIdentity final {
        MiddlewareBankId id;
        MiddlewareBankRole role{};
        MiddlewareLanguageId language; /**< Unassigned for neutral content. Initialization is always neutral. */
        MiddlewareBankProfile profile;
        std::uint64_t projectRevision{};
        MiddlewareDigest content{};
        MiddlewareDigest manifest{}; /**< Covers event bindings, parameter schema and the complete dependency graph. */
        std::uint64_t residentBytes{};
        bool operator==(const MiddlewareBankIdentity &) const = default;
    };

    /** @brief Every non-initialization record must depend transitively on the one initialization bank. */
    struct CookedMiddlewareBank final {
        MiddlewareBankIdentity identity;
        std::span<const MiddlewareBankId> dependencies;
    };

    /** @brief Host-only evidence. The host verifies package integrity and obtains a license decision before admission. */
    struct MiddlewareBankLease final {
        MiddlewareBankIdentity identity;
        std::uint64_t contentGeneration{};
        bool approved{};
        std::shared_ptr<const void> resident; /**< Pins the complete ready bank or stream, including its adapter code. */
    };

    /** @brief Each registered event must have exactly one loaded owning bank. */
    struct MiddlewareEventBank final {
        StableEventId event;
        MiddlewareBankId bank;
    };

    /** @brief Complete borrowed load candidate. The owner selects the language and supplies all required dependencies. */
    struct MiddlewareBankLoad final {
        MiddlewareBridgeConfig registry;
        MiddlewareLanguageId language;
        std::uint64_t projectRevision{};
        MiddlewareDigest manifest{};
        std::span<const CookedMiddlewareBank> banks;
        std::span<const MiddlewareEventBank> owners;
        std::span<const MiddlewareBankLease> leases;
    };

    /** @brief An internal adapter must also acknowledge that every non-voice reader has detached. */
    class MiddlewareBankAdapter : public MiddlewareEventAdapter {
    public:
        /** @brief Check callbacks, queues, rings and external views on control after proxy release.
         * @param generation Exact retiring content. @return True only at a verified safe point.
         */
        [[nodiscard]] virtual bool Quiescent(std::uint64_t generation) const noexcept = 0;
    };

    /** @brief Typed activation and teardown outcomes. Only Loaded replaces the complete last-good generation. */
    enum class MiddlewareBankStatus : std::uint8_t {
        Invalid,
        Incompatible,
        MissingDependency,
        InvalidRegistry,
        NotReady,
        Capacity,
        Busy,
        Stale,
        Loaded,
        Unloaded
    };

    /** @brief Check a complete cooked catalog independently of runtime leases and epochs.
     * @param catalog Host-supplied immutable bank and binding tables. @param profile Required version and target.
     * @return True only for a compatible, fully rooted catalog with complete event ownership.
     */
    [[nodiscard]] bool ValidateMiddlewareBankCatalog(const MiddlewareBankLoad &catalog, const MiddlewareBankProfile &profile) noexcept;

    /** @brief Exclusive control owner of the bridge and active generation leases.
     * @details Prepare candidates off callback. Any replacement must fit alongside the pinned generation
     * and wait for every current instance and external reader to retire. Nested control calls during
     * adapter operations or lease disposal return Busy until the complete transaction finishes.
     */
    class AudioMiddlewareBanks final {
    public:
        /** @brief Pin the host contract. @param budget Shared native/event policy. @param adapter Trusted internal adapter.
         * @param profile Required target. @param maximumBytes Peak resident capacity including reload overlap.
         * @pre Budget and adapter outlive this owner, all posts, and all retirement acknowledgements.
         */
        AudioMiddlewareBanks(AudioMiddlewareVoiceBudget &budget, MiddlewareBankAdapter &adapter, MiddlewareBankProfile profile,
                             std::uint64_t maximumBytes) noexcept;
        /** @brief Destroy only on detached control. @pre A busy generation must remain owned until Unload succeeds. */
        ~AudioMiddlewareBanks();
        AudioMiddlewareBanks(const AudioMiddlewareBanks &) = delete;
        AudioMiddlewareBanks &operator=(const AudioMiddlewareBanks &) = delete;

        /** @brief Publish a complete generation while idle. @param candidate Trusted prepared package and registry.
         * @return Loaded or typed rejection preserving the previous mapping and leases.
         */
        [[nodiscard]] MiddlewareBankStatus Load(const MiddlewareBankLoad &candidate) noexcept;
        /** @brief Rebind an identical mapping after an idle device epoch change without reloading banks.
         * @param registry Current generation with the newly acknowledged output.
         * @return Loaded on success. A changed mapping requires a new complete content generation.
         */
        [[nodiscard]] MiddlewareBankStatus Rebind(const MiddlewareBridgeConfig &registry) noexcept;
        /** @brief Close new posts and wait for exact retirement. @param generation Active content generation.
         * @return Busy while pinned, Unloaded on success or idempotent retry, Stale for zero or a different generation.
         */
        [[nodiscard]] MiddlewareBankStatus Unload(std::uint64_t generation) noexcept;
        /** @brief Route through the normal event bridge only while banks are leased.
         * @param frame Complete normalized work. @param now Current sample cursor.
         * @param admission Canonical projection for a post. @return Ordinary bridge outcome.
         */
        [[nodiscard]] MiddlewareEventOutcome Submit(const AudioFrontendFrame &frame, std::uint64_t now,
                                                    const AudioVoiceAdmissionRequest *admission = nullptr);
        /** @brief Drain existing posts even during unload. @param report Ordered counts.
         * @param sampleFrame Current sample cursor. @param failed Terminal failure. @return Correlated bridge outcome.
         */
        [[nodiscard]] MiddlewareEventOutcome Observe(const AudioMiddlewareVoiceReport &report, std::uint64_t sampleFrame,
                                                     bool failed = false) noexcept;

        /** @brief Inspect the pinned generation's charge. @return Resident bytes, including streamed buffers. */
        [[nodiscard]] std::uint64_t ResidentBytes() const noexcept {
            return residentBytes_;
        }

    private:
        /** @brief Query the complete retirement barrier for the active generation. */
        [[nodiscard]] bool Idle() const noexcept;

        AudioMiddlewareVoiceBudget &budget_;
        MiddlewareBankAdapter &adapter_;
        AudioMiddlewareEventBridge bridge_;
        const MiddlewareBankProfile profile_;
        const std::uint64_t maximumBytes_;
        std::array<std::shared_ptr<const void>, MaximumMiddlewareBanks> leases_{};
        std::uint64_t generation_{};
        std::uint64_t residentBytes_{};
        bool draining_{};
        bool calling_{}; /**< Exclusive control lane only. Includes final release of retired package leases. */
    };
}  // namespace Horo::Audio::Internal
