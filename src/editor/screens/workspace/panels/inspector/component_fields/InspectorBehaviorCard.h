#pragma once

/** @file InspectorBehaviorCard.h @brief Shared editing view for one authored Behavior attachment. */

#include "Horo/Foundation/Paths.h"
#include "Horo/Gameplay/BehaviorComponent.h"

#include <optional>
#include <span>
#include <string>

namespace Horo::Gameplay {
    struct BehaviorDescriptor;
}

namespace Horo::Editor {
    struct EditorGuiContext;
    struct ReplicationInspectorProjection;
}  // namespace Horo::Editor

namespace Horo::Editor::InspectorPanelDetail {
    /** @brief Result of drawing one attached behavior card. */
    struct BehaviorCardResult {
        Gameplay::BehaviorComponent edited;
        bool committed{false};
        bool removeRequested{false};
        std::optional<ProjectPath> openScript{}; /**< Read-only source navigation, independent of behavior edits. */
    };

    /** @brief Present project-wide declaration failures independently of the selected behavior.
     * @param projection Borrowed owner publication or null if inspection is unavailable.
     * @param context Borrowed presentation services for the current frame. */
    void DrawReplicationDiagnostics(const ReplicationInspectorProjection *projection, const EditorGuiContext &context);

    /** @brief Draws the typed fields and actions for a single behavior attachment.
     * @param attached Authored attachment to copy into the transient draft.
     * @param descriptor Available field definition, or null when the type is unavailable.
     * @param enabledEntries Localized Off and On labels.
     * @param context Borrowed GUI services for the current draw.
     * @param customFields Fields already presented by a validated contribution.
     * @param replication Optional immutable type registrations for read-only inspection.
     * @return Proposed draft, commit flag and remove or source navigation gesture for host routing.
     */
    [[nodiscard]] BehaviorCardResult DrawBehaviorCard(const Gameplay::BehaviorComponent &attached,
                                                      const Gameplay::BehaviorDescriptor *descriptor,
                                                      std::span<const char *const, 2> enabledEntries, const EditorGuiContext &context,
                                                      std::span<const std::string> customFields = {},
                                                      const ReplicationInspectorProjection *replication = nullptr);
}  // namespace Horo::Editor::InspectorPanelDetail
