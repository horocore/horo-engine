#pragma once

/**
 * @file SaveRepository.h
 * @brief Optional asynchronous persistence boundary for one server-owned partition.
 */

#include "Horo/Foundation/CancellationToken.h"
#include "Horo/Runtime/Save/SaveOperationSnapshot.h"
#include "Horo/Runtime/Save/SaveRepositoryScope.h"

#include <memory>
#include <optional>
#include <variant>
#include <vector>

namespace Horo::Runtime {
    struct SaveRepositoryMutationTag;
    using SaveRepositoryMutationId = PersistentSaveIdentity<SaveRepositoryMutationTag>;

    /** @brief Checkpoints are immutable backup markers. Their canonical payload names product-owned restore evidence. */
    enum class SaveRepositoryKind : std::uint8_t {
        World,
        Account,
        Character,
        Checkpoint
    };

    struct SaveRepositoryKey final {
        SaveRepositoryKind kind{};
        SaveRecordId id;
        [[nodiscard]] constexpr auto operator<=>(const SaveRepositoryKey &) const noexcept = default;
    };

    /** @brief An owned canonical record. Only the trusted host maps an account or character to this partition. */
    struct SaveRepositoryRecord final {
        SaveRepositoryKey key;
        SaveSchemaVersion schema;
        std::vector<std::byte> bytes;
    };

    /** @brief An atomic batch of replacements ordered by unique key. A retry preserves the exact original batch. */
    struct SaveRepositoryTransaction final {
        SaveRepositoryMutationId mutation;
        std::vector<SaveRepositoryRecord> records;
    };

    /** @brief Resume strictly after the returned key, at the exact same version. */
    struct SaveRepositoryCursor final {
        SaveRepositoryHead head;
        SaveRepositoryKey after;
    };

    struct SaveRepositoryQuery final {
        std::size_t maximumRecords{64};
        std::optional<SaveRepositoryCursor> cursor;
    };

    /** @brief A mutation ID alone requests reconciliation under the current authority. */
    using SaveRepositoryRequest = std::variant<SaveRepositoryTransaction, SaveRepositoryQuery, SaveRepositoryMutationId>;

    /** @brief Stable reason codes contain no payload, account name or provider text. */
    enum class SaveRepositoryStatus : std::uint8_t {
        Published,
        Page,
        UnknownMutation,
        StaleHead,
        MutationMismatch,
        MarkerExists,
        Capacity,
        Cancelled,
        AllocationFailed,
        StorageFailed
    };

    /** @brief Detached, single-consumer terminal result. A receipt reports the original head even after later commits. */
    struct SaveRepositoryResult final {
        SaveRepositoryStatus status{SaveRepositoryStatus::UnknownMutation};
        SaveOperationCommitOutcome commit{SaveOperationCommitOutcome::NotCommitted};
        SaveRepositoryHead head;
        std::vector<SaveRepositoryRecord> records;
        std::optional<SaveRepositoryCursor> next;
    };

    enum class SaveRepositoryCapability : std::uint8_t {
        Unsupported,
        Volatile,
        Durable
    };

    struct SaveRepositoryHealth final {
        SaveRepositoryCapability capability{};
        bool accepting{};
        SaveRepositoryHead head;
        std::size_t outstanding{};
        std::size_t retainedReceipts{};
        std::size_t payloadBytes{};
    };

    /** @brief Unique per repository instance. Retaining this tag never retains a provider. */
    struct SaveRepositoryIssuer final {};

    /** @brief Instance-local ticket. The host routes tickets back to the issuing instance. */
    struct SaveRepositoryTicket final {
        std::uint64_t sequence{};
        std::shared_ptr<const SaveRepositoryIssuer> issuer;
        [[nodiscard]] bool operator==(const SaveRepositoryTicket &) const noexcept = default;
    };

    /** @brief Single owner lane. Production providers enqueue work and publish completions without blocking the game loop.
     * Each accepted operation retains one result slot until Take. Polling a pending ticket reports OperationInProgress.
     * The owner must close and settle accepted work before disposing of the adapter.
     */
    class ISaveRepository {
    public:
        virtual ~ISaveRepository() = default;
        [[nodiscard]] virtual SaveRepositoryHealth Health() const noexcept = 0;
        /** @brief Copy one bounded request. Recheck writer epoch and expected head at publication. */
        [[nodiscard]] virtual Result<SaveRepositoryTicket> Submit(const SaveRepositoryHead &expected, const SaveRepositoryRequest &request,
                                                                  CancellationToken cancellation = {}) = 0;
        /** @brief Publish at most one completion. The in-memory implementation executes one FIFO step here. */
        virtual bool AdvanceOne() noexcept = 0;
        [[nodiscard]] virtual Result<SaveRepositoryResult> Take(SaveRepositoryTicket ticket) = 0;
        /** @brief Reject work from the previous writer after a successful handoff. */
        [[nodiscard]] virtual Result<SaveRepositoryHead> Fence(const SaveRepositoryHead &expected) = 0;
        /** @brief Stop admission. Pending work still requires delivery. An acknowledged commit remains committed. */
        virtual void Close() noexcept = 0;
    };

    /** @brief In-memory bounds include pending and completed tickets. Exhausted receipt storage blocks new commits. */
    struct SaveRepositoryLimits final {
        std::size_t operations{8};
        std::size_t records{4096};
        std::size_t payloadBytes{4U * 1024U * 1024U};
        std::size_t receipts{4096};
        std::size_t batchRecords{256};
    };

    /** @brief Explicit unsupported composition for hosts without server persistence. */
    [[nodiscard]] Result<std::unique_ptr<ISaveRepository>> CreateNullSaveRepository();
    /** @brief Deterministic reference adapter. Receipts and records live only for this instance's lifetime. */
    [[nodiscard]] Result<std::unique_ptr<ISaveRepository>> CreateMemorySaveRepository(SaveRepositoryScope scope,
                                                                                      SaveRepositoryLimits limits = {});
}  // namespace Horo::Runtime
