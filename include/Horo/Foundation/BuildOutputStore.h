#pragma once

#include "Horo/Foundation/Diagnostics.h"
#include "Horo/Foundation/OperationId.h"

/**
 * @file BuildOutputStore.h
 * @brief Bounded thread-safe typed build diagnostics and source locations.
 */

#include <atomic>
#include <chrono>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace Horo {
    /** @brief Store-issued non-zero identity for one producer-owned build-output session. */
    class BuildOutputSessionId final {
    public:
        /** @brief Constructs the reserved invalid identity. */
        constexpr BuildOutputSessionId() = default;

        /** @brief Returns whether this identity was issued by a build-output store. */
        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return value_ != 0U;
        }

        /** @brief Returns the store-issued value, or zero for the invalid identity. */
        [[nodiscard]] constexpr std::uint64_t Value() const noexcept {
            return value_;
        }

        [[nodiscard]] constexpr auto operator<=>(const BuildOutputSessionId &) const noexcept = default;

    private:
        friend class BuildOutputStore;

        explicit constexpr BuildOutputSessionId(const std::uint64_t value) noexcept : value_(value) {}

        std::uint64_t value_{};
    };

    /** @brief Terminal result for the independently correlated scope represented by a record. */
    enum class BuildOutputResult : std::uint8_t {
        None,
        Succeeded,
        Failed,
        Cached,
        Cancelled,
        TimedOut,
    };

    /** @brief Optional navigable origin for one diagnostic. */
    struct DiagnosticSourceLocation {
        std::string absolutePath;
        std::uint32_t line{};
        std::uint32_t column{};
    };

    /** @brief Immutable typed build output entry. */
    struct BuildOutputRecord {
        std::uint64_t sequence{};
        std::chrono::system_clock::time_point timestampUtc;
        std::optional<BuildOutputSessionId> sessionId;
        std::optional<OperationId> operationId;
        DiagnosticSeverity severity{DiagnosticSeverity::Note};
        BuildOutputResult result{BuildOutputResult::None};
        std::string stage;
        DiagnosticCode code;
        std::optional<std::string> toolCode; /**< Optional producer/tool-native code; never replaces the stable Horo code. */
        std::string message;
        std::optional<DiagnosticSourceLocation> source;
    };

    /** @brief Owned bounded build-output projection. */
    struct BuildOutputSnapshot {
        std::uint64_t revision{};
        std::uint64_t droppedRecordCount{};
        std::size_t capacity{};
        std::vector<BuildOutputRecord> records;
    };

    /** @brief Read-only freshness witness for the retained output of one exact operation. */
    class BuildOutputOperationWitness final {
    public:
        /** @brief An inert witness has no producer authority. */
        BuildOutputOperationWitness() = default;
        /** @brief Checks the selected operation without accessing or retaining the output store. */
        [[nodiscard]] bool IsCurrent() const noexcept;

    private:
        friend class BuildOutputStore;

        explicit BuildOutputOperationWitness(std::shared_ptr<const std::atomic<bool>> current) : current_(std::move(current)) {}

        std::shared_ptr<const std::atomic<bool>> current_;
    };

    /** @brief Which messages from the exact operation are selected for review. */
    enum class BuildOutputTailKind : std::uint8_t {
        Messages,
        Diagnostics
    };

    /** @brief Raw in-memory message tail with no diagnostics paths, commands, or unrelated operation records. */
    struct BuildOutputOperationTail final {
        OperationId operation{};
        std::uint64_t lastSequence{};
        bool truncated{}; /**< The capture cut off earlier records or the store has reported retention loss. */
        std::vector<std::string> messages;
        BuildOutputOperationWitness witness;
        BuildOutputTailKind kind{BuildOutputTailKind::Messages};
    };

    /** @brief Read-only build-output capability exposed to presentation surfaces. */
    class IBuildOutputQuery {
    public:
        virtual ~IBuildOutputQuery() = default;
        /**
         * @brief Returns a new owned snapshot only when the store revision changed.
         * @param knownRevision Last revision already observed by the caller.
         * @return An owned immutable-by-convention copy, or no value when unchanged.
         */
        [[nodiscard]] virtual std::optional<BuildOutputSnapshot> SnapshotIfChanged(std::uint64_t knownRevision) const = 0;

        /** @brief Copies a bounded, exact-operation tail without copying or opening unrelated output.
         * @param operation Nonzero operation correlated by an authorized caller.
         * @param maximumRecords Positive cap, at most 16 raw messages.
         * @param maximumBytes Positive raw message cap, at most 32 KiB.
         * @return A nonempty chronological tail, or no value when unsupported, absent, or at witness capacity.
         */
        [[nodiscard]] virtual std::optional<BuildOutputOperationTail> CaptureOperationTail(OperationId operation,
                                                                                           std::size_t maximumRecords,
                                                                                           std::size_t maximumBytes) const;
        /** @brief Captures warning, error and fatal messages of one authorized operation.
         * @param operation Exact correlated operation.
         * @param maximumRecords Positive cap, at most 16 messages.
         * @param maximumBytes Positive raw message cap, at most 32 KiB.
         * @return A bounded chronological diagnostic tail with a revocable witness, or no available capture.
         */
        [[nodiscard]] virtual std::optional<BuildOutputOperationTail> CaptureOperationDiagnostics(OperationId operation,
                                                                                                  std::size_t maximumRecords,
                                                                                                  std::size_t maximumBytes) const;
    };

    /**
     * @brief Fixed-capacity build diagnostic store with overwrite-oldest retention.
     * @details The process or project-session composition root owns this store. Producers
     *          may append from any thread while it is alive; presentation clients borrow
     *          only IBuildOutputQuery and own every returned snapshot. The owner must stop
     *          all producers and detach query clients before destroying the store.
     */
    class BuildOutputStore final : public IBuildOutputQuery {
    public:
        /**
         * @brief Creates an empty store; zero capacity is clamped to one.
         * @param capacity Maximum retained record count.
         */
        explicit BuildOutputStore(std::size_t capacity);
        ~BuildOutputStore() override;

        /**
         * @brief Allocates one deterministic non-zero session identity.
         * @return A process-local identity, or no value after the 64-bit space is exhausted.
         * @details Allocation is thread-safe and monotonically increasing for this store's lifetime.
         */
        [[nodiscard]] std::optional<BuildOutputSessionId> BeginSession();

        /**
         * @brief Appends one immutable producer value and assigns its sequence.
         * @param record Owned record copied into the bounded store.
         */
        void Append(BuildOutputRecord record);

        /** @brief Appends a record and returns the exact sequence from the same locked publication. */
        [[nodiscard]] std::uint64_t AppendWithSequence(BuildOutputRecord record);

        /** @brief Reads the retention floor without copying records.
         * @return Oldest retained sequence, or no value when the store is empty.
         * @details Read under the record lock. Append allocates consecutive sequences and overwrites the oldest
         *          record at capacity, so any previously issued sequence at or above this floor is still retained
         *          at the time of the read.
         */
        [[nodiscard]] std::optional<std::uint64_t> OldestRetainedSequence() const;

        /** @copydoc IBuildOutputQuery::SnapshotIfChanged */
        [[nodiscard]] std::optional<BuildOutputSnapshot> SnapshotIfChanged(std::uint64_t knownRevision) const override;
        /** @copydoc IBuildOutputQuery::CaptureOperationTail */
        [[nodiscard]] std::optional<BuildOutputOperationTail> CaptureOperationTail(OperationId operation, std::size_t maximumRecords,
                                                                                   std::size_t maximumBytes) const override;
        /** @copydoc IBuildOutputQuery::CaptureOperationDiagnostics */
        [[nodiscard]] std::optional<BuildOutputOperationTail> CaptureOperationDiagnostics(OperationId operation, std::size_t maximumRecords,
                                                                                          std::size_t maximumBytes) const override;

    private:
        /** @brief Applies the selected message filter before reserving the bounded tail. */
        [[nodiscard]] std::optional<BuildOutputOperationTail> CaptureOperationMessages(OperationId operation, std::size_t maximumRecords,
                                                                                       std::size_t maximumBytes,
                                                                                       BuildOutputTailKind kind) const;

        struct OperationObserver {
            OperationId operation;
            std::weak_ptr<std::atomic<bool>> current;
        };

        /** @brief Revoke selected observers on record publication or eviction. Requires the store lock. */
        void RevokeOperation(std::optional<OperationId> operation) noexcept;
        const std::size_t capacity_;
        mutable std::mutex mutex_;
        std::deque<BuildOutputRecord> records_;
        // This bounded registry shares the same lock as records. Only the store invalidates observers. Worker reads
        // touch the atomic value alone, and the store revokes all extant observers before destruction.
        mutable std::vector<OperationObserver> operationObservers_;
        std::uint64_t nextSessionValue_{1};
        std::uint64_t nextSequence_{1};
        std::uint64_t revision_{};
        std::uint64_t droppedRecordCount_{};
    };
}  // namespace Horo
