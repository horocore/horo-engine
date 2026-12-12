#include "EditorProjectSceneHostOwner.h"
#include "PhysicsDebugTable.h"

#include <new>

namespace Horo::Application::Internal::EditorProjectSceneDetail {
    /** @copydoc ProjectPlaySceneHost::ReadPhysicsDebugger */
    std::shared_ptr<const Editor::EditorPhysicsDebugFrame> ProjectPlaySceneHost::ReadPhysicsDebugger() {
        if (std::this_thread::get_id() != ownerLane_)
            return {};
        const auto scope = native_.Borrow();
        if (scope.HasError() || scope.Value().physics.State() != Physics::PhysicsWorldState::ActiveSolver) {
            physicsDebugger_.reset();
            return {};
        }
        try {
            physicsDebugger_ = Editor::CapturePhysicsDebugger(scope.Value().physics, physicsDebugger_);
        } catch (const std::bad_alloc &) {
            physicsDebugger_.reset();
        }
        return physicsDebugger_;
    }
}  // namespace Horo::Application::Internal::EditorProjectSceneDetail
