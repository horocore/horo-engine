#pragma once

/**
 * @file SpatialInterest.h
 * @brief Deterministic spatial routing from pinned global positions and per-peer hysteresis.
 */

#include "Horo/Math/WorldCoordinate64.h"
#include "Horo/Network/ReplicationInterest.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace Horo::Network {
    /** @brief One committed authority snapshot shared across all recipients. */
    struct SpatialInterestCut final {
        NetworkSessionGeneration session;
        ReplicationAuthorityEpoch authority;
        std::uint64_t generation{}; /**< Advance on Scene travel or scheduling profile replacement. */
        std::uint64_t tick{};
    };

    /** @brief Detached point storage. Global coordinates are independent of floating origin changes. */
    class SpatialInterestPoint final {
    public:
        /** @brief Empty slot, invalid until populated. */
        SpatialInterestPoint() = default;

        /**
         * @brief Projects one read-only replicated occurrence, without retaining its owner.
         * @param object Exact active object identity.
         * @param position Committed global position.
         */
        SpatialInterestPoint(NetworkObjectId object, const Math::WorldCoordinate64 &position) noexcept
            : object_(object), position_(position.Millimeters()) {}

    private:
        friend class SpatialInterestIndex;
        friend class SpatialInterest;

        NetworkObjectId object_;
        std::array<std::int64_t, 3> position_{};
        std::size_t axis_{};
    };

    /** @brief A borrowed balanced k-d tree. Prepare once per authority cut, never once per viewer. */
    class SpatialInterestIndex final {
    public:
        /**
         * @brief Validates and partitions detached storage in place, without allocating an additional world copy.
         * @param cut Exact committed world identity.
         * @param maximumObjects Pinned profile's maxNetworkObjects.
         * @param points Caller scratch, one point per live slot. May be reordered even on failure.
         * @return Immutable view or typed capacity or identity failure.
         * @pre Keep the backing storage alive and unchanged through every projection and query using this cut.
         */
        [[nodiscard]] static Result<SpatialInterestIndex> Build(SpatialInterestCut cut, NetworkCountLimit maximumObjects,
                                                                std::span<SpatialInterestPoint> points);

    private:
        friend class SpatialInterest;

        SpatialInterestIndex(SpatialInterestCut cut, NetworkCountLimit maximumObjects, std::span<const SpatialInterestPoint> points)
            : cut_(cut), maximumObjects_(maximumObjects), points_(points) {}

        static void Partition(std::span<SpatialInterestPoint> points);

        SpatialInterestCut cut_;
        NetworkCountLimit maximumObjects_;
        std::span<const SpatialInterestPoint> points_;
    };

    /** @brief Inclusive thresholds in exact millimetres, with exit at least as large as entry. */
    struct SpatialInterestRadii final {
        std::uint32_t enter{};
        std::uint32_t exit{};
    };

    /** @brief Last committed spatial membership for the same recipient and world generation. Empty on activation. */
    struct SpatialInterestHistory final {
        InterestQuery cut;
        std::span<const NetworkObjectId> members; /**< Strictly increasing, immutable and separate from output scratch. */
    };

    /** @brief Per-peer sphere query. Only a previously admitted exact occurrence may use the wider exit radius. */
    class SpatialInterest final : public IInterestProjection {
    public:
        /**
         * @brief Pins one viewer against an already prepared index. No traversal or allocation occurs here.
         * @param index Shared read-only cut.
         * @param recipient Exact active peer.
         * @param viewer Committed global location for this tick.
         * @param radii Entry and exit distances. The scheduler separately enforces dwell and transition limits.
         * @param previous Optional borrowed spatial history, kept pinned until the last query.
         * @return Projection or typed identity, policy or history failure.
         */
        [[nodiscard]] static Result<SpatialInterest> Create(const SpatialInterestIndex &index, NetworkPeerId recipient,
                                                            const Math::WorldCoordinate64 &viewer, SpatialInterestRadii radii,
                                                            SpatialInterestHistory previous = {});

        /** @copydoc IInterestProjection::Collect */
        [[nodiscard]] bool Collect(const InterestQuery &query, InterestWriter &writer) const noexcept override;

    private:
        SpatialInterest(const SpatialInterestIndex &index, InterestQuery query, const Math::WorldCoordinate64 &viewer,
                        SpatialInterestRadii radii, std::span<const NetworkObjectId> previous) noexcept;
        [[nodiscard]] bool Visit(std::span<const SpatialInterestPoint> points, InterestWriter &writer) const noexcept;
        /** @brief Restrict one identity-sorted cluster to its entry or retention radius. */
        [[nodiscard]] bool VisitCoincident(std::span<const SpatialInterestPoint> points, InterestWriter &writer) const noexcept;
        [[nodiscard]] bool Consider(const SpatialInterestPoint &point, InterestWriter &writer) const noexcept;

        InterestQuery query_;
        std::array<std::int64_t, 3> viewer_;
        SpatialInterestRadii radii_;
        std::span<const SpatialInterestPoint> points_;
        std::span<const NetworkObjectId> previous_;
    };
}  // namespace Horo::Network
