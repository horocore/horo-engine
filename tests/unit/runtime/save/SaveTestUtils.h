#pragma once

#include "Horo/Runtime/Save/SaveArchiveMetadata.h"
#include "Horo/Runtime/Save/SaveStorageAdapter.h"
#include "SaveCatalogTestUtils.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace Horo::Runtime::Test {
    std::vector<std::byte> MakeSaveArchiveReaderFixture();

    inline SaveStorageAddress Address(const std::uint8_t slot = 4) {
        return {.namespaceAccess = {.expected = CatalogNamespace(), .expectedRevision = 7}, .slot = Id<SaveGameSlotId>(slot)};
    }

    inline std::vector<SaveManifestParticipant> StandardParticipants(const std::uint32_t sceneVersion,
                                                                     const std::uint32_t gameplayVersion) {
        return {{.participant = SaveParticipantId::Parse("horo.scene.core.v1").Value(),
                 .schemaVersion = V<ParticipantSchemaVersion>(sceneVersion),
                 .required = true,
                 .chunks = {Id<SaveRecordId>(20), Id<SaveRecordId>(21)}},
                {.participant = SaveParticipantId::Parse("project.gameplay.v1").Value(),
                 .schemaVersion = V<ParticipantSchemaVersion>(gameplayVersion),
                 .required = false,
                 .chunks = {Id<SaveRecordId>(22)}}};
    }
}  // namespace Horo::Runtime::Test
