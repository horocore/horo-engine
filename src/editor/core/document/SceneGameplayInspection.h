#pragma once

/** @file SceneGameplayInspection.h @brief Compatibility inspection of detached authored gameplay components. */

#include "Horo/Foundation/ErrorCode.h"
#include "Horo/Gameplay/ComponentInspectionStatus.h"
#include "Horo/Gameplay/ComponentTypeId.h"
#include "Horo/Scene/SceneObjectId.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Horo::Gameplay {
    class ComponentRegistry;
}

namespace Horo::SceneSource {
    struct SceneObjectSnapshot;
}

namespace Horo::Editor {
    /** @brief One authored gameplay component that cannot be activated by the current project generation. */
    struct SceneGameplayComponentIssue {
        SceneSource::SceneObjectId object;
        std::size_t componentIndex{};
        Gameplay::ComponentTypeId typeId;
        std::uint32_t schemaVersion{};
        Gameplay::ComponentInspectionStatus status{Gameplay::ComponentInspectionStatus::MissingDescriptor};
        std::optional<Error> validationError;
    };

    /** @brief Deterministically ordered compatibility findings for one scene snapshot. */
    struct SceneGameplayInspection {
        std::vector<SceneGameplayComponentIssue> issues;

        /** @brief Reports whether any component blocks activation. */
        [[nodiscard]] bool HasBlockingIssues() const noexcept {
            return !issues.empty();
        }
    };

    /**
     * @brief Inspects opaque authored gameplay components without mutating their payloads.
     * @param objects Immutable scene objects from one coherent document snapshot.
     * @param registry Frozen component descriptors for the active project generation.
     * @return Stable object/type ordered findings for missing or incompatible components.
     * @details Borrows the objects and registry synchronously. Findings own their identity and diagnostic values.
     */
    [[nodiscard]] SceneGameplayInspection InspectSceneGameplayComponents(std::span<const SceneSource::SceneObjectSnapshot> objects,
                                                                         const Gameplay::ComponentRegistry &registry);
}  // namespace Horo::Editor
