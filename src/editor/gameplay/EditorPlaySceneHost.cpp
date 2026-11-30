#include "EditorPlaySceneHost.h"

#include "Horo/Gameplay/GameplayErrors.h"

namespace Horo::Editor {
    /** @copydoc EditorPlaySceneHost::QueueInitialScene */
    Result<void> EditorPlaySceneHost::QueueInitialScene(const Runtime::RuntimeSceneDefinition &definition,
                                                       const EditorPlayChildSceneSource *source, const CancellationToken &cancellation) {
        if (source)
            return Result<void>::Failure(MakeError(Gameplay::GameplayErrors::InvalidBehaviorComponent,
                                                   "Play requires an installed child Scene readiness owner for this document."));
        if (cancellation.IsCancellationRequested())
            return Result<void>::Failure(
                MakeError(Gameplay::GameplayErrors::InvalidBehaviorComponent, "Play Scene preparation was cancelled."));
        return Scenes().QueuePreparation(definition);
    }
}  // namespace Horo::Editor
