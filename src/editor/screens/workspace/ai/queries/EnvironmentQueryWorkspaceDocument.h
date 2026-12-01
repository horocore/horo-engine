#pragma once

/** @file EnvironmentQueryWorkspaceDocument.h @brief Authored Environment Query and scene preview projection. */

#include "Horo/AI/EnvironmentQueryAuthoring.h"
#include "Horo/Assets/AssetId.h"
#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "Horo/Foundation/Result.h"
#include "Horo/Foundation/Sha256.h"
#include "Horo/Runtime/Scene/EntityIdentity.h"
#include "Horo/Scene/SceneObjectId.h"
#include "editor/core/document/EditorDocumentRevision.h"

#include <cstdint>
#include <memory>
#include <optional>

namespace Horo::AI {
    class EnvironmentQueryAsset;
    class QuerySchemaRegistry;
    struct QueryDebugSnapshot;
}  // namespace Horo::AI

namespace Horo::Editor {
    struct DocumentRecoveryRecord;

    /** @brief Result of checking a saved query against the application's current descriptor registry. */
    enum class QueryDescriptorAvailability : std::uint8_t {
        RegistryUnavailable,
        Incompatible,
        Validated
    };

    /** @brief Owner-published state of a read-only Scene preview. */
    enum class EnvironmentQueryPreviewStatus : std::uint8_t {
        Idle,
        Running,
        Ready,
        Stale,
        Cancelled,
        Failed
    };

    /** @brief Exact authored Scene and installed preview scene pinned before worker submission. */
    struct EnvironmentQueryPreviewScene final {
        DocumentRevision document;
        SceneSource::SceneObjectId anchor;
        Runtime::SceneRuntimeId runtime;
        std::uint64_t structure{};
        std::optional<SceneSource::SceneObjectId> target; /**< The distinct secondary Scene selection when required by the query. */
    };

    /** @brief Workspace-only evidence, with no runtime apply or navigation capability. */
    struct EnvironmentQueryPreviewView final {
        EnvironmentQueryPreviewStatus status{EnvironmentQueryPreviewStatus::Idle};
        EnvironmentQueryPreviewScene scene;
        std::shared_ptr<const AI::QueryDebugSnapshot> snapshot;
        std::optional<Error> diagnostic;
    };

    /** @brief An immutable, registered Environment Query source in a normal workspace document. */
    struct EnvironmentQueryWorkspaceDocument final {
        DocumentIdentity identity;
        Assets::AssetId asset;
        Sha256Digest source;
        std::shared_ptr<const AI::EnvironmentQueryAsset> query;
        QueryDescriptorAvailability descriptors{QueryDescriptorAvailability::RegistryUnavailable};
        EnvironmentQueryPreviewView preview;
        std::optional<AI::BuiltinPointQuerySettings> settings;
        std::optional<AI::BuiltinPerceptionQuerySettings> perception;
        std::uint64_t revision{1};
        bool dirty{};
        bool canUndo{};
        bool canRedo{};
        bool conflict{};
        std::optional<Error> diagnostic;
        std::shared_ptr<const DocumentRecoveryRecord> recovery;
        std::shared_ptr<const AI::QuerySchemaRegistry> authoringSchema;
    };
}  // namespace Horo::Editor
