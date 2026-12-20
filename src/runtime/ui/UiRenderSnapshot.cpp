#include "Horo/Runtime/Ui/UiRenderSnapshot.h"

#include "Horo/Runtime/Ui/UiAnimationOwner.h"
#include "Horo/Runtime/Ui/UiErrors.h"
#include "UiCpuWorkProbe.h"
#include "UiPaintSnapshotStorage.h"
#include "UiRenderPaintValidation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <new>
#include <utility>
#include <vector>

namespace Horo::Runtime::Ui {
    namespace {
        template <typename T = void> [[nodiscard]] Result<T> Failure(const ErrorCodeDescriptor &descriptor) {
            return Result<T>::Failure(MakeError(descriptor));
        }

        bool UnitInterval(const float value) noexcept {
            return std::isfinite(value) && value >= 0.0F && value <= 1.0F;
        }

        bool ValidRole(const UiRenderResourceRole role) noexcept {
            return role >= UiRenderResourceRole::Image && role <= UiRenderResourceRole::Mask;
        }

        bool ValidImageReference(const UiRenderResourceReference &resource) noexcept {
            if (resource.role != UiRenderResourceRole::Image && resource.role != UiRenderResourceRole::Mask)
                return true;
            using enum UiImageResidencyState;
            const bool validColorSpace =
                static_cast<std::uint8_t>(resource.colorSpace) <= static_cast<std::uint8_t>(UiImageColorSpace::Srgb);
            const bool validFallback =
                static_cast<std::uint8_t>(resource.fallback) <= static_cast<std::uint8_t>(UiImageFallbackPolicy::Checkerboard);
            const bool validResidency =
                static_cast<std::uint8_t>(resource.residency) <= static_cast<std::uint8_t>(UiImageResidencyState::Failed);
            const bool drawable = resource.residency == Resident ||
                                  (resource.residency == MissingFallback && resource.fallback != UiImageFallbackPolicy::Reject);
            return validColorSpace && resource.sampling.IsValid() && validFallback && validResidency && drawable;
        }

        bool PresentIndex(const std::uint32_t index, const std::size_t size) noexcept {
            return index < size;
        }

        bool OptionalIndex(const std::uint32_t index, const std::size_t size) noexcept {
            return index == NoUiRenderIndex || PresentIndex(index, size);
        }

        bool ValidUvRect(const std::array<float, 4> &uv) noexcept {
            return std::ranges::all_of(uv,
                                       [](const float value) {
                return std::isfinite(value) && value >= 0.0F && value <= 1.0F;
            }) && uv[0] <= uv[2] &&
                   uv[1] <= uv[3];
        }

        Result<void> ValidateTreeDescriptor(const UiElementTree &tree, const UiRenderSnapshotDescriptor &descriptor) {
            if (tree.State() != UiElementTreeState::Active)
                return Failure(UiErrors::ElementTreeLifecycleUnavailable);
            if (descriptor.instance != tree.Instance() || descriptor.canvas != tree.Canvas())
                return Failure(UiErrors::HandleOwnerMismatch);
            if (descriptor.document != tree.SourceDocument() || descriptor.documentRevision != tree.SourceDocumentRevision() ||
                descriptor.treeRevision != tree.Revision())
                return Failure(UiErrors::RevisionStale);
            return Result<void>::Success();
        }

        bool FitsWithin(const UiRenderSnapshotLimits &requested, const UiRenderSnapshotLimits &reserved) noexcept {
            const std::array requestedCounts{requested.commands, requested.textRuns,   requested.glyphs,    requested.clips,
                                             requested.masks,    requested.transforms, requested.resources, requested.groups};
            const std::array reservedCounts{reserved.commands, reserved.textRuns,   reserved.glyphs,    reserved.clips,
                                            reserved.masks,    reserved.transforms, reserved.resources, reserved.groups};
            for (std::size_t index = 0; index < requestedCounts.size(); ++index)
                if (requestedCounts[index] > reservedCounts[index])
                    return false;
            return true;
        }

