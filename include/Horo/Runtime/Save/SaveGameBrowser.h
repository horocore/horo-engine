#pragma once

/** @file SaveGameBrowser.h
 * @brief Owner-thread runtime save browser behavior independent of layout, editor and storage.
 */

#include "Horo/Runtime/Save/SaveCommands.h"
#include "Horo/Runtime/Ui/UiAccessibilityTypes.h"

#include <cstddef>
#include <cstdint>
#include <optional>

namespace Horo::Runtime {
    /** @brief Map gamepad Up/Down or traversal Previous/Next to one non-wrapping step. */
    enum class SaveBrowserMove : std::uint8_t {
        Previous,
        Next
    };

    /** @brief Explicit user intents. Existing and empty targets are never interchangeable. */
    enum class SaveBrowserAction : std::uint8_t {
        Load,
        Create,
        Overwrite
    };

    /** @brief Closed status keys for localized labels. Resolve text before Runtime UI publication. */
    enum class SaveBrowserMessage : std::uint8_t {
        Unknown,
        Ready,
        Verify,
        Migrate,
        Incompatible,
        Corrupt,
        ReviewConflict,
        Working
    };

    /** @brief Semantic companion to one page row. A conflict selection only opens host-owned review. */
    struct SaveBrowserItem final {
        SaveManagerSelection selection;
        Ui::UiAccessibilityRole role{Ui::UiAccessibilityRole::ListItem};
        Ui::UiAccessibilityTextSource nameSource{Ui::UiAccessibilityTextSource::UserContent};
        Ui::UiAccessibilityState state{Ui::UiAccessibilityStateFlag::Focusable};
        SaveBrowserMessage message{SaveBrowserMessage::Unknown};
        std::optional<SaveManagerOperationRow> activity;
    };

    /** @brief Detached action without authority or an option to bypass confirmation. */
    struct SaveBrowserIntent final {
        SaveBrowserAction action{};
        SaveManagerSnapshotId snapshot;
        std::uint64_t runtimeRevision{};
        SaveGameSlotId slot;
        std::optional<SlotGenerationId> generation;
        [[nodiscard]] bool operator==(const SaveBrowserIntent &) const noexcept = default;
    };

    /** @brief Prompt tied to the initial host descriptor. Never reuse operation identities. */
    struct SaveBrowserPrompt final {
        static constexpr auto Role = Ui::UiAccessibilityRole::Dialog;
        static constexpr Ui::UiAccessibilityState State{Ui::UiAccessibilityStateFlag::Modal};
        SaveBrowserIntent intent;
        OperationId request{};
        [[nodiscard]] bool operator==(const SaveBrowserPrompt &) const noexcept = default;
    };

    /** @brief One owner-thread page. Reopen on publication changes, restoring exact selection with Focus.
     * Retains no live command service, operation handle, provider, or widget. Only the trusted host calls
     * Submit and Confirm, using its latest projection and original SaveCommands. The host owns returned
     * handles, cancellation, operation acknowledgement and mandatory dispatch-time revalidation.
     */
    class SaveGameBrowser final {
    public:
        SaveGameBrowser(const SaveGameBrowser &) = delete;
        SaveGameBrowser &operator=(const SaveGameBrowser &) = delete;
        SaveGameBrowser(SaveGameBrowser &&) noexcept = default;
        SaveGameBrowser &operator=(SaveGameBrowser &&) noexcept = default;

        /** @brief Build a page from immutable published data without opening storage.
         * @param view Host-published snapshot. @param runtimeRevision Matching SaveCommandHostState revision.
         * @param request Bounded page, filter and ordering. @return Controller or a typed admission failure.
         */
        [[nodiscard]] static Result<SaveGameBrowser> Open(const SaveManagerProjection &view, std::uint64_t runtimeRevision,
                                                          const SaveManagerPageRequest &request = {});

        /** @brief Borrow display rows, count and continuation. @return Page valid for this controller's lifetime. */
        [[nodiscard]] const SaveManagerPage &Page() const noexcept {
            return page_;
        }

        /** @brief Read detached semantics. @param index Page-relative position. @return Empty outside the page. */
        [[nodiscard]] std::optional<SaveBrowserItem> Item(std::size_t index) const noexcept;
        /** @brief Advance focus unless a modal prompt owns it. @param direction Traversal direction. @return Whether focus moved. */
        [[nodiscard]] bool Move(SaveBrowserMove direction) noexcept;
        /** @brief Restore stable identity across reorder or refresh, without retargeting a replacement.
         * @param previous Prior selection. @return Success only for an unchanged generation on this page.
         */
        [[nodiscard]] Result<void> Focus(const SaveManagerSelection &previous);
        /** @brief Capture the current focus or a host-supplied identity for a new manual save.
         * @param action Explicit user intent. @param newSlot Only for Create. @return Detached action or rejection.
         */
        [[nodiscard]] Result<SaveBrowserIntent> Intent(SaveBrowserAction action, std::optional<SaveGameSlotId> newSlot = {}) const;

        /** @brief Read the sole outstanding request. @return A copy safe to retain until a user response. */
        [[nodiscard]] std::optional<SaveBrowserPrompt> Prompt() const noexcept {
            return prompt_;
        }

        /** @brief Dismiss the local prompt without changing any admitted work. */
        void Dismiss() noexcept {
            prompt_.reset();
        }

        /** @brief Revalidate focused intent and delegate all admission to the trusted command owner.
         * @param commands Host authority. @param latest Latest publication. @param intent Previously captured action.
         * @param operation Fresh host descriptor. @return Admission, prompt or typed rejection.
         */
        [[nodiscard]] Result<SaveCommandSubmission> Submit(SaveCommands &commands, const SaveManagerProjection &latest,
                                                           const SaveBrowserIntent &intent, SaveOperationDescriptor operation);
        /** @brief Consume only the exact pending prompt and recheck all current preconditions.
         * @param commands Host authority. @param latest Latest publication. @param prompt Previously displayed prompt.
         * @param operation Fresh host descriptor. @return Admission or typed rejection.
         */
        [[nodiscard]] Result<SaveCommandSubmission> Confirm(SaveCommands &commands, const SaveManagerProjection &latest,
                                                            SaveBrowserPrompt prompt, SaveOperationDescriptor operation);

    private:
        SaveGameBrowser(const SaveManagerProjection &view, std::uint64_t runtimeRevision, SaveManagerPage page) noexcept;
        /** @brief Shared validation for first submissions and exact confirmed retries. */
        [[nodiscard]] Result<SaveCommandSubmission> Dispatch(SaveCommands &commands, const SaveManagerProjection &latest,
                                                             const SaveBrowserIntent &intent, SaveOperationDescriptor operation,
                                                             SaveCommandConfirmation confirmation);
        SaveManagerProjection view_;
        std::uint64_t runtimeRevision_;
        SaveManagerPage page_;
        std::size_t focus_{};
        std::optional<SaveBrowserPrompt> prompt_;
    };
}  // namespace Horo::Runtime
