#include "PhysicsInspectorCommand.h"

#include "PhysicsInspectorRequest.h"

#include <utility>

namespace Horo::Editor {
    /** @copydoc PhysicsInspectorCommand::PhysicsInspectorCommand() */
    PhysicsInspectorCommand::PhysicsInspectorCommand() noexcept = default;

    /** @copydoc PhysicsInspectorCommand::PhysicsInspectorCommand(PhysicsInspectorRequest) */
    PhysicsInspectorCommand::PhysicsInspectorCommand(PhysicsInspectorRequest request)
        : request_(std::make_unique<PhysicsInspectorRequest>(std::move(request))) {}

    PhysicsInspectorCommand::~PhysicsInspectorCommand() = default;

    PhysicsInspectorCommand::PhysicsInspectorCommand(const PhysicsInspectorCommand &other)
        : request_(other.request_ ? std::make_unique<PhysicsInspectorRequest>(*other.request_) : nullptr) {}

    PhysicsInspectorCommand &PhysicsInspectorCommand::operator=(const PhysicsInspectorCommand &other) {
        if (this != &other)
            *this = PhysicsInspectorCommand(other);
        return *this;
    }

    PhysicsInspectorCommand::PhysicsInspectorCommand(PhysicsInspectorCommand &&) noexcept = default;
    PhysicsInspectorCommand &PhysicsInspectorCommand::operator=(PhysicsInspectorCommand &&) noexcept = default;
}  // namespace Horo::Editor