        Result<void> ValidateViewDescriptor(const UiRenderSnapshotDescriptor &descriptor, const UiRenderViewId expectedView,
                                            const UiRenderSnapshotRevision lastRevision, const UiRenderSnapshotLimits &reservedLimits) {
            if (!descriptor.interactionRevision.IsValid() || !descriptor.snapshotRevision.IsValid())
                return Failure(UiErrors::RevisionInvalid);
            if (!descriptor.view.IsValid() || descriptor.view.ownership != descriptor.instance.ownership || descriptor.view != expectedView)
                return Failure(UiErrors::HandleOwnerMismatch);
            if (lastRevision.IsValid() && descriptor.snapshotRevision.Compare(lastRevision) != UiRevisionRelation::Newer)
                return Failure(UiErrors::RevisionStale);
            return descriptor.limits.IsValid() && FitsWithin(descriptor.limits, reservedLimits) ? Result<void>::Success()
                                                                                                : Failure(UiErrors::CapacityExceeded);
        }

        Result<void> ValidateCounts(const UiRenderSnapshotLimits &limits, const UiRenderProjection &projection) {
            const std::array counts{projection.commands.size(),  projection.textRuns.size(), projection.glyphs.size(),
                                    projection.clips.size(),     projection.masks.size(),    projection.transforms.size(),
                                    projection.resources.size(), projection.groups.size()};
            const std::array capacities{static_cast<std::size_t>(limits.commands),  static_cast<std::size_t>(limits.textRuns),
                                        static_cast<std::size_t>(limits.glyphs),    static_cast<std::size_t>(limits.clips),
                                        static_cast<std::size_t>(limits.masks),     static_cast<std::size_t>(limits.transforms),
                                        static_cast<std::size_t>(limits.resources), static_cast<std::size_t>(limits.groups)};
            return std::ranges::equal(counts, capacities, std::less_equal{}) ? Result<void>::Success()
                                                                             : Failure(UiErrors::CapacityExceeded);
        }

        Result<void> ValidateResources(const std::span<const UiRenderResourceReference> resources) {
            for (const auto &resource : resources) {
                if (!resource.asset.IsValid() || !resource.revision.IsValid() || !ValidRole(resource.role))
                    return Failure(UiErrors::RenderResourceReferenceInvalid);
                if (!ValidImageReference(resource))
                    return Failure(UiErrors::RenderResourceReferenceInvalid);
            }
            return Result<void>::Success();
        }

        Result<void> ValidateText(const std::span<const UiTextRun> runs, const std::span<const UiPositionedGlyph> glyphs,
                                  const std::span<const UiRenderResourceReference> resources) {
            for (const auto &run : runs) {
                if (!PresentIndex(run.fontResource, resources.size()) || resources[run.fontResource].role != UiRenderResourceRole::FontFace)
                    return Failure(UiErrors::RenderResourceReferenceInvalid);
                if (run.firstGlyph > glyphs.size() || run.glyphCount > glyphs.size() - run.firstGlyph || !run.color.IsValid())
                    return Failure(UiErrors::RenderSnapshotInvalid);
            }
            for (const auto &glyph : glyphs)
                if (!glyph.extent.IsValid() || !ValidUvRect(glyph.uv))
                    return Failure(UiErrors::RenderSnapshotInvalid);
            return Result<void>::Success();
        }

        Result<void> ValidateClips(const std::span<const UiClip> clips) {
            for (std::uint32_t index = 0; index < clips.size(); ++index) {
                if (!clips[index].rect.extent.IsValid() || (clips[index].parent != NoUiRenderIndex && clips[index].parent >= index))
                    return Failure(UiErrors::RenderSnapshotInvalid);
            }
            return Result<void>::Success();
        }

        Result<void> ValidatePayload(const UiSolidDraw &draw, const std::span<const UiTextRun>,
                                     const std::span<const UiRenderResourceReference>) {
            return draw.color.IsValid() ? Result<void>::Success() : Failure(UiErrors::RenderCommandInvalid);
        }

        Result<void> ValidatePayload(const UiBorderDraw &draw, const std::span<const UiTextRun>,
                                     const std::span<const UiRenderResourceReference>) {
            return draw.width >= 0 && draw.color.IsValid() ? Result<void>::Success() : Failure(UiErrors::RenderCommandInvalid);
        }

        Result<void> ValidatePayload(const UiImageDraw &draw, const std::span<const UiTextRun>,
                                     const std::span<const UiRenderResourceReference> resources) {
            if (!PresentIndex(draw.resource, resources.size()) || resources[draw.resource].role != UiRenderResourceRole::Image)
                return Failure(UiErrors::RenderResourceReferenceInvalid);
            return draw.tint.IsValid() ? Result<void>::Success() : Failure(UiErrors::RenderCommandInvalid);
        }

