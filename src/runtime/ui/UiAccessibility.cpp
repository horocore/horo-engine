#include "Horo/Runtime/Ui/UiAccessibility.h"

#include "Horo/Foundation/Utf8.h"
#include "Horo/Runtime/Ui/UiErrors.h"
#include "UiAccessibilityPolicy.h"
#include "UiAccessibilityReading.h"
#include "UiAccessibilityStorage.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <limits>
#include <new>
#include <ranges>
#include <string_view>
#include <utf8proc.h>
#include <utility>

namespace Horo::Runtime::Ui {
    namespace {
        template <typename T> [[nodiscard]] Result<T> Failure(const ErrorCodeDescriptor &descriptor) {
            return Result<T>::Failure(MakeError(descriptor));
        }

        using AccessibilityInternal::AllowsActivate;
        using AccessibilityInternal::AllowsChecked;
        using AccessibilityInternal::AllowsDismiss;
        using AccessibilityInternal::AllowsExpanded;
        using AccessibilityInternal::AllowsMultiSelectable;
        using AccessibilityInternal::AllowsPopup;
        using AccessibilityInternal::AllowsPressed;
        using AccessibilityInternal::AllowsRange;
        using AccessibilityInternal::AllowsReadOnly;
        using AccessibilityInternal::AllowsRequired;
        using AccessibilityInternal::AllowsScroll;
        using AccessibilityInternal::AllowsSelected;
        using AccessibilityInternal::AllowsSelection;
        using AccessibilityInternal::AllowsValue;
        using AccessibilityInternal::FindProjectionIndex;
        using AccessibilityInternal::IsKnownActionKind;
        using AccessibilityInternal::IsKnownActionValueKind;
        using AccessibilityInternal::IsKnownErrorKind;
        using AccessibilityInternal::IsKnownExposure;
        using AccessibilityInternal::IsKnownRelationKind;
        using AccessibilityInternal::IsKnownRole;
        using AccessibilityInternal::IsKnownSelectionMode;
        using AccessibilityInternal::IsKnownSource;
        using AccessibilityInternal::IsKnownTextSource;
        using AccessibilityInternal::IsValueCompatible;
        using AccessibilityInternal::ProjectionLookup;
        using AccessibilityInternal::ProjectionLookupEntry;
        using AccessibilityInternal::RelationVisit;
        using AccessibilityInternal::RequiresName;

        [[nodiscard]] Result<void> BuildProjectionLookup(const std::span<const UiAccessibilityNodeInput> nodes,
                                                         std::vector<ProjectionLookupEntry> &lookup) {
            lookup.clear();
            for (std::size_t index = 0; index < nodes.size(); ++index)
                lookup.push_back({nodes[index].element, static_cast<std::uint32_t>(index)});
            std::ranges::sort(lookup, {}, &ProjectionLookupEntry::element);
            if (std::ranges::adjacent_find(lookup, [](const ProjectionLookupEntry &left, const ProjectionLookupEntry &right) {
                return left.element == right.element;
            }) != lookup.end())
                return Failure<void>(UiErrors::AccessibilitySchemaInvalid);
            return Result<void>::Success();
        }

        /** @brief Separators, controls and formatting alone cannot supply an accessible name or error. */
        [[nodiscard]] bool HasReadableContent(std::string_view text) noexcept {
            while (!text.empty()) {
                utf8proc_int32_t scalar{};
                const auto length = utf8proc_iterate(reinterpret_cast<const utf8proc_uint8_t *>(text.data()),
                                                     static_cast<utf8proc_ssize_t>(text.size()), &scalar);
                if (length <= 0)
                    return false;
                const auto *property = utf8proc_get_property(scalar);
                const auto category = property->category;
                if (!property->ignorable && category != UTF8PROC_CATEGORY_ZS && category != UTF8PROC_CATEGORY_ZL &&
                    category != UTF8PROC_CATEGORY_ZP && category != UTF8PROC_CATEGORY_CC && category != UTF8PROC_CATEGORY_CF)
                    return true;
                text.remove_prefix(static_cast<std::size_t>(length));
            }
            return false;
        }

