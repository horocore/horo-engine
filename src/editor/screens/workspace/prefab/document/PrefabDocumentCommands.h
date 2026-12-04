#pragma once

/** @file PrefabDocumentCommands.h @brief Source-owned Prefab edit values and command admission. */

#include "Horo/Assets/AssetId.h"
#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "Horo/Math/SceneMath.h"
#include "Horo/Prefab/PrefabObjectIdentity.h"

#include <cstdint>
#include <string>
#include <variant>

namespace Horo::Editor {
    /** @brief Closed prefab application intents; destructive decisions are explicit. */
    enum class PrefabDocumentAction {
        Save,
        Undo,
        Redo,
        Reload,
        DiscardAndReload,
        Recover,
        DiscardRecovery,
        DiscardAndClose,
        CompareExternal,
        KeepExternalDraft,
        SaveAs
    };

    /** @brief Exact source command admission; preview generations never authorize edits. */
    struct PrefabDocumentFence final {
        Assets::AssetId owner;
        DocumentInstanceId instance;
        std::uint64_t revision{};
    };

    /** @brief Semantic name edit of one source-owned local object. */
    struct RenamePrefabObject final {
        Prefab::LocalObjectId object;
        std::string name;
    };

    /** @brief Semantic local transform edit; derived scene IDs never enter source history. */
    struct TransformPrefabObject final {
        Prefab::LocalObjectId object;
        Math::Transform transform;
    };

    /** @brief Semantic edit submitted with its exact Prefab document fence. */
    using PrefabSourceEdit = std::variant<RenamePrefabObject, TransformPrefabObject>;
}  // namespace Horo::Editor
