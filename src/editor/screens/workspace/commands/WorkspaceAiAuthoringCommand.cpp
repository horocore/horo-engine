#include "WorkspaceAiAuthoringCommand.h"

#include "WorkspaceAiAuthoringRequests.h"

#include <utility>

namespace Horo::Editor {
    /** @copydoc WorkspaceAiAuthoringCommand::WorkspaceAiAuthoringCommand() */
    WorkspaceAiAuthoringCommand::WorkspaceAiAuthoringCommand() noexcept = default;

    /** @copydoc WorkspaceAiAuthoringCommand::WorkspaceAiAuthoringCommand(WorkspaceAiAuthoringRequests &&) */
    WorkspaceAiAuthoringCommand::WorkspaceAiAuthoringCommand(WorkspaceAiAuthoringRequests &&requests)
        : values_(std::make_unique<WorkspaceAiAuthoringRequests>(std::move(requests))) {}

    WorkspaceAiAuthoringCommand::~WorkspaceAiAuthoringCommand() = default;

    WorkspaceAiAuthoringCommand::WorkspaceAiAuthoringCommand(const WorkspaceAiAuthoringCommand &other)
        : values_(other.values_ ? std::make_unique<WorkspaceAiAuthoringRequests>(*other.values_) : nullptr) {}

    WorkspaceAiAuthoringCommand &WorkspaceAiAuthoringCommand::operator=(const WorkspaceAiAuthoringCommand &other) {
        if (this != &other)
            *this = WorkspaceAiAuthoringCommand(other);
        return *this;
    }

    WorkspaceAiAuthoringCommand::WorkspaceAiAuthoringCommand(WorkspaceAiAuthoringCommand &&) noexcept = default;
    WorkspaceAiAuthoringCommand &WorkspaceAiAuthoringCommand::operator=(WorkspaceAiAuthoringCommand &&) noexcept = default;

    /** @copydoc WorkspaceAiAuthoringCommand::Edit */
    WorkspaceAiAuthoringRequests &WorkspaceAiAuthoringCommand::Edit() {
        if (!values_)
            values_ = std::make_unique<WorkspaceAiAuthoringRequests>();
        return *values_;
    }
}  // namespace Horo::Editor
