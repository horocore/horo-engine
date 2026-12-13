#pragma once

/** @file SaveRepositoryStorage.h
 * @brief Optional local reference backends for a dedicated server persistence worker. */

#include "Horo/Foundation/Sha256.h"
#include "Horo/Runtime/Save/SaveRepository.h"

#include <filesystem>

namespace Horo::Application {
    enum class SaveRepositoryLayout : std::uint8_t {
        TransactionalRecords,
        ImmutableBlobs
    };

    /** @brief The host supplies a dedicated absolute path on a private local volume. Never derive it from a save.
     * Open, pump and destroy the adapter on one worker. The exclusive lease lasts until destruction.
     * Journal limits charge logical history, including repeated payloads, independently of live record limits.
     */
    struct SaveRepositoryStorage final {
        std::filesystem::path file;
        SaveRepositoryLayout layout{};
        std::size_t historyBytes{128U * 1024U * 1024U};
    };

    /** @brief Open or initialize the dedicated store and verify all committed batches before admission. */
    [[nodiscard]] Result<std::unique_ptr<Runtime::ISaveRepository>> OpenSaveRepository(const SaveRepositoryStorage &storage,
                                                                                       Runtime::SaveRepositoryScope scope,
                                                                                       Runtime::SaveRepositoryLimits limits = {});

    /** @brief Pin the verified history separately from its location. Retain this receipt in the host backup catalog. */
    struct SaveRepositoryBackup final {
        SaveRepositoryStorage storage;
        Runtime::SaveRepositoryHead head;
        Sha256Digest history;
    };

    /** @brief One offline worker job on private host storage. The leaf directory must not already exist. */
    struct SaveRepositoryCopyTarget final {
        std::filesystem::path directory;
        std::uint64_t maximumBytes{256ULL << 20U};
        Runtime::SaveRepositoryLimits limits{};
        CancellationToken stop;
    };

    /** @brief Copy a drained, closed store at an exact head and replay the copy before returning its receipt. */
    [[nodiscard]] Result<SaveRepositoryBackup> BackupSaveRepository(const SaveRepositoryStorage &source,
                                                                    Runtime::SaveRepositoryHead expected,
                                                                    const SaveRepositoryCopyTarget &target);

    /** @brief Verify the retained receipt and materialize an isolated recovery candidate. No active route changes. */
    [[nodiscard]] Result<SaveRepositoryStorage> RestoreSaveRepositoryBackup(const SaveRepositoryBackup &backup,
                                                                            const SaveRepositoryCopyTarget &target);
}  // namespace Horo::Application
