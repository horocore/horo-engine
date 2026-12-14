#include "DecisionTaskPropertiesView.h"

#include "Horo/AI/BehaviorTreeProperty.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/Localization/ILocalizationService.h"

#include <array>
#include <charconv>
#include <cstdint>
#include <string_view>
#include <variant>

namespace Horo::Editor {
    namespace {
        /** @brief Renders supported source values through shared editor text controls. */
        class DecisionPropertyValues final {
        public:
            DecisionPropertyValues(const ILocalizationService &localization, const Theme::Fonts &fonts)
                : localization_(localization), fonts_(fonts) {}

            void Draw(const AI::BehaviorTreePropertyValue &value) const {
                std::visit([this](const auto &entry) {
                    Show(entry);
                }, value);
            }

            void Label(std::string_view label) const {
                Text(label, Theme::Muted());
            }

        private:
            const std::string &Localized(const char *key) const {
                return localization_.Get("editor", key);
            }

            void Text(std::string_view value, ImVec4 color) const {
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, value, color, fonts_);
            }

            template <typename Number> void NumberValue(Number value) const {
                std::array<char, 64> buffer;
                const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
                if (result.ec == std::errc{})
                    Text(std::string_view(buffer.data(), result.ptr), Theme::Text());
            }

            template <typename Number> void LabeledNumber(const char *key, Number value) const {
                Label(Localized(key));
                NumberValue(value);
            }

            void Show(std::monostate) const {
                Label(Localized("workspace.decision_graph.task_property_unavailable"));
            }

            void Show(bool value) const {
                Text(Localized(value ? "workspace.blackboard.value_true" : "workspace.blackboard.value_false"), Theme::Text());
            }

            void Show(std::int64_t value) const {
                NumberValue(value);
            }

            void Show(double value) const {
                NumberValue(value);
            }

            void Show(std::string_view value) const {
                Text(value, Theme::Text());
            }

            void Show(AI::BehaviorTreeNodeId value) const {
                NumberValue(value.Value());
            }

            void Show(const AI::BehaviorTreeOpaqueProperty &value) const {
                Label(Localized("workspace.decision_graph.task_property_opaque"));
                LabeledNumber("workspace.decision_graph.task_property_version", value.contractVersion);
            }

            void Show(const AI::BehaviorTreeQueryOutput &value) const {
                LabeledNumber("workspace.decision_graph.bound_query", value.query.Value());
                LabeledNumber("workspace.decision_graph.task_property_result", value.result.Value());
                LabeledNumber("workspace.decision_graph.task_property_version", value.resultVersion);
                LabeledNumber("workspace.decision_graph.task_property_item", value.item.Value());
                LabeledNumber("workspace.decision_graph.query_output_key", value.key.Value());
                LabeledNumber("workspace.decision_graph.query_timeout", value.timeoutTicks);
            }

            const ILocalizationService &localization_;
            const Theme::Fonts &fonts_;
        };
    }  // namespace

    /** @copydoc DrawDecisionTaskProperties(std::span<const AI::BehaviorTreeProperty>, const ILocalizationService &, const Theme::Fonts &,
     * const char *) */
    void DrawDecisionTaskProperties(std::span<const AI::BehaviorTreeProperty> properties, const ILocalizationService &localization,
                                    const Theme::Fonts &fonts, const char *heading) {
        if (properties.empty())
            return;
        Ui::Card card({.id = heading});
        const auto &title = localization.Get("editor", heading);
        card.DrawTitleBar({.id = "##PropertyHeading", .title = title.c_str(), .fonts = fonts});
        if (!card.BeginBody())
            return;
        const DecisionPropertyValues view{localization, fonts};
        for (const auto &property : properties) {
            view.Label(property.displayName);
            view.Draw(property.value);
        }
    }

    /** @copydoc DrawDecisionTaskProperties(std::span<const AI::BehaviorTreeProperty>, const EditorGuiContext &, const char *) */
    void DrawDecisionTaskProperties(std::span<const AI::BehaviorTreeProperty> properties, const EditorGuiContext &context,
                                    const char *heading) {
        DrawDecisionTaskProperties(properties, context.localization, context.theme.fonts, heading);
    }
}  // namespace Horo::Editor
