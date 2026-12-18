#include "EditorPlaySaveHostRestore.h"
#include "EditorPlaySavePhysicsServices.h"
#include "Horo/Runtime/Save/SaveErrors.h"

#include <algorithm>

namespace Horo::Application::Internal {
    namespace {
        using namespace Runtime;

        /** @brief The solver installs both owners atomically. This participant verifies that the exact declared
         * dependency owns the prepared Character state throughout application and reference fixup. */
        class CharacterReceipt final : public IStagedRestoreParticipant {
        public:
            using IStagedRestoreParticipant::FixupReferences;

            CharacterReceipt(std::shared_ptr<PlaySaveCharacterRecord> record, const StagedRestoreContext &context,
                             const CanonicalStateParticipantDescriptor &descriptor)
                : record_(std::move(record)), context_(context),
                  requirement_{descriptor.participant, descriptor.schemaVersion, descriptor.scope} {}

            const StagedRestoreParticipantRequirement &Requirement() const noexcept override {
                return requirement_;
            }

            Result<void> Decode(const StagedRestoreContext &context) override {
                if (context != context_ || !record_ || !record_->revision || record_->bytes.empty() ||
                    record_->bytes.size() > Character::CharacterStateLimits{}.bytes)
                    return Result<void>::Failure(MakeError(SaveErrors::RestoreContextInvalid));
                return Result<void>::Success();
            }

            Result<void> Validate(const StagedRestoreContext &context) override {
                if (context != context_ || !record_ || !record_->expected || record_->expected->structuralRevision != record_->revision)
                    return Result<void>::Failure(MakeError(SaveErrors::RestoreTransitionInvalid));
                return Result<void>::Success();
            }

            Result<void> Instantiate(const StagedRestoreContext &context) override {
                if (auto valid = Validate(context); valid.HasError())
                    return valid;
                const auto owner = record_->prepared.lock();
                if (!owner || !record_->dependency)
                    return Result<void>::Failure(MakeError(SaveErrors::RestoreParticipantInvalid));
                return owner->CheckPrepared();
            }

            const ICanonicalRestorePreparedState *PreparedState() const noexcept override {
                return record_ && !record_->prepared.expired() ? record_.get() : nullptr;
            }

            Result<void> ApplyState(const ICanonicalRestoreDependencyLookup &dependencies) override {
                if (!record_ || !record_->dependency ||
                    dependencies.Find(Physics::Detail::PhysicsStateSaveParticipant()) != record_->dependency)
                    return Result<void>::Failure(MakeError(SaveErrors::RestoreParticipantInvalid));
                return Instantiate(context_);
            }

            Result<void> FixupReferences(const ICanonicalRestoreDependencyLookup &dependencies) override {
                return ApplyState(dependencies);
            }

            void PublishPrepared() noexcept override {
                record_.reset();
            }

            void RollbackPrepared() noexcept override {
                record_.reset();
            }

        private:
            std::shared_ptr<PlaySaveCharacterRecord> record_;
            StagedRestoreContext context_;
            StagedRestoreParticipantRequirement requirement_;
        };
    }  // namespace

    /** @copydoc PlaySaveRestoreSource::StageLifecycle */
    Result<void> PlaySaveRestoreSource::StageLifecycle(Runtime::RuntimeSaveRestoreStaging &staging,
                                                       const Runtime::ValidatedSaveArchive &archive,
                                                       std::shared_ptr<Gameplay::BehaviorRuntimeRestoreCandidate> candidate,
                                                       const Runtime::PersistentEntityIdentityMap &identities) const {
        if (!lifecycle_)
            return Result<void>::Success();
        const auto descriptor = Gameplay::BehaviorLifecycleParticipant();
        const auto &rows = archive.Manifest().participants;
        const auto saved = std::ranges::find(rows, descriptor.participant, &Runtime::SaveManifestParticipant::participant);
        const auto bytes = archive.SelectChunk(Gameplay::BehaviorLifecycleRecord());
        if (bytes.HasError())
            return Result<void>::Failure(bytes.ErrorValue());
        if (saved == rows.end() || !bytes.Value())
            return Result<void>::Failure(MakeError(Runtime::SaveErrors::CaptureIncomplete));
        auto receipt = lifecycle_->StageRestore(saved->schemaVersion, Gameplay::BehaviorLifecycleRecord(), *bytes.Value(),
                                                std::move(candidate), identities);
        if (receipt.HasError())
            return Result<void>::Failure(receipt.ErrorValue());
        staging.participants.push_back(std::move(receipt).Value());
        return Result<void>::Success();
    }

