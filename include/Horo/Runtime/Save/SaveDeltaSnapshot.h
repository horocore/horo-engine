#pragma once

/**
 * @file SaveDeltaSnapshot.h
 * @brief Detached, bounded record deltas for admitted scene schema 2 archives.
 *
 * Opt-in background processing only. Existing readers, writers and durable slot
 * formats are unchanged. Legacy saves require a separately migrated full baseline.
 */
#include "Horo/Runtime/Save/SaveArchiveAuthenticity.h"
#include "Horo/Runtime/Save/SaveSceneCanonicalState.h"
#include "Horo/Runtime/Save/SaveSlotMetadata.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Horo::Runtime {
    /** @brief Exact committed publication and its production-reader proof, borrowed for one call. */
    struct SaveDeltaSource final {
        const SaveSlotPublicationMetadata &publication;
        const ValidatedSaveArchive &archive;
    };

    /** @brief Host response to an unusable chain. Consolidation requires a separately verified full source. */
    enum class SaveDeltaRecovery : std::uint8_t {
        Reject,
        RequestFullSnapshot
    };

    /** @brief Trusted reconstruction ceilings. The defaults are also the hard maxima. */
    struct SaveDeltaPolicy final {
        std::size_t maximumDepth{32};
        std::uint64_t maximumCanonicalBytes{64ULL << 20U}; /**< Maximum encoded full state, including tuple framing. */
        std::uint64_t maximumReplayBytes{256ULL << 20U};   /**< Baseline plus every replacement, even if later removed. */
        SaveDeltaRecovery onFailure{SaveDeltaRecovery::RequestFullSnapshot};
    };

    /** @brief Complete logical state or a typed cause with a host action. Neither outcome grants publication authority. */
    struct SaveDeltaMaterialization final {
        Result<CanonicalEncodedValue> state;
        std::optional<SaveDeltaRecovery> recovery;
    };

    /** @brief One replacement keyed by globally unique record ID. Opaque frames preserve exact stored bytes and evidence. */
    struct SaveDeltaRecord final {
        SaveRecordId record;
        std::vector<std::byte> bytes;
        std::optional<SaveChunkDirectoryEntry> opaque;
    };

    /** @brief Immutable direct-generation edge owning changed records, tombstones and the destination manifest. */
    class SaveDeltaSnapshot final {
    public:
        SaveDeltaSnapshot(const SaveDeltaSnapshot &) = delete;
        SaveDeltaSnapshot &operator=(const SaveDeltaSnapshot &) = delete;
        SaveDeltaSnapshot(SaveDeltaSnapshot &&) noexcept = default;
        SaveDeltaSnapshot &operator=(SaveDeltaSnapshot &&) noexcept = default;

        /** @brief Derives a sealed edge only after authenticating both canonical states and checking exact publication facts.
         * @param base Known committed predecessor in the same slot and scope.
         * @param next Direct successor with an unchanged participant schema inventory.
         * @return Owned record differences or a typed incompatibility, ancestry, integrity or allocation error.
         */
        [[nodiscard]] static Result<SaveDeltaSnapshot> Build(SaveDeltaSource base, SaveDeltaSource next);

        /** @brief Rebuilds the canonical stream and verifies the requested head without modifying any source.
         * @param base Known committed full snapshot. Its immutable source must outlive the call.
         * @param chain Ordered sealed edges, oldest first. Empty selects the baseline.
         * @param expected Independently pinned destination publication, preventing silent chain truncation.
         * @param policy Host ceilings and failure action. No partial reconstruction escapes.
         * @return Complete canonical logical bytes, or failure with the configured host action.
         */
        [[nodiscard]] static SaveDeltaMaterialization Materialize(SaveDeltaSource base, std::span<const SaveDeltaSnapshot> chain,
                                                                  const SaveSlotPublicationMetadata &expected,
                                                                  const SaveDeltaPolicy &policy = {});

        /** @brief Reports whether this edge still owns its sealed manifest. @return False after transfer. */
        [[nodiscard]] bool IsValid() const noexcept {
            return !manifest_.participants.empty();
        }

        /** @brief Returns the exact predecessor. @return Borrowed immutable publication. */
        [[nodiscard]] const SaveSlotPublicationMetadata &Base() const noexcept {
            return base_;
        }

        /** @brief Returns the exact successor. @return Borrowed immutable publication. */
        [[nodiscard]] const SaveSlotPublicationMetadata &Target() const noexcept {
            return target_;
        }

        /** @brief Returns inserted or changed records. @return Stable record order. */
        [[nodiscard]] std::span<const SaveDeltaRecord> Replacements() const noexcept {
            return replacements_;
        }

        /** @brief Returns deleted records. @return Stable record order. */
        [[nodiscard]] std::span<const SaveRecordId> Tombstones() const noexcept {
            return tombstones_;
        }

    private:
        SaveDeltaSnapshot() = default;
        SaveSlotPublicationMetadata base_;
        SaveSlotPublicationMetadata target_;
        SaveGameManifest manifest_;
        std::vector<SaveDeltaRecord> replacements_;
        std::vector<SaveRecordId> tombstones_;
    };

    /** @brief Trusted slot lease snapshot. Holds include product/legal pins and any references from other branches. */
    struct SaveDeltaRepositoryView final {
        const SaveSlotPublicationMetadata &active;
        std::span<const SlotGenerationId> holds;
    };

    /** @brief Untrusted, independently stored full archive for a generation on the pinned route. */
    struct SaveDeltaReplica final {
        SlotGenerationId generation;
        std::span<const std::byte> bytes;
    };

    /** @brief A complete independent baseline that passed the production reader and a canonical restore drill. */
    struct SaveDeltaBackup final {
        SaveSlotPublicationMetadata publication;
        std::vector<std::byte> bytes;
    };

    /** @brief Trusted worker limits. Replay ceilings apply separately to the route and the aggregate backup drills. */
    struct SaveDeltaMaintenancePolicy final {
        SaveSignatureAdmission signature; /**< Required unless explicitly configured for a local product. */
        SaveDeltaPolicy replay;
        std::size_t keepPrevious{3}; /**< Newest predecessors by ancestry, in addition to the active head and all holds. */
        std::uint64_t maximumBackupBytes{256ULL << 20U}; /**< Aggregate stored replica ceiling, also the hard maximum. */
    };

    /** @brief Detached, all-or-nothing chain consolidation. No repository mutation or publication authority. */
    class SaveDeltaConsolidation final {
    public:
        SaveDeltaConsolidation(const SaveDeltaConsolidation &) = delete;
        SaveDeltaConsolidation &operator=(const SaveDeltaConsolidation &) = delete;
        SaveDeltaConsolidation(SaveDeltaConsolidation &&) noexcept = default;
        SaveDeltaConsolidation &operator=(SaveDeltaConsolidation &&) noexcept = default;

        /**
         * @brief Replaces replay dependencies with independently restorable full replicas of the same publications.
         * @param base Pinned full baseline.
         * @param chain Ordered detached deltas ending at the active generation.
         * @param view Trusted active publication and unique holds on this route.
         * @param replicas Exactly one independent full copy for the head, each kept predecessor and each held generation.
         * @param policy Trusted authority, replay and aggregate storage limits.
         * @return Immutable candidate or a typed failure leaving the original route untouched.
         */
        [[nodiscard]] static Result<SaveDeltaConsolidation> Prepare(SaveDeltaSource base, std::span<const SaveDeltaSnapshot> chain,
                                                                    SaveDeltaRepositoryView view,
                                                                    std::span<const SaveDeltaReplica> replicas,
                                                                    const SaveDeltaMaintenancePolicy &policy);

        /** @brief Returns independent baselines in reverse ancestry order. @return The active head first, then recovery backups. */
        [[nodiscard]] std::span<const SaveDeltaBackup> Backups() const noexcept {
            return backups_;
        }

        /**
         * @brief Rechecks the active publication and hold set under the slot lease, retaining all held ancestry.
         * @param current Trusted current slot view under the same lease as publication and cleanup.
         * @return Borrowed obsolete generations, usable only after durable installation of all independent backups.
         */
        [[nodiscard]] Result<std::span<const SlotGenerationId>> Retirements(SaveDeltaRepositoryView current) const &;
        Result<std::span<const SlotGenerationId>> Retirements(SaveDeltaRepositoryView current) const && = delete;

    private:
        SaveDeltaConsolidation() = default;
        std::vector<SaveDeltaBackup> backups_;
        std::vector<SlotGenerationId> holds_;
        std::vector<SlotGenerationId> retirements_;
    };
}  // namespace Horo::Runtime
