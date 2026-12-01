#include "PhysicsInspectorRequest.h"

#include "Horo/Editor/PhysicsInspectorTypes.h"

#include <utility>

namespace Horo::Editor {
    /** @copydoc PhysicsInspectorRequest::PhysicsInspectorRequest() */
    PhysicsInspectorRequest::PhysicsInspectorRequest() noexcept = default;

    /** @copydoc PhysicsInspectorRequest::PhysicsInspectorRequest(SceneTransactionContext, std::uint64_t, PhysicsInspectorValues) */
    PhysicsInspectorRequest::PhysicsInspectorRequest(SceneTransactionContext expected, const std::uint64_t selection,
                                                      PhysicsInspectorValues values)
        : context(std::move(expected)), selectionRevision(selection), values_(std::make_unique<PhysicsInspectorValues>(std::move(values))) {}

    PhysicsInspectorRequest::~PhysicsInspectorRequest() = default;

    PhysicsInspectorRequest::PhysicsInspectorRequest(const PhysicsInspectorRequest &other)
        : context(other.context), selectionRevision(other.selectionRevision),
          values_(other.values_ ? std::make_unique<PhysicsInspectorValues>(*other.values_) : nullptr) {}

    PhysicsInspectorRequest &PhysicsInspectorRequest::operator=(const PhysicsInspectorRequest &other) {
        if (this != &other)
            *this = PhysicsInspectorRequest(other);
        return *this;
    }

    PhysicsInspectorRequest::PhysicsInspectorRequest(PhysicsInspectorRequest &&) noexcept = default;
    PhysicsInspectorRequest &PhysicsInspectorRequest::operator=(PhysicsInspectorRequest &&) noexcept = default;
}  // namespace Horo::Editor
