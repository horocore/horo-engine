#pragma once

/** @file SaveArchiveInspection.h
 * @brief Read-only metadata admission for external copies in a host-approved directory.
 */

#include "Horo/Platform/ProjectReadFiles.h"
#include "Horo/Runtime/Save/SaveArchiveReader.h"

#include <optional>
#include <vector>

namespace Horo::Application {
    /** @brief Operation scope chosen by the trusted host before reading any bytes. */
    enum class SaveInspectionDepth {
        Metadata, /**< Framing, integrity, manifest and chunk directory only. */
        Chunks    /**< Also verify decoded hashes for every unsigned archive chunk. */
    };

    /** @brief Maximum detached rows per request, independently of archive size. */
    inline constexpr std::size_t MaximumSaveInspectionPageSize = 32;

    /** @brief A continuation must refer to the same admitted bytes, even if a copy reuses a generation. */
    struct SaveInspectionQuery final {
        std::size_t limit{};
        std::size_t offset{};
        std::optional<Runtime::ArchiveContentHash> expectedContent;
    };

    /** @brief One directory entry. References use zero-based ordinals rather than untrusted owner or gameplay text. */
    struct SaveInspectionEntry final {
        std::size_t participantIndex{}; /**< Position in the sorted participant manifest. */
        std::size_t recordIndex{};      /**< Position in that participant's sorted record references. */
        Runtime::ParticipantSchemaVersion participantVersion;
        bool required{};
        Runtime::SaveChunkCodec codec{};
        std::uint64_t storedBytes{};
        std::uint64_t decodedBytes{}; /**< Declared length only. Inspection never calls the chunk decoder. */
    };

    /** @brief Content-bound directory page in canonical record order. No source bytes are retained. */
    struct SaveInspectionPage final {
        Runtime::ArchiveContentHash content;
        std::size_t offset{};
        std::vector<SaveInspectionEntry> entries;
        std::optional<std::size_t> nextOffset;
    };

    /** @brief Projects a page from an existing reader admission without copying or decoding its payload.
     * @param archive Immutable reader proof borrowed for this call.
     * @param query Positive bounded row count and optional continuation.
     * @return Owned scalar metadata or a typed query, stale or directory failure.
     */
    [[nodiscard]] Result<SaveInspectionPage> InspectSaveArchivePage(const Runtime::ValidatedSaveArchive &archive,
                                                                    const SaveInspectionQuery &query);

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
        std::optional<SaveInspectionPage> page;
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
     * @param page Optional directory projection for metadata inspection only.
     * @return Detached metadata or a typed failure. Success grants no import, migration or restore authority.
     */
    [[nodiscard]] Result<SaveArchiveInspection> InspectSaveArchiveCopy(const Platform::IProjectReadFiles &files,
                                                                       const Platform::ProjectReadContext &context,
                                                                       Runtime::SaveGameSlotId slot,
                                                                       std::optional<Runtime::SlotGenerationId> expected,
                                                                       SaveInspectionDepth depth,
                                                                       std::optional<SaveInspectionQuery> page = std::nullopt);
}  // namespace Horo::Application
