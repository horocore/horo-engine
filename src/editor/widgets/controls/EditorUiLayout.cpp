#include "Horo/Editor/EditorUiLayout.h"

#include "Horo/Editor/EditorTheme.h"

namespace Horo::Editor::Ui {
    /** @copydoc ScaledLayoutValue */
    float ScaledLayoutValue(const float value) noexcept {
        return value * Theme::GetActiveTokens().sizes.uiScale;
    }

    /** @copydoc ScopedContentRegion::ScopedContentRegion */
    ScopedContentRegion::ScopedContentRegion(const ContentRegionProps &props)
        : customBackground_(props.background.has_value()) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, props.padding);
        if (customBackground_)
            ImGui::PushStyleColor(ImGuiCol_ChildBg, *props.background);

        ImGuiWindowFlags flags = ImGuiWindowFlags_NoSavedSettings;
        if (props.scroll == ContentRegionScroll::AlwaysVertical)
            flags |= ImGuiWindowFlags_AlwaysVerticalScrollbar;
        if (props.scroll == ContentRegionScroll::Disabled)
            flags |= ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
        ImGuiChildFlags childFlags = ImGuiChildFlags_AlwaysUseWindowPadding;
        if (props.autoHeight && props.size.y == 0.0F)
            childFlags |= ImGuiChildFlags_AutoResizeY;
        visible_ = ImGui::BeginChild(props.id, props.size, childFlags, flags);
    }

    /** @copydoc ScopedContentRegion::~ScopedContentRegion */
    ScopedContentRegion::~ScopedContentRegion() {
        ImGui::EndChild();
        if (customBackground_)
            ImGui::PopStyleColor();
        ImGui::PopStyleVar();
    }
}  // namespace Horo::Editor::Ui
