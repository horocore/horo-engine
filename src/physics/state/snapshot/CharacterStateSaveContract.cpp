#include "CharacterStateSaveContract.h"

#include "../../internal/CharacterRestoreInput.h"
#include "../../internal/CharacterSceneFixedAccess.h"
#include "../../world/state/PhysicsWorldStateRestartAccess.h"
#include "Horo/Physics/PhysicsWorld.h"
#include "Horo/Runtime/Save/SaveErrors.h"
#include "PhysicsStateSaveContract.h"

#include <algorithm>
#include <new>

namespace Horo::Physics::Detail {
    namespace {
        using namespace Runtime;

        SaveParticipantId Participant() {
            return SaveParticipantId::Parse("horo.character.world.state.v1").Value();
        }

        SaveRecordId Record() {
            return SaveRecordId::Parse("81b078b5-393c-48af-a298-34a16a9ac542").Value();
        }

        bool MatchesSupport(const PhysicsWorld &world, const Character::Detail::CharacterRestoreTarget &target) noexcept {
            if (!target.support)
                return true;
            const auto &resolved = target.support->resolution;
            if (resolved.body.has_value() != (resolved.binding.body != 0))
                return false;
            std::optional<PhysicsStateBodyBinding> body;
            if (resolved.body)
                body = PhysicsStateBodyBinding{resolved.binding.body, *resolved.body};
            return PhysicsWorldStateRestartAccess::MatchesSupport(world, {resolved.binding.shape, resolved.shape}, body);
        }

        /** @brief Pin the solver only for the current Scene and verify support IDs against its configured handle map. */
        Result<PhysicsStateSnapshotLease> CaptureSolver(PhysicsWorld &physics, const RuntimeSaveCaptureProvenance &provenance,
                                                        std::span<const Character::CharacterStateSource> sources) {
            using Outcome = Result<PhysicsStateSnapshotLease>;
            if (!provenance.capturedState.IsValid() || !provenance.epoch.IsValid() || !provenance.registryGeneration ||
                !provenance.sceneRevision || !provenance.sceneIncarnation || sources.empty())
                return Outcome::Failure(MakeError(SaveErrors::CaptureContextInvalid));
            if (sources.size() > Character::CharacterStateLimits{}.controllers)
                return Outcome::Failure(MakeError(SaveErrors::CaptureBudgetExceeded));
            if (std::ranges::any_of(sources, [&](const auto &source) {
                return source.controller.sceneGeneration != provenance.sceneIncarnation;
            }))
                return Outcome::Failure(MakeError(SaveErrors::CaptureContextInvalid));
            auto snapshot = physics.CaptureState();
            if (snapshot.HasError())
                return snapshot;
            for (const auto &source : sources)
                if (source.shape && !PhysicsWorldStateRestartAccess::MatchesSupport(physics, *source.shape, source.body))
                    return Outcome::Failure(MakeError(Character::CharacterErrors::HandleStale));
            return snapshot;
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

    /** @copydoc CharacterSaveHeader */
    Character::CharacterCheckpointHeaderV1 CharacterSaveHeader(const CharacterSaveProfile &profile, std::uint64_t structuralRevision,
                                                               const PhysicsStateWorldView &world,
                                                               const PhysicsStateCompatibility &compatibility,
                                                               std::span<const std::byte> solver) {
        return {.committedTick = world.completedTick,
                .sceneRevision = profile.sceneRevision,
                .structuralRevision = structuralRevision,
                .worldIdentity = profile.worldIdentity,
                .originRevision = profile.originRevision,
                .origin = profile.origin,
                .collisionSchema = profile.collisionSchema,
                .profileRevision = profile.profileRevision,
                .physicsCheckpoint = ComputeSha256(solver),
                .determinismFingerprint = compatibility.build};
    }

    /** @copydoc CharacterStateSaveAdapter::CaptureJoined */
    Result<CharacterSaveCut> CharacterStateSaveAdapter::CaptureJoined(Character::CharacterWorld &world, PhysicsWorld &physics,
                                                                      const RuntimeSaveCaptureProvenance &provenance,
                                                                      const CharacterSaveProfile &profile,
                                                                      std::span<const Character::CharacterStateSource> sources) {
        using Outcome = Result<CharacterSaveCut>;
        auto snapshot = CaptureSolver(physics, provenance, sources);
        if (snapshot.HasError())
            return Outcome::Failure(std::move(snapshot).ErrorValue());
        CharacterSaveCut cut{.provenance = provenance, .physics = std::move(snapshot).Value()};
        cut.expected = CharacterSaveHeader(profile, provenance.sceneRevision, cut.physics->World(), cut.physics->Compatibility(),
                                           cut.physics->Bytes());
        auto bytes = Character::CaptureCharacterState(world, physics, cut.expected, sources);
        if (bytes.HasError())
            return Outcome::Failure(std::move(bytes).ErrorValue());
        cut.bytes = std::move(bytes).Value();
        try {
            cut.roster.reserve(sources.size());
            for (const auto &source : sources)
                cut.roster.push_back(source.binding);
        } catch (const std::bad_alloc &) {
            return Outcome::Failure(MakeError(SaveErrors::CaptureBudgetExceeded));
        }
        return Outcome::Success(std::move(cut));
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
            input.expected.determinismFingerprint != snapshot->Compatibility().build ||
            input.expected.physicsCheckpoint != ComputeSha256(snapshot->Bytes()))
            return Outcome::Failure(MakeError(Character::CharacterErrors::QuerySnapshotStale));
        if (input.targets.size() > Character::CharacterStateLimits::MaximumControllers)
            return Outcome::Failure(MakeError(Character::CharacterErrors::CapacityExceeded));
        for (const auto &target : input.targets)
            if (!MatchesSupport(physics, target))
                return Outcome::Failure(MakeError(Character::CharacterErrors::HandleStale));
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
            cut->expected.determinismFingerprint != cut->physics->Compatibility().build ||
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
