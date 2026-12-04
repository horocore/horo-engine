#pragma once

/**
 * @file InspectorPanelInternal.h
 * @brief Private shared drawing helpers for Inspector panel translation units.
 */

#include "component_fields/InspectorComponentCard.h"
#include "editor/screens/workspace/panels/inspector/InspectorPanel.h"

namespace Horo::Editor::InspectorPanelDetail {
    /** @brief Geometry shared by the editable object title and its trailing controls. */
    struct ObjectTitleLayout {
        float uiScale;
        float rowHeight;
        float optionsWidth;
        float trailingWidth;
    };

    /** @brief Resolves object-title geometry from the active UI scale. */
    [[nodiscard]] inline ObjectTitleLayout ResolveObjectTitleLayout() {
        const float uiScale = Theme::GetActiveTokens().sizes.uiScale;
        const float optionsWidth = 30.0F * uiScale;
        return {.uiScale = uiScale,
                .rowHeight = 38.0F * uiScale,
                .optionsWidth = optionsWidth,
                .trailingWidth = optionsWidth + 6.0F * uiScale};
    }

    /** @brief Adopts a component-removal command when no earlier Inspector command won the frame. */
    [[nodiscard]] bool TryAdoptComponentRemoval(bool removeRequested, const SceneObject &object,
                                                EditorWorkspaceViewCommandData &command, ComponentType type);

}  // namespace Horo::Editor::InspectorPanelDetail
