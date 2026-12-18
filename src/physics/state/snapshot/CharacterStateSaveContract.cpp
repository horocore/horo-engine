#include "CharacterStateSaveContract.h"

#include "../../internal/CharacterRestoreInput.h"
#include "../../internal/CharacterSceneFixedAccess.h"
#include "Horo/Physics/PhysicsWorld.h"
#include "Horo/Runtime/Save/SaveErrors.h"
#include "PhysicsStateSaveContract.h"

#include <algorithm>

namespace Horo::Physics::Detail {
    namespace {
        using namespace Runtime;

        SaveParticipantId Participant() {
            return SaveParticipantId::Parse("horo.character.world.state.v1").Value();
        }

        SaveRecordId Record() {
            return SaveRecordId::Parse("81b078b5-393c-48af-a298-34a16a9ac542").Value();
        }
    }  // namespace

    /** @copydoc CharacterStateSaveDescriptor */
    CanonicalStateParticipantDescriptor CharacterStateSaveDescriptor() {
        return {.participant = Participant(),
                .schemaVersion = ParticipantSchemaVersion::Create(1).Value(),
                .scope = SaveParticipantScope::RuntimeScene,
                .roles = SaveParticipantRole::Capture | SaveParticipantRole::Restore,
                .required = true,
                .limits = {Character::CharacterStateLimits{}.bytes, 1, 1},
                .dependencies = {PhysicsStateSaveParticipant()},
                .ownedRecords = {Record()}};
    }

    /** @copydoc CharacterStateSaveAdapter::PrepareRestore */
    Result<std::unique_ptr<Character::CharacterWorld>> CharacterStateSaveAdapter::PrepareRestore(
        std::unique_ptr<Character::CharacterWorld> candidate, PhysicsWorld &physics,
        const Character::Detail::CharacterRestoreInput &input) {
        using Outcome = Result<std::unique_ptr<Character::CharacterWorld>>;
        const auto restored = physics.CaptureState();
        if (restored.HasError())
            return Outcome::Failure(restored.ErrorValue());
        const auto &snapshot = restored.Value();
        if (input.expected.committedTick != snapshot->World().completedTick ||
            input.expected.physicsCheckpoint != ComputeSha256(snapshot->Bytes()))
            return Outcome::Failure(MakeError(Character::CharacterErrors::QuerySnapshotStale));
        return Character::Detail::CharacterSceneFixedAccess::PreparePortableRestore(std::move(candidate), physics, input);
    }

    /** @copydoc Runtime::ICanonicalStateAdapter::Capture */
    Result<CanonicalCaptureDisposition> CharacterStateSaveAdapter::Capture(const CanonicalCaptureContext &context,
                                                                           ICanonicalCaptureSink &sink) const {
        using Outcome = Result<CanonicalCaptureDisposition>;
        if (owner_ != std::this_thread::get_id() || context.participant != Participant() || context.schemaVersion.Value() != 1 ||
            context.scope != SaveParticipantScope::RuntimeScene || !source_)
            return Outcome::Failure(MakeError(SaveErrors::CaptureRegistryStale));
        const auto cut = source_();
        if (!cut || cut->provenance != context.provenance)
            return Outcome::Failure(MakeError(SaveErrors::CaptureContextInvalid));
        const auto &budget = context.admission;
        if (!budget.operationRecords || !budget.participantRecords || !budget.operationSegments ||
            cut->bytes.size() > std::min({budget.operationPayloadBytes, budget.participantPayloadBytes, budget.maximumCopiedRecordBytes}))
            return Outcome::Failure(MakeError(SaveErrors::CaptureBudgetExceeded));
        if (!cut->physics.IsValid() || cut->expected.committedTick != cut->physics->World().completedTick ||
            cut->expected.structuralRevision != context.provenance.sceneRevision ||
            cut->expected.physicsCheckpoint != ComputeSha256(cut->physics->Bytes()))
            return Outcome::Failure(MakeError(SaveErrors::CaptureContextInvalid));
        const auto decoded = Character::CharacterStateCodecV1::Decode(cut->bytes, cut->expected, cut->roster);
        if (decoded.HasError())
            return Outcome::Failure(decoded.ErrorValue());
        if (auto written = sink.WriteCopied(Record(), cut->bytes); written.HasError())
            return Outcome::Failure(written.ErrorValue());
        return Outcome::Success(CanonicalCaptureDisposition::Captured);
    }
}  // namespace Horo::Physics::Detail
