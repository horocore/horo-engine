#include "EditorUiFormRows.h"

#include "Horo/Editor/EditorUiLayout.h"

#include <algorithm>
#include <cmath>

namespace Horo::Editor::Ui {
    namespace {
        /** @brief Resolved horizontal geometry for an expanding cell and its trailing item. */
        struct TrailingRow {
            float primaryWidth;
            float trailingWidth;
            bool sameLine;
        };

        /** @brief Reserves space for the trailing item when the leading cell can stay usable. */
        TrailingRow ResolveTrailingRow(const float naturalWidth, const float gap, const float minimumPrimaryWidth) {
            const float availableWidth = std::max(1.0F, ImGui::GetContentRegionAvail().x);
            const float trailingWidth = std::min(availableWidth, naturalWidth);
            const float primaryWidth = availableWidth - trailingWidth - gap;
            const bool sameLine = primaryWidth >= ScaledLayoutValue(std::max(1.0F, minimumPrimaryWidth));
            return {sameLine ? primaryWidth : availableWidth, trailingWidth, sameLine};
        }

        /** @brief Measures body text with the same typography used for drawing. */
        ImVec2 MeasureBodyText(const std::string_view text, const Theme::Fonts &fonts) {
            if (text.empty())
                return {};
            const Theme::ScopedTextStyle textStyle(fonts.sans, Theme::TextPx::Body(), Theme::FontPx::Sans);
            return ImGui::CalcTextSize(text.data(), text.data() + text.size());
        }

        /** @brief Draws a text cell at its normal height and expands it for wrapped text. */
        void DrawTextCell(const char *id, const std::string_view text, const ImVec2 textSize, const ImVec2 size, const float padding,
                          const ImVec4 color, const Theme::Fonts &fonts) {
            const float border = ImGui::GetStyle().ChildBorderSize;
            const float textAllowance = std::min(textSize.x, size.x * 0.5F);
            const float maxPadding = std::max(0.0F, (size.x - textAllowance) * 0.5F - border);
            const float horizontalPadding = std::min(padding, maxPadding);
            const bool wrap = std::ceil(textSize.x) + 2.0F * (horizontalPadding + border) > size.x;
            const ScopedCard card(id, {size.x, wrap ? 0.0F : size.y}, horizontalPadding, std::max(0.0F, (size.y - textSize.y) * 0.5F),
                                  Theme::Bg3(), wrap);
            if (!text.empty())
                WrappedText(ImGui::GetContentRegionAvail().x, text, color, fonts);
        }

        /** @brief Measures the visible label with the same preset as the secondary button. */
        float MeasureButtonLabelWidth(const ButtonProps &props) {
            const auto &tokens = Theme::GetActiveTokens();
            const auto &metrics = DesignSystem::MetricsFor(tokens, props.componentSize);
            const float padding = props.style.paddingX ? DesignSystem::SpacingFor(tokens, *props.style.paddingX) : metrics.paddingX;
            const Theme::ScopedTextStyle textStyle(props.font, metrics.fontSize, props.baseFontSize);
            return ImGui::CalcTextSize(props.label, nullptr, true).x + 2.0F * padding;
        }

        /** @brief Resolves the shared button width modes within the current row. */
        float ResolveButtonWidth(const ButtonProps &props, const float availableWidth) {
            if (props.style.width == StyleWidth::FillAvailable)
                return availableWidth;
            if (props.size.x < 0.0F)
                return std::max(1.0F, availableWidth + props.size.x);
            const float preferredWidth = props.size.x > 0.0F ? ScaledLayoutValue(props.size.x) : MeasureButtonLabelWidth(props);
            return std::clamp(preferredWidth, 1.0F, availableWidth);
        }
    }  // namespace

    /** @copydoc InputTextWithSuffix */
    bool InputTextWithSuffix(const InputTextSuffixProps &props, std::string &value, const std::size_t maximumBytes,
                             const Theme::Fonts &fonts) {
        auto options = props.input;
        options.width = -1.0F;
        if (props.suffix.empty())
            return InputTextControl(props.id, value, maximumBytes, fonts, options);

        const auto textSize = MeasureBodyText(props.suffix, fonts);
        const float gap = props.spacing ? ScaledLayoutValue(std::max(0.0F, *props.spacing)) : ImGui::GetStyle().ItemSpacing.x;
        const float padding = ScaledLayoutValue(std::max(0.0F, props.suffixPadding));
        const float naturalSuffixWidth = std::ceil(textSize.x) + 2.0F * (padding + ImGui::GetStyle().ChildBorderSize);
        const auto row = ResolveTrailingRow(naturalSuffixWidth, gap, props.minimumInputWidth);
        if (row.sameLine)
            options.width = row.primaryWidth / Theme::GetActiveTokens().sizes.uiScale;

        ImGui::BeginGroup();
        const bool changed = InputTextControl(props.id, value, maximumBytes, fonts, options);
        const float height = ImGui::GetItemRectSize().y;
        if (row.sameLine)
            ImGui::SameLine(0.0F, gap);
        DrawTextCell(props.suffixId, props.suffix, textSize, {row.trailingWidth, height}, padding, Theme::Muted(), fonts);
        ImGui::EndGroup();
        return changed;
    }

    /** @copydoc ReadOnlyTextWithAction */
    bool ReadOnlyTextWithAction(const ReadOnlyTextActionProps &props, const Theme::Fonts &fonts) {
        const auto &tokens = Theme::GetActiveTokens();
        const auto &metrics = DesignSystem::MetricsFor(tokens, props.componentSize);
        const float gap = ScaledLayoutValue(std::max(0.0F, props.spacing));
        ButtonProps action{.label = props.actionLabel,
                           .variant = ButtonVariant::Secondary,
                           .enabled = props.actionEnabled,
                           .font = fonts.sans,
                           .componentSize = props.componentSize};
        const auto row = ResolveTrailingRow(MeasureButtonLabelWidth(action), gap, props.minimumTextWidth);
        const auto textSize = MeasureBodyText(props.text, fonts);

        ImGui::BeginGroup();
        DrawTextCell(props.id, props.text, textSize, {row.primaryWidth, metrics.minimumHeight},
                     ScaledLayoutValue(std::max(0.0F, props.padding)), Theme::Text(), fonts);
        if (row.sameLine) {
            const float textHeight = ImGui::GetItemRectSize().y;
            ImGui::SameLine(0.0F, gap);
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::max(0.0F, (textHeight - metrics.minimumHeight) * 0.5F));
        }
        action.size.x = row.trailingWidth / tokens.sizes.uiScale;
        const bool clicked = Button(action);
        ImGui::EndGroup();
        return clicked;
    }

    /** @copydoc EndAlignedButton */
    bool EndAlignedButton(const ButtonProps &props) {
        const float availableWidth = std::max(1.0F, ImGui::GetContentRegionAvail().x);
        const float width = ResolveButtonWidth(props, availableWidth);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + availableWidth - width);
        auto action = props;
        action.size.x = width / Theme::GetActiveTokens().sizes.uiScale;
        return Button(action);
    }
}  // namespace Horo::Editor::Ui
