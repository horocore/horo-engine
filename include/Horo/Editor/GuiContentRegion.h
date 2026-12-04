#pragma once

/** @file GuiContentRegion.h @brief Screen-space bounds reserved for Editor content. */

namespace Horo::Editor {
    /** @brief Screen-space region reserved by the editor shell for active screen content. */
    struct GuiContentRegion {
        float x = 0.0F;
        float y = 0.0F;
        float width = 0.0F;
        float height = 0.0F;
    };
}  // namespace Horo::Editor
