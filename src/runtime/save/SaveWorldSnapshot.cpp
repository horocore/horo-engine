#include "Horo/Runtime/Save/SaveWorldSnapshot.h"

#include "Horo/Runtime/Save/SaveErrors.h"

#include <algorithm>
#include <new>
#include <utility>

namespace Horo::Runtime {
    struct SaveWorldSnapshot::Root final {
        using Page = std::vector<std::byte>;
        SaveWorldGeneration generation;
        std::vector<std::shared_ptr<const Page>> pages;
        std::uint64_t length{};

        /** @brief Separate lease lifetime lets an unpinned live root release worker capacity. */
        struct Lease final : IImmutableCanonicalPayload {
            explicit Lease(std::shared_ptr<const Root> value) : root(std::move(value)) {}

            [[nodiscard]] std::uint64_t ByteLength() const noexcept override {
                return root->length;
            }

            [[nodiscard]] std::size_t SegmentCount() const noexcept override {
                return root->pages.size();
            }

            [[nodiscard]] std::span<const std::byte> Segment(const std::size_t index) const noexcept override {
                if (index >= root->pages.size() || !root->pages[index])
                    return {};
                return *root->pages[index];
            }

            std::shared_ptr<const Root> root;
        };
    };

    SaveWorldSnapshot::SaveWorldSnapshot(const SaveWorldSnapshotLimits limits) : limits_(limits) {
        pins_.reserve(limits.pinnedGenerations);
    }

    /** @copydoc SaveWorldSnapshot::Create */
    Result<SaveWorldSnapshot> SaveWorldSnapshot::Create(const SaveWorldSnapshotLimits limits) {
        if (limits.pageCount == 0 || limits.pageCount > MaximumRuntimeSaveCaptureSegments || limits.generationBytes == 0 ||
            limits.generationBytes > MaximumRuntimeSaveCapturePayloadBytes || limits.pinnedGenerations == 0 ||
            limits.pinnedGenerations > 64 || limits.residentPayloadBytes / limits.generationBytes < limits.pinnedGenerations + 2)
            return Result<SaveWorldSnapshot>::Failure(MakeError(SaveErrors::CaptureBudgetExceeded));
        try {
            return Result<SaveWorldSnapshot>::Success(SaveWorldSnapshot(limits));
        } catch (const std::bad_alloc &) {
            return Result<SaveWorldSnapshot>::Failure(MakeError(SaveErrors::CaptureAllocationFailed));
        }
    }

    /** @copydoc SaveWorldSnapshot::Publish */
    Result<void> SaveWorldSnapshot::Publish(const SaveWorldGeneration generation, const std::span<const SaveWorldPage> changes) {
        if (!generation.epoch.IsValid() || !generation.sceneIncarnation || !generation.sceneRevision)
            return Result<void>::Failure(MakeError(SaveErrors::CaptureContextInvalid));
        if (current_ && (current_->generation.sceneIncarnation != generation.sceneIncarnation ||
                         current_->generation.epoch >= generation.epoch || current_->generation.sceneRevision > generation.sceneRevision))
            return Result<void>::Failure(MakeError(SaveErrors::GenerationStale));
        if (!current_ && changes.size() != limits_.pageCount)
            return Result<void>::Failure(MakeError(SaveErrors::CaptureIncomplete));
        std::uint64_t length = current_ ? current_->length : 0;
        std::size_t nextIndex = 0;
        for (const auto &change : changes) {
            if (change.index < nextIndex || change.index >= limits_.pageCount)
                return Result<void>::Failure(MakeError(SaveErrors::CaptureRecordInvalid));
            nextIndex = change.index + 1;
            if (current_ && current_->pages[change.index])
                length -= current_->pages[change.index]->size();
        }
        // Subtract all displaced pages first so a later eviction can fund an earlier growth.
        for (const auto &change : changes) {
            if (change.bytes.size() > limits_.generationBytes - length)
                return Result<void>::Failure(MakeError(SaveErrors::CaptureBudgetExceeded));
            length += change.bytes.size();
        }
        try {
            auto staged = std::make_shared<Root>();
            staged->generation = generation;
            staged->length = length;
            if (current_)
                staged->pages = current_->pages;
            else
                staged->pages.resize(limits_.pageCount);
            for (const auto &change : changes) {
                auto &page = staged->pages[change.index];
                if (change.bytes.empty())
                    page.reset();
                else
                    page = std::make_shared<const Root::Page>(change.bytes.begin(), change.bytes.end());
            }
            current_ = std::move(staged);
            currentPin_.reset();
            return Result<void>::Success();
        } catch (const std::bad_alloc &) {
            return Result<void>::Failure(MakeError(SaveErrors::CaptureAllocationFailed));
        }
    }

    /** @copydoc SaveWorldSnapshot::Pin */
    Result<std::shared_ptr<const IImmutableCanonicalPayload>> SaveWorldSnapshot::Pin(const RuntimeSaveCaptureProvenance &source) {
        using PinResult = Result<std::shared_ptr<const IImmutableCanonicalPayload>>;
        if (!current_ || current_->generation != SaveWorldGeneration{source.epoch, source.sceneIncarnation, source.sceneRevision})
            return PinResult::Failure(MakeError(SaveErrors::GenerationStale));
        if (auto existing = currentPin_.lock())
            return PinResult::Success(std::move(existing));
        std::erase_if(pins_, [](const auto &pin) {
            return pin.expired();
        });
        if (pins_.size() >= limits_.pinnedGenerations)
            return PinResult::Failure(MakeError(SaveErrors::CaptureBudgetExceeded));
        try {
            auto lease = std::make_shared<const Root::Lease>(current_);
            pins_.emplace_back(lease);
            currentPin_ = lease;
            return PinResult::Success(std::move(lease));
        } catch (const std::bad_alloc &) {
            return PinResult::Failure(MakeError(SaveErrors::CaptureAllocationFailed));
        }
    }
}  // namespace Horo::Runtime
