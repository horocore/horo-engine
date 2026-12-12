#pragma once

/**
 * @file PerceptionSpatialBroadphase.h
 * @brief Scene-scoped immutable spatial candidate snapshots for headless perception workers.
 */

#include "Horo/AI/BlackboardInstance.h"
#include "Horo/AI/PerceptionDescriptorRegistry.h"
#include "Horo/AI/PerceptionFiltering.h"
#include "Horo/Foundation/CancellationToken.h"
#include "Horo/Math/WorldCoordinate64.h"
#include "Horo/Runtime/Scene/RuntimeSceneView.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace Horo::AI {
    namespace Detail {
        struct PerceptionGroupPublication;
    }

    /** @brief Fixed hard ceilings for one scene publication and allocation-free candidate query. */
    struct PerceptionSpatialLimits final {
        static constexpr std::size_t Sources = 8192;
        static constexpr std::size_t Listeners = 2048;
        static constexpr std::size_t SensesPerRecord = AiControllerPerceptionEndpoints::MaximumSenses;
        static constexpr std::size_t CandidatesPerQuery = 128;
        static constexpr std::uint64_t RadiusMillimeters = 1'000'000;
    };

    /** @brief Owner-supplied, declared source facts captured after the scene structural safe point. */
    struct PerceptionSpatialSource final {
        Runtime::EntityRef entity;        /**< Exact active scene and entity generation. */
        Math::WorldCoordinate64 position; /**< Canonical global position, never a rebased float view. */
        std::uint64_t layers{};           /**< Non-zero source layer bitset. */
        std::uint64_t affiliation{};      /**< Host-defined affiliation identity; zero denotes unaligned. */
        std::array<SenseTypeId, PerceptionSpatialLimits::SensesPerRecord> senses{}; /**< Supported typed senses. */
        std::size_t senseCount{};                                                   /**< Active non-empty prefix of senses. */
        PerceptionTeamId team;                                                      /**< Gameplay-owned source team. */
        std::uint64_t listenerMask{~std::uint64_t{}};                               /**< Source disclosure to listener layers. */
        PerceptionGameplayVisibility visibility{PerceptionGameplayVisibility::Everyone};
        CancellationToken ownerCancellation; /**< Optional exact gameplay-owner lifetime captured at publication. */
    };

    /** @brief Owner-supplied listener position and exact generation captured at the same safe point. */
    struct PerceptionSpatialListener final {
        Runtime::EntityRef entity;                                                  /**< Exact active scene and entity generation. */
        Math::WorldCoordinate64 position;                                           /**< Canonical global listener position. */
        std::array<SenseTypeId, PerceptionSpatialLimits::SensesPerRecord> senses{}; /**< Enabled typed senses. */
        std::size_t senseCount{};                                                   /**< Active non-empty prefix of senses. */
        PerceptionParticipantFilter filtering;                                      /**< Listener layers, source mask and team. */
        PerceptionListenerFilter admission;                                         /**< Typed affiliation and team admission. */
        CancellationToken ownerCancellation;                                        /**< Optional exact gameplay-owner lifetime. */
    };

    /** @brief Affiliation test applied to a source's host-defined stable affiliation identity. */
    enum class PerceptionAffiliationFilter : std::uint8_t {
        Any,
        Same,
        Different,
        Count,
    };

    /** @brief Bounded worker query against one fixed publication. */
    struct PerceptionSpatialQuery final {
        Runtime::EntityRef listener;       /**< Listener in the same immutable publication. */
        SenseTypeId sense;                 /**< Exact sense supported by both listener and source. */
        std::uint64_t radiusMillimeters{}; /**< Inclusive exact range, at most RadiusMillimeters. */
        std::uint64_t visibleLayers{};     /**< Non-zero bitset intersected with source layers. */
        PerceptionAffiliationFilter affiliationFilter{PerceptionAffiliationFilter::Any};
        std::uint64_t affiliation{};                                                /**< Comparison identity for Same or Different. */
        std::size_t maximumCandidates{PerceptionSpatialLimits::CandidatesPerQuery}; /**< In [1, CandidatesPerQuery]. */
        bool includeSelf{}; /**< Normally a listener does not sense its own source record. */
    };

    /** @brief One immutable candidate value; consumers must revalidate liveness before acting in a later scene revision. */
    struct PerceptionSpatialCandidate final {
        Runtime::EntityRef entity;
        Math::WorldCoordinate64 position;
        std::uint64_t layers{};
        std::uint64_t affiliation{};
    };

    /** @brief Fixed-storage, stable-identity-ordered result and explicit capacity truncation. */
    struct PerceptionSpatialResult final {
        std::array<PerceptionSpatialCandidate, PerceptionSpatialLimits::CandidatesPerQuery> candidates{};
        std::size_t count{};
        bool truncated{};
        std::size_t examinedSources{}; /**< Number of leaf records inspected after spatial pruning. */
    };

    /** @brief Immutable scene-generation snapshot borrowed by workers without any Scene pointer or callback. */
    class PerceptionSpatialSnapshot final {
    public:
        /** @brief Frozen spatial input facts, borrowed for the lifetime of this snapshot. */
        struct InputView final {
            std::span<const PerceptionSpatialSource> sources;
            std::span<const PerceptionSpatialListener> listeners;
            const PerceptionFilteringPolicy &filtering;
        };

        /** @brief Borrows the exact input records and admission policy for diagnostics.
         * @return Frozen source and listener records and the filtering policy used by this publication.
         * @details Retain the snapshot while using the view. Inputs do not include provider outputs or mutable Scene data.
         */
        [[nodiscard]] InputView Inputs() const & noexcept;
        InputView Inputs() const && = delete;
        /** @brief Returns the exact source scene incarnation. @return Non-zero runtime scene ID. */
        [[nodiscard]] Runtime::SceneRuntimeId Scene() const noexcept;
        /** @brief Checks whether this snapshot was prepared for the supplied current owner-thread Scene view. */
        [[nodiscard]] bool MatchesScene(const Runtime::RuntimeSceneView &scene) const noexcept;
        /** @brief Returns the owner's non-zero safe-point publication revision. @return Revision value. */
        [[nodiscard]] std::uint64_t Revision() const noexcept;
        /** @brief Returns this publication's revocable read lease for derived blackboard values.
         * @return Shared permission state, without Scene/publisher ownership. Revoked before replacement or teardown.
         */
        [[nodiscard]] std::shared_ptr<const BlackboardValueAuthorization> ReadAuthorization() const noexcept;
        /** @brief Returns read permission for detached observations under the current disclosure policy.
         * @return Permission that survives position-only refreshes for the same live endpoints.
         */
        [[nodiscard]] std::shared_ptr<const BlackboardValueAuthorization> ReadPolicyAuthorization() const noexcept;
        /** @brief Returns the admitted source count. @return At most Sources. */
        [[nodiscard]] std::size_t SourceCount() const noexcept;
        /** @brief Returns the admitted listener count. @return At most Listeners. */
        [[nodiscard]] std::size_t ListenerCount() const noexcept;
        /**
         * @brief Reads the frozen position used by candidate gathering and detailed sensing.
         * @param listener Exact listener incarnation in this publication.
         * @return Captured global position or a typed invalid/missing-listener failure.
         */
        [[nodiscard]] Result<Math::WorldCoordinate64> ListenerPosition(Runtime::EntityRef listener) const;
        /**
         * @brief Queries the frozen spatial index with no allocation or mutable scene access.
         * @param query Valid exact listener, sense, range and filters.
         * @return Identity-ordered bounded candidates, or typed invalid/missing-listener failure.
         */
        [[nodiscard]] Result<PerceptionSpatialResult> Query(const PerceptionSpatialQuery &query) const;

        /** @brief Checks exact frozen participants for publication or event routing, without a spatial range test.
         * @param listener Exact listener. @param source Exact source. @param sense Required sense.
         * @return False for undeclared participants, disabled senses or denied Gameplay policy.
         */
        [[nodiscard]] bool Allows(Runtime::EntityRef listener, Runtime::EntityRef source, SenseTypeId sense) const noexcept;

    private:
        friend class PerceptionSpatialBroadphase;
        friend struct Detail::PerceptionGroupPublication;

        struct Node final {
            std::array<std::int64_t, 3> minimum{};
            std::array<std::int64_t, 3> maximum{};
            std::size_t begin{};
            std::size_t end{};
            std::size_t left{};
            std::size_t right{};
        };

        [[nodiscard]] std::size_t BuildNode(std::size_t begin, std::size_t end);
        void Visit(std::size_t node, const PerceptionSpatialListener &listener, const PerceptionSpatialQuery &query,
                   PerceptionSpatialResult &result) const;

        Runtime::SceneRuntimeId scene_;
        Runtime::RuntimeSceneView::IncarnationIdentity sceneIdentity_;
        std::uint64_t revision_{};
        PerceptionFilteringPolicy filtering_;
        std::shared_ptr<BlackboardValueAuthorization> authorization_{std::make_shared<BlackboardValueAuthorization>()};
        std::shared_ptr<BlackboardValueAuthorization> policyAuthorization_;
        std::vector<PerceptionSpatialSource> sources_;
        std::vector<PerceptionSpatialListener> listeners_;
        std::vector<std::size_t> sourceOrder_; /**< BVH partition order, independent of the entity-ordered source records. */
        std::vector<Node> nodes_;
    };

    /** @brief Owner-thread transactional publication of declared scene facts at a structural safe point. */
    class PerceptionSpatialBroadphase final {
    public:
        PerceptionSpatialBroadphase() = default;
        PerceptionSpatialBroadphase(const PerceptionSpatialBroadphase &) = delete;
        PerceptionSpatialBroadphase &operator=(const PerceptionSpatialBroadphase &) = delete;
        /** @brief Revokes all derived read leases before this Scene publication owner is destroyed. */
        ~PerceptionSpatialBroadphase();
        /**
         * @brief Validates and publishes one complete listener/source set after a Scene structural commit.
         * @details The host projects only declared perception participants. A failed publication leaves Current unchanged;
         * retained old snapshots remain historical values, and new worker dispatch must use the newly published snapshot.
         * @param scene Fresh owner-thread scene view acquired after the safe point.
         * @param revision Non-zero, increasing per scene; a new scene incarnation starts a new sequence.
         * @param listeners Borrowed declared listeners and their captured global positions.
         * @param sources Borrowed declared sources and their captured global positions.
         * @param filtering Complete typed Gameplay policy; changes publish together with endpoint facts once.
         * @return Complete immutable snapshot or a typed invalid, stale, conflict or limit failure.
         * @throws std::bad_alloc When bounded private snapshot storage cannot be allocated.
         */
        [[nodiscard]] Result<std::shared_ptr<const PerceptionSpatialSnapshot>> Publish(const Runtime::RuntimeSceneView &scene,
                                                                                       std::uint64_t revision,
                                                                                       std::span<const PerceptionSpatialListener> listeners,
                                                                                       std::span<const PerceptionSpatialSource> sources,
                                                                                       const PerceptionFilteringPolicy &filtering = {});

        /** @brief Returns the latest successfully published snapshot. @return Shared immutable snapshot or null before publication. */
        [[nodiscard]] std::shared_ptr<const PerceptionSpatialSnapshot> Current() const noexcept;

        /** @brief Borrows current perception only for the exact live Scene instance.
         * @param scene Fresh owner-thread Scene view. @return Snapshot or null for a retired, foreign, or unpublished Scene.
         */
        [[nodiscard]] std::shared_ptr<const PerceptionSpatialSnapshot> CurrentFor(const Runtime::RuntimeSceneView &scene) const noexcept;

    private:
        friend struct Detail::PerceptionGroupPublication;
        /** @brief Validates and allocates a complete value snapshot, including admitted detached Scene memberships. */
        [[nodiscard]] Result<std::shared_ptr<const PerceptionSpatialSnapshot>> Prepare(
            const Runtime::RuntimeSceneView &scene, std::uint64_t revision, std::span<const PerceptionSpatialListener> listeners,
            std::span<const PerceptionSpatialSource> sources, const PerceptionFilteringPolicy &filtering,
            std::span<const Runtime::RuntimeEntityView> additions) const;
        /** @brief Runs only after the owner fence validates the prepared revision. */
        void PublishPrepared(std::shared_ptr<const PerceptionSpatialSnapshot> prepared,
                             const Runtime::RuntimeSceneView &scene = {}) noexcept;
        Runtime::RuntimeSceneView publicationScene_;
        std::shared_ptr<const PerceptionSpatialSnapshot> current_;
    };
}  // namespace Horo::AI