        [[nodiscard]] Result<void> ValidateText(const UiAccessibilityTextInput &text, const bool allowEmpty = true) {
            if (!IsKnownTextSource(text.source) || text.text.size() > MaximumUiAccessibilityTextBytes ||
                !IsValidUtf8ScalarSequence(text.text) || (!allowEmpty && !HasReadableContent(text.text)))
                return Failure<void>(UiErrors::AccessibilityTextInvalid);
            return Result<void>::Success();
        }

        [[nodiscard]] Result<void> ValidateValue(const UiAccessibilityValueInput &value) {
            if (!IsKnownUiAccessibilityValueKind(value.kind))
                return Failure<void>(UiErrors::AccessibilityValueInvalid);
            switch (value.kind) {
                case UiAccessibilityValueKind::None:
                    return Result<void>::Success();
                case UiAccessibilityValueKind::Boolean:
                case UiAccessibilityValueKind::Integer:
                    return Result<void>::Success();
                case UiAccessibilityValueKind::Number:
                    return std::isfinite(value.number) ? Result<void>::Success() : Failure<void>(UiErrors::AccessibilityValueInvalid);
                case UiAccessibilityValueKind::Text:
                    return ValidateText(value.text);
            }
            return Failure<void>(UiErrors::AccessibilityValueInvalid);
        }

        [[nodiscard]] Result<void> ValidateError(const UiAccessibilityErrorInput &error) {
            if (!IsKnownErrorKind(error.kind))
                return Failure<void>(UiErrors::AccessibilitySchemaInvalid);
            return ValidateText(error.message, error.kind == UiAccessibilityErrorKind::None);
        }

        /** @brief Keeps integer comparisons exact when adjacent values would round to the same double. */
        [[nodiscard]] bool WithinBounds(const UiAccessibilityValueInput &value, const double minimum, const double maximum) noexcept {
            if (value.kind == UiAccessibilityValueKind::Number)
                return value.number >= minimum && value.number <= maximum;

            constexpr double first = static_cast<double>(std::numeric_limits<std::int64_t>::min());
            constexpr double pastLast = -first;
            if (minimum >= pastLast || maximum < first)
                return false;
            return (minimum <= first || value.integer >= static_cast<std::int64_t>(std::ceil(minimum))) &&
                   (maximum >= pastLast || value.integer <= static_cast<std::int64_t>(std::floor(maximum)));
        }

        [[nodiscard]] Result<void> ValidateActionArgument(const UiAccessibilityActionInput &action) {
            using ActionKind = UiAccessibilityActionKind;
            using ValueKind = UiAccessibilityActionValueKind;
            bool argumentValid{};
            switch (action.kind) {
                case ActionKind::SetValue:
                    argumentValid = action.argumentKind == ValueKind::Integer || action.argumentKind == ValueKind::Number;
                    break;
                case ActionKind::SetText:
                    argumentValid = action.argumentKind == ValueKind::Text;
                    break;
                case ActionKind::ScrollTo:
                    argumentValid = action.argumentKind == ValueKind::Integer || action.argumentKind == ValueKind::Number;
                    break;
                default:
                    argumentValid = action.argumentKind == ValueKind::None;
                    break;
            }
            if (!argumentValid)
                return Failure<void>(UiErrors::AccessibilityActionInvalid);
            return Result<void>::Success();
        }

        [[nodiscard]] Result<void> ValidateActionAdmission(const UiAccessibilityActionInput &action, const UiAccessibilityNodeInput &node) {
            using ActionKind = UiAccessibilityActionKind;
            bool admitted = false;
            switch (action.kind) {
                case ActionKind::Focus:
                    admitted = node.state.Has(UiAccessibilityStateFlag::Focusable);
                    break;
                case ActionKind::Activate:
                    admitted = AllowsActivate(node.role);
                    break;
                case ActionKind::Increment:
                case ActionKind::Decrement:
                    admitted = node.role == UiAccessibilityRole::Slider && node.hasRange;
                    break;
                case ActionKind::SetValue:
                    admitted = node.role == UiAccessibilityRole::Slider && node.hasRange;
                    break;
                case ActionKind::SetText:
                    admitted = node.role == UiAccessibilityRole::TextField && node.state.Has(UiAccessibilityStateFlag::Editable);
                    break;
                case ActionKind::ScrollForward:
                case ActionKind::ScrollBackward:
                    admitted = AllowsScroll(node.role);
                    break;
                case ActionKind::ScrollTo:
                    admitted = AllowsScroll(node.role);
                    break;
                case ActionKind::Expand:
                case ActionKind::Collapse:
                    admitted = AllowsExpanded(node.role);
                    break;
                case ActionKind::Select:
                case ActionKind::ClearSelection:
                    admitted = node.hasSelection && node.selection.mode != UiAccessibilitySelectionMode::None && AllowsSelection(node.role);
                    break;
                case ActionKind::Dismiss:
                    admitted = AllowsDismiss(node.role);
                    break;
            }
            return admitted ? Result<void>::Success() : Failure<void>(UiErrors::AccessibilityActionInvalid);
        }

