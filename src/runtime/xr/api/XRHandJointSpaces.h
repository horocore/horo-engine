#pragma once

/** @file XRHandJointSpaces.h @brief Shared space identity checks for joint publication and direct gesture evaluation. */
#include "Horo/XR/XRHandTracking.h"

namespace Horo::XR::HandTrackingInternal {
    /** @brief A session slot identifies only one live coordinate space at a given cutoff. */
    [[nodiscard]] inline bool SpaceConflict(const XRCoordinateSpace &left, const XRCoordinateSpace &right) noexcept {
        return left.id.slot.index == right.id.slot.index && left != right;
    }

    /** @brief A live space slot cannot change generation or meaning within one hand observation.
     * @param joints Bounded records with populated samples. Different slots may have independent generations.
     * @param palm Optional tracked pose for the same hand device.
     * @return True when every source is compatible with the common target and all preceding sources.
     */
    [[nodiscard]] inline bool ConsistentHandSpaces(std::span<const XRHandJointRecord> joints,
                                                   const XRPoseSample *palm = nullptr) noexcept {
        if (joints.empty() || joints.size() > XRHandTrackingHardLimits::JointsPerHand || !joints.front().sample)
            return false;
        const auto &target = joints.front().sample->Target();
        const auto conflictsWithPalm = [palm](const XRCoordinateSpace &space) {
            return palm && (SpaceConflict(space, palm->Source()) || SpaceConflict(space, palm->Target()));
        };
        if (conflictsWithPalm(target))
            return false;
        for (std::size_t index = 0; index < joints.size(); ++index) {
            const auto &sample = joints[index].sample;
            if (!sample || sample->Target() != target)
                return false;
            const auto &source = sample->Source();
            // A provider can publish the entire hand in one shared space.
            if (index > 0 && source == joints[index - 1].sample->Source())
                continue;
            if (SpaceConflict(source, target) || conflictsWithPalm(source))
                return false;
            for (const auto &prior : joints.first(index))
                if (SpaceConflict(source, prior.sample->Source()))
                    return false;
        }
        return true;
    }
}  // namespace Horo::XR::HandTrackingInternal
