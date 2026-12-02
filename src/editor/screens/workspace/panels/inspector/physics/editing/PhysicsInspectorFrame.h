#pragma once

/** @file PhysicsInspectorFrame.h @brief Mounted Physics draft field groups and action controls. */

#include "PhysicsInspectorWidgets.h"

#include <cstdint>

namespace Horo::Editor {
    /** @brief One action emitted after the editable Physics fields are drawn. */
    enum class PhysicsInspectorFrameAction : std::uint8_t {
        None,
        Apply,
        Cancel
    };

    /**
     * @brief Draws body, collider, and constraint fields in authored order and resolves Apply or Cancel.
     * @param draft Panel-owned draft. Only its editable fields change during this call.
     * @param references Borrowed profile and material choices for this frame.
     * @param commandAvailable Whether the host action slot remains available after selection and earlier controls.
     * @param context Borrowed GUI services for the active Inspector frame.
     * @return The detached action. Cancel takes precedence over Apply.
     */
    [[nodiscard]] PhysicsInspectorFrameAction DrawPhysicsInspectorFrame(PhysicsInspectorDraft &draft,
                                                                        PhysicsInspectorWidgets::ColliderReferences references,
                                                                        bool commandAvailable, const EditorGuiContext &context);
}  // namespace Horo::Editor
