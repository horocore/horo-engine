#pragma once

/** @file PrefabDocumentPresentation.h @brief Detached Prefab document values for Editor presentation. */
#include "Horo/Assets/AssetSourceTypes.h"
#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "Horo/Foundation/Sha256.h"
#include "Horo/Math/SceneMath.h"
#include "Horo/Prefab/PrefabObjectIdentity.h"
#include "Horo/Prefab/PrefabSourceRevision.h"
#include "editor/screens/workspace/prefab/PrefabReviewState.h"

#include <cstdint>
#include <memory>
#include <string>
#include <variant>

namespace Horo::Prefab {
    class PrefabDocument;
}

namespace Horo::Editor {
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

    using PrefabSourceEdit = std::variant<RenamePrefabObject, TransformPrefabObject>;

    /** @brief Immutable comparison and exact disk identity reviewed by the workspace owner. */
    struct PrefabExternalComparison final {
        Assets::AssetSourceIdentity observed;
        PrefabExternalDifferences differences;
    };

    /** @brief Immutable source/session projection; dirty/saved/recovery and runtime state are independent. */
    struct PrefabDocumentSnapshot final {
        DocumentIdentity identity;
        PrefabDocumentFence fence;
        std::shared_ptr<const Prefab::PrefabDocument> source;
        Prefab::PrefabSourceRevision sourceRevision;
        Assets::AssetSourceIdentity acceptedSource;
        Sha256Digest savedState;
        std::uint64_t recoveryRevision{};
        std::uint64_t previewRevision{};
        bool dirty{};
        bool externalConflict{};
        bool canUndo{};
        bool canRedo{};
        bool stageActive{};
        std::shared_ptr<const PrefabExternalComparison> externalComparison;
        bool keepExternalDraft{};
    };
}  // namespace Horo::Editor
