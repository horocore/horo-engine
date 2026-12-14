#pragma once

#include "Horo/Runtime/Ui/UiPaintSnapshot.h"

#include <atomic>
#include <vector>

namespace Horo::Runtime::Ui {
    /** @brief One preallocated frame-owned slot guarded by an explicit immutable lease count. */
    struct UiRenderSnapshot::Storage {
        using ReleaseSource = void (*)(const Storage &) noexcept;

        /** @brief Releases an acquired slot unless publication commits it to a snapshot. */
        class PublishLease final {
        public:
            explicit PublishLease(Storage &storage) noexcept : storage_(&storage) {}

            PublishLease(const PublishLease &) = delete;
            PublishLease &operator=(const PublishLease &) = delete;

            ~PublishLease() {
                if (storage_)
                    storage_->leases.store(0);
            }

            void Commit() noexcept {
                storage_ = nullptr;
            }

        private:
            Storage *storage_;
        };

        mutable std::atomic<std::uint64_t> leases{};
        UiRenderSnapshotDescriptor descriptor;
        bool preparationOnly{};
        // The extractor installs a fixed callback at slot creation. Only the final reader calls it,
        // and it finishes before zero allows the owner thread to reuse the slot.
        const ReleaseSource releaseSource;
        std::vector<UiDrawCommand> commands;
        std::vector<UiTextRun> textRuns;
        std::vector<UiPositionedGlyph> glyphs;
        std::vector<UiClip> clips;
        std::vector<UiMask> masks;
        std::vector<UiOpacityGroup> groups;
        std::vector<UiLogicalTransform> transforms;
        std::vector<UiRenderResourceReference> resources;

        /** @brief Reserves every table and binds the extractor's immutable final-release callback. */
        Storage(const UiRenderSnapshotLimits &limits, ReleaseSource release);

        /** @brief Copies a validated projection into the preallocated tables. */
        void Publish(const UiRenderSnapshotDescriptor &sourceDescriptor, const UiRenderProjection &projection);
    };
}  // namespace Horo::Runtime::Ui