        [[nodiscard]] Result<void> ValidateAction(const UiAccessibilityActionInput &action, const UiAccessibilityNodeInput &node) {
            if (!action.id.IsValid() || !IsKnownActionKind(action.kind) || !IsKnownActionValueKind(action.argumentKind))
                return Failure<void>(UiErrors::AccessibilityActionInvalid);
            if (const auto name = ValidateText(action.name); name.HasError())
                return name;
            if (const auto argument = ValidateActionArgument(action); argument.HasError())
                return argument;
            return ValidateActionAdmission(action, node);
        }

        [[nodiscard]] Result<void> ValidateNodeStateCompatibility(const UiAccessibilityNodeInput &node) {
            if (node.state.Has(UiAccessibilityStateFlag::Checked) && !AllowsChecked(node.role))
                return Failure<void>(UiErrors::AccessibilityStateInvalid);
            if (node.state.Has(UiAccessibilityStateFlag::Pressed) && !AllowsPressed(node.role))
                return Failure<void>(UiErrors::AccessibilityStateInvalid);
            if (node.state.Has(UiAccessibilityStateFlag::Selected) && !AllowsSelected(node.role))
                return Failure<void>(UiErrors::AccessibilityStateInvalid);
            if (node.state.Has(UiAccessibilityStateFlag::Selected) != (node.hasSelection && node.selection.selected))
                return Failure<void>(UiErrors::AccessibilitySelectionInvalid);
            if (node.state.Has(UiAccessibilityStateFlag::Expanded) && !AllowsExpanded(node.role))
                return Failure<void>(UiErrors::AccessibilityStateInvalid);
            if (node.state.Has(UiAccessibilityStateFlag::Editable) && node.role != UiAccessibilityRole::TextField)
                return Failure<void>(UiErrors::AccessibilityStateInvalid);
            if (node.state.Has(UiAccessibilityStateFlag::ReadOnly) && !AllowsReadOnly(node.role))
                return Failure<void>(UiErrors::AccessibilityStateInvalid);
            if (node.state.Has(UiAccessibilityStateFlag::Required) && !AllowsRequired(node.role))
                return Failure<void>(UiErrors::AccessibilityStateInvalid);
            if (node.state.Has(UiAccessibilityStateFlag::MultiSelectable) && !AllowsMultiSelectable(node.role))
                return Failure<void>(UiErrors::AccessibilityStateInvalid);
            if (node.state.Has(UiAccessibilityStateFlag::HasPopup) && !AllowsPopup(node.role))
                return Failure<void>(UiErrors::AccessibilityStateInvalid);
            if (AccessibilityInternal::InvalidFocus(node))
                return Failure<void>(UiErrors::AccessibilityStateInvalid);
            if (node.state.Has(UiAccessibilityStateFlag::Invalid) && node.error.kind == UiAccessibilityErrorKind::None)
                return Failure<void>(UiErrors::AccessibilityStateInvalid);
            return Result<void>::Success();
        }

        /** @brief Checks local declarations before a standalone node can use a label to satisfy its name requirement. */
        [[nodiscard]] Result<void> ValidateRelationDeclarations(const UiAccessibilityNodeInput &node) {
            for (std::size_t index = 0; index < node.relations.size(); ++index) {
                const auto &relation = node.relations[index];
                if (!IsKnownRelationKind(relation.kind) || !relation.target.IsValid() || relation.target == node.element)
                    return Failure<void>(UiErrors::AccessibilityRelationInvalid);
                for (const auto &previous : node.relations.first(index))
                    if (previous.kind == relation.kind && previous.target == relation.target)
                        return Failure<void>(UiErrors::AccessibilityRelationInvalid);
            }
            return Result<void>::Success();
        }

