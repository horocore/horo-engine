#pragma once

/** @file DestructionCell.h
 * @brief Owner-lane replacement of a resident intact body by a bounded set of streamed chunks.
 */
#include "Horo/Destruction/DestructionScenePublication.h"
#include "Horo/Physics/PhysicsWorld.h"
#include "Horo/Runtime/Render/RenderResourceIdentity.h"
#include "Horo/WorldStreaming/StreamingCellState.h"

namespace Horo::Render {
    class RenderFrontend;
}

namespace Horo::Destruction {
    /** @brief Alias the mesh handle in the host's immutable residency lease. Last release belongs to the host. */
    using DestructionMeshLease = std::shared_ptr<const Render::RenderMeshHandle>;

    /** @brief One admitted chunk. Shape indices address the private Physics group in the same request. */
    struct DestructionChunkRequest final {
        DestructionChunkId id;
        Physics::PhysicsSceneGroupBody body;
        DestructionMeshLease mesh;
    };

    /** @brief Complete source and destination representations borrowed only during preparation. */
    struct DestructionCellInput final {
        DestructionSceneTicket ticket;
        std::weak_ptr<const WorldStreaming::StreamingCellStateLedger> residency; /**< Live WST authority for this occurrence. */
        Physics::BodyHandle intact;
        DestructionMeshLease intactMesh;
        /** Empty selects host-resident Physics shapes. Otherwise every body uses the private group by index. */
        std::span<const Physics::PhysicsSceneGroupShape> shapes;
        std::span<const DestructionChunkRequest> chunks;
        std::shared_ptr<const Render::RenderFrontend> renderer; /**< Required only for a rendered cell. */
        CancellationToken cancellation;
    };

    /** @brief Published mapping retained by the Scene. Physics handles remain world-scoped and non-owning. */
    struct DestructionChunkBinding final {
        DestructionChunkId id;
        Physics::BodyHandle body;
        DestructionMeshLease mesh;
    };

    /** @brief One immutable visibility snapshot. Retained readers pin meshes without authorizing future callbacks. */
    struct DestructionCellView final {
        Physics::BodyHandle intact;
        DestructionMeshLease intactMesh;
        std::vector<DestructionChunkBinding> chunks;
    };

    /** @brief One exact WST occurrence. Scene retains the owner through ordered retirement or solver teardown.
     * @details Read and mutate only on the serialized Scene lane. Replacement creates a new occurrence.
     */
    class DestructionCell final {
    public:
        /** @brief Resolve only the original activation ticket. Retirement permanently invalidates it. */
        [[nodiscard]] std::shared_ptr<const DestructionCellView> Read(const DestructionSceneTicket &ticket) const noexcept;

        /** @brief Stage native retirement of every chunk and owned shape after reserving durable handoff.
         * @param world Original Physics owner. @param handoff Exact retirement ticket and persistence receipt.
         * @param cancellation Cancellation through the last aggregate validation.
         * @return Scene candidate or typed rejection preserving the active occurrence.
         */
        [[nodiscard]] Result<std::unique_ptr<Runtime::SceneStructuralCandidate>> PrepareRetirement(
            Physics::PhysicsWorld &world, std::unique_ptr<IDestructionSceneReceipt> handoff, CancellationToken cancellation = {}) const;

    private:
        friend class DestructionCellTransaction;
        struct State;
        explicit DestructionCell(std::shared_ptr<State> state);
        std::shared_ptr<State> state_;
    };

    /** @brief Transfer the candidate to Scene and retain its occurrence in the cell owner. */
    struct PreparedDestructionCell final {
        DestructionCell cell;
        std::unique_ptr<Runtime::SceneStructuralCandidate> candidate;
    };

    /** @brief Stage up to 256 strictly ordered dynamic chunks and 1024 analytic or compound shapes.
     * @param world Active solver owning the intact body. @param input Exact admitted recipe and mesh leases.
     * @return Private activation candidate with an initially intact view, or a typed error with no live changes.
     */
    [[nodiscard]] Result<PreparedDestructionCell> PrepareDestructionCell(Physics::PhysicsWorld &world, const DestructionCellInput &input);
}  // namespace Horo::Destruction
