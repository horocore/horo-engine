#pragma once

/** @file PrefabCreationIntent.h @brief Captured selection and destination for prefab creation. */

#include "Horo/Scene/SceneObjectId.h"

#include <cstdint>
#include <filesystem>

namespace Horo::Editor {
    /** @brief Selection fence captured before opening the transient filename workflow. */
    struct PrefabCreationIntent final {
        SceneSource::SceneObjectId root;
        std::uint64_t documentRevision{};
        std::uint64_t replacementEpoch{};
        std::filesystem::path destination;
    };
}  // namespace Horo::Editor
