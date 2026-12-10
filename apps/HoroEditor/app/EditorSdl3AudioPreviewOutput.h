#pragma once
#include "EditorAudioPreviewHost.h"

namespace Horo::Editor {
    /** @brief Requests an SDL3 preview output for an editor audio runtime.
     * @param owner Runtime that owns the output.
     * @return The prepared output or a typed error, including ProviderUnavailable when SDL3 support is absent.
     */
    [[nodiscard]] Result<EditorAudioPreviewBackend> MakeSdl3AudioPreviewOutput(Audio::AudioRuntimeId owner);
}  // namespace Horo::Editor
