#include "UiAnimationOwnerInternal.h"
#include "UiLayoutClippingInternal.h"

namespace Horo::Runtime::Ui {
    namespace {
        /** @brief Copies actual scroll translation and ancestor clipping into one interaction box. */
        Result<UiLogicalRect> Project(const UiLogicalRect &source, const UiLayoutClipRecord &record,
                                      const std::span<const UiLayoutClipNode> clips) {
            const auto translated = UiLayoutClippingInternal::Translate(source, record.scrollTranslation);
            if (translated.HasError())
                return translated;
            auto box = translated.Value();
            for (auto index = record.clip; index != NoUiLayoutClip; index = clips[index].parent) {
                if (index >= clips.size() || (clips[index].parent != NoUiLayoutClip && clips[index].parent >= index))
                    return Result<UiLogicalRect>::Failure(MakeError(UiErrors::LayoutClipInvalid));
                box = UiLayoutClippingInternal::Intersect(box, clips[index].rect);
            }
            return Result<UiLogicalRect>::Success(box);
        }
    }  // namespace

    /** @copydoc UiAnimationOwner::ProjectAttachmentFocus */
    Result<void> UiAnimationOwner::ProjectAttachmentFocus(Storage &storage, const UiLayoutSnapshot &layout,
                                                          const UiLayoutClipSnapshot *clipping,
                                                          const std::span<UiAnimationFocusGeometry> output) {
        const auto records = layout.Records();
        if (output.size() != records.size() || (clipping && clipping->Records().size() != records.size()))
            return Result<void>::Failure(MakeError(UiErrors::LayoutClipSourceStale));
        for (std::size_t index = 0; index < records.size(); ++index) {
            auto box = records[index].arrangement.hitTest;
            if (clipping) {
                if (clipping->Records()[index].element != records[index].element)
                    return Result<void>::Failure(MakeError(UiErrors::LayoutClipSourceStale));
                auto projected = Project(box, clipping->Records()[index], clipping->Clips());
                if (projected.HasError())
                    return Result<void>::Failure(projected.ErrorValue());
                box = projected.Value();
            }
            const bool eligible = PreparedRouteTargetEligible(storage, records[index].element) &&
                                  (!clipping || (box.extent.width > 0 && box.extent.height > 0));
            if (!eligible)
                box.extent = {};
            output[index] = {records[index].element, box, eligible};
        }
        return Result<void>::Success();
    }

    /** @copydoc UiAnimationOwner::PrepareFocusGeometry */
    Result<void> UiAnimationOwner::PrepareFocusGeometry(Storage &storage) {
        auto *canvas = storage.publisher.Current()->Canvas(storage.definition.canvas);
        if (!canvas->focus)
            return Result<void>::Success();
        const auto &layout = storage.candidate.layout->Candidate();
        const auto records = layout.Records();
        if (records.size() > storage.work.focusBounds.size())
            return Result<void>::Failure(MakeError(UiErrors::LayoutClipSourceStale));
        for (std::size_t index = 0; index < records.size(); ++index) {
            UiLogicalRect box = records[index].arrangement.hitTest;
            if (storage.candidate.clipping) {
                const auto &clipped = storage.candidate.clipping->Candidate();
                const auto projections = clipped.Records();
                if (records.size() != projections.size() || records[index].element != projections[index].element)
                    return Result<void>::Failure(MakeError(UiErrors::LayoutClipSourceStale));
                const auto projected = Project(box, projections[index], clipped.Clips());
                if (projected.HasError())
                    return Result<void>::Failure(projected.ErrorValue());
                box = projected.Value();
            }
            const bool eligible = PreparedRouteTargetEligible(storage, records[index].element) &&
                                  (!storage.candidate.clipping || (box.extent.width > 0 && box.extent.height > 0));
            storage.work.focusEligibility[index] = eligible ? 1 : 0;
            if (!eligible)
                box.extent = {};
            storage.work.focusBounds[index] = box;
        }
        return canvas->focus->PrepareLayout(layout, std::span<const UiLogicalRect>{storage.work.focusBounds}.first(records.size()),
                                            std::span<const std::uint8_t>{storage.work.focusEligibility}.first(records.size()));
    }
}  // namespace Horo::Runtime::Ui
