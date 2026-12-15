#include "Horo/Editor/EditorUiStack.h"

#include <algorithm>
#include <cfloat>

namespace Horo::Editor::Ui {
    namespace LayoutDetail {
        /** @copydoc PlaceVerticalStack */
        ContentRegionProps PlaceVerticalStack(const VerticalStackProps &props) {
            const float availableWidth = std::max(1.0F, ImGui::GetContentRegionAvail().x);
            const float width = props.maxWidth > 0.0F ? std::min(ScaledLayoutValue(props.maxWidth), availableWidth) : availableWidth;
            if (props.alignment == StackAlignment::Center)
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (availableWidth - width) * 0.5F);
            return {.id = props.id,
                    .size = {width, std::max(0.0F, props.viewportHeight)},
                    .padding = {ScaledLayoutValue(props.padding.x), ScaledLayoutValue(props.padding.y)},
                    .background = props.background,
                    .autoHeight = !props.fillHeight};
        }

        /** @copydoc ScopedStackItem::ScopedStackItem */
        ScopedStackItem::ScopedStackItem(float spacing) : spacing_(std::max(0.0F, spacing)) {
            ImGui::BeginGroup();
            ImGui::PushItemWidth(-FLT_MIN);
        }

        /** @copydoc ScopedStackItem::~ScopedStackItem */
        ScopedStackItem::~ScopedStackItem() {
            ImGui::PopItemWidth();
            const auto innerSpacing = ImGui::GetStyle().ItemSpacing;
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {innerSpacing.x, spacing_});
            ImGui::EndGroup();
            ImGui::PopStyleVar();
        }
    }  // namespace LayoutDetail
}  // namespace Horo::Editor::Ui
