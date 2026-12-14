#include "UiAccessibilityReading.h"

#include "Horo/Runtime/Ui/UiErrors.h"

#include <limits>

namespace Horo::Runtime::Ui::AccessibilityInternal {
    namespace {
        /** @brief Measures text without overflow, allocation or content scanning. */
        bool MeasureText(const std::string_view text, std::size_t &remaining) noexcept {
            if (text.size() > remaining)
                return false;
            remaining -= text.size();
            return true;
        }

        /** @brief Accounts for every text field in one bounded candidate node. */
        bool MeasureNodeText(const UiAccessibilityNodeInput &node, std::size_t &remaining) noexcept {
            if (!MeasureText(node.name.text, remaining) || !MeasureText(node.description.text, remaining) ||
                !MeasureText(node.error.message.text, remaining) ||
                (node.value.kind == UiAccessibilityValueKind::Text && !MeasureText(node.value.text.text, remaining)))
                return false;
            for (const auto &action : node.actions)
                if (!MeasureText(action.name.text, remaining))
                    return false;
            return true;
        }

        /** @brief Classifies exposure that retains readable semantics while closing interaction. */
        bool IsInactive(const UiAccessibilityExposure exposure) noexcept {
            using enum UiAccessibilityExposure;
            return exposure == Covered || exposure == Suppressed || exposure == Suspended;
        }

        /** @brief Applies ancestor policy over at most the retained tree's fixed depth bound. */
        UiAccessibilityExposure Exposure(const UiElementTree &tree, UiElementHandle parent, UiAccessibilityExposure exposure,
                                         const UiAccessibilityProjection &projection, const ProjectionLookup lookup) {
            using enum UiAccessibilityExposure;
            if (exposure == Hidden)
                return Hidden;
            while (parent.IsValid()) {
                const auto ancestor = tree.Get(parent).Value();
                if (const auto index = FindProjectionIndex(lookup, ancestor.id); index != std::numeric_limits<std::size_t>::max()) {
                    const auto policy = projection.nodes[index].exposure;
                    if (policy == Hidden)
                        return policy;
                    if (IsInactive(policy) || (policy == Offscreen && exposure == Visible))
                        exposure = policy;
                }
                parent = ancestor.parent;
            }
            return exposure;
        }

        /** @brief Checks inclusive retained ancestry within the tree's admitted depth bound. */
        bool WithinModal(const UiElementTree &tree, UiElementHandle element, const UiElementHandle root) {
            while (element.IsValid()) {
                if (element == root)
                    return true;
                element = tree.Get(element).Value().parent;
            }
            return false;
        }

        /** @brief Applies the inclusive modal fence without removing outside diagnostic semantics. */
        void ApplyModalExposure(const UiElementTree &tree, const UiElementHandle element, const UiElementHandle root,
                                UiAccessibilityNodeInput &node) {
            if (node.exposure != UiAccessibilityExposure::Hidden && root.IsValid() && !WithinModal(tree, element, root))
                node.exposure = UiAccessibilityExposure::Covered;
        }
    }  // namespace

    /** @copydoc InvalidFocus */
    bool InvalidFocus(const UiAccessibilityNodeInput &node) noexcept {
        using enum UiAccessibilityStateFlag;
        return node.state.Has(Focused) && (!node.state.Has(Focusable) || node.state.Has(Disabled) ||
                                           node.exposure == UiAccessibilityExposure::Hidden || IsInactive(node.exposure));
    }

    /** @copydoc ValidateInputBounds */
    Result<void> ValidateInputBounds(const UiAccessibilityProjection &projection, const UiAccessibilityLimits &limits) {
        std::size_t relations = limits.relations;
        std::size_t actions = limits.actions;
        std::size_t text = limits.textBytes;
        for (const auto &node : projection.nodes) {
            if (node.relations.size() > relations || node.actions.size() > actions)
                return Result<void>::Failure(MakeError(UiErrors::CapacityExceeded));
            relations -= node.relations.size();
            actions -= node.actions.size();
            if (!MeasureNodeText(node, text))
                return Result<void>::Failure(MakeError(UiErrors::CapacityExceeded));
        }
        return Result<void>::Success();
    }

    /** @copydoc BuildReadingProjection */
    Result<void> BuildReadingProjection(const UiElementTree &tree, const UiAccessibilityProjection &projection,
                                        const ProjectionLookup lookup, std::vector<UiElementHandle> &preorder,
                                        std::vector<UiAccessibilityNodeInput> &reading) {
        const auto order = tree.Preorder(preorder);
        if (order.HasError())
            return Result<void>::Failure(order.ErrorValue());
        // Only an empty handle means no modal. A partial handle cannot remove the modal boundary.
        if (projection.modalRoot != UiElementHandle{} && tree.Get(projection.modalRoot).HasError())
            return Result<void>::Failure(MakeError(UiErrors::AccessibilitySnapshotSourceStale));
        reading.clear();
        for (const auto handle : std::span{preorder}.first(order.Value())) {
            const auto record = tree.Get(handle).Value();
            const auto index = FindProjectionIndex(lookup, record.id);
            if (index == std::numeric_limits<std::size_t>::max())
                continue;
            auto node = projection.nodes[index];
            node.exposure = Exposure(tree, record.parent, node.exposure, projection, lookup);
            ApplyModalExposure(tree, handle, projection.modalRoot, node);
            if (InvalidFocus(node))
                return Result<void>::Failure(MakeError(UiErrors::AccessibilityStateInvalid));
            if (node.exposure != UiAccessibilityExposure::Hidden)
                reading.push_back(node);
        }
        return Result<void>::Success();
    }
}  // namespace Horo::Runtime::Ui::AccessibilityInternal