        [[nodiscard]] Result<void> ValidateNode(const UiAccessibilityNodeInput &node) {
            if (!node.element.IsValid() || !IsKnownSource(node.source) || !IsKnownExposure(node.exposure) || !node.bounds.IsValid())
                return Failure<void>(UiErrors::AccessibilitySchemaInvalid);
            if (!IsKnownRole(node.role))
                return Failure<void>(UiErrors::AccessibilityRoleInvalid);
            if (node.source == UiAccessibilityControlSource::Core ? node.contributor.IsValid() : !node.contributor.IsValid())
                return Failure<void>(UiErrors::AccessibilityContributorInvalid);
            if (const auto text = ValidateText(node.name); text.HasError())
                return text;
            if (const auto text = ValidateText(node.description); text.HasError())
                return text;
            if (const auto value = ValidateValue(node.value); value.HasError())
                return value;
            if (const auto error = ValidateError(node.error); error.HasError())
                return error;
            if (!node.state.IsValid())
                return Failure<void>(UiErrors::AccessibilityStateInvalid);
            if (node.hasRange && (!AllowsRange(node.role) || !node.range.IsValid()))
                return Failure<void>(UiErrors::AccessibilityRangeInvalid);
            if (node.role == UiAccessibilityRole::Slider && !node.hasRange)
                return Failure<void>(UiErrors::AccessibilityRangeInvalid);
            if (node.hasSelection && (!AllowsSelection(node.role) || !node.selection.IsValid()))
                return Failure<void>(UiErrors::AccessibilitySelectionInvalid);
            if (const auto state = ValidateNodeStateCompatibility(node); state.HasError())
                return state;
            if (node.value.kind != UiAccessibilityValueKind::None &&
                (!AllowsValue(node.role) || !IsValueCompatible(node.role, node.value.kind)))
                return Failure<void>(UiErrors::AccessibilityValueInvalid);
            // A ranged control may omit its scalar, but both representations must report the same reading.
            if (node.hasRange && node.value.kind != UiAccessibilityValueKind::None &&
                !WithinBounds(node.value, node.range.current, node.range.current))
                return Failure<void>(UiErrors::AccessibilityValueInvalid);
            for (const auto &action : node.actions)
                if (const auto validation = ValidateAction(action, node); validation.HasError())
                    return validation;
            for (std::size_t index = 0; index < node.actions.size(); ++index)
                for (std::size_t previous = 0; previous < index; ++previous)
                    if (node.actions[index].id == node.actions[previous].id)
                        return Failure<void>(UiErrors::AccessibilityActionInvalid);
            return ValidateRelationDeclarations(node);
        }

        /** @brief Checks that all declared targets survive in this projection, including after hidden nodes are filtered. */
        [[nodiscard]] Result<void> ValidateRelationTargets(const std::span<const UiAccessibilityNodeInput> nodes,
                                                           const ProjectionLookup lookup) {
            for (const auto &node : nodes)
                for (const auto &relation : node.relations)
                    if (FindProjectionIndex(lookup, relation.target) == std::numeric_limits<std::size_t>::max())
                        return Failure<void>(UiErrors::AccessibilityRelationInvalid);
            return Result<void>::Success();
        }

        /** @brief Visits each node once, checking all edges for cycles but inheriting names only through explicit labels. */
        [[nodiscard]] bool VisitRelations(const std::size_t nodeIndex, const std::span<const UiAccessibilityNodeInput> nodes,
                                          const ProjectionLookup lookup, const std::span<RelationVisit> visits) {
            auto &visit = visits[nodeIndex];
            if (visit.state != RelationVisit::State::Unvisited)
                return visit.state != RelationVisit::State::Visiting;
            visit.state = RelationVisit::State::Visiting;
            if (HasReadableContent(nodes[nodeIndex].name.text))
                visit.nameProvider = static_cast<std::uint32_t>(nodeIndex);
            for (const auto &relation : nodes[nodeIndex].relations) {
                const auto target = FindProjectionIndex(lookup, relation.target);
                if (target == std::numeric_limits<std::size_t>::max() || !VisitRelations(target, nodes, lookup, visits))
                    return false;
                // Prefer an explicit name, then the first meaningful label in authored order.
                if (relation.kind == UiAccessibilityRelationKind::LabelledBy && visit.nameProvider == NoUiAccessibilityIndex)
                    visit.nameProvider = visits[target].nameProvider;
            }
            visit.state = RelationVisit::State::Complete;
            return true;
        }

