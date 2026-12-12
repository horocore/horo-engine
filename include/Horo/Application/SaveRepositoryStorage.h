#pragma once

/** @file SaveRepositoryStorage.h
 * @brief Optional local reference backends for a dedicated server persistence worker. */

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
}  // namespace Horo::Application
