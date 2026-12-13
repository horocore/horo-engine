#pragma once

/** @file SaveRepositoryCell.h
 * @brief Detached dirty-cell publication and incarnation-safe fixups for the server repository.
 */

#include "Horo/Runtime/Save/SavePersistentEntity.h"
#include "Horo/Runtime/Save/SaveRepository.h"
#include "Horo/Runtime/Save/SaveRestoreReferenceContext.h"

#include <limits>
#include <span>

namespace Horo::Runtime {
    /** @brief Stable dataset and full manifest tuple within an authoritative repository scope.
     * Streaming validates membership before capture. Runtime residency attempts are never persisted.
     */
    struct SaveRepositoryCellId final {
        SaveAssetId dataset;
        std::int32_t x{};
        std::int32_t y{};
        std::int32_t z{};
        std::uint8_t lod{};
        std::uint16_t layer{std::numeric_limits<std::uint16_t>::max()}; /**< Zero is valid, 0xffff is reserved. */
    };

    /** @brief Independent cooked dataset and gameplay delta versions. Both must match before application. */
    struct SaveRepositoryCellBaseline final {
        SaveRepositoryCellId cell;
        std::uint64_t cookedRevision{};
        SaveSchemaVersion schema;
    };

    /** @brief Reserved world-record and entity-owner keys derived from one qualified cell identity. */
    struct SaveRepositoryCellKeys final {
        SaveRepositoryKey record;
        SaveEntityOwnerId owner;
    };

    /** @brief One complete replacement delta relative to its cooked base, borrowed until submission returns.
     * Include retained tombstones and durable reference identities. An absent row means unchanged, not empty.
     */
    struct SaveRepositoryDirtyCell final {
        SaveRepositoryHead captured;
        SaveRepositoryCellBaseline baseline;
        std::span<const std::byte> canonical;
    };

    /** @brief Owned delta awaiting gameplay validation and normal streaming activation. */
    struct SaveRepositoryCellSnapshot final {
        std::uint64_t revision{}; /**< Partition revision that last changed this cell. */
        std::vector<std::byte> canonical;
    };

    /** @brief A durable gameplay reference is local to one partition and incarnation, not to an old owner. */
    struct SaveRepositoryCellReference final {
        SaveRepositoryScope scope;
        SaveRestoreEntityTarget target;
    };

    /** @brief Trusted streaming owner evidence for this call only. Never persist or reuse after eviction. */
    struct SaveRepositoryCellActivation final {
        SaveRepositoryHead head;
        SaveRepositoryCellId cell;
    };

    /** @brief The current owner is known even if the target has to remain deferred. */
    struct SaveRepositoryCellFixup final {
        SaveEntityOwnerId owner;
        std::optional<SaveRestoreEntityTarget> resolved; /**< Empty until that exact owner is active. */
    };

    /** @brief Derive deterministic keys without native struct layout, pointers or runtime epochs.
     * @param scope Authoritative repository namespace. @param cell Trusted dataset and manifest tuple.
     * @return Domain-separated keys or an identity error.
     */
    [[nodiscard]] Result<SaveRepositoryCellKeys> SaveRepositoryCellKeysFor(const SaveRepositoryScope &scope,
                                                                           const SaveRepositoryCellId &cell);

    /** @brief Submit one atomic dirty cut without reading or decoding unchanged cells.
     * @param repository Issuing server adapter. @param expected Pinned authority, epoch and revision.
     * @param mutation Stable retry identity. @param dirty At most 256 changed cells and 4 MiB including framing.
     * @param cancellation Cooperative publication cancellation.
     * @return Repository ticket or typed admission error. Keep dirty evidence pinned until a committed
     * receipt for this exact cut. Retire only the captured changes, never newer live edits.
     */
    [[nodiscard]] Result<SaveRepositoryTicket> SubmitSaveRepositoryCells(ISaveRepository &repository, const SaveRepositoryHead &expected,
                                                                         SaveRepositoryMutationId mutation,
                                                                         std::span<const SaveRepositoryDirtyCell> dirty,
                                                                         CancellationToken cancellation = {});

    /** @brief Restore one exact, integrity-checked record without materializing unrelated payloads.
     * @param expected Pinned read head. @param baseline Required dataset, cooked revision and schema.
     * @param page Trusted repository page containing the requested key at this head.
     * @return Detached canonical delta or a typed failure. Missing evidence is never an implicit empty delta.
     */
    [[nodiscard]] Result<SaveRepositoryCellSnapshot> RestoreSaveRepositoryCell(const SaveRepositoryHead &expected,
                                                                               const SaveRepositoryCellBaseline &baseline,
                                                                               const SaveRepositoryResult &page);

    /** @brief Resolve one stable incarnation or safely defer it to its current owner, including after relocation.
     * @param entities Complete identity cut. @param expected Exact pinned authority.
     * @param reference Participant-decoded target. @param active Current activation proof if available.
     * @return Detached fixup or an error for foreign, stale, deleted or unknown targets. Repeat with fresh
     * owner evidence before applying a deferred reference. This never requests residency.
     */
    [[nodiscard]] Result<SaveRepositoryCellFixup> ResolveSaveRepositoryCellReference(
        const SavePersistentEntitySnapshot &entities, const SaveRepositoryHead &expected, const SaveRepositoryCellReference &reference,
        std::optional<SaveRepositoryCellActivation> active = {});
}  // namespace Horo::Runtime