        /** @brief Shares the retained label's owned text and provenance without charging it twice to the text budget. */
        void ResolvePublishedNames(const std::span<UiAccessibilityNode> nodes, const UiAccessibilityProjection &input,
                                   const std::span<const RelationVisit> visits, const ProjectionLookup reading) {
            for (std::size_t index = 0; index < visits.size(); ++index) {
                const auto provider = visits[index].nameProvider;
                if (provider == NoUiAccessibilityIndex || provider == index)
                    continue;
                const auto retained = FindProjectionIndex(reading, input.nodes[index].element);
                if (retained == std::numeric_limits<std::size_t>::max())
                    continue;
                // All links from retained nodes survived hidden-subtree filtering in PrepareReading.
                const auto label = FindProjectionIndex(reading, input.nodes[provider].element);
                nodes[retained].name = nodes[label].name;
            }
        }

        struct ProjectionTotals final {
            std::size_t relations{};
            std::size_t actions{};
            std::size_t textBytes{};
            std::size_t focused{};
        };

        [[nodiscard]] Result<ProjectionTotals> ValidateAndMeasureNodes(const UiElementTree &tree,
                                                                       const UiAccessibilityProjection &projection,
                                                                       const UiAccessibilityLimits &limits) {
            if (const auto bounds = AccessibilityInternal::ValidateInputBounds(projection, limits); bounds.HasError())
                return Result<ProjectionTotals>::Failure(bounds.ErrorValue());
            ProjectionTotals totals;
            for (const auto &node : projection.nodes) {
                if (const auto validation = ValidateNode(node); validation.HasError())
                    return Result<ProjectionTotals>::Failure(validation.ErrorValue());
                if (tree.Find(node.element).HasError())
                    return Result<ProjectionTotals>::Failure(MakeError(UiErrors::AccessibilitySnapshotSourceStale));
                totals.relations += node.relations.size();
                totals.actions += node.actions.size();
                totals.textBytes += node.name.text.size() + node.description.text.size() + node.error.message.text.size();
                if (node.value.kind == UiAccessibilityValueKind::Text)
                    totals.textBytes += node.value.text.text.size();
                for (const auto &action : node.actions)
                    totals.textBytes += action.name.text.size();
                if (node.state.Has(UiAccessibilityStateFlag::Focused))
                    ++totals.focused;
            }
            return Result<ProjectionTotals>::Success(totals);
        }

        [[nodiscard]] Result<void> ValidateProjection(const UiElementTree &tree, const UiAccessibilitySnapshotDescriptor &descriptor,
                                                      const UiAccessibilityProjection &projection,
                                                      const UiAccessibilityExtractorDescriptor &owner,
                                                      const UiAccessibilitySemanticRevision lastRevision,
                                                      std::vector<RelationVisit> &relationScratch,
                                                      std::vector<ProjectionLookupEntry> &lookupScratch) {
            if (!descriptor.IsValid() || descriptor.limits.nodes > owner.limits.nodes ||
                descriptor.limits.relations > owner.limits.relations || descriptor.limits.actions > owner.limits.actions ||
                descriptor.limits.textBytes > owner.limits.textBytes)
                return Failure<void>(UiErrors::AccessibilitySnapshotInvalid);
            if (descriptor.instance != owner.instance || descriptor.canvas != owner.canvas || descriptor.document != owner.document)
                return Failure<void>(UiErrors::AccessibilitySnapshotSourceStale);
            if (tree.State() != UiElementTreeState::Active || tree.Instance() != descriptor.instance ||
                tree.Canvas() != descriptor.canvas || tree.SourceDocument() != descriptor.document ||
                tree.SourceDocumentRevision() != descriptor.documentRevision || tree.Revision() != descriptor.treeRevision)
                return Failure<void>(UiErrors::AccessibilitySnapshotSourceStale);
            if (lastRevision.IsValid() && descriptor.semanticRevision.Compare(lastRevision) != UiRevisionRelation::Newer)
                return Failure<void>(UiErrors::AccessibilitySnapshotSourceStale);
            if (projection.nodes.size() > descriptor.limits.nodes || projection.nodes.size() > MaximumUiAccessibilityNodes)
                return Failure<void>(UiErrors::CapacityExceeded);

            if (const auto lookup = BuildProjectionLookup(projection.nodes, lookupScratch); lookup.HasError())
                return lookup;
            const auto totalsResult = ValidateAndMeasureNodes(tree, projection, descriptor.limits);
            if (totalsResult.HasError())
                return Result<void>::Failure(totalsResult.ErrorValue());
            const auto &totals = totalsResult.Value();
            if (totals.relations > descriptor.limits.relations || totals.relations > MaximumUiAccessibilityRelations ||
                totals.actions > descriptor.limits.actions || totals.actions > MaximumUiAccessibilityActions ||
                totals.textBytes > descriptor.limits.textBytes || totals.textBytes > MaximumUiAccessibilityTextBytes)
                return Failure<void>(UiErrors::CapacityExceeded);
            if (totals.focused > 1)
                return Failure<void>(UiErrors::AccessibilityFocusConflict);
            if (const auto relations = ValidateRelationTargets(projection.nodes, lookupScratch); relations.HasError())
                return relations;
            relationScratch.assign(projection.nodes.size(), RelationVisit{});
            for (std::size_t index = 0; index < projection.nodes.size(); ++index) {
                if (!VisitRelations(index, projection.nodes, lookupScratch, relationScratch))
                    return Failure<void>(UiErrors::AccessibilityRelationInvalid);
                if (RequiresName(projection.nodes[index].role) && relationScratch[index].nameProvider == NoUiAccessibilityIndex)
                    return Failure<void>(UiErrors::AccessibilityNameMissing);
            }
            return Result<void>::Success();
        }

