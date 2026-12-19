#include "Horo/Network/SpatialInterest.h"

#include "Horo/Network/NetworkErrors.h"

#include <algorithm>

namespace Horo::Network {
    namespace {
        using Position = std::array<std::int64_t, 3>;
        constexpr std::size_t Coincident = Position{}.size();  // No split axis when every coordinate is identical.

        /** @brief Unsigned subtraction represents even the full signed coordinate span exactly. */
        [[nodiscard]] std::uint64_t Distance(const std::int64_t a, const std::int64_t b) noexcept {
            return static_cast<std::uint64_t>(std::max(a, b)) - static_cast<std::uint64_t>(std::min(a, b));
        }

        /** @brief Debit one squared axis at a time so the sum of three squares cannot wrap. */
        [[nodiscard]] bool Inside(const Position &point, const Position &viewer, const std::uint32_t radius) noexcept {
            auto remaining = std::uint64_t{radius} * radius;
            for (std::size_t axis = 0; axis < point.size(); ++axis) {
                const auto distance = Distance(point[axis], viewer[axis]);
                if (distance > radius || distance * distance > remaining)
                    return false;
                remaining -= distance * distance;
            }
            return true;
        }
    }  // namespace

    /** @copydoc SpatialInterestIndex::Build */
    Result<SpatialInterestIndex> SpatialInterestIndex::Build(const SpatialInterestCut cut, const NetworkCountLimit maximumObjects,
                                                             const std::span<SpatialInterestPoint> points) {
        using Index = Result<SpatialInterestIndex>;
        if (!cut.session.IsValid() || !cut.authority.IsValid() || !cut.generation || !maximumObjects.IsValid())
            return Index::Failure(MakeError(NetworkErrors::ReplicationWorldInvalid));
        if (points.size() > maximumObjects.value)
            return Index::Failure(MakeError(NetworkErrors::ReplicationWorldCapacityExceeded));

        std::ranges::sort(points, {}, &SpatialInterestPoint::object_);
        std::uint64_t previousSlot{};
        for (const auto &point : points) {
            if (!point.object_.IsValid() || point.object_.Epoch() != cut.authority || point.object_.Slot() == previousSlot)
                return Index::Failure(MakeError(NetworkErrors::NetworkObjectIdentityInvalid));
            previousSlot = point.object_.Slot();
        }
        Partition(points);
        return Index::Success(SpatialInterestIndex{cut, maximumObjects, points});
    }

    /** @copydoc SpatialInterestIndex::Partition */
    void SpatialInterestIndex::Partition(const std::span<SpatialInterestPoint> points) {
        if (points.size() < 2)
            return;
        // Splitting the widest axis also prunes flat scenes and long narrow corridors.
        std::size_t axis{};
        std::uint64_t widest{};
        for (std::size_t i = 0; i < 3; ++i) {
            const auto [low, high] = std::ranges::minmax_element(points, {}, [i](const auto &p) {
                return p.position_[i];
            });
            const auto width = Distance(low->position_[i], high->position_[i]);
            if (width > widest) {
                widest = width;
                axis = i;
            }
        }
        const auto middle = points.size() / 2;
        std::ranges::nth_element(points, points.begin() + middle, [axis](const auto &a, const auto &b) {
            if (a.position_[axis] != b.position_[axis])
                return a.position_[axis] < b.position_[axis];
            return a.object_ < b.object_;
        });
        points[middle].axis_ = widest == 0 ? Coincident : axis;
        Partition(points.first(middle));
        Partition(points.subspan(middle + 1));
    }

    /** @copydoc SpatialInterest::Create */
    Result<SpatialInterest> SpatialInterest::Create(const SpatialInterestIndex &index, const NetworkPeerId recipient,
                                                    const Math::WorldCoordinate64 &viewer, const SpatialInterestRadii radii,
                                                    const SpatialInterestHistory previous) {
        using Projection = Result<SpatialInterest>;
        if (!recipient.IsValid() || radii.enter > radii.exit)
            return Projection::Failure(MakeError(NetworkErrors::ReplicationWorldInvalid));
        const auto &cut = index.cut_;
        const InterestQuery query{cut.session, cut.authority, recipient, cut.generation, cut.tick};
        if (previous.members.size() > index.maximumObjects_.value)
            return Projection::Failure(MakeError(NetworkErrors::ReplicationWorldCapacityExceeded));
        if (!previous.members.empty() &&
            (previous.cut.session != cut.session || previous.cut.authority != cut.authority || previous.cut.recipient != recipient ||
             previous.cut.generation != cut.generation || previous.cut.tick >= cut.tick))
            return Projection::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
        return Projection::Success(SpatialInterest{index, query, viewer, radii, previous.members});
    }

    /** @copydoc SpatialInterest::SpatialInterest */
    SpatialInterest::SpatialInterest(const SpatialInterestIndex &index, const InterestQuery query, const Math::WorldCoordinate64 &viewer,
                                     const SpatialInterestRadii radii, const std::span<const NetworkObjectId> previous) noexcept
        : query_(query), viewer_(viewer.Millimeters()), radii_(radii), points_(index.points_), previous_(previous) {}

    /** @copydoc SpatialInterest::Collect */
    bool SpatialInterest::Collect(const InterestQuery &query, InterestWriter &writer) const noexcept {
        if (query != query_)
            return false;
        NetworkObjectId prior;
        for (const auto &member : previous_) {
            if (!writer.Visit() || !member.IsValid() || member.Epoch() != query.authority || member.Slot() <= prior.Slot())
                return false;
            prior = member;
        }
        return Visit(points_, writer);
    }

    /** @copydoc SpatialInterest::Visit */
    bool SpatialInterest::Visit(const std::span<const SpatialInterestPoint> points, InterestWriter &writer) const noexcept {
        if (points.empty())
            return true;
        if (!writer.Visit())
            return false;
        const auto middle = points.size() / 2;
        const auto &point = points[middle];
        // Only retained members can qualify beyond the entry sphere.
        const auto radius = previous_.empty() ? radii_.enter : radii_.exit;
        if (point.axis_ == Coincident) {
            if (!Inside(point.position_, viewer_, radius))
                return true;
            // Each in-range occurrence still consumes its own visit and membership checks.
            return Consider(point, writer) && Visit(points.first(middle), writer) && Visit(points.subspan(middle + 1), writer);
        }
        if (!Consider(point, writer))
            return false;
        const auto viewer = viewer_[point.axis_];
        const auto split = point.position_[point.axis_];
        const bool overlap = Distance(viewer, split) <= radius;
        if ((viewer < split || overlap) && !Visit(points.first(middle), writer))
            return false;
        if (viewer > split || overlap)
            return Visit(points.subspan(middle + 1), writer);
        return true;
    }

    /** @copydoc SpatialInterest::Consider */
    bool SpatialInterest::Consider(const SpatialInterestPoint &point, InterestWriter &writer) const noexcept {
        if (Inside(point.position_, viewer_, radii_.enter))
            return writer.Emit(point.object_);
        if (previous_.empty() || !Inside(point.position_, viewer_, radii_.exit))
            return true;
        auto members = previous_;
        while (!members.empty()) {
            if (!writer.Visit())
                return false;
            const auto middle = members.size() / 2;
            if (members[middle] == point.object_)
                return writer.Emit(point.object_);
            members = members[middle] < point.object_ ? members.subspan(middle + 1) : members.first(middle);
        }
        return true;
    }
}  // namespace Horo::Network
