#include "EditorPlaySaveHostInternal.h"
#include "Horo/Runtime/Save/SaveErrors.h"

namespace Horo::Application::Internal {
    namespace {
        /** @brief Owner-only request preparation; session clears it before any worker dispatch.
         * Borrowed host state remains retained by the existing Save session retirement contract.
         */
        class PhysicsCapturePreparation final : public Runtime::IRuntimeSaveCapturePreparation {
        public:
            using PrepareFunction = std::function<Result<void>(const Runtime::SaveOperationHandle &)>;
            using Observe = std::function<Result<Runtime::RuntimeSaveCapturePreparationEvidence>()>;

            PhysicsCapturePreparation(PrepareFunction prepare, Observe observe)
                : prepare_(std::move(prepare)), observe_(std::move(observe)) {}

            Result<Runtime::RuntimeSaveCapturePreparationEvidence> Prepare(
                const Runtime::RuntimeSaveCapturePreparationContext &context) override {
                using Outcome = Result<Runtime::RuntimeSaveCapturePreparationEvidence>;
                if (context.cancellation.IsCancellationRequested())
                    return Outcome::Failure(MakeError(Runtime::SaveErrors::OperationCancelled));
                auto observed = observe_();
                if (observed.HasError())
                    return Outcome::Failure(observed.ErrorValue());
                if (!observed.Value().ready)
                    return observed;
                if (auto prepared = prepare_(context.operation); prepared.HasError())
                    return Outcome::Failure(prepared.ErrorValue());
                return observe_();  // Re-read actual host authority after cold preparation; never echo expected values.
            }

        private:
            PrepareFunction prepare_;
            Observe observe_;
        };
    }  // namespace

    /** @copydoc EditorPlaySaveHost::State::RegisterPhysicsCapture */
    Result<void> EditorPlaySaveHost::State::RegisterPhysicsCapture() {
        if (!schema->physics)
            return Result<void>::Success();
        if (!physics || *schema->physics != Physics::Detail::PhysicsStateSaveDescriptor())
            return Result<void>::Failure(MakeError(Runtime::SaveErrors::ParticipantAdapterMissing));
        const auto added = registry.Register(*schema->physics, std::make_shared<PlaySavePhysicsCapture>(physics));
        if (added.HasError())
            return Result<void>::Failure(added.ErrorValue());
        if (schema->UsesCharacters()) {
            auto peer = registry.Register(Physics::Detail::CharacterStateSaveDescriptor(), physics->BindCharacters());
            if (peer.HasError())
                return Result<void>::Failure(peer.ErrorValue());
        }
        return Result<void>::Success();
    }

    /** @copydoc EditorPlaySaveHost::State::ReleasePhysicsCapture */
    Result<void> EditorPlaySaveHost::State::ReleasePhysicsCapture() {
        if (!physics)
            return Result<void>::Success();
        if (schema->UsesCharacters()) {
            auto peer = registry.Unregister(Physics::Detail::CharacterStateSaveDescriptor().participant);
            if (peer.HasError())
                return Result<void>::Failure(peer.ErrorValue());
        }
        if (const auto removed = registry.Unregister(Physics::Detail::PhysicsStateSaveParticipant()); removed.HasError())
            return Result<void>::Failure(removed.ErrorValue());
        physics->CloseCapture();
        return Result<void>::Success();
    }

    Result<void> EditorPlaySaveHost::State::PrepareCaptureSources(const Runtime::SaveOperationHandle &operation) const {
        if (physics) {
            auto current = CurrentIdentities();
            if (current.HasError())
                return Result<void>::Failure(current.ErrorValue());
            if (const auto state = physics->PrepareCapture(current.Value()); state.HasError())
                return state;
        }
        if (supplementCapture) {
            supplementCapture->Use({});
            auto adapter = environment.supplement->prepareCapture(environment.storage.world, *environment.storage.entropy, operation);
            if (adapter.HasError())
                return Result<void>::Failure(adapter.ErrorValue());
            supplementCapture->Use(std::move(adapter).Value());
        }
        return Result<void>::Success();
    }

    /** @copydoc EditorPlaySaveHost::State::CapturePreparation */
    std::shared_ptr<Runtime::IRuntimeSaveCapturePreparation> EditorPlaySaveHost::State::CapturePreparation() const {
        if (!physics && !supplementCapture)
            return {};
        return std::make_shared<PhysicsCapturePreparation>([this](const Runtime::SaveOperationHandle &operation) {
            if (retiring || suspending || std::this_thread::get_id() != owner)
                return Result<void>::Failure(MakeError(Runtime::SaveErrors::LifecycleUnavailable));
            return PrepareCaptureSources(operation);
        }, [this]() {
            using Outcome = Result<Runtime::RuntimeSaveCapturePreparationEvidence>;
            if (retiring || suspending || std::this_thread::get_id() != owner)
                return Outcome::Failure(MakeError(Runtime::SaveErrors::LifecycleUnavailable));
            if (!physics)
                return Outcome::Success({authority->Generation(), Provenance(), true});
            auto ready = physics->CaptureReady();
            if (ready.HasError())
                return Outcome::Failure(ready.ErrorValue());
            return Outcome::Success({authority->Generation(), Provenance(), ready.Value()});
        });
    }
}  // namespace Horo::Application::Internal
