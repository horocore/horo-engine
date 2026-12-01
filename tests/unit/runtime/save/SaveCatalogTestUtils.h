#pragma once

#include "Horo/Foundation/Sha256.h"
#include "Horo/Runtime/Save/SaveNamespace.h"
#include "Horo/Runtime/Save/SaveSlotMetadata.h"

#include <array>
#include <cstdint>

namespace Horo::Runtime::Test {
    template <typename Identity> Identity Id(const std::uint8_t suffix) {
        std::array<std::uint8_t, 16> bytes{};
        bytes.back() = suffix;
        return Identity::FromBytes(bytes).Value();
    }

    template <typename Version> Version V(const std::uint32_t value) {
        return Version::Create(value).Value();
    }

    inline Sha256Digest Digest(const std::uint8_t suffix) {
        Sha256Digest value{};
        value.bytes.back() = suffix;
        return value;
    }

    inline SaveNamespaceId CatalogNamespace() {
        return {.product = Id<ProductStorageId>(1),
                .environment = Id<EnvironmentStorageId>(2),
                .owner = ServerWorldOwner{Id<ServerStorageOwnerId>(3)}};
    }

    inline SaveSlotCatalogEntry Entry(const std::uint8_t slot, const std::uint8_t generation) {
        return {.publication = {.slot = Id<SaveGameSlotId>(slot),
                                .generation = Id<SlotGenerationId>(generation),
                                .kind = SaveSlotKind::Manual,
                                .savedAtUnixMilliseconds = 1'700'000'000'000ULL + generation,
                                .playTimeNanoseconds = 42,
                                .baseScene = Id<SaveBaseSceneId>(3),
                                .productCompatibility = V<ProductSaveCompatibilityVersion>(1),
                                .saveSchema = V<SaveSchemaVersion>(1),
                                .projectBuildId = "test-build",
                                .canonicalState = {.value = Digest(generation)},
                                .archiveContent = {.value = Digest(static_cast<std::uint8_t>(generation + 40))},
                                .cloudState = SaveSlotCloudState::LocalOnly},
                .display = {.displayName = "Slot"}};
    }
}  // namespace Horo::Runtime::Test