        [[nodiscard]] UiAccessibilityActionValueKind ActionArgumentKind(const UiAccessibilityValueKind kind) noexcept {
            switch (kind) {
                case UiAccessibilityValueKind::None:
                    return UiAccessibilityActionValueKind::None;
                case UiAccessibilityValueKind::Boolean:
                    return UiAccessibilityActionValueKind::Boolean;
                case UiAccessibilityValueKind::Integer:
                    return UiAccessibilityActionValueKind::Integer;
                case UiAccessibilityValueKind::Number:
                    return UiAccessibilityActionValueKind::Number;
                case UiAccessibilityValueKind::Text:
                    return UiAccessibilityActionValueKind::Text;
            }
            return UiAccessibilityActionValueKind::None;
        }
    }  // namespace

    /** @copydoc UiAccessibilityActionId::Create */
    Result<UiAccessibilityActionId> UiAccessibilityActionId::Create(const std::uint32_t value) {
        return value == 0 ? Failure<UiAccessibilityActionId>(UiErrors::AccessibilityActionInvalid)
                          : Result<UiAccessibilityActionId>::Success(UiAccessibilityActionId{value});
    }

    /** @copydoc UiAccessibilityContributorId::Create */
    Result<UiAccessibilityContributorId> UiAccessibilityContributorId::Create(const std::uint64_t value) {
        return value == 0 ? Failure<UiAccessibilityContributorId>(UiErrors::AccessibilityContributorInvalid)
                          : Result<UiAccessibilityContributorId>::Success(UiAccessibilityContributorId{value});
    }

    /** @copydoc UiAccessibilityRange::IsValid */
    bool UiAccessibilityRange::IsValid() const noexcept {
        return std::isfinite(minimum) && std::isfinite(maximum) && std::isfinite(current) && std::isfinite(step) && minimum <= maximum &&
               current >= minimum && current <= maximum && step >= 0.0;
    }

    /** @copydoc UiAccessibilitySelection::IsValid */
    bool UiAccessibilitySelection::IsValid() const noexcept {
        if (!IsKnownSelectionMode(mode))
            return false;
        if (mode == UiAccessibilitySelectionMode::None)
            return !selected && index == 0 && count == 0;
        return count != 0 && index < count;
    }

    /** @copydoc UiAccessibilityLimits::IsValid */
    bool UiAccessibilityLimits::IsValid() const noexcept {
        return nodes != 0 && nodes <= MaximumUiAccessibilityNodes && relations <= MaximumUiAccessibilityRelations &&
               actions <= MaximumUiAccessibilityActions && textBytes <= MaximumUiAccessibilityTextBytes;
    }

