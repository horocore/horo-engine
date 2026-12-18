#pragma once

/** @file DestructionScenePublication.h
 * @brief Scene-owned commit boundary for prepared destruction representations and streamed cell retirement.
 */
#include "Horo/Destruction/DestructionCanonicalState.h"
#include "Horo/Foundation/CancellationToken.h"
#include "Horo/Runtime/Scene/SceneStructuralParticipant.h"
#include "Horo/WorldStreaming/WorldStreamingIdentity.h"

namespace Horo::Destruction {
    /** @brief The host selects the admitted representation profile before preparation. */
    enum class DestructionSceneProfile : std::uint8_t {
        Rendered,
        Headless
    };
    /** @brief Retirement requires a durable ledger reservation even during forced eviction. */
    enum class DestructionSceneAction : std::uint8_t {
        Activate,
        Retire
    };
    /** @brief Separate receipts own each private representation. */
    enum class DestructionSceneRole : std::uint8_t {
        Persistence,
        Physics,
        Render,
        Semantics
    };

    /** @brief Exact snapshot and residency attempt shared by every private owner of a transition. */
    struct DestructionSceneTicket final {
        DestructionHandle target;
        FractureArtifactContentIdentity content;
        DestructionAuthorityEpoch authority;
        DestructionStateRevision revision;
        WorldStreaming::StreamingFence cell; /**< Authored owner, independent of moving chunk positions. */
        std::uint64_t attempt{};             /**< Unique within this cell generation, including retries. */
        DestructionSceneAction action{};
        DestructionSceneProfile profile{};

        [[nodiscard]] auto operator<=>(const DestructionSceneTicket &) const noexcept = default;
    };

    /** @brief Private owner receipt for one exact ticket. Destruction before Publish rolls back only this receipt.
     * @details ValidatePublication rechecks current owner generation and readiness. Physics owns pre-cooked bodies,
     * Render owns chunk visibility, and Persistence proves a durable handoff including required motion disposition.
     * Publish transfers already reserved roots. Old resources stay leased until their retirement owner drains them.
     */
    class IDestructionSceneReceipt : public Runtime::SceneStructuralCandidate {
    public:
        /** @brief Returns the immutable preparation fence. */
        [[nodiscard]] virtual const DestructionSceneTicket &Ticket() const noexcept = 0;
        /** @brief Returns the exact owner represented by this receipt. */
        [[nodiscard]] virtual DestructionSceneRole Role() const noexcept = 0;
    };

    /** @brief Ownership transfers into the Scene transaction, including on failure. */
    struct DestructionSceneReceipts final {
        std::unique_ptr<IDestructionSceneReceipt> persistence;
        std::unique_ptr<IDestructionSceneReceipt> physics;
        std::unique_ptr<IDestructionSceneReceipt> render;
        std::unique_ptr<IDestructionSceneReceipt> semantics;
    };

    /** @brief Combine private receipts into a single structural candidate, without changing the live Scene.
     * @param ticket Exact authorized transition. @param receipts Complete role-specific reservations.
     * @param cancellation Owner cancellation observed before admission and at final validation.
     * @return Candidate for the Scene safe point or a typed rejection. Scene must validate before Publish.
     */
    [[nodiscard]] Result<std::unique_ptr<Runtime::SceneStructuralCandidate>> PrepareDestructionScenePublication(
        const DestructionSceneTicket &ticket, DestructionSceneReceipts receipts, CancellationToken cancellation = {});
}  // namespace Horo::Destruction
