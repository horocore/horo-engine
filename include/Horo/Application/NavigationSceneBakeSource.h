#pragma once

/** @file NavigationSceneBakeSource.h @brief Owned authored Scene evidence shared by bake and preview. */

#include "Horo/Assets/AssetId.h"
#include "Horo/Foundation/Paths.h"
#include "Horo/Foundation/Sha256.h"
#include "Horo/Scene/SceneSourceDocument.h"

namespace Horo::Application {
    /** @brief Canonically decoded authored Scene with its stable asset identity and exact source evidence. */
    struct NavigationSceneBakeSource final {
        Assets::AssetId asset;
        ProjectPath path;
        Sha256Digest digest;
        SceneSource::SceneSourceDocument document;
    };
}  // namespace Horo::Application