        Result<void> ValidatePayload(const UiSpriteDraw &draw, const std::span<const UiTextRun>,
                                     const std::span<const UiRenderResourceReference> resources) {
            if (!PresentIndex(draw.resource, resources.size()) || resources[draw.resource].role != UiRenderResourceRole::Image)
                return Failure(UiErrors::RenderResourceReferenceInvalid);
            return draw.tint.IsValid() && ValidUvRect(draw.uv) ? Result<void>::Success() : Failure(UiErrors::RenderCommandInvalid);
        }

        Result<void> ValidatePayload(const UiNineSliceDraw &draw, const std::span<const UiTextRun>,
                                     const std::span<const UiRenderResourceReference> resources) {
            if (!PresentIndex(draw.resource, resources.size()) || resources[draw.resource].role != UiRenderResourceRole::Image)
                return Failure(UiErrors::RenderResourceReferenceInvalid);
            return draw.tint.IsValid() && ValidUvRect(draw.uv) && draw.sourceExtent.IsValid() && draw.insets.IsValid(draw.sourceExtent)
                       ? Result<void>::Success()
                       : Failure(UiErrors::RenderCommandInvalid);
        }

        Result<void> ValidatePayload(const UiTextDraw &draw, const std::span<const UiTextRun> runs,
                                     const std::span<const UiRenderResourceReference>) {
            return PresentIndex(draw.run, runs.size()) ? Result<void>::Success() : Failure(UiErrors::RenderCommandInvalid);
        }

        Result<void> ValidatePayload(const UiVisualIndicatorDraw &draw, const std::span<const UiTextRun>,
                                     const std::span<const UiRenderResourceReference>) {
            return draw.state.IsValid() ? Result<void>::Success() : Failure(UiErrors::RenderCommandInvalid);
        }

        Result<void> ValidateCommands(const UiElementTree &tree, const std::span<const UiDrawCommand> commands,
                                      const std::span<const UiTextRun> runs, const std::span<const UiClip> clips,
                                      const std::span<const UiMask> masks, const std::span<const UiLogicalTransform> transforms,
                                      const std::span<const UiRenderResourceReference> resources) {
            for (const auto &command : commands) {
                if (tree.Get(command.element).HasError() || !command.rect.extent.IsValid() || !UnitInterval(command.opacity))
                    return Failure(UiErrors::RenderCommandInvalid);
                if (!PresentIndex(command.transform, transforms.size()) || !OptionalIndex(command.clip, clips.size()) ||
                    !OptionalIndex(command.mask, masks.size()))
                    return Failure(UiErrors::RenderCommandInvalid);
                const auto payload = std::visit([runs, resources]<typename Draw>(const Draw &draw) {
                    return ValidatePayload(draw, runs, resources);
                }, command.payload);
                if (payload.HasError())
                    return payload;
            }
            return Result<void>::Success();
        }

        Result<void> ValidateProjectionTables(const UiRenderProjection &projection) {
            if (const auto resources = ValidateResources(projection.resources); resources.HasError())
                return resources;
            if (!std::ranges::all_of(projection.transforms, &UiLogicalTransform::IsValid))
                return Failure(UiErrors::RenderSnapshotInvalid);
            return ValidateText(projection.textRuns, projection.glyphs, projection.resources);
        }

        Result<void> ValidateProjectionTopology(const UiElementTree &tree, const UiRenderProjection &projection) {
            if (const auto clips = ValidateClips(projection.clips); clips.HasError())
                return clips;
            if (const auto paint = PaintInternal::ValidateEffects(tree, projection); paint.HasError())
                return paint;
            return ValidateCommands(tree, projection.commands, projection.textRuns, projection.clips, projection.masks,
                                    projection.transforms, projection.resources);
        }

    }  // namespace

    /** @copydoc UiRenderExtractorDescriptor::IsValid */
    bool UiRenderExtractorDescriptor::IsValid() const noexcept {
        return view.IsValid() && limits.IsValid() && concurrentSnapshots > 0 && concurrentSnapshots <= MaximumUiRenderSnapshotsInFlight;
    }

    /** @brief Preallocated snapshot slots and owner-thread admission state for one exact view. */
    struct UiRenderExtractor::Storage final {
        /** @brief Producer-owned source pin tied to an otherwise independent paint slot. */
        struct Slot final : UiRenderSnapshot::Storage {
            mutable UiAnimationFrameLease sourceFrame;

