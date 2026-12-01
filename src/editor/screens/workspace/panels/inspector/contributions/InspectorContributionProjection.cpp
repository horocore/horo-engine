#include "InspectorContributionSnapshot.h"
#include "InspectorContributionView.h"
#include "Horo/Gameplay/BehaviorDescriptor.h"
#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/screens/workspace/extensions/InspectorProviderApproval.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <limits>
#include <type_traits>

namespace Horo::Editor {
    using namespace Extensions;

    namespace {
        /** @brief Resolves one exact selected attachment; ambiguity never chooses an arbitrary first repeated behavior. */
        const Gameplay::BehaviorComponent *Unique(const SceneObject &object, const Gameplay::BehaviorComponent &primary, bool first) {
            const Gameplay::BehaviorComponent *found{};
            for (const auto &behavior : object.components.behaviors) {
                if (behavior.typeId != primary.typeId || behavior.schemaVersion != primary.schemaVersion)
                    continue;
                if (first) {
                    if (behavior.instanceId == primary.instanceId)
                        return &behavior;
                } else {
                    if (found)
                        return nullptr;
                    found = &behavior;
                }
            }
            return found;
        }

        /** @brief Copies exact scalar owner values without coercing integers through floating point. */
        std::optional<EditorInspectorScalar> Scalar(const Gameplay::BehaviorFieldValue &input) {
            return std::visit([]<class T>(const T &value) -> std::optional<EditorInspectorScalar> {
                if constexpr (std::is_same_v<T, bool> || std::is_same_v<T, std::int64_t> || std::is_same_v<T, double> ||
                              std::is_same_v<T, std::string>)
                    return EditorInspectorScalar{value};
                else
                    return std::nullopt;
            }, input);
        }

        /** @brief Formats a finite decimal without changing the owner's round-trip precision. */
        bool FormatDecimal(double number, std::string &buffer) {
            std::array<char, 64> text{};
            const auto result = std::to_chars(text.data(), text.data() + text.size(), number, std::chars_format::general,
                                              std::numeric_limits<double>::max_digits10);
            if (result.ec != std::errc{})
                return false;
            buffer.assign(text.data(), result.ptr);
            return true;
        }

        /** @brief Installs exact numeric alternatives only when the admitted control has the same numeric kind. */
        bool InstallNumber(EditorUiNumberNode &node, const EditorInspectorScalar &value, std::string &buffer) {
            return std::visit([&node, &buffer]<class T>(const T &number) {
                if constexpr (std::is_same_v<T, std::int64_t>) {
                    if (node.numberKind != EditorUiNumberKind::Integer)
                        return false;
                    node.value = number;
                    buffer = std::to_string(number);
                } else if constexpr (std::is_same_v<T, double>) {
                    if (node.numberKind != EditorUiNumberKind::Decimal || !FormatDecimal(number, buffer))
                        return false;
                    node.value = number;
                } else
                    return false;
                buffer.reserve(64);
                return true;
            }, value);
        }

        /** @brief Installs actual values in one admitted primitive, retaining constraints and exact full-width storage. */
        bool Install(EditorUiNode &node, const EditorInspectorScalar &value, std::string &buffer) {
            return std::visit([&value, &buffer]<class T>(T &typed) {
                if constexpr (std::is_same_v<T, EditorUiBooleanNode>) {
                    const auto *boolean = std::get_if<bool>(&value);
                    if (!boolean)
                        return false;
                    typed.value = *boolean;
                } else if constexpr (std::is_same_v<T, EditorUiTextFieldNode>) {
                    const auto *text = std::get_if<std::string>(&value);
                    if (!text)
                        return false;
                    typed.value = *text;
                    buffer = typed.value;
                    buffer.reserve(typed.maximumBytes);
                } else if constexpr (std::is_same_v<T, EditorUiNumberNode>)
                    return InstallNumber(typed, value, buffer);
                else
                    return false;
                return true;
            }, node.payload);
        }
    }  // namespace

    /** @copydoc InspectorContributionView::InspectorContributionView */
    InspectorContributionView::InspectorContributionView(EditorInspectorHost &host, const EditorThemeFrame &theme)
        : host_(host), theme_(theme) {}

    /** @copydoc InspectorContributionView::CaptureValues */
    bool InspectorContributionView::CaptureValues(Entry &entry, const Gameplay::BehaviorDescriptor &descriptor,
                                                  const Gameplay::BehaviorComponent &behavior,
                                                  const InspectorContributionSnapshot &snapshot) const {
        auto &presentation = entry.presentation;
        for (const auto &field : entry.contribution.definition->fields) {
            const auto declared = std::ranges::find(descriptor.fields, field.field, &Gameplay::BehaviorFieldDescriptor::name);
            const auto source = std::ranges::find(behavior.fields, field.field, &Gameplay::BehaviorField::name);
            if (declared == descriptor.fields.end() || source == behavior.fields.end() ||
                source->value.index() != declared->defaultValue.index())
                return false;
            const auto value = Scalar(source->value);
            if (!value || ValidateEditorInspectorValue(field, *value).HasError())
                return false;
            const auto node = std::ranges::find_if(presentation.form.nodes, [&](const auto &candidate) {
                return EditorUiNodeBaseOf(candidate).id == field.node;
            });
            if (node == presentation.form.nodes.end())
                return false;
            const auto index = static_cast<std::size_t>(node - presentation.form.nodes.begin());
            if (entry.targets.size() == 1) {
                if (!Install(*node, *value, presentation.buffers[index]))
                    return false;
                presentation.fields[index] = {
                    .bound = true,
                    .editable = CanEditEditorInspectorField(*entry.contribution.definition, field),
                };
            } else {
                const auto &first = entry.targets.front();
                const auto firstObject = std::ranges::find(snapshot.objects, first.object, &SceneObject::id);
                const auto firstBehavior =
                    std::ranges::find(firstObject->components.behaviors, first.attachment, &Gameplay::BehaviorComponent::instanceId);
                const auto firstField = std::ranges::find(firstBehavior->fields, field.field, &Gameplay::BehaviorField::name);
                auto &mixed = presentation.fields[index].mixed;
                mixed = mixed || firstField->value != source->value;
            }
        }
        return true;
    }

