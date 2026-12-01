#pragma once

#include "Horo/Editor/SourceDocumentSnapshot.h"

#include <atomic>

namespace Horo::Editor::Detail {
    struct SourceText final {
        std::string bytes;
        SourceTextMetadata metadata;
    };

    struct SourceDocumentRoot final {
        SourceDocumentRoot() = default;

        /** @brief Clones source data into a new publication without transferring a prior save receipt. */
        explicit SourceDocumentRoot(const SourceDocumentRoot &previous)
            : identity(previous.identity), currentRevision(previous.currentRevision), revision(previous.revision),
              baseRevision(previous.baseRevision), text(previous.text), base(previous.base), external(previous.external),
              saveUnconfirmed(previous.saveUnconfirmed), draft(previous.draft) {}

        DocumentIdentity identity;
        /** @brief Shared per-incarnation witness. The owner writes the exact revision before publication and zero before retirement.
         * Worker snapshots only read it. It outlives the owner until the last immutable root is released.
         */
        std::shared_ptr<std::atomic<std::uint64_t>> currentRevision;
        std::uint64_t revision{1};
        std::uint64_t baseRevision{1};
        std::shared_ptr<const SourceText> text;
        std::shared_ptr<const SourceText> base;
        SourceExternalState external{SourceExternalState::InSync};
        bool saveUnconfirmed{};
        bool draft{}; /**< A new source without a durable base, including an empty draft. */
        /** @brief Owner-lane write-once receipt for this exact revision, observed by immutable readers. */
        mutable std::atomic_bool savedInPlace{};
    };
}  // namespace Horo::Editor::Detail
