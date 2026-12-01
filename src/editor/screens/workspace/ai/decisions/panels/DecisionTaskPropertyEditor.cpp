#include "DecisionGraphAuthoringView.h"
#include "DecisionStateMachineAuthoring.h"
#include "DecisionTaskPropertiesView.h"
#include "Horo/AI/UtilityDecision.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "editor/screens/workspace/ai/blackboard/BlackboardScalarInput.h"

#include <algorithm>
#include <charconv>
#include <format>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Draws stable references from the current tree. An unresolved default remains unselected. */
        AI::BehaviorTreeNodeId DrawDecisionTreeReference(std::span<const AI::BehaviorTreeNode> nodes, AI::BehaviorTreeNodeId selected,
                                                         const ILocalizationService &localization, const Theme::Fonts &fonts) {
            const auto found = std::ranges::lower_bound(nodes, selected, {}, &AI::BehaviorTreeNode::id);
            auto row = found == nodes.end() || found->id != selected ? 0 : static_cast<int>(found - nodes.begin()) + 1;
            const auto &placeholder = localization.Get("editor", "workspace.decision_graph.edit_property_select_node");
            std::array<char, AI::BehaviorTreeAssetHardLimits::DisplayNameBytes + 25> label;
            const Ui::ComboItemSource options{.label = [&](int index) -> const char * {
                if (index == 0)
                    return placeholder.c_str();
                const auto &node = nodes[static_cast<std::size_t>(index - 1)];
                auto *end = label.data() + label.size() - 1;
                if (node.displayName.empty())
                    *std::to_chars(label.data(), end, node.id.Value()).ptr = '\0';
                else
                    *std::format_to_n(label.data(), end - label.data(), "{} ({})", node.displayName, node.id.Value()).out = '\0';
                return label.data();
            }};
            static_cast<void>(Ui::ComboControl("##DecisionTaskReference", &row, static_cast<int>(nodes.size()) + 1, options, fonts));
            return row == 0 ? AI::BehaviorTreeNodeId{} : nodes[static_cast<std::size_t>(row - 1)].id;
        }
    }  // namespace

    /** @copydoc DecisionGraphAuthoringView::TaskPropertyDraft::Select */
    void DecisionGraphAuthoringView::TaskPropertyDraft::Select(const AI::BehaviorTreeProperty &effective) {
        property = effective.id;
        fieldScope = std::format("{}/{}/{}/{}/{}", fence.instance.Value(), node.Value(), fence.revision, catalogRevision, property.Value());
        text.fill('\0');
        if (const auto *string = std::get_if<std::string>(&effective.value)) {
            std::ranges::copy(*string, text.begin());
        } else if (const auto *boolean = std::get_if<bool>(&effective.value)) {
            checked = *boolean;
        } else if (const auto *integer = std::get_if<std::int64_t>(&effective.value)) {
            static_cast<void>(std::to_chars(text.data(), text.data() + text.size() - 1, *integer));
        } else if (const auto *number = std::get_if<double>(&effective.value)) {
            static_cast<void>(std::to_chars(text.data(), text.data() + text.size() - 1, *number));
        } else if (const auto *target = std::get_if<AI::BehaviorTreeNodeId>(&effective.value)) {
            reference = *target;
        }
    }

    /** @copydoc DecisionGraphAuthoringView::DrawTaskPropertyValue */
    std::optional<AI::BehaviorTreePropertyValue> DecisionGraphAuthoringView::DrawTaskPropertyValue(
        const AI::BehaviorTreeProperty &effective, std::string_view label, std::size_t textLimit,
        std::span<const AI::BehaviorTreeNode> references, TaskPropertyDraft &draft, bool &textInputOwned) const {
        const auto text = [&](const char *key) -> const std::string & {
            return m_localization.Get("editor", key);
        };
        ImGui::PushID(draft.fieldScope.c_str());
        Ui::WrappedText(ImGui::GetContentRegionAvail().x, label, Theme::Text(), m_fonts);
        std::optional<AI::BehaviorTreePropertyValue> value;
        bool changed = false;
        if (const auto *original = std::get_if<AI::BehaviorTreeNodeId>(&effective.value)) {
            draft.reference = DrawDecisionTreeReference(references, draft.reference, m_localization, m_fonts);
            value = draft.reference;
            changed = draft.reference.IsValid() && draft.reference != *original;
        } else if (const auto *original = std::get_if<bool>(&effective.value)) {
            static_cast<void>(Ui::CheckboxControl(text("workspace.decision_graph.edit_property_enabled").c_str(), &draft.checked, m_fonts));
            value = draft.checked;
            changed = draft.checked != *original;
        } else {
            static_cast<void>(Ui::InputTextControl("##DecisionTaskPropertyValue", draft.text.data(), draft.text.size(), m_fonts));
            textInputOwned = textInputOwned || ImGui::IsItemActive();
            if (const auto *original = std::get_if<std::string>(&effective.value)) {
                const std::string_view edited{draft.text.data()};
                if (edited.size() <= textLimit) {
                    changed = edited != *original;
                } else {
                    Ui::WrappedText(ImGui::GetContentRegionAvail().x, text("workspace.decision_graph.edit_property_text_too_long"),
                                    Theme::Warn(), m_fonts);
                }
            } else {
                const auto kind = effective.kind == AI::BehaviorTreePropertyKind::SignedInteger ? AI::BlackboardValueKind::SignedInteger
                                                                                                : AI::BlackboardValueKind::Scalar;
                const auto number = ReadBlackboardNumericDefault(kind, draft.text.data());
                if (number) {
                    value = kind == AI::BlackboardValueKind::SignedInteger ? AI::BehaviorTreePropertyValue{std::get<std::int64_t>(*number)}
                                                                           : AI::BehaviorTreePropertyValue{std::get<double>(*number)};
                    changed = *value != effective.value;
                } else {
                    Ui::WrappedText(ImGui::GetContentRegionAvail().x, text("workspace.decision_graph.edit_property_invalid_number"),
                                    Theme::Warn(), m_fonts);
                }
            }
        }
        const bool apply =
            Ui::Button({.label = text("workspace.decision_graph.edit_property_apply").c_str(), .enabled = changed, .font = m_fonts.sans});
        ImGui::PopID();
        if (!apply)
            return std::nullopt;
        if (!value)
            value = std::string{draft.text.data()};
        return value;
    }

    /** @copydoc DecisionGraphAuthoringView::DrawTaskPropertyEditor */
    std::optional<DecisionGraphAuthoringView::TaskPropertyIntent> DecisionGraphAuthoringView::DrawTaskPropertyEditor(
        DecisionGraphDocumentFence fence, AI::DecisionPlanKind family, DecisionTaskPropertyCatalog catalog,
        const TaskPropertyBinding &binding, std::span<const AI::BehaviorTreeNode> references, TaskPropertyDraft &draft,
        bool &textInputOwned) const {
        const auto contract = std::ranges::find_if(catalog.choices, [&](const DecisionTaskChoice &choice) {
            return choice.type == binding.type && binding.versions.Contains(choice.version);
        });
        if (contract == catalog.choices.end() || contract->editableProperties.empty())
            return std::nullopt;

        if (draft.fence.instance != fence.instance || draft.fence.revision != fence.revision || draft.node != binding.node ||
            draft.catalogRevision != catalog.revision) {
            draft = {.fence = fence, .node = binding.node, .catalogRevision = catalog.revision};
        }
        std::array<const AI::BehaviorTreeProperty *, AI::BehaviorTreeAssetHardLimits::PropertiesPerNode> fields;
        std::size_t count = 0;
        int row = 0;
        for (const auto &property : contract->editableProperties) {
            if (!CanEditDecisionTaskProperty(property.kind, family))
                continue;
            fields[count++] = &property;
            if (property.id == draft.property)
                row = static_cast<int>(count);
        }
        if (count == 0)
            return std::nullopt;
        const auto &placeholder = m_localization.Get("editor", "workspace.decision_graph.edit_property_select");
        const Ui::ComboItemSource items{.label = [&](int index) {
            return index == 0 ? placeholder.c_str() : fields[static_cast<std::size_t>(index - 1)]->displayName.c_str();
        }};
        Ui::FieldLabel(m_localization.Get("editor", "workspace.decision_graph.edit_property").c_str(), m_fonts);
        static_cast<void>(Ui::ComboControl("##DecisionTaskProperty", &row, static_cast<int>(count) + 1, items, m_fonts));
        if (row == 0) {
            draft.property = {};
            return std::nullopt;
        }
        const auto &declaration = *fields[static_cast<std::size_t>(row - 1)];
        const auto authored = std::ranges::find(binding.properties, declaration.id, &AI::BehaviorTreeProperty::id);
        if (authored != binding.properties.end() && authored->kind != declaration.kind)
            return std::nullopt;
        const auto &property = authored != binding.properties.end() ? *authored : declaration;
        if (draft.property != property.id)
            draft.Select(property);
        const auto textLimit = family == AI::DecisionPlanKind::BehaviorTree ? AI::BehaviorTreeAssetHardLimits::DisplayNameBytes
                                                                            : AI::BehaviorTreeAssetHardLimits::PropertyBytes;
        if (auto value = DrawTaskPropertyValue(property, declaration.displayName, textLimit, references, draft, textInputOwned)) {
            return TaskPropertyIntent{{contract->type, contract->provider, contract->version, catalog.revision},
                                      {property.id, std::move(*value)}};
        }
        return std::nullopt;
    }

    /** @copydoc DecisionGraphAuthoringView::DrawStateMachineTaskProperties */
    std::optional<StateMachineEditRequest> DecisionGraphAuthoringView::DrawStateMachineTaskProperties(DecisionGraphDocumentFence fence,
                                                                                                      const AI::StateMachineState &state,
                                                                                                      DecisionTaskPropertyCatalog catalog,
                                                                                                      bool &textInputOwned) {
        constexpr std::array Headings{"workspace.decision_graph.task_properties_entry", "workspace.decision_graph.task_properties_update",
                                      "workspace.decision_graph.task_properties_exit"};
        std::optional<StateMachineEditRequest> request;
        for (std::size_t index = 0; index < Headings.size(); ++index) {
            const auto phase = static_cast<StateMachineTaskPhase>(index);
            const auto &action = state.*StateMachineTaskSlot(phase);
            if (!action)
                continue;
            const TaskPropertyBinding binding{action->binding.id, action->binding.type, action->binding.descriptorVersion,
                                              action->properties};
            ImGui::PushID(Headings[index]);
            DrawDecisionTaskProperties(action->properties, m_localization, m_fonts, Headings[index]);
            Ui::FieldLabel(m_localization.Get("editor", Headings[index]).c_str(), m_fonts);
            auto edit = DrawTaskPropertyEditor(fence, AI::DecisionPlanKind::StateMachine, catalog, binding, {},
                                               m_stateTaskProperties[index], textInputOwned);
            ImGui::PopID();
            if (edit) {
                request = StateMachineEditRequest{.instance = fence.instance,
                                                  .revision = fence.revision,
                                                  .operation = StateMachineEditOperation::SetTaskProperty,
                                                  .node = state.id,
                                                  .taskPhase = phase,
                                                  .task = edit->task,
                                                  .property = std::move(edit->property)};
            }
        }
        return request;
    }

    /** @copydoc DecisionGraphAuthoringView::DrawUtilityTaskProperties */
    std::optional<UtilityGraphEditRequest> DecisionGraphAuthoringView::DrawUtilityTaskProperties(DecisionGraphDocumentFence fence,
                                                                                                 const AI::UtilityDecisionOption &option,
                                                                                                 DecisionTaskPropertyCatalog catalog,
                                                                                                 bool &textInputOwned) {
        DrawDecisionTaskProperties(option.properties, m_localization, m_fonts);
        const TaskPropertyBinding binding{option.option.id, option.provider.type, option.provider.descriptorVersion, option.properties};
        auto edit =
            DrawTaskPropertyEditor(fence, AI::DecisionPlanKind::Utility, catalog, binding, {}, m_utilityTaskProperty, textInputOwned);
        if (!edit)
            return std::nullopt;
        return UtilityGraphEditRequest{.instance = fence.instance,
                                       .revision = fence.revision,
                                       .operation = UtilityGraphEditOperation::SetTaskProperty,
                                       .option = option.option.id,
                                       .task = edit->task,
                                       .property = std::move(edit->property)};
    }
}  // namespace Horo::Editor
