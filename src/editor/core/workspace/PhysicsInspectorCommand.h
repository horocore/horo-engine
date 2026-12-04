#pragma once

/** @file PhysicsInspectorCommand.h @brief Owning workspace transport for a Physics Inspector Apply. */

#include <memory>

namespace Horo::Editor {
    struct PhysicsInspectorRequest;

    /** @brief Carries a detached request with independent value copies. */
    class PhysicsInspectorCommand final {
    public:
        /** @brief Creates an allocation-free empty command. */
        PhysicsInspectorCommand() noexcept;
        /** @brief Takes the exact validated request.
         * @param request Detached authored values and the captured edit fence.
         */
        explicit PhysicsInspectorCommand(PhysicsInspectorRequest request);
        ~PhysicsInspectorCommand();
        PhysicsInspectorCommand(const PhysicsInspectorCommand &);
        PhysicsInspectorCommand &operator=(const PhysicsInspectorCommand &);
        PhysicsInspectorCommand(PhysicsInspectorCommand &&) noexcept;
        PhysicsInspectorCommand &operator=(PhysicsInspectorCommand &&) noexcept;

        /** @brief Borrows the request. @return Null for an empty or moved-from command. */
        [[nodiscard]] const PhysicsInspectorRequest *Request() const noexcept {
            return request_.get();
        }

        /** @brief Borrows the request for draft assembly. @return Null for an empty or moved-from command. */
        [[nodiscard]] PhysicsInspectorRequest *Request() noexcept {
            return request_.get();
        }

    private:
        std::unique_ptr<PhysicsInspectorRequest> request_;
    };
}  // namespace Horo::Editor
