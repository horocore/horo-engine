#include "Horo/Runtime/Save/SaveGameBrowser.h"

#include "Horo/Runtime/Save/SaveErrors.h"

#include <algorithm>
#include <utility>

namespace Horo::Runtime {
    namespace {
        /** @brief Review hints are not a grant to load, migrate or overwrite. */
        SaveBrowserMessage Status(const SaveManagerSlotRow &row) noexcept {
            using enum SaveBrowserMessage;
            if (row.cloud == SaveSlotCloudState::Conflict)
                return ReviewConflict;
            if (row.integrity == SaveManagerIntegrity::Failed)
                return Corrupt;
            if (row.compatibility == SaveManagerCompatibility::Unsupported ||
                row.compatibility == SaveManagerCompatibility::UnsupportedNewer)
                return Incompatible;
            if (row.integrity == SaveManagerIntegrity::VerificationRequired)
                return Verify;
            if (row.compatibility == SaveManagerCompatibility::MigrationAvailable)
                return Migrate;
            if (row.compatibility == SaveManagerCompatibility::Direct && row.integrity == SaveManagerIntegrity::Verified)
                return Ready;
            return Unknown;
        }
    }  // namespace

    /** @brief Retains only an immutable publication and one bounded page. */
    SaveGameBrowser::SaveGameBrowser(const SaveManagerProjection &view, const std::uint64_t runtimeRevision, SaveManagerPage page) noexcept
        : view_(view), runtimeRevision_(runtimeRevision), page_(std::move(page)) {}

    /** @copydoc SaveGameBrowser::Open */
    Result<SaveGameBrowser> SaveGameBrowser::Open(const SaveManagerProjection &view, const std::uint64_t runtimeRevision,
                                                  const SaveManagerPageRequest &request) {
        if (runtimeRevision == 0)
            return Result<SaveGameBrowser>::Failure(MakeError(SaveErrors::CommandInvalid));
        auto page = view.Page(request);
        if (page.HasError())
            return Result<SaveGameBrowser>::Failure(page.ErrorValue());
        return Result<SaveGameBrowser>::Success(SaveGameBrowser{view, runtimeRevision, std::move(page).Value()});
    }

    /** @copydoc SaveGameBrowser::Item */
    std::optional<SaveBrowserItem> SaveGameBrowser::Item(const std::size_t index) const noexcept {
        if (index >= page_.rows.size())
            return std::nullopt;
        const auto &row = page_.rows[index];
        SaveBrowserItem item{.selection = {view_.Id(), row.slot, row.generation}, .message = Status(row)};
        using enum Ui::UiAccessibilityStateFlag;
        if (prompt_)
            item.state = focus_ == index ? Ui::UiAccessibilityState{Selected} : Ui::UiAccessibilityState{};
        else if (focus_ == index)
            item.state = Focusable | Selected | Focused;
        for (const auto &operation : view_.Operations()) {
            if (operation.slot != row.slot || operation.generation != row.generation ||
                (operation.state != SaveOperationState::Queued && operation.state != SaveOperationState::Running))
                continue;
            item.state = item.state.flags | Busy;
            item.activity = operation;
            if (item.message != SaveBrowserMessage::ReviewConflict)
                item.message = SaveBrowserMessage::Working;
            break;
        }
        return item;
    }

    /** @copydoc SaveGameBrowser::Move */
    bool SaveGameBrowser::Move(const SaveBrowserMove direction) noexcept {
        if (prompt_)
            return false;
        if (direction == SaveBrowserMove::Previous && focus_ > 0)
            --focus_;
        else if (direction == SaveBrowserMove::Next && focus_ + 1 < page_.rows.size())
            ++focus_;
        else
            return false;
        return true;
    }

    /** @copydoc SaveGameBrowser::Focus */
    Result<void> SaveGameBrowser::Focus(const SaveManagerSelection &previous) {
        if (prompt_)
            return Result<void>::Failure(MakeError(SaveErrors::OperationInProgress));
        const auto refreshed = view_.RefreshSelection(previous);
        if (refreshed.HasError())
            return Result<void>::Failure(refreshed.ErrorValue());
        if (refreshed.Value().generationChanged)
            return Result<void>::Failure(MakeError(SaveErrors::CommandStale));
        const auto selected = std::ranges::find(page_.rows, previous.slot, &SaveManagerSlotRow::slot);
        if (selected == page_.rows.end())
            return Result<void>::Failure(MakeError(SaveErrors::CommandTargetUnavailable));
        focus_ = static_cast<std::size_t>(selected - page_.rows.begin());
        return Result<void>::Success();
    }