    /** @copydoc UiAccessibilitySnapshotDescriptor::IsValid */
    bool UiAccessibilitySnapshotDescriptor::IsValid() const noexcept {
        return schemaVersion == CurrentUiAccessibilitySchemaVersion && instance.IsValid() && canvas.IsValid() && document.IsValid() &&
               documentRevision.IsValid() && treeRevision.IsValid() && interactionRevision.IsValid() && semanticRevision.IsValid() &&
               limits.IsValid() && instance.ownership == canvas.ownership;
    }

    /** @copydoc UiAccessibilityExtractorDescriptor::IsValid */
    bool UiAccessibilityExtractorDescriptor::IsValid() const noexcept {
        return instance.IsValid() && canvas.IsValid() && document.IsValid() && instance.ownership == canvas.ownership && limits.IsValid() &&
               concurrentSnapshots != 0 && concurrentSnapshots <= MaximumUiAccessibilitySnapshotsInFlight;
    }

    /** @copydoc UiAccessibilityExtractor::Extract */
    Result<UiAccessibilitySnapshot> UiAccessibilityExtractor::Extract(const UiElementTree &tree,
                                                                      const UiAccessibilitySnapshotDescriptor &descriptor,
                                                                      const UiAccessibilityProjection &projection) {
        return ExtractPrepared(tree, descriptor, projection);
    }

    /** @copydoc UiAccessibilityExtractor::Storage::PrepareReading */
    Result<void> UiAccessibilityExtractor::Storage::PrepareReading(const UiElementTree &tree,
                                                                   const UiAccessibilitySnapshotDescriptor &source,
                                                                   const UiAccessibilityProjection &projection) {
        if (const auto validation = ValidateProjection(tree, source, projection, descriptor, lastRevision, relationScratch, lookupScratch);
            validation.HasError())
            return validation;
        if (const auto reading =
                AccessibilityInternal::BuildReadingProjection(tree, projection, lookupScratch, preorderScratch, readingScratch);
            reading.HasError())
            return reading;
        const UiAccessibilityProjection reading{readingScratch};
        if (const auto lookup = BuildProjectionLookup(reading.nodes, lookupScratch); lookup.HasError())
            return lookup;
        return ValidateRelationTargets(reading.nodes, lookupScratch);
    }

    /** @copydoc UiAccessibilityExtractor::ExtractPrepared */
    Result<UiAccessibilitySnapshot> UiAccessibilityExtractor::ExtractPrepared(const UiElementTree &tree,
                                                                              const UiAccessibilitySnapshotDescriptor &descriptor,
                                                                              const UiAccessibilityProjection &projection,
                                                                              const std::span<const UiFocusTarget> focusOrder,
                                                                              const UiFocusSnapshot *focusState) {
        if (!storage_ || storage_->lifecycle != UiAccessibilityExtractorState::Active)
            return Failure<UiAccessibilitySnapshot>(UiErrors::AccessibilityLifecycleUnavailable);
        if (const auto validation = storage_->PrepareReading(tree, descriptor, projection); validation.HasError())
            return Result<UiAccessibilitySnapshot>::Failure(validation.ErrorValue());
        if (const auto exposure = storage_->ValidateFocusExposure(focusOrder); exposure.HasError())
            return Result<UiAccessibilitySnapshot>::Failure(exposure.ErrorValue());
        const UiAccessibilityProjection reading{storage_->readingScratch};
        auto slot = storage_->TryAcquire();
        if (!slot)
            return Failure<UiAccessibilitySnapshot>(UiErrors::AccessibilitySnapshotStorageExhausted);

        struct PublishLease final {
            UiAccessibilitySnapshot::Storage *storage{};

            explicit PublishLease(UiAccessibilitySnapshot::Storage *value) noexcept : storage(value) {}

            PublishLease(const PublishLease &) = delete;
            PublishLease &operator=(const PublishLease &) = delete;
            PublishLease(PublishLease &&) = delete;
            PublishLease &operator=(PublishLease &&) = delete;

            ~PublishLease() {
                if (storage)
                    storage->leases.store(0);
            }

            void Commit() noexcept {
                storage = nullptr;
            }
        };

        PublishLease lease{slot.get()};

        try {
            slot->Publish(tree, descriptor, reading, storage_->lookupScratch);
            ResolvePublishedNames(slot->nodes, projection, storage_->relationScratch, storage_->lookupScratch);
            slot->PublishFocus(focusOrder, focusState);
        } catch (const std::bad_alloc &) {
            return Failure<UiAccessibilitySnapshot>(UiErrors::CapacityExceeded);
        }
        lease.Commit();
        storage_->lastRevision = descriptor.semanticRevision;
        return Result<UiAccessibilitySnapshot>::Success(UiAccessibilitySnapshot{std::move(slot)});
    }

