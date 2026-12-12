#pragma once

/**
 * @file CloudSaveConflictPresentation.h
 * @brief Owner-lane publication of detached, localizable Save cloud status and resolution choices.
 */

#include "Horo/Application/CloudSaveTransport.h"

#include <memory>
#include <optional>
#include <variant>

namespace Horo::Application {
    /** @brief The host derives this status from its current provider and Save observations. */
    enum class CloudSavePanelStatus : std::uint8_t {
        Unavailable,
        SignedOut,
        Offline,
        Quota,
        Syncing,
        Synced,
        Review
    };
    /** @brief A retry requests new observations and never repeats a previous choice. */
    enum class CloudSavePanelAction : std::uint8_t {
        Defer,
        Retry,
        KeepBoth,
        KeepLocal,
        KeepRemote
    };

    /** @brief Capabilities already intersected with project policy and available recovery storage by the host. */
    struct CloudSavePanelPolicy final {
        bool keepBoth{};
        bool keepLocal{};
        bool keepRemote{};
        bool retry{};
    };

    /** @brief Safe for detached UI surfaces. Contains no session, provider revision, storage handle or archive. */
    struct CloudSavePanelView final {
        static constexpr auto initialFocus = CloudSavePanelAction::Defer;
        CloudSavePanelStatus status{};
        CloudSavePanelPolicy available;
        std::optional<Runtime::SaveCloudConflictSnapshot> comparison;

        /** @brief Tests one explicit action against the published capability subset. */
        [[nodiscard]] bool Allows(CloudSavePanelAction action) const noexcept;
    };

    /** @brief Leave both publications untouched. */
    struct CloudSaveDeferred final {};

    /** @brief Ask the owner for a fresh status and review. */
    struct CloudSaveRetry final {};

    using CloudSavePanelDecision = std::variant<CloudSaveDeferred, CloudSaveRetry, CloudSaveManualConfirmation>;
    using CloudSavePanelSnapshot = std::shared_ptr<const CloudSavePanelView>;

    /** @brief Host-owned, single-use review. Only the detached publication is passed to the view.
     * Publish on every binding, status, policy or head change. A failed refresh also revokes the previous view.
     * The owner dispatches manual confirmations through BeginResolution for fresh provider and local checks.
     */
    class CloudSaveConflictPresenter final {
    public:
        CloudSaveConflictPresenter() = default;
        CloudSaveConflictPresenter(const CloudSaveConflictPresenter &) = delete;
        CloudSaveConflictPresenter &operator=(const CloudSaveConflictPresenter &) = delete;

        /** @brief Replace the current publication. Only Review requires and accepts a verified pair. */
        [[nodiscard]] Result<CloudSavePanelSnapshot> Publish(CloudSavePanelStatus status, CloudSavePanelPolicy policy,
                                                             const CloudSaveConflictReview *review = nullptr);
        /** @brief Consume the exact publication once on explicit action. Closing a panel requires no submission. */
        [[nodiscard]] Result<CloudSavePanelDecision> Submit(const CloudSavePanelSnapshot &shown, CloudSavePanelAction action);

    private:
        CloudSavePanelSnapshot current_;
        std::optional<CloudSaveConflictReview> review_;
    };
}  // namespace Horo::Application
