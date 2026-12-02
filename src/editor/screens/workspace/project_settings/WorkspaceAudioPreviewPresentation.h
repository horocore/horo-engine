#pragma once

/** @file WorkspaceAudioPreviewPresentation.h @brief Scene Audio preview evidence for the mounted Inspector. */

#include "Horo/Editor/AudioComponentPreviewState.h"
#include "Horo/Foundation/ErrorCode.h"

#include <optional>

namespace Horo::Editor {
    /** @brief Availability, latest captured output and diagnostic owned by the workspace presentation. */
    struct WorkspaceAudioPreviewPresentation final {
        bool available{};
        std::optional<AudioComponentPreviewSnapshot> snapshot;
        std::optional<Error> failure;
    };
}  // namespace Horo::Editor
