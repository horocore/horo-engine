#include "editor/core/document/SceneGameplayInspection.h"

#include "Horo/Gameplay/ComponentRegistry.h"
#include "Horo/Scene/SceneSourceModel.h"

#include <algorithm>

namespace Horo::Editor {
    /** @copydoc InspectSceneGameplayComponents */
    SceneGameplayInspection InspectSceneGameplayComponents(const std::span<const SceneSource::SceneObjectSnapshot> objects,
                                                           const Gameplay::ComponentRegistry &registry) {
        SceneGameplayInspection inspection;
        for (const SceneSource::SceneObjectSnapshot &object : objects) {
            for (std::size_t componentIndex = 0; componentIndex < object.components.gameplayComponents.size(); ++componentIndex) {
                const Gameplay::SerializedComponent &component = object.components.gameplayComponents[componentIndex];
                const Result<Gameplay::ComponentInspection> result = registry.Inspect(component);
                if (result.HasError()) {
                    inspection.issues.push_back(SceneGameplayComponentIssue{.object = object.id,
                                                                            .componentIndex = componentIndex,
                                                                            .typeId = component.typeId,
                                                                            .schemaVersion = component.schemaVersion,
                                                                            .status = Gameplay::ComponentInspectionStatus::InvalidEnvelope,
                                                                            .validationError = result.ErrorValue()});
                    continue;
                }
                if (result.Value().status != Gameplay::ComponentInspectionStatus::Current) {
                    inspection.issues.push_back(SceneGameplayComponentIssue{.object = object.id,
                                                                            .componentIndex = componentIndex,
                                                                            .typeId = component.typeId,
                                                                            .schemaVersion = component.schemaVersion,
                                                                            .status = result.Value().status});
                }
            }
        }
        std::ranges::sort(inspection.issues, [](const SceneGameplayComponentIssue &left, const SceneGameplayComponentIssue &right) {
            if (left.object != right.object)
                return left.object < right.object;
            if (left.typeId != right.typeId)
                return left.typeId < right.typeId;
            return left.componentIndex < right.componentIndex;
        });
        return inspection;
    }
}  // namespace Horo::Editor
