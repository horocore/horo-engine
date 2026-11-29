#pragma once

/** @file WorkspaceLivePipe.h @brief Private, bounded local transport for the live Workspace client. */

#include "Horo/Foundation/Result.h"

#include <optional>
#include <string>
#include <string_view>

namespace Horo::Application::Internal {
    namespace WorkspaceLiveErrors {
        extern const ErrorCodeDescriptor Unavailable;
        extern const ErrorCodeDescriptor InvalidMessage;
        extern const ErrorCodeDescriptor Rejected;
    }  // namespace WorkspaceLiveErrors

    /** @brief One nonblocking, message-oriented connection owned by its caller lane. */
    class WorkspaceLivePipe final {
    public:
        static constexpr std::size_t MaximumMessageBytes = 16 * 1024;
        static constexpr std::size_t TokenLength = 32;

        [[nodiscard]] static bool Supported() noexcept;
        [[nodiscard]] static Result<WorkspaceLivePipe> Listen(std::string_view token);
        [[nodiscard]] static Result<WorkspaceLivePipe> Connect(std::string_view token);

        WorkspaceLivePipe(WorkspaceLivePipe &&other) noexcept;
        WorkspaceLivePipe &operator=(WorkspaceLivePipe &&) = delete;
        WorkspaceLivePipe(const WorkspaceLivePipe &) = delete;
        WorkspaceLivePipe &operator=(const WorkspaceLivePipe &) = delete;
        ~WorkspaceLivePipe();

        /** @brief Polls for one message. Empty means waiting. A disconnected client returns a typed failure. */
        [[nodiscard]] Result<std::optional<std::string>> Receive();
        /** @brief Sends one nonempty, bounded message or reports failure. */
        [[nodiscard]] Result<void> Send(std::string_view message);
        /** @brief Closes the current peer on a listener without republishing its identity. */
        void DropPeer() noexcept;

    private:
        WorkspaceLivePipe(void *handle, bool listener) noexcept;
        void *handle_{};
        bool listener_{};
        bool connected_{};
    };
}  // namespace Horo::Application::Internal
