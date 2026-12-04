#pragma once

/** @file SourceEditingCommand.h @brief Owning and revision-fenced source edit and history intents. */

#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "Horo/Editor/SourceEditingTypes.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <variant>

namespace Horo::Editor {
    /** @brief Owning atomic edit proposal; apply through the document service with its captured revision. */
    struct SourceEditingPlan final {
        std::uint64_t revision{};
        std::size_t offset{};
        std::size_t eraseBytes{};
        std::string insert;
        SourceEditingView before;
        SourceEditingView after;
        /** @brief Borrows this plan synchronously. @return Revision-fenced patch including history view states. */
        [[nodiscard]] SourceTextEdit Edit() const noexcept;
    };

    /** @brief Owning semantic edit submission from any presentation or service client. */
    struct SourceEditSubmission final {
        DocumentInstanceId instance;
        SourceEditingPlan plan;
    };
    /** @brief History replay direction, owned by the document service rather than a widget. */
    enum class SourceHistoryDirection {
        Undo,
        Redo
    };

    /** @brief Exact document and revision fence for a history command. */
    struct SourceHistoryRequest final {
        DocumentInstanceId instance;
        std::uint64_t expectedRevision{};
        SourceHistoryDirection direction{SourceHistoryDirection::Undo};
    };

    /** @brief Closed set of owning source mutations routed through the workspace controller. */
    using SourceEditingCommand = std::variant<SourceEditSubmission, SourceHistoryRequest>;
}  // namespace Horo::Editor
