#include "InspectorContributionPresentation.h"

#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "editor/design_system/components/EditorUiCustomResources.h"
#include "editor/ui/EditorNumberParsing.h"

#include <algorithm>
#include <cstdint>
#include <imgui.h>

namespace Horo::Editor {
    using namespace Extensions;

    namespace {
        /** @brief Uses the admitted scalar binding with the shared custom presenter and a local preview. */
        std::optional<EditorUiValue> DrawScalar(InspectorContributionDraft &draft, const InspectorContributionFrame &frame,
                                                std::size_t index, const EditorUiNumberNode &number) {
            const auto &render = draft.render->nodes[index];
            const auto fonts = Ui::EditorUiFonts(frame.fonts, render.font);
            const auto retained = std::ranges::find_if(draft.scalars, [index](const auto &candidate) {
                return candidate.first == index;
            });
            if (retained == draft.scalars.end())
                return {};
            const auto value = Ui::EditorUiScalar(number, retained->second, &draft.render->accessibility[index], frame.theme, fonts,
                                                  frame.enabled && draft.fields[index].editable,
                                                  {render.width, frame.theme.metrics.largeControlHeight * number.base.custom->controlRows *
                                                                     frame.theme.uiScale});
            return value ? std::optional<EditorUiValue>{*value} : std::nullopt;
        }

        /** @brief Parses an exact typed gesture after the shared control finishes editing. */
        std::optional<EditorUiValue> DrawValue(InspectorContributionDraft &draft, const InspectorContributionFrame &frame,
                                               std::size_t index) {
            const auto &node = draft.form.nodes[index].payload;
            const auto *number = std::get_if<EditorUiNumberNode>(&node);
            if (number && number->base.custom && number->base.custom->widget == EditorUiCustomWidget::ScalarDial)
                return DrawScalar(draft, frame, index, *number);
            if (const auto *boolean = std::get_if<EditorUiBooleanNode>(&node)) {
                if (auto value = boolean->value; Ui::ToggleControl("value", &value, frame.fonts))
                    return EditorUiValue{value};
                return {};
            }
            const auto *text = std::get_if<EditorUiTextFieldNode>(&node);
            if (!number && !text)
                return {};
            auto &buffer = draft.buffers[index];
            const auto capacity = text ? text->maximumBytes + 1 : std::size_t{65};
            static_cast<void>(Ui::InputTextControl("value", buffer, capacity, frame.fonts));
            if (!ImGui::IsItemDeactivatedAfterEdit() || ImGui::IsKeyPressed(ImGuiKey_Escape))
                return {};
            if (text)
                return EditorUiValue{buffer};
            if (number->numberKind == EditorUiNumberKind::Integer) {
                std::int64_t value{};
                // Preserve the signed 64-bit text limit of the Inspector integer control.
                if (buffer.size() <= 20 && ParseEditorNumber(buffer, value))
                    return EditorUiValue{value};
            } else {
                double value{};
                if (ParseEditorNumber(buffer, value))
                    return EditorUiValue{value};
            }
            draft.invalidValue = true;
            return {};
        }

        /** @brief Draws one prepared field or passive text using its resolved geometry and fonts. */
        void DrawNode(InspectorContributionDraft &draft, const InspectorContributionFrame &frame, std::size_t index,
                      const InspectorContributionIntentSink &emit) {
            const auto &node = draft.form.nodes[index];
            const auto &base = EditorUiNodeBaseOf(node);
            const auto &field = draft.fields[index];
            const auto &geometry = draft.render->nodes[index];
            ImGui::PushID(base.id.value.c_str());
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + geometry.width);
            const auto fonts = Ui::EditorUiFonts(frame.fonts, geometry.font);
            if (!base.label.value.empty())
                Ui::FieldLabel(frame.text(base.label), fonts);
            if (field.bound) {
                if (field.mixed)
                    ImGui::TextWrapped("%s", frame.localization.Get("editor", "workspace.inspector.extension_mixed").c_str());
                ImGui::BeginDisabled(!frame.enabled || !field.editable);
                ImGui::SetNextItemWidth(geometry.width);
                if (auto value = DrawValue(draft, frame, index);
                    value && frame.inputAdmitted && frame.enabled && field.editable && frame.commandAvailable) {
                    const auto result = emit(InspectorContributionEditIntent{base.id, std::move(*value)});
                    if (result != InspectorContributionResult::Ignored)
                        draft.invalidValue = result == InspectorContributionResult::InvalidValue;
                }
                ImGui::EndDisabled();
            } else {
                std::visit([&](const auto &typed) {
                    if constexpr (requires { typed.text; })
                        ImGui::TextWrapped("%s", frame.text(typed.text));
                }, node.payload);
            }
            if (!base.description.value.empty())
                ImGui::TextWrapped("%s", frame.text(base.description));
            ImGui::PopTextWrapPos();
            ImGui::PopID();
        }