    /** @copydoc InspectorContributionView::Capture */
    std::optional<InspectorContributionView::Entry> InspectorContributionView::Capture(const EditorInspectorContribution &contribution,
                                                                                       const Gameplay::BehaviorDescriptor &descriptor,
                                                                                       const Gameplay::BehaviorComponent &primary,
                                                                                       const InspectorContributionSnapshot &snapshot,
                                                                                       std::span<const SceneSource::SceneObjectId> selection) const {
        if (!contribution.context.IsUsable() || selection.empty() || selection.size() > MaximumInspectorBehaviorSelection)
            return std::nullopt;
        Entry entry{.contribution = contribution,
                    .behavior = descriptor.typeId,
                    .schemaVersion = descriptor.schemaVersion,
                    .presentation = {.form = contribution.definition->form},
                    .enabled = true};
        for (const auto id : selection) {
            const auto object = std::ranges::find(snapshot.objects, id, &SceneObject::id);
            if (object == snapshot.objects.end())
                return std::nullopt;
            const auto *behavior = Unique(*object, primary, snapshot.primarySelection == id);
            if (!behavior || Gameplay::ValidateBehaviorComponent(*behavior).HasError())
                return std::nullopt;
            entry.targets.push_back({id, behavior->instanceId});
            entry.enabled = entry.enabled && behavior->enabled;
            if (!CaptureValues(entry, descriptor, *behavior, snapshot))
                return std::nullopt;
        }
        for (const auto &field : contribution.definition->fields)
            entry.covered.push_back(field.field);
        entry.primaryAttachment = primary.instanceId;
        entry.approved = std::ranges::any_of(snapshot.approvals, [&](const auto &approval) {
            return approval.provider == contribution.context.Provider() && approval.surface == contribution.context.Surface().id &&
                   approval.behavior == descriptor.typeId && approval.schemaVersion == descriptor.schemaVersion &&
                   approval.documentGeneration == snapshot.documentGeneration &&
                   approval.behaviorRegistryRevision == snapshot.behaviorRegistryRevision &&
                   approval.declaration == contribution.definition && approval.fields == entry.covered;
        });
        for (std::size_t index = 0; index < entry.presentation.form.nodes.size(); ++index) {
            const auto &base = EditorUiNodeBaseOf(entry.presentation.form.nodes[index]);
            if (base.custom && base.custom->widget == EditorUiCustomWidget::ScalarDial)
                entry.presentation.scalars.emplace_back(index, EditorUiScalarState{});
        }
        return entry;
    }

    /** @copydoc InspectorContributionView::SynchronizeProjection */
    void InspectorContributionView::SynchronizeProjection(const InspectorContributionSnapshot &snapshot,
                                                          std::span<const SceneSource::SceneObjectId> selection) {
        const auto registry = host_.Revision();
        if (documentRevision_ == snapshot.documentRevision && documentGeneration_ == snapshot.documentGeneration &&
            selectionRevision_ == snapshot.selectionRevision && registryRevision_ == registry &&
            behaviorRegistryRevision_ == snapshot.behaviorRegistryRevision && approvalRevision_ == snapshot.approvalRevision)
            return;
        entries_.clear();
        coverage_.clear();
        documentRevision_ = snapshot.documentRevision;
        documentGeneration_ = snapshot.documentGeneration;
        selectionRevision_ = snapshot.selectionRevision;
        registryRevision_ = registry;
        behaviorRegistryRevision_ = snapshot.behaviorRegistryRevision;
        approvalRevision_ = snapshot.approvalRevision;
        if (!documentGeneration_ || !selectionRevision_ || !snapshot.primarySelection || selection.empty())
            return;
        const auto primary = std::ranges::find(snapshot.objects, *snapshot.primarySelection, &SceneObject::id);
        if (primary == snapshot.objects.end())
            return;
        for (const auto &behavior : primary->components.behaviors) {
            const auto descriptor = std::ranges::find(snapshot.availableBehaviors, behavior.typeId, &Gameplay::BehaviorDescriptor::typeId);
            if (descriptor == snapshot.availableBehaviors.end() || descriptor->schemaVersion != behavior.schemaVersion)
                continue;
            auto available = host_.Contributions(behavior.typeId.Value(), behavior.schemaVersion);
            if (available.HasError())
                continue;
            Coverage covered{behavior.instanceId, {}};
            for (const auto &contribution : available.Value()) {
                if (entries_.size() >= 16)
                    break;
                auto captured = Capture(contribution, *descriptor, behavior, snapshot, selection);
                if (!captured)
                    continue;
                if (captured->approved)
                    covered.fields.insert(covered.fields.end(), captured->covered.begin(), captured->covered.end());
                entries_.push_back(std::move(*captured));
            }
            if (!covered.fields.empty())
                coverage_.push_back(std::move(covered));
        }
    }
}  // namespace Horo::Editor
