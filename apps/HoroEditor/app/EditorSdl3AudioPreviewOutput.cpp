#include "EditorSdl3AudioPreviewOutput.h"

#if HORO_EDITOR_AUDIO_SDL3
#include "Horo/Audio/Internal/Sdl3AudioBackend.h"
#endif

namespace Horo::Editor {
    /** @copydoc MakeSdl3AudioPreviewOutput */
    Result<EditorAudioPreviewBackend> MakeSdl3AudioPreviewOutput(const Audio::AudioRuntimeId owner) {
#if HORO_EDITOR_AUDIO_SDL3
        auto created = Audio::Backend::CreateSdl3AudioBackend({owner, 1});
        if (created.HasError())
            return Result<EditorAudioPreviewBackend>::Failure(created.ErrorValue());
        auto *backend = created.Value().get();
        return Result<EditorAudioPreviewBackend>::Success({std::move(created).Value(), [backend] {
            return backend->AdvanceControl();
        }});
#else
        static_cast<void>(owner);
        return Result<EditorAudioPreviewBackend>::Failure(MakeError(AudioComponentPreviewErrors::ProviderUnavailable));
#endif
    }
}  // namespace Horo::Editor
