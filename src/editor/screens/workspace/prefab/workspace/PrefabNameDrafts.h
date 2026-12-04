#pragma once

/** @file PrefabNameDrafts.h @brief Retained workspace input buffers for the mounted Prefab source. */

#include "Horo/Prefab/PrefabHardLimits.h"
#include "editor/screens/workspace/EditorWorkspaceView.h"
#include "editor/screens/workspace/prefab/document/PrefabDocumentCommands.h"

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace Horo::Editor {
    /** @brief Keeps bounded editable names until the exact source publication changes. */
    struct EditorWorkspaceView::PrefabNameDrafts final {
        /** @brief Refreshes the edit buffers for a changed source publication. @param source Current mounted source snapshot. */
        void Refresh(const PrefabDocumentSnapshot &source);

        std::optional<PrefabDocumentFence> fence;
        std::string widgetScope;
        std::vector<std::array<char, Prefab::PrefabHardLimits::ObjectNameBytes + 1>> names;
    };
}  // namespace Horo::Editor