    /** @copydoc SaveGameBrowser::Intent */
    Result<SaveBrowserIntent> SaveGameBrowser::Intent(const SaveBrowserAction action, const std::optional<SaveGameSlotId> newSlot) const {
        using IntentResult = Result<SaveBrowserIntent>;
        if (action > SaveBrowserAction::Overwrite || (action == SaveBrowserAction::Create) != newSlot.has_value())
            return IntentResult::Failure(MakeError(SaveErrors::CommandInvalid));
        if (newSlot) {
            if (!newSlot->IsValid())
                return IntentResult::Failure(MakeError(SaveErrors::CommandInvalid));
            if (view_.Select(*newSlot).HasValue())
                return IntentResult::Failure(MakeError(SaveErrors::CommandTargetUnavailable));
            return IntentResult::Success({action, view_.Id(), runtimeRevision_, *newSlot, std::nullopt});
        }
        if (focus_ >= page_.rows.size())
            return IntentResult::Failure(MakeError(SaveErrors::CommandTargetUnavailable));
        const auto &row = page_.rows[focus_];
        if (row.cloud == SaveSlotCloudState::Conflict)
            return IntentResult::Failure(MakeError(SaveErrors::CommandIneligible));
        return IntentResult::Success({action, view_.Id(), runtimeRevision_, row.slot, row.generation});
    }

    /** @copydoc SaveGameBrowser::Dispatch */
    Result<SaveCommandSubmission> SaveGameBrowser::Dispatch(SaveCommands &commands, const SaveManagerProjection &latest,
                                                            const SaveBrowserIntent &intent, SaveOperationDescriptor operation,
                                                            const SaveCommandConfirmation confirmation) {
        using Submission = Result<SaveCommandSubmission>;
        if (latest.Id() != view_.Id())
            return Submission::Failure(MakeError(SaveErrors::CommandStale));
        const auto captured = Intent(intent.action, intent.action == SaveBrowserAction::Create ? std::optional{intent.slot} : std::nullopt);
        if (captured.HasError())
            return Submission::Failure(captured.ErrorValue());
        if (captured.Value() != intent)
            return Submission::Failure(MakeError(SaveErrors::CommandStale));
        const SaveCommandRequest request{.kind = intent.action == SaveBrowserAction::Load ? SaveCommandKind::LoadSlot
                                                                                          : SaveCommandKind::ManualSave,
                                         .access = {intent.snapshot.namespaceId, intent.snapshot.bindingRevision},
                                         .catalogRevision = intent.snapshot.catalogRevision,
                                         .runtimeRevision = intent.runtimeRevision,
                                         .slot = intent.slot,
                                         .expectedGeneration = intent.generation,
                                         .confirmation = confirmation};
        return commands.Submit(request, std::move(operation));
    }

    /** @copydoc SaveGameBrowser::Submit */
    Result<SaveCommandSubmission> SaveGameBrowser::Submit(SaveCommands &commands, const SaveManagerProjection &latest,
                                                          const SaveBrowserIntent &intent, SaveOperationDescriptor operation) {
        if (prompt_)
            return Result<SaveCommandSubmission>::Failure(MakeError(SaveErrors::OperationInProgress));
        const auto request = operation.operation;
        auto result = Dispatch(commands, latest, intent, std::move(operation), SaveCommandConfirmation::Unconfirmed);
        if (result.HasValue() && result.Value().disposition == SaveCommandDisposition::ConfirmationRequired)
            prompt_ = SaveBrowserPrompt{intent, request};
        return result;
    }

    /** @copydoc SaveGameBrowser::Confirm */
    Result<SaveCommandSubmission> SaveGameBrowser::Confirm(SaveCommands &commands, const SaveManagerProjection &latest,
                                                           SaveBrowserPrompt prompt, SaveOperationDescriptor operation) {
        if (!prompt_ || *prompt_ != prompt)
            return Result<SaveCommandSubmission>::Failure(MakeError(SaveErrors::CommandStale));
        Dismiss();
        return Dispatch(commands, latest, prompt.intent, std::move(operation), SaveCommandConfirmation::Confirmed);
    }
}  // namespace Horo::Runtime
