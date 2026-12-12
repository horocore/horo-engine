#pragma once

/** @file XRHandJointSpaces.h @brief Shared space identity checks for joint publication and direct gesture evaluation. */
#include "Horo/XR/XRHandTracking.h"

namespace Horo::XR::HandTrackingInternal {
    /** @brief A live space slot cannot change generation or meaning within one hand observation.
     * @param joints Bounded records with populated samples. Different slots may have independent generations.
     * @return True when every source is compatible with the common target and all preceding sources.
     */
    [[nodiscard]] inline bool ConsistentHandSpaces(std::span<const XRHandJointRecord> joints) noexcept {
        if (joints.empty() || joints.size() > XRHandTrackingHardLimits::JointsPerHand || !joints.front().sample)
            return false;
        const auto &target = joints.front().sample->Target();
        for (std::size_t index = 0; index < joints.size(); ++index) {
            const auto &sample = joints[index].sample;
            if (!sample || sample->Target() != target)
                return false;
            const auto &source = sample->Source();
            // A provider can publish the entire hand in one shared space.
            if (index > 0 && source == joints[index - 1].sample->Source())
                continue;
            const auto conflicts = [&source](const XRCoordinateSpace &other) {
                return source.id.slot.index == other.id.slot.index && source != other;
            };
            if (conflicts(target))
                return false;
            for (const auto &prior : joints.first(index))
                if (conflicts(prior.sample->Source()))
                    return false;
        }
        return true;
    }
}  // namespace Horo::XR::HandTrackingInternal
