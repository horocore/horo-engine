#pragma once

/** @file InspectorContributionSnapshot.h @brief Borrowed authoring data for Inspector contribution preparation. */
#include "Horo/Scene/SceneObjectId.h"

#include <cstdint>
#include <optional>
#include <span>

namespace Horo::Gameplay {
    struct BehaviorDescriptor;
}

namespace Horo::Editor {
    struct InspectorProviderApproval;
    struct SceneObject;

    /** @brief Borrows read-side data only for the duration of a synchronization call. */
    struct InspectorContributionSnapshot final {
        std::span<const SceneObject> objects;
        std::span<const Gameplay::BehaviorDescriptor> availableBehaviors;
        std::span<const InspectorProviderApproval> approvals;
        std::optional<SceneSource::SceneObjectId> primarySelection;
        std::uint64_t documentRevision{};
        std::uint64_t documentGeneration{};
        std::uint64_t selectionRevision{};
        std::uint64_t behaviorRegistryRevision{};
        std::uint64_t approvalRevision{};
    };
}  // namespace Horo::Editor