        /** @brief Displays the actual covered field identities before the user can request approval. */
        void DrawApproval(const InspectorContributionFrame &frame, const InspectorContributionIntentSink &emit) {
            ImGui::PushID(frame.surface.c_str());
            ImGui::TextWrapped("%s", frame.localization.Get("editor", "workspace.inspector.extension_approval").c_str());
            ImGui::TextWrapped("%s / %s", frame.provider.c_str(), frame.behavior.c_str());
            for (const auto &field : frame.coveredFields)
                ImGui::TextWrapped("%s", field.c_str());
            ImGui::BeginDisabled(!frame.commandAvailable);
            if (Ui::Button({.label = frame.localization.Get("editor", "workspace.inspector.extension_approve").c_str(),
                            .variant = Ui::ButtonVariant::Secondary,
                            .font = frame.fonts.sans,
                            .style = {.width = Ui::StyleWidth::FillAvailable}}) &&
                frame.inputAdmitted)
                emit(InspectorContributionApprovalIntent{});
            ImGui::EndDisabled();
            ImGui::PopID();
        }
    }  // namespace

    /** @copydoc ResetInspectorContributionPreview */
    void ResetInspectorContributionPreview(InspectorContributionDraft &draft) noexcept {
        for (auto &[index, state] : draft.scalars) {
            const auto &number = std::get<EditorUiNumberNode>(draft.form.nodes[index].payload);
            state = {};
            state.preview = std::get<double>(number.value);
        }
    }

    /** @copydoc PrepareInspectorContribution */
    bool PrepareInspectorContribution(InspectorContributionDraft &draft, const EditorThemeFrame &theme, bool inputAdmitted) {
        if (!theme.revision || draft.form.nodes.size() > draft.order.size()) {
            ResetInspectorContributionPreview(draft);
            draft.render.reset();
            return false;
        }
        const float width = ImGui::GetContentRegionAvail().x;
        if (draft.render && draft.render->themeRevision == theme.revision && draft.preparedWidth == width)
            return true;
        auto render = BuildEditorUiRenderSnapshot(draft.form, theme, width / theme.uiScale);
        if (render.HasError()) {
            draft.render.reset();
            return false;
        }
        draft.render.emplace(std::move(render).Value());
        draft.preparedWidth = width;
        Ui::ApplyEditorUiInput(*draft.render, inputAdmitted);
        for (std::size_t i = 0; i < draft.form.nodes.size(); ++i)
            draft.order[i] = i;
        std::sort(draft.order.begin(), draft.order.begin() + static_cast<std::ptrdiff_t>(draft.form.nodes.size()), [&](auto a, auto b) {
            return draft.render->nodes[a].y != draft.render->nodes[b].y ? draft.render->nodes[a].y < draft.render->nodes[b].y : a < b;
        });
        return true;
    }

    /** @copydoc DrawInspectorContribution */
    void DrawInspectorContribution(InspectorContributionDraft &draft, const InspectorContributionFrame &frame,
                                   const InspectorContributionIntentSink &emit) {
        const Ui::ScopedEditorUiInput inputScope{frame.inputAdmitted};
        if (!frame.approved) {
            DrawApproval(frame, emit);
            return;
        }
        if (!PrepareInspectorContribution(draft, frame.theme, frame.inputAdmitted && frame.enabled))
            return;
        const auto origin = ImGui::GetCursorScreenPos();
        float extra{};
        float bottom{};
        const bool custom = RequiresEditorUiComposition(draft.form);
        for (std::size_t ordinal = 0; ordinal < draft.form.nodes.size(); ++ordinal) {
            const auto index = draft.order[ordinal];
            const auto &geometry = draft.render->nodes[index];
            ImGui::SetCursorScreenPos({origin.x + geometry.x, origin.y + geometry.y + extra});
            const auto before = ImGui::GetCursorScreenPos().y;
            if (custom)
                ImGui::PushClipRect({origin.x + geometry.x, origin.y + geometry.y},
                                    {origin.x + geometry.x + geometry.width, origin.y + geometry.y + geometry.height}, true);
            DrawNode(draft, frame, index, emit);
            if (custom)
                ImGui::PopClipRect();
            else
                extra += std::max(0.0F, ImGui::GetCursorScreenPos().y - before - geometry.height);
            bottom = std::max(bottom, geometry.y + geometry.height + extra);
        }
        ImGui::SetCursorScreenPos({origin.x, origin.y + bottom});
        if (draft.invalidValue)
            ImGui::TextWrapped("%s", frame.localization.Get("editor", "workspace.inspector.extension_invalid").c_str());
    }
}  // namespace Horo::Editor
