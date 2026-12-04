#pragma once
/** @file TerrainToolSelection.h @brief Owner-lane transient terrain palette and selection, exposed read-only during Draw. */
#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "editor/screens/workspace/terrain/foliage/FoliagePaletteModel.h"
#include "editor/screens/workspace/terrain/foliage/FoliageSelectionModel.h"

namespace Horo::Editor {
    /** @brief One document's disposable tool state. The controller publishes const shared borrows; no source authority is retained. */
    struct TerrainToolSelection final {
        DocumentInstanceId document;
        FoliagePaletteModel palette;
        FoliageSelectionModel selection;
    };
}  // namespace Horo::Editor
