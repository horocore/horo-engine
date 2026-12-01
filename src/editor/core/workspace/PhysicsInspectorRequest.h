#pragma once

/** @file PhysicsInspectorRequest.h @brief Detached Physics Inspector Apply request. */
#include "Horo/Editor/SceneTransactionContext.h"

#include <cstdint>
#include <memory>

namespace Horo::Editor {
    struct PhysicsInspectorValues;

    /** @brief One detached Physics gesture, fenced to the exact projected owner state. */
    struct PhysicsInspectorRequest final {
        /** @brief Creates an empty request. */
        PhysicsInspectorRequest() noexcept;
        /** @brief Takes the validated authored draft for explicit Apply against the captured transaction and selection. */
        PhysicsInspectorRequest(SceneTransactionContext expected, std::uint64_t selection, PhysicsInspectorValues values);
        ~PhysicsInspectorRequest();
        PhysicsInspectorRequest(const PhysicsInspectorRequest &);
        PhysicsInspectorRequest &operator=(const PhysicsInspectorRequest &);
        PhysicsInspectorRequest(PhysicsInspectorRequest &&) noexcept;
        PhysicsInspectorRequest &operator=(PhysicsInspectorRequest &&) noexcept;

        /** @brief Borrows the owned authored values. @return Null for an empty or moved-from request. */
        [[nodiscard]] const PhysicsInspectorValues *Values() const noexcept {
            return values_.get();
        }

        /** @brief Borrows the owned authored values for draft assembly. @return Null for an empty or moved-from request. */
        [[nodiscard]] PhysicsInspectorValues *Values() noexcept {
            return values_.get();
        }

        SceneTransactionContext context;
        std::uint64_t selectionRevision{};

    private:
        std::unique_ptr<PhysicsInspectorValues> values_;
    };
}  // namespace Horo::Editor
