#pragma once
/** @file PhysicsDebugTable.h
 * @brief Physics owner-side conversion to editor-only diagnostic values.
 */
#include "PhysicsDebugPresentation.h"
#include "PhysicsDebugSelection.h"

namespace Horo::Editor {
    /** @brief Build an editor frame at an owner-thread safe point after fixed work has joined.
     * @param world Borrowed active Physics world on its owner lane.
     * @param previous Optional host-owned frame for reuse during pause.
     * @return Immutable publication or absence before the first tick and after capture rejection.
     */
    [[nodiscard]] std::shared_ptr<const EditorPhysicsDebugFrame> CapturePhysicsDebugger(
        const Physics::PhysicsWorld &world, const std::shared_ptr<const EditorPhysicsDebugFrame> &previous);

    /** @brief Pairs a projected table with the exact source used to service its navigation requests. */
    class PhysicsDebugTable final {
    public:
        /** @brief Copy the retained evidence into editor fields once per observation. Pass null to disconnect. */
        explicit PhysicsDebugTable(std::shared_ptr<const Physics::PhysicsDebugSnapshot> snapshot);

        /** @brief Return a read-only projection with no ownership of runtime resources. */
        [[nodiscard]] const std::shared_ptr<const PhysicsDebugPresentation> &Observation() const noexcept {
            return observation_;
        }

        /** @brief Resolve a deferred UI request using a fresh host context and the exact original snapshot. */
        [[nodiscard]] PhysicsDebugSelection Resolve(const PhysicsDebugSelectionContext &current,
                                                    const PhysicsPaneNavigation &request) const noexcept;

    private:
        std::shared_ptr<const Physics::PhysicsDebugSnapshot> source_;
        std::shared_ptr<const PhysicsDebugPresentation> observation_;
    };
}  // namespace Horo::Editor