    /** @copydoc ValidateUiAccessibilityActionRequest */
    Result<void> ValidateUiAccessibilityActionRequest(const UiAccessibilitySnapshot &snapshot,
                                                      const UiAccessibilityActionRequest &request) {
        if (!snapshot.IsValid())
            return Failure<void>(UiErrors::AccessibilityActionStale);
        const auto &descriptor = snapshot.Descriptor();
        if (request.instance != descriptor.instance || request.canvas != descriptor.canvas || request.document != descriptor.document ||
            request.documentRevision != descriptor.documentRevision || request.treeRevision != descriptor.treeRevision ||
            request.interactionRevision != descriptor.interactionRevision || request.semanticRevision != descriptor.semanticRevision)
            return Failure<void>(UiErrors::AccessibilityActionStale);
        const auto *focus = snapshot.FocusState();
        if (focus ? request.audience != focus->owner.scope || request.activeModal != focus->activeModal
                  : request.audience.has_value() || request.activeModal.has_value())
            return Failure<void>(UiErrors::AccessibilityActionStale);
        if (!request.action.IsValid())
            return Failure<void>(UiErrors::AccessibilityActionInvalid);
        const auto nodeResult = snapshot.Get(request.node);
        if (nodeResult.HasError())
            return Failure<void>(UiErrors::AccessibilityActionStale);
        const auto &node = nodeResult.Value();
        if (node.state.Has(UiAccessibilityStateFlag::Disabled) ||
            (node.exposure != UiAccessibilityExposure::Visible && node.exposure != UiAccessibilityExposure::Offscreen))
            return Failure<void>(UiErrors::AccessibilityActionRejected);
        const auto actions = snapshot.Actions(node);
        const auto found = std::ranges::find_if(actions, [&request](const UiAccessibilityAction &action) {
            return action.id == request.action;
        });
        if (found == actions.end())
            return Failure<void>(UiErrors::AccessibilityActionStale);
        // For read-only value controls, focus is the only declared action that does not edit the value.
        if (node.state.Has(UiAccessibilityStateFlag::ReadOnly) && found->kind != UiAccessibilityActionKind::Focus)
            return Failure<void>(UiErrors::AccessibilityActionRejected);
        if (ActionArgumentKind(request.argument.kind) != found->argumentKind)
            return Failure<void>(UiErrors::AccessibilityActionRejected);
        if (const auto value = ValidateValue(request.argument); value.HasError())
            return value;
        if (found->kind == UiAccessibilityActionKind::SetValue && !WithinBounds(request.argument, node.range.minimum, node.range.maximum))
            return Failure<void>(UiErrors::AccessibilityActionRejected);
        return Result<void>::Success();
    }

    /** @copydoc ValidateUiAccessibilityNodeInput */
    Result<void> ValidateUiAccessibilityNodeInput(const UiAccessibilityNodeInput &node) {
        constexpr UiAccessibilityLimits limits{1, MaximumUiAccessibilityRelations, MaximumUiAccessibilityActions,
                                               MaximumUiAccessibilityTextBytes};
        if (const auto bounds = AccessibilityInternal::ValidateInputBounds({std::span{&node, 1}}, limits); bounds.HasError())
            return bounds;
        if (const auto valid = ValidateNode(node); valid.HasError())
            return valid;
        // A standalone node can declare a label reference. The full projection resolves its target.
        if (RequiresName(node.role) && !HasReadableContent(node.name.text) &&
            std::ranges::none_of(node.relations, [](const UiAccessibilityRelationInput &relation) {
            return relation.kind == UiAccessibilityRelationKind::LabelledBy;
        }))
            return Failure<void>(UiErrors::AccessibilityNameMissing);
        return Result<void>::Success();
    }
}  // namespace Horo::Runtime::Ui