    /** @copydoc PlaySaveRestoreSource::StagePhysics */
    Result<void> PlaySaveRestoreSource::StagePhysics(Runtime::RuntimeSaveRestoreStaging &staging,
                                                     const std::shared_ptr<const Runtime::ValidatedSaveArchive> &archive,
                                                     const Runtime::SaveParticipantRegistrySnapshot &participants,
                                                     Runtime::RuntimeSceneView scene,
                                                     const Runtime::PersistentEntityIdentityMap &identities) const {
        if (!schema_->physics)
            return Result<void>::Success();
        const auto *registered = participants.Find(Physics::Detail::PhysicsStateSaveParticipant());
        if (!physics_ || !physicsFence_ || !context_ || !registered)
            return Result<void>::Failure(MakeError(Runtime::SaveErrors::ParticipantAdapterMissing));
        if (registered->Descriptor() != *schema_->physics)
            return Result<void>::Failure(MakeError(Runtime::SaveErrors::CaptureRegistryStale));
        auto bytes = archive->SelectChunk(Physics::Detail::PhysicsStateSaveRecord());
        if (bytes.HasError())
            return Result<void>::Failure(bytes.ErrorValue());
        if (!bytes.Value())
            return Result<void>::Failure(MakeError(Runtime::SaveErrors::CaptureIncomplete));
        auto selected = std::move(bytes).Value();
        auto source = std::make_shared<const std::vector<std::byte>>(std::move(*selected));
        std::shared_ptr<PlaySaveCharacterRecord> characters;
        const auto descriptor = Physics::Detail::CharacterStateSaveDescriptor();
        if (schema_->UsesCharacters()) {
            const auto *peer = participants.Find(descriptor.participant);
            const auto core = PreparedScene();
            if (!peer || peer->Descriptor() != descriptor || !core || !core->characterSceneRevision)
                return Result<void>::Failure(MakeError(Runtime::SaveErrors::CaptureRegistryStale));
            auto payload = archive->SelectChunk(descriptor.ownedRecords.front());
            if (payload.HasError() || !payload.Value())
                return Result<void>::Failure(MakeError(Runtime::SaveErrors::CaptureIncomplete));
            characters = std::make_shared<PlaySaveCharacterRecord>();
            characters->revision = core->characterSceneRevision;
            characters->bytes = std::move(*payload.Value());
        }
        auto receipt = physics_->StageRestore(std::move(source), *context_, scene, identities, cancellation_, physicsFence_, characters);
        if (receipt.HasError())
            return Result<void>::Failure(receipt.ErrorValue());
        staging.participants.push_back(std::move(receipt).Value());
        if (characters)
            staging.participants.push_back(std::make_unique<CharacterReceipt>(std::move(characters), *context_, descriptor));
        return Result<void>::Success();
    }

    Result<void> PlaySaveFinalCheck::ValidateAndArm() {
        if (physics_) {
            if (const auto armed = physics_->ValidateAndArm(); armed.HasError())
                return armed;
        }
        return supplement_ ? supplement_->ValidateAndArm() : Result<void>::Success();
    }

    std::shared_ptr<Runtime::IStagedRestoreFinalPublicationCheck> PlaySaveRestoreSource::FinalCheck() const noexcept {
        return finalCheck_;
    }
}  // namespace Horo::Application::Internal
