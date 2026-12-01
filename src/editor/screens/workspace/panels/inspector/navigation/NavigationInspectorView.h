#pragma once

/** @file NavigationInspectorView.h @brief Detached presentation of portable Navigation component drafts. */

#include "NavigationInspectorSession.h"

#include <optional>
#include <string_view>

namespace Horo::Editor {
    struct EditorGuiContext;

    /** @brief Navigation selection plus host admission facts borrowed for one draw. */
    struct NavigationInspectorView final {
        NavigationInspectorInput selection;
        std::string_view editError;
        bool canEdit{};   /**< Workspace admits editing the current selection. */
        bool canSubmit{}; /**< Workspace has room for a new frame action. */
    };

    /** @brief Draws shared typed Navigation controls for the selected objects or the exact Prefab member.
     * @param session Panel-owned drafts, refreshed against the current owner and selection.
     * @param frame Borrowed selection and admission facts.
     * @param context Frame services.
     * @return An explicit Apply request for the workspace to admit, if requested. */
    [[nodiscard]] std::optional<NavigationInspectorRequest> DrawNavigationInspectorView(NavigationInspectorSession &session,
                                                                                        const NavigationInspectorView &frame,
                                                                                        const EditorGuiContext &context);
}  // namespace Horo::Editor