            explicit Slot(const UiRenderSnapshotLimits &limits) : UiRenderSnapshot::Storage(limits, &ReleaseFrame) {}

            /** @brief Clears this slot's source pin before the paint lease makes it reusable. */
            static void ReleaseFrame(const UiRenderSnapshot::Storage &storage) noexcept {
                static_cast<const Slot &>(storage).sourceFrame = {};
            }
        };

        UiRenderExtractorDescriptor descriptor;
        UiCpuWorkStatistics cpuWork{descriptor.measureCpuWork};
        UiRenderExtractorState lifecycle{UiRenderExtractorState::Active};
        std::vector<std::shared_ptr<Slot>> slots;
        std::size_t nextSlot{};
        UiRenderSnapshotRevision lastRevision;

        explicit Storage(const UiRenderExtractorDescriptor &source) : descriptor(source) {
            slots.reserve(source.concurrentSnapshots);
            for (std::uint32_t index = 0; index < source.concurrentSnapshots; ++index)
                slots.push_back(std::make_shared<Slot>(source.limits));
        }

        /** @brief Validates one transaction against the exact tree, view, revision lineage, and reserved bounds. */
        Result<void> Validate(const UiElementTree &tree, const UiRenderSnapshotDescriptor &snapshotDescriptor,
                              const UiRenderProjection &projection) const {
            if (const auto treeEvidence = ValidateTreeDescriptor(tree, snapshotDescriptor); treeEvidence.HasError())
                return treeEvidence;
            if (const auto viewEvidence = ValidateViewDescriptor(snapshotDescriptor, descriptor.view, lastRevision, descriptor.limits);
                viewEvidence.HasError())
                return viewEvidence;
            if (const auto counts = ValidateCounts(snapshotDescriptor.limits, projection); counts.HasError())
                return counts;
            if (const auto tables = ValidateProjectionTables(projection); tables.HasError())
                return tables;
            return ValidateProjectionTopology(tree, projection);
        }

        /** @brief Acquires one free slot in deterministic round-robin order. */
        std::shared_ptr<Slot> TryAcquire() noexcept {
            for (std::size_t offset = 0; offset < slots.size(); ++offset) {
                const auto index = (nextSlot + offset) % slots.size();
                std::uint64_t expected{};
                if (slots[index]->leases.compare_exchange_strong(expected, 1)) {
                    nextSlot = (index + 1) % slots.size();
                    return slots[index];
                }
            }
            return {};
        }

        /** @brief Reports whether every preallocated slot is no longer leased. */
        bool IsDrained() const noexcept {
            return std::ranges::all_of(slots, [](const auto &slot) {
                return slot->leases.load() == 0;
            });
        }
    };

    /** @copydoc UiRenderExtractor::Create */
    Result<UiRenderExtractor> UiRenderExtractor::Create(const UiRenderExtractorDescriptor &descriptor) {
        if (!descriptor.view.IsValid())
            return Failure<UiRenderExtractor>(UiErrors::HandleMalformed);
        if (!descriptor.IsValid())
            return Failure<UiRenderExtractor>(UiErrors::CapacityExceeded);
        try {
            return Result<UiRenderExtractor>::Success(UiRenderExtractor{std::make_unique<Storage>(descriptor)});
        } catch (const std::bad_alloc &) {
            return Failure<UiRenderExtractor>(UiErrors::CapacityExceeded);
        }
    }

    /** @copydoc UiRenderExtractor::UiRenderExtractor(std::unique_ptr<Storage>) */
    UiRenderExtractor::UiRenderExtractor(std::unique_ptr<Storage> storage) noexcept : storage_(std::move(storage)) {}

    /** @copydoc UiRenderExtractor::~UiRenderExtractor */
    UiRenderExtractor::~UiRenderExtractor() {
        Close();
    }

    /** @copydoc UiRenderExtractor::UiRenderExtractor(UiRenderExtractor&&) */
    UiRenderExtractor::UiRenderExtractor(UiRenderExtractor &&) noexcept = default;

    /** @copydoc UiRenderExtractor::operator=(UiRenderExtractor&&) */
    UiRenderExtractor &UiRenderExtractor::operator=(UiRenderExtractor &&) noexcept = default;

