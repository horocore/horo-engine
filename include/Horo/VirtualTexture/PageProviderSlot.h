#pragma once

/**
 * @file PageProviderSlot.h
 * @brief Owner-controlled installation and retirement of a single virtual texture's CPU page provider.
 */

#include "Horo/VirtualTexture/PageProvider.h"

namespace Horo::VirtualTexture {
    /** @brief One move-only reservation. Dropping it discards all staged bytes and releases admission. */
    class PageProviderUpdate final {
    public:
        PageProviderUpdate(const PageProviderUpdate &) = delete;
        PageProviderUpdate &operator=(const PageProviderUpdate &) = delete;
        PageProviderUpdate(PageProviderUpdate &&) noexcept = default;
        PageProviderUpdate &operator=(PageProviderUpdate &&) noexcept = default;

        /**
         * @brief Loads and verifies the candidate once, without borrowing the slot or changing the active provider.
         * @param published Bounded immutable publication selected for this worker call.
         * @return Success for a complete private candidate. Failure releases the reservation.
         * @pre Sole access to this update on a worker. Cancellation and slot shutdown may run concurrently.
         */
        [[nodiscard]] Result<void> Prepare(const Assets::IAssetProvider &published);

    private:
        friend class PageProviderSlot;
        struct Operation;
        explicit PageProviderUpdate(std::shared_ptr<Operation> operation) noexcept;
        std::shared_ptr<Operation> operation_;
    };

    /** @brief Owner-lane CPU selection. Calls are serialized by the host. Detached reads may run on workers. */
    class PageProviderSlot final {
    public:
        /**
         * @brief Binds one logical asset and independent service and overlap budgets.
         * @param asset Persistent texture ID.
         * @param limits Fixed worker admission limits for each selected provider.
         * @param maximumEnvelopeBytes Maximum combined retained root and pack bytes during replacement.
         * @details The host budgets provider I/O, index, temporary decoding and returned page storage separately.
         */
        PageProviderSlot(Assets::AssetId asset, PageProviderLimits limits, std::size_t maximumEnvelopeBytes) noexcept;
        ~PageProviderSlot();
        PageProviderSlot(const PageProviderSlot &) = delete;
        PageProviderSlot &operator=(const PageProviderSlot &) = delete;

        /**
         * @brief Reserves the sole candidate slot under the remaining envelope ceiling.
         * @param selection Exact immutable build identity and accepted target.
         * @param cancellation Host stop signal, observed through owner commit.
         * @return A transferable update or a typed rejection without changing the existing provider.
         */
        [[nodiscard]] Result<PageProviderUpdate> Begin(const PageOpenRequest &selection, const CancellationToken &cancellation = {});
        /**
         * @brief Consumes one completed candidate at the owner's publication safe point.
         * @param update Prepared reservation issued by this slot.
         * @param current Fresh host selection and bounds, checked against the captured request.
         * @return Installed identity on success. Failure preserves the previous active provider.
         */
        [[nodiscard]] Result<PageGenerationId> Commit(PageProviderUpdate update, const PageOpenRequest &current);

        /** @brief Returns a read-only provider reference, empty before installation or after shutdown. */
        [[nodiscard]] std::shared_ptr<const PageProvider> Current() const noexcept {
            return active_;
        }

        /** @brief Revokes candidate publication and closes reads without waiting on workers. */
        void Shutdown() noexcept;
        /** @brief Reports shutdown acknowledgement after all pending and retired CPU leases have drained. */
        [[nodiscard]] bool Drained() const noexcept;

    private:
        Assets::AssetId asset_;
        PageProviderLimits limits_;
        std::size_t maximumEnvelopeBytes_;
        std::shared_ptr<PageProvider> active_;
        std::weak_ptr<PageProviderUpdate::Operation> pending_;
        std::weak_ptr<const void> retiring_;
        std::weak_ptr<const void> closing_;
        bool closed_{};
    };
}  // namespace Horo::VirtualTexture
