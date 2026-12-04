#pragma once

/** @file DecisionGraphDocumentHistory.h @brief Prepared in-memory publication for one authored Decision document. */
#include "DecisionGraphDocumentFence.h"
#include "Horo/Editor/SemanticDocumentHistory.h"
#include "Horo/Foundation/Result.h"
#include "Horo/Foundation/Sha256.h"
#include "graph/DecisionGraphLayoutFwd.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

namespace Horo::AI {
    struct DecisionGraphSource;
}

namespace Horo::Editor {
    /** @brief Immutable graph/layout pair and canonical semantic digest retained in history. */
    struct DecisionGraphDocumentRoot final {
        std::shared_ptr<const AI::DecisionGraphSource> graph;
        std::shared_ptr<const DecisionGraphLayout> layout;
        Sha256Digest digest;

        bool operator==(const DecisionGraphDocumentRoot &) const noexcept = default;
    };

    /** @brief Captures the session, last accepted source and exact live roots of an edit participant. */
    struct DecisionGraphHistoryFence final {
        DecisionGraphDocumentFence document;
        Sha256Digest acceptedSource;
        DecisionGraphDocumentRoot root;
        bool conflict{};
    };

    class DecisionGraphHistoryReservation;

    /** @brief Retains and prepares semantic history on the Decision workspace owner lane. */
    class DecisionGraphDocumentHistory final {
        friend class DecisionGraphHistoryReservation;

        struct Entry final {
            DecisionGraphDocumentRoot before;
            DecisionGraphDocumentRoot after;
            std::size_t bytes{};
            std::uint64_t group{};
        };

        using History = SemanticDocumentHistory<Entry>;

    public:
        /** @brief Detached reservation for one complete root swap, owned by exactly one history. */
        using Prepared = DecisionGraphHistoryReservation;

        /** @brief Reserves the history entry for an already semantically validated candidate.
         * @param current Exact current accepted source and owner root. @param candidate Validated replacement.
         * @param bytes Charged canonical graph/layout representations. @param group Nonzero for a coordinated operation.
         * @return Detached reservation or typed stale or budget refusal.
         */
        [[nodiscard]] Result<Prepared> PrepareChange(const DecisionGraphHistoryFence &current, DecisionGraphDocumentRoot candidate,
                                                     std::size_t bytes, std::uint64_t group = 0) const;

        /** @brief Reserves the exact next replay without moving the current root or history cursor.
         * @param current Live participant state. @param redo Replay direction.
         * @param group Zero for standalone replay, or the exact coordinated operation at this boundary.
         * @return Detached reservation or typed stale/history refusal.
         */
        [[nodiscard]] Result<Prepared> PrepareReplay(const DecisionGraphHistoryFence &current, bool redo, std::uint64_t group = 0) const;

        /** @brief Checks the reservation again immediately before owner-lane publication.
         * @param prepared Reservation from this participant. @param current Live state, reacquired after validation.
         * @return True only while this is the same unreplaced history boundary and exact accepted document state.
         */
        [[nodiscard]] bool CanPublish(const Prepared &prepared, const DecisionGraphHistoryFence &current) const noexcept;

        /** @brief Swaps previously reserved history or moves its replay boundary without allocation.
         * @param prepared Exact reservation. @param current Owner state pinned through publication.
         * @return False if the reservation is no longer valid; neither history direction is changed in that case.
         */
        [[nodiscard]] bool Publish(Prepared &prepared, const DecisionGraphHistoryFence &current) noexcept;

        /** @brief Resolves a coordinated entry at the requested history boundary. @param redo Replay direction. */
        [[nodiscard]] std::optional<std::uint64_t> NextReferenceGroup(bool redo) const noexcept;

        /** @brief Checks whether the requested replay boundary has an entry. @param redo Replay direction. */
        [[nodiscard]] bool HasReplay(bool redo) const noexcept;

        /** @brief Retires history past an unavailable coordinated transition. @param group Exact workspace identity. */
        void RetireReferenceGroup(std::uint64_t group) noexcept;

    private:
        /** @brief Checks root and exact non-exhausted instance/revision authority. */
        static bool Valid(const DecisionGraphHistoryFence &fence) noexcept;

        History history_;
        std::uint64_t serial_{};
    };

    /** @brief Detached reservation for one complete root swap, owned by exactly one history. */
    class DecisionGraphHistoryReservation final {
    public:
        DecisionGraphHistoryReservation(DecisionGraphHistoryReservation &&) noexcept = default;
        DecisionGraphHistoryReservation &operator=(DecisionGraphHistoryReservation &&) noexcept = default;

        /** @brief Borrows the exact graph/layout candidate for validation or publication. @return Immutable pending root. */
        [[nodiscard]] const DecisionGraphDocumentRoot &Candidate() const noexcept {
            return candidate_;
        }

    private:
        friend class DecisionGraphDocumentHistory;

        /** @brief Associates the reserved storage or replay cursor with its exact owner and original root. */
        DecisionGraphHistoryReservation(const DecisionGraphDocumentHistory *owner, std::uint64_t serial,
                                        DecisionGraphHistoryFence expected, DecisionGraphDocumentRoot candidate,
                                        std::unique_ptr<DecisionGraphDocumentHistory::History> history,
                                        std::optional<bool> redo = {}) noexcept
            : owner_(owner), serial_(serial), expected_(std::move(expected)), candidate_(std::move(candidate)),
              history_(std::move(history)), redo_(redo) {}

        const DecisionGraphDocumentHistory *owner_;
        std::uint64_t serial_;
        DecisionGraphHistoryFence expected_;
        DecisionGraphDocumentRoot candidate_;
        std::unique_ptr<DecisionGraphDocumentHistory::History> history_;
        std::optional<bool> redo_;
    };
}  // namespace Horo::Editor
