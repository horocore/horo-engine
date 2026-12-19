#include "EditorPlaySavePhysicsArchive.h"

#include "CharacterStateSaveContract.h"
#include "Horo/Runtime/Save/SaveErrors.h"
#include "PhysicsStateSaveContract.h"

#include <algorithm>

namespace Horo::Application::Internal {
    /** @copydoc ValidatePlaySavePhysicsArchive */
    Result<PlaySavePhysicsReadPolicy> ValidatePlaySavePhysicsArchive(const Runtime::ValidatedSaveArchive &archive,
                                                                     const PlaySaveStorageSchema &schema) {
        using Outcome = Result<PlaySavePhysicsReadPolicy>;
        const auto expected = Physics::Detail::PhysicsStateSaveDescriptor();
        const auto &rows = archive.Manifest().participants;
        const auto found = std::ranges::find(rows, expected.participant, &Runtime::SaveManifestParticipant::participant);
        const auto character = Physics::Detail::CharacterStateSaveDescriptor();
        const auto peer = std::ranges::find(rows, character.participant, &Runtime::SaveManifestParticipant::participant);
        if (schema.UsesCharacters() != (peer != rows.end()))
            return Outcome::Failure(MakeError(Runtime::SaveErrors::CompositionUnsupported));
        if (peer != rows.end()) {
            if (!peer->required || peer->schemaVersion != character.schemaVersion || peer->chunks != character.ownedRecords)
                return Outcome::Failure(MakeError(Runtime::SaveErrors::CaptureRegistryStale));
            auto payload = archive.SelectChunk(character.ownedRecords.front());
            if (payload.HasError() || !payload.Value() || payload.Value()->empty())
                return Outcome::Failure(MakeError(Runtime::SaveErrors::CaptureIncomplete));
        }
        if (!schema.physics) {
            if (found != rows.end())
                return Outcome::Failure(MakeError(Runtime::SaveErrors::CompositionUnsupported));
            return Outcome::Success(PlaySavePhysicsReadPolicy::Unavailable);
        }
        if (*schema.physics != expected)
            return Outcome::Failure(MakeError(Runtime::SaveErrors::CaptureRegistryStale));
        if (found == rows.end())
            return Outcome::Failure(MakeError(Runtime::SaveErrors::CaptureIncomplete));
        if (found->schemaVersion != expected.schemaVersion || !found->required || found->chunks != expected.ownedRecords)
            return Outcome::Failure(MakeError(Runtime::SaveErrors::CaptureRegistryStale));
        const auto bytes = archive.SelectChunk(Physics::Detail::PhysicsStateSaveRecord());
        if (bytes.HasError())
            return Outcome::Failure(bytes.ErrorValue());
        if (!bytes.Value())
            return Outcome::Failure(MakeError(Runtime::SaveErrors::CaptureIncomplete));
        return Outcome::Success(schema.UsesCharacters() ? PlaySavePhysicsReadPolicy::PairedCharacterRequired
                                                        : PlaySavePhysicsReadPolicy::CanonicalRecordRequired);
    }
}  // namespace Horo::Application::Internal
