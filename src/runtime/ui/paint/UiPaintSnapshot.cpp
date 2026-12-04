#include "UiPaintSnapshotStorage.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <limits>
#include <utility>

namespace Horo::Runtime::Ui {
    namespace {
        /** @brief Checks whether a linear color component is normalized. */
        bool UnitInterval(const float value) noexcept {
            return std::isfinite(value) && value >= 0.0F && value <= 1.0F;
        }

        /** @brief Checks the bounds of paint commands and their payload tables. */
        bool ValidPaintLimits(const UiRenderSnapshotLimits &limits) noexcept {
            return limits.commands <= MaximumUiRenderCommands && limits.textRuns <= MaximumUiRenderTextRuns &&
                   limits.glyphs <= MaximumUiRenderGlyphs && limits.resources <= MaximumUiRenderResources &&
                   limits.groups <= MaximumUiRenderOpacityGroups;
        }

        /** @brief Checks bounds for clipping, masking, and transforms. */
        bool ValidProjectionLimits(const UiRenderSnapshotLimits &limits) noexcept {
            return limits.clips <= MaximumUiRenderClips && limits.masks <= MaximumUiRenderMasks && limits.transforms > 0 &&
                   limits.transforms <= MaximumUiRenderTransforms;
        }

        /** @brief Copies one table into preallocated slot storage. */
        template <typename Value> void CopyInto(std::vector<Value> &destination, const std::span<const Value> source) {
            destination.resize(source.size());
            std::ranges::copy(source, destination.begin());
        }
    }  // namespace

    /** @copydoc UiLinearColor::IsValid */
    bool UiLinearColor::IsValid() const noexcept {
        return UnitInterval(red) && UnitInterval(green) && UnitInterval(blue) && UnitInterval(alpha);
    }

    /** @copydoc UiRenderSnapshotLimits::IsValid */
    bool UiRenderSnapshotLimits::IsValid() const noexcept {
        return ValidPaintLimits(*this) && ValidProjectionLimits(*this);
    }

    /** @copydoc UiRenderSnapshot::Storage::Storage */
    UiRenderSnapshot::Storage::Storage(const UiRenderSnapshotLimits &limits, const ReleaseSource release)
        : releaseSource(release) {
        commands.reserve(limits.commands);
        textRuns.reserve(limits.textRuns);
        glyphs.reserve(limits.glyphs);
        clips.reserve(limits.clips);
        masks.reserve(limits.masks);
        groups.reserve(limits.groups);
        transforms.reserve(limits.transforms);
        resources.reserve(limits.resources);
    }

    /** @copydoc UiRenderSnapshot::Storage::Publish */
    void UiRenderSnapshot::Storage::Publish(const UiRenderSnapshotDescriptor &sourceDescriptor, const UiRenderProjection &projection) {
        descriptor = sourceDescriptor;
        CopyInto(commands, projection.commands);
        CopyInto(textRuns, projection.textRuns);
        CopyInto(glyphs, projection.glyphs);
        CopyInto(clips, projection.clips);
        CopyInto(masks, projection.masks);
        CopyInto(groups, projection.groups);
        CopyInto(transforms, projection.transforms);
        CopyInto(resources, projection.resources);
    }

    /** @copydoc UiRenderSnapshot::UiRenderSnapshot(std::shared_ptr<const Storage>) */
    UiRenderSnapshot::UiRenderSnapshot(std::shared_ptr<const Storage> storage) noexcept : storage_(std::move(storage)) {}

    /** @copydoc UiRenderSnapshot::~UiRenderSnapshot */
    UiRenderSnapshot::~UiRenderSnapshot() {
        Release();
    }

    /** @copydoc UiRenderSnapshot::UiRenderSnapshot(const UiRenderSnapshot&) */
    UiRenderSnapshot::UiRenderSnapshot(const UiRenderSnapshot &other) noexcept : storage_(other.storage_) {
        Retain();
    }

    /** @copydoc UiRenderSnapshot::operator=(const UiRenderSnapshot&) */
    UiRenderSnapshot &UiRenderSnapshot::operator=(const UiRenderSnapshot &other) noexcept {
        if (this != &other) {
            UiRenderSnapshot replacement{other};
            *this = std::move(replacement);
        }
        return *this;
    }

