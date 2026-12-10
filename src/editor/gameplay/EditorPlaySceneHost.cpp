#include "EditorPlaySceneHost.h"

#include "EditorPlaySaveSession.h"
#include "Horo/AI/AIErrors.h"
#include "Horo/Gameplay/GameplayErrors.h"
#include "Horo/Runtime/Save/SaveErrors.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"

namespace Horo::Editor {
    /** @copydoc EditorPlaySceneHost::QueueDecisionReload */
    Result<void> EditorPlaySceneHost::QueueDecisionReload(const EditorPlayDecisionReloadRequest &) {
        return Result<void>::Failure(MakeError(AI::AIErrors::RuntimeUnavailable));
    }

    /** @copydoc EditorPlaySceneHost::ConfigureDecisionProviders */
    Result<void> EditorPlaySceneHost::ConfigureDecisionProviders(const Runtime::RuntimeSceneDefinition &,
                                                                 const EditorPlayDecisionProviderSource &, const CancellationToken &) {
        return Result<void>::Failure(MakeError(Runtime::SaveErrors::CompositionUnsupported));
    }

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

    /** @copydoc EditorPlaySceneHost::ConfigureSaveSession */
    Result<void> EditorPlaySceneHost::ConfigureSaveSession(std::vector<PlaySaveGameplayBinding>,
                                                           std::shared_ptr<Gameplay::BehaviorRuntimeSceneOwner>) {
        return Result<void>::Failure(MakeError(Runtime::SaveErrors::CompositionUnsupported));
    }

    /** @copydoc EditorPlaySceneHost::RetireSaveSession */
    bool EditorPlaySceneHost::RetireSaveSession() noexcept {
        auto *save = SaveSession();
        if (!save)
            return true;
        save->BeginRetirement();
        return save->IsSettled();
    }

    /** @copydoc EditorPlaySceneHost::CommitSceneChanges */
    Result<void> EditorPlaySceneHost::CommitSceneChanges(const Runtime::FrameContext &frame) {
        return Scenes().OnPhase(Runtime::RuntimePhase::CommitDeferredLifecycleChanges, frame);
    }

    /** @copydoc EditorPlaySceneHost::OnRuntimeFixedUpdate */
    Result<void> EditorPlaySceneHost::OnRuntimeFixedUpdate(const Runtime::FixedStepContext &context) {
        return FixedUpdate(Gameplay::FixedDeltaTime{static_cast<double>(context.fixedDelta.ToNanoseconds()) / 1'000'000'000.0});
    }
}  // namespace Horo::Editor
