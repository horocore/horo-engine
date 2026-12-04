#pragma once

/** @file EnvironmentQueryPreviewRequest.h @brief Detached Editor Environment Query preview request. */

#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "Horo/Foundation/Sha256.h"
#include "Horo/Scene/SceneObjectId.h"
#include "editor/core/document/EditorDocumentRevision.h"

#include <cstdint>
#include <memory>
#include <optional>

namespace Horo::AI {
    struct QueryDebugSnapshot;
}

namespace Horo::Editor {
    /** @brief One workspace-only preview action. */
    enum class EnvironmentQueryPreviewAction : std::uint8_t {
        Run,
        Cancel,
        FocusCandidate
    };

    /** @brief A request correlated to the exact saved query and current authored Scene. */
    struct EnvironmentQueryPreviewRequest final {
        DocumentInstanceId instance;
        Sha256Digest source;
        DocumentRevision scene;
        std::optional<SceneSource::SceneObjectId> anchor;
        EnvironmentQueryPreviewAction action{EnvironmentQueryPreviewAction::Run};
        std::optional<SceneSource::SceneObjectId> target;
        std::shared_ptr<const AI::QueryDebugSnapshot> previewEvidence; /**< Exact presented publication for candidate navigation. */
        std::optional<std::uint32_t> candidate;
    };
}  // namespace Horo::Editor