    /** @copydoc UiRenderSnapshot::UiRenderSnapshot(UiRenderSnapshot&&) */
    UiRenderSnapshot::UiRenderSnapshot(UiRenderSnapshot &&other) noexcept : storage_(std::move(other.storage_)) {}

    /** @copydoc UiRenderSnapshot::operator=(UiRenderSnapshot&&) */
    UiRenderSnapshot &UiRenderSnapshot::operator=(UiRenderSnapshot &&other) noexcept {
        if (this != &other) {
            Release();
            storage_ = std::move(other.storage_);
        }
        return *this;
    }

    /** @copydoc UiRenderSnapshot::Retain */
    void UiRenderSnapshot::Retain() const noexcept {
        if (!storage_)
            return;
        auto current = storage_->leases.load();
        while (current > 0 && current < std::numeric_limits<std::uint64_t>::max() - 1) {
            if (storage_->leases.compare_exchange_weak(current, current + 1))
                return;
        }
        std::terminate();
    }

    /** @copydoc UiRenderSnapshot::Release */
    void UiRenderSnapshot::Release() noexcept {
        if (!storage_)
            return;
        auto current = storage_->leases.load(std::memory_order_seq_cst);
        bool released = false;
        while (!released) {
            if (current == 1) {
                // Reserve the slot until its final source pin is gone; publishing zero first permits concurrent reuse.
                if (!storage_->leases.compare_exchange_weak(current, std::numeric_limits<std::uint64_t>::max(), std::memory_order_seq_cst))
                    continue;
                storage_->releaseSource(*storage_);
                storage_->leases.store(0, std::memory_order_seq_cst);
                released = true;
            } else {
                released = storage_->leases.compare_exchange_weak(current, current - 1, std::memory_order_seq_cst);
            }
        }
        storage_.reset();
    }

    /** @copydoc UiRenderSnapshot::Descriptor */
    const UiRenderSnapshotDescriptor &UiRenderSnapshot::Descriptor() const noexcept {
        return storage_->descriptor;
    }

    /** @copydoc UiRenderSnapshot::IsValid */
    bool UiRenderSnapshot::IsValid() const noexcept {
        return static_cast<bool>(storage_);
    }

    /** @copydoc UiRenderSnapshot::IsPreparationOnly */
    bool UiRenderSnapshot::IsPreparationOnly() const noexcept {
        return storage_ && storage_->preparationOnly;
    }

    /** @copydoc UiRenderSnapshot::Commands */
    std::span<const UiDrawCommand> UiRenderSnapshot::Commands() const noexcept {
        return storage_->commands;
    }

    /** @copydoc UiRenderSnapshot::TextRuns */
    std::span<const UiTextRun> UiRenderSnapshot::TextRuns() const noexcept {
        return storage_->textRuns;
    }

    /** @copydoc UiRenderSnapshot::Glyphs */
    std::span<const UiPositionedGlyph> UiRenderSnapshot::Glyphs() const noexcept {
        return storage_->glyphs;
    }

    /** @copydoc UiRenderSnapshot::Clips */
    std::span<const UiClip> UiRenderSnapshot::Clips() const noexcept {
        return storage_->clips;
    }

    /** @copydoc UiRenderSnapshot::Masks */
    std::span<const UiMask> UiRenderSnapshot::Masks() const noexcept {
        return storage_->masks;
    }

    /** @copydoc UiRenderSnapshot::Groups */
    std::span<const UiOpacityGroup> UiRenderSnapshot::Groups() const noexcept {
        return storage_->groups;
    }

    /** @copydoc UiRenderSnapshot::Transforms */
    std::span<const UiLogicalTransform> UiRenderSnapshot::Transforms() const noexcept {
        return storage_->transforms;
    }

    /** @copydoc UiRenderSnapshot::Resources */
    std::span<const UiRenderResourceReference> UiRenderSnapshot::Resources() const noexcept {
        return storage_->resources;
    }
}  // namespace Horo::Runtime::Ui