    /** @copydoc UiRenderExtractor::PublishSnapshot */
    Result<UiRenderSnapshot> UiRenderExtractor::PublishSnapshot(const UiElementTree &tree, const UiRenderSnapshotDescriptor &descriptor,
                                                                const UiRenderProjection &projection, const Purpose purpose,
                                                                const UiAnimationFrameLease *sourceFrame) {
        UiCpuWorkStatistics disabled{};
        UiCpuWorkProbe work{storage_ ? storage_->cpuWork : disabled};
        if (sourceFrame) {
            if (!sourceFrame->MatchesSourceTree(tree))
                return Failure<UiRenderSnapshot>(UiErrors::HandleOwnerMismatch);
            const auto geometry = sourceFrame->FindViewGeometry(descriptor.view);
            if (!geometry)
                return Failure<UiRenderSnapshot>(UiErrors::HandleOwnerMismatch);
            if (const auto &layout = geometry->layout.Descriptor();
                sourceFrame->Clocks().updateSequence == 0 || layout.instance != descriptor.instance || layout.canvas != descriptor.canvas ||
                layout.document != descriptor.document || layout.sources.document != descriptor.documentRevision ||
                layout.sources.tree != descriptor.treeRevision || layout.interaction != descriptor.interactionRevision)
                return Failure<UiRenderSnapshot>(UiErrors::RevisionStale);
        }
        if (!storage_ || storage_->lifecycle != UiRenderExtractorState::Active)
            return Failure<UiRenderSnapshot>(UiErrors::RenderSnapshotLifecycleUnavailable);
        if (const auto validated = storage_->Validate(tree, descriptor, projection); validated.HasError())
            return Result<UiRenderSnapshot>::Failure(validated.ErrorValue());
        auto slot = storage_->TryAcquire();
        if (!slot)
            return Failure<UiRenderSnapshot>(UiErrors::RenderSnapshotStorageExhausted);
        UiRenderSnapshot::Storage::PublishLease publishLease{*slot};
        try {
            slot->Publish(descriptor, projection);
        } catch (const std::bad_alloc &) {
            return Failure<UiRenderSnapshot>(UiErrors::CapacityExceeded);
        }
        slot->preparationOnly = purpose == Purpose::Preparation;
        if (sourceFrame)
            slot->sourceFrame = *sourceFrame;
        publishLease.Commit();
        storage_->lastRevision = descriptor.snapshotRevision;
        work.Succeed();
        return Result<UiRenderSnapshot>::Success(UiRenderSnapshot{std::move(slot)});
    }

    /** @copydoc UiRenderExtractor::Extract */
    Result<UiRenderSnapshot> UiRenderExtractor::Extract(const UiElementTree &tree, const UiRenderSnapshotDescriptor &descriptor,
                                                        const UiRenderProjection &projection) {
        return PublishSnapshot(tree, descriptor, projection, Purpose::Presentation);
    }

    /** @copydoc UiRenderExtractor::Extract */
    Result<UiRenderSnapshot> UiRenderExtractor::Extract(const UiElementTree &tree, const UiRenderSnapshotDescriptor &descriptor,
                                                        const UiRenderProjection &projection, const UiAnimationFrameLease &frame) {
        return PublishSnapshot(tree, descriptor, projection, Purpose::Presentation, &frame);
    }

    /** @copydoc UiRenderExtractor::ExtractPrototype */
    Result<UiRenderSnapshot> UiRenderExtractor::ExtractPrototype(const UiElementTree &tree, const UiRenderSnapshotDescriptor &descriptor,
                                                                 const UiRenderProjection &projection) {
        return PublishSnapshot(tree, descriptor, projection, Purpose::Preparation);
    }

    /** @copydoc UiRenderExtractor::Close */
    void UiRenderExtractor::Close() noexcept {
        if (storage_)
            storage_->lifecycle = UiRenderExtractorState::Closed;
    }

    /** @copydoc UiRenderExtractor::IsDrained */
    bool UiRenderExtractor::IsDrained() const noexcept {
        return !storage_ || storage_->IsDrained();
    }

    /** @copydoc UiRenderExtractor::CpuWorkStatistics */
    UiCpuWorkStatistics UiRenderExtractor::CpuWorkStatistics() const noexcept {
        return storage_ ? storage_->cpuWork : UiCpuWorkStatistics{};
    }

    /** @copydoc UiRenderExtractor::State */
    UiRenderExtractorState UiRenderExtractor::State() const noexcept {
        return storage_ ? storage_->lifecycle : UiRenderExtractorState::Closed;
    }
}  // namespace Horo::Runtime::Ui
