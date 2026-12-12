#pragma once

/** @file SaveArchiveInspection.h
 * @brief Read-only metadata admission for external copies in a host-approved directory.
 */

#include "Horo/Platform/ProjectReadFiles.h"
#include "Horo/Runtime/Save/SaveIdentity.h"

#include <optional>
#include <vector>

namespace Horo::Application {
    /** @brief Operation scope chosen by the trusted host before reading any bytes. */
    enum class SaveInspectionDepth {
        Metadata, /**< Framing, integrity, manifest and chunk directory only. */
        Chunks    /**< Also verify decoded hashes for every unsigned archive chunk. */
    };

    /** @brief Allowlisted summary without owner identities, paths, signatures, labels or game data. */
    struct SaveArchiveInspection final {
        Runtime::SaveGameSlotId slot;
        Runtime::SlotGenerationId generation;
        Runtime::ArchiveFormatVersion archiveVersion;
        Runtime::SaveSchemaVersion schemaVersion;
        Runtime::ProductSaveCompatibilityVersion productVersion;
        std::size_t participants{};
        std::size_t chunks{};
        std::size_t archiveBytes{};
        std::uint64_t decodedBytes{};
        bool signaturePresent{};
    };

    /** @brief Lists external candidate identities in stable order without admitting them as committed or loadable slots.
     * @param files Host-issued read-only directory authority.
     * @param context Borrowed authority, cancellation and deadline fence.
     * @return Canonical slot names for regular files, or a typed inventory/budget error.
     */
    [[nodiscard]] Result<std::vector<Runtime::SaveGameSlotId>> ListSaveArchiveCopies(const Platform::IProjectReadFiles &files,
                                                                                     const Platform::ProjectReadContext &context);

    /** @brief Validates one bounded external archive copy without invoking any participant or modifying storage.
     * @param files Host-issued read-only directory authority.
     * @param context Borrowed authority, cancellation and deadline fence.
     * @param slot Canonical opaque identity required in both filename and archive header.
     * @param expected Optional generation fence for scripts inspecting a particular publication.
     * @param depth Structural inspection or additional chunk verification. Signed archives require a separate
     * authenticated host for chunk verification.
     * @return Detached metadata or a typed failure. Success grants no import, migration or restore authority.
     */
    [[nodiscard]] Result<SaveArchiveInspection> InspectSaveArchiveCopy(const Platform::IProjectReadFiles &files,
                                                                       const Platform::ProjectReadContext &context,
                                                                       Runtime::SaveGameSlotId slot,
                                                                       std::optional<Runtime::SlotGenerationId> expected,
                                                                       SaveInspectionDepth depth);
}  // namespace Horo::Application
