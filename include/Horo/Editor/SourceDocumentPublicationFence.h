#pragma once

/** @file SourceDocumentPublicationFence.h @brief Non-owning identity of one immutable source publication. */

#include <memory>

namespace Horo::Editor {
    namespace Detail {
        struct SourceDocumentRoot;
    }

    /** @brief Opaque source publication token that can cross a deferred command without retaining the source text. */
    class SourceDocumentPublicationFence final {
    public:
        /** @brief Creates a fence with no publication. */
        SourceDocumentPublicationFence() = default;

    private:
        friend class SourceDocumentSnapshot;
        std::weak_ptr<const Detail::SourceDocumentRoot> root_;
    };
}  // namespace Horo::Editor
