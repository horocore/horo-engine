#include "Horo/VirtualTexture/PageProviderSlot.h"

#include "PageManifest.h"
#include "PublicationRead.h"

#include <algorithm>
#include <new>
#include <utility>

namespace Horo::VirtualTexture {
    namespace {
        /** @brief Check caller cancellation, slot ownership and selection policy before testing replacement pressure. */
        Result<void> ValidateSlotSelection(const Assets::AssetId &asset, const PageProviderLimits &limits, const PageOpenRequest &selection,
                                           const CancellationToken &cancellation) {
            if (cancellation.IsCancellationRequested())
                return Result<void>::Failure(MakeError(ExtractionCancelled));
            if (selection.asset != asset)
                return Result<void>::Failure(MakeError(ImportErrors::InvalidSource));
            return Detail::ValidateSelection(selection, limits);
        }

        /** @brief The manifest alone cannot authorize an installation after host policy changes. */
        bool SameSelection(const PageOpenRequest &a, const PageOpenRequest &b) noexcept {
            return a.asset == b.asset && a.generation == b.generation && a.dependencyFingerprint == b.dependencyFingerprint &&
                   a.profile == b.profile && a.maximumGenerationBytes == b.maximumGenerationBytes &&
                   a.limits.maximumAssets == b.limits.maximumAssets && a.limits.maximumArtifactBytes == b.limits.maximumArtifactBytes;
        }
    }  // namespace

    struct PageProviderUpdate::Operation final {
        PageOpenRequest selection;
        PageProviderLimits limits;
        std::size_t available;
        CancellationSource stop;
        std::shared_ptr<PageProvider> candidate;

        Operation(const PageOpenRequest &request, PageProviderLimits bounds, std::size_t remaining, const CancellationToken &parent)
            : selection(request), limits(bounds), available(remaining), stop(parent) {}
    };

    /** @copydoc PageProviderUpdate::PageProviderUpdate */
    PageProviderUpdate::PageProviderUpdate(std::shared_ptr<Operation> operation) noexcept : operation_(std::move(operation)) {}

    /** @copydoc PageProviderUpdate::Prepare */
    Result<void> PageProviderUpdate::Prepare(const Assets::IAssetProvider &published) {
        if (!operation_ || operation_->candidate)
            return Result<void>::Failure(MakeError(PageReadErrors::Closed));
        auto operation = std::move(operation_);
        try {
            auto request = operation->selection;
            request.maximumGenerationBytes = std::min(request.maximumGenerationBytes, operation->available);
            auto opened = PageProvider::Open(published, request, operation->limits, operation->stop.Token());
            if (opened.HasError())
                return Result<void>::Failure(opened.ErrorValue());
            operation->candidate = std::move(opened).Value();
            operation_ = std::move(operation);
            return Result<void>::Success();
        } catch (const std::bad_alloc &) {
            return Result<void>::Failure(MakeError(ImportErrors::Capacity));
        }
    }

    /** @copydoc PageProviderSlot::PageProviderSlot */
    PageProviderSlot::PageProviderSlot(const Assets::AssetId asset, const PageProviderLimits limits,
                                       const std::size_t maximumEnvelopeBytes) noexcept
        : asset_(asset), limits_(limits), maximumEnvelopeBytes_(maximumEnvelopeBytes) {}

    /** @copydoc PageProviderSlot::~PageProviderSlot */
    PageProviderSlot::~PageProviderSlot() {
        Shutdown();
    }

    /** @copydoc PageProviderSlot::Begin */
    Result<PageProviderUpdate> PageProviderSlot::Begin(const PageOpenRequest &selection, const CancellationToken &cancellation) {
        using Return = Result<PageProviderUpdate>;
        if (closed_)
            return Return::Failure(MakeError(PageReadErrors::Closed));
        if (auto checked = ValidateSlotSelection(asset_, limits_, selection, cancellation); checked.HasError())
            return Return::Failure(std::move(checked).ErrorValue());
        if (!pending_.expired() || !retiring_.expired())
            return Return::Failure(MakeError(PageReadErrors::Busy, "Release the previous update or retired page reads."));
        const auto reserved = active_ ? active_->RetainedEnvelopeBytes() : 0;
        if (reserved >= maximumEnvelopeBytes_ || maximumEnvelopeBytes_ - reserved <= Detail::MinimumManifestBytes)
            return Return::Failure(MakeError(ImportErrors::Capacity));
        try {
            auto operation =
                std::make_shared<PageProviderUpdate::Operation>(selection, limits_, maximumEnvelopeBytes_ - reserved, cancellation);
            pending_ = operation;
            return Return::Success(PageProviderUpdate(std::move(operation)));
        } catch (const std::bad_alloc &) {
            return Return::Failure(MakeError(ImportErrors::Capacity));
        }
    }

    /** @copydoc PageProviderSlot::Commit */
    Result<PageGenerationId> PageProviderSlot::Commit(PageProviderUpdate update, const PageOpenRequest &current) {
        using Return = Result<PageGenerationId>;
        if (closed_)
            return Return::Failure(MakeError(PageReadErrors::Closed));
        const auto &operation = update.operation_;
        if (!operation || operation != pending_.lock() || !operation->candidate || !SameSelection(operation->selection, current))
            return Return::Failure(MakeError(ImportErrors::Stale));
        if (operation->stop.Token().IsCancellationRequested())
            return Return::Failure(MakeError(ExtractionCancelled));

        auto previous = std::exchange(active_, std::move(operation->candidate));
        if (previous) {
            retiring_ = previous->AcquireState();
            previous->Shutdown();
        }
        pending_.reset();
        return Return::Success(active_->Identity());
    }

    /** @copydoc PageProviderSlot::Shutdown */
    void PageProviderSlot::Shutdown() noexcept {
        if (closed_)
            return;
        closed_ = true;
        if (const auto pending = pending_.lock())
            pending->stop.RequestCancellation();
        if (active_) {
            closing_ = active_->AcquireState();
            active_->Shutdown();
            active_.reset();
        }
    }

    /** @copydoc PageProviderSlot::Drained */
    bool PageProviderSlot::Drained() const noexcept {
        return closed_ && pending_.expired() && retiring_.expired() && closing_.expired();
    }
}  // namespace Horo::VirtualTexture
