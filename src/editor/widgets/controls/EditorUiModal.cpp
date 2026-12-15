#include "Horo/Editor/EditorUiModal.h"

#include "Horo/Editor/EditorUiLayout.h"

#include <algorithm>
#include <cmath>
#include <imgui_internal.h>

namespace Horo::Editor::Ui {
    /** @copydoc IconCloseButton */
    [[nodiscard]] bool IconCloseButton(const char *id, const ImVec2 size, const CloseButtonVariant variant) {
        using enum CloseButtonVariant;
        using namespace Theme;

        ImGui::PushID(id);
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        const bool clicked = ImGui::InvisibleButton("##close", size, ImGuiButtonFlags_EnableNav);
        const bool hovered = ImGui::IsItemHovered();

        auto *dl = ImGui::GetWindowDrawList();
        const float glyphSize = variant == Compact ? 10.0F : std::min(size.x, size.y) - 8.0F;
        const ImVec2 center{pos.x + size.x * 0.5F, pos.y + size.y * 0.5F};
        const float radius = glyphSize * 0.5F;
        const ImVec2 a{center.x - radius, center.y - radius};
        const ImVec2 b{center.x + radius, center.y + radius};
        const ImU32 col = U32(variant == Compact || hovered ? Text() : Dim());
        dl->AddLine(a, b, col, variant == Compact ? 1.7F : 1.5F);
        dl->AddLine({b.x, a.y}, {a.x, b.y}, col, variant == Compact ? 1.7F : 1.5F);

        ImGui::PopID();
        return clicked;
    }

    // ── Modal shell ──────────────────────────────────────────────────────

    namespace {
        /** @brief Applies placement and dragging before Begin initializes the window's content and clipping rectangles. */
        ImVec2 ResolveModalPosition(const char *id, const ImVec2 regionPosition, const ImVec2 regionSize, const ImVec2 size) {
            ImVec2 position{regionPosition.x + (regionSize.x - size.x) * 0.5F, regionPosition.y + (regionSize.y - size.y) * 0.5F};
            if (const ImGuiWindow *window = ImGui::FindWindowByName(id); window != nullptr && window->WasActive) {
                position = window->Pos;
                const ImGuiID draggingStateId = ImHashStr("##ModalHeaderDragging", 0, window->ID);
                if (window->StateStorage.GetBool(draggingStateId) && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    const ImVec2 delta = ImGui::GetIO().MouseDelta;
                    position.x += delta.x;
                    position.y += delta.y;
                }
            }
            return {std::clamp(position.x, regionPosition.x, regionPosition.x + std::max(0.0F, regionSize.x - size.x)),
                    std::clamp(position.y, regionPosition.y, regionPosition.y + std::max(0.0F, regionSize.y - size.y))};
        }

        /** @brief Measured title chrome reserves independent space for branding and the close action. */
        struct ModalHeaderLayout {
            float closeRightInset{};
            float titleWidth{};
            float titleHeight{};
            float height{};
        };

        /** @brief Wraps localized titles at their existing font role before allocating header and body space. */
        ModalHeaderLayout MeasureModalHeader(const ModalShellProps &props, const Theme::Fonts &fonts, const float width) {
            ModalHeaderLayout layout;
            layout.closeRightInset = props.closeButtonVariant == CloseButtonVariant::Compact ? 13.0F : 22.0F;
            const float headerPadding = ScaledLayoutValue(props.headerHorizontalPadding);
            const float leadingWidth = props.logo != 0 || props.showBrandMark ? 20.0F + 10.0F : 0.0F;
            const float closeWidth = props.showClose ? 28.0F + layout.closeRightInset : headerPadding;
            layout.titleWidth = std::max(1.0F, std::floor(width - headerPadding - leadingWidth - closeWidth - 1.0F));
            Theme::ScopedTextStyle titleStyle(fonts.sansEmphasis, props.titleFontSize, Theme::FontPx::SansEmphasis);
            layout.titleHeight = ImGui::CalcTextSize(props.title, nullptr, false, layout.titleWidth).y;
            layout.height = std::max(ScaledLayoutValue(props.headerHeight), layout.titleHeight + ImGui::GetStyle().ItemSpacing.y * 2.0F);
            return layout;
        }
    }  // namespace

    /** @copydoc ScopedModalShell::ScopedModalShell */
    ScopedModalShell::ScopedModalShell(const ModalShellProps &props, const Theme::Fonts &fonts)
        : footerHeight_(ScaledLayoutValue(props.footerHeight)), foregroundBorder_(props.foregroundBorder), modalPopup_(props.modalPopup) {
        const ImGuiViewport *viewport = ImGui::GetMainViewport();
        const ImVec2 regionPosition = props.placementRegion ? props.placementRegion->position : viewport->WorkPos;
        const ImVec2 regionSize = props.placementRegion ? props.placementRegion->size : viewport->WorkSize;
        // Minimum dimensions are preferences; the usable placement region is the hard limit.
        const float availableWidth = std::max(1.0F, regionSize.x - ScaledLayoutValue(props.viewportPadding));
        const float availableHeight = std::max(1.0F, regionSize.y - ScaledLayoutValue(props.viewportPadding));
        const float width = std::clamp(ScaledLayoutValue(props.requestedSize.x),
                                       std::min(ScaledLayoutValue(props.minimumWidth), availableWidth), availableWidth);
        const float height = std::clamp(ScaledLayoutValue(props.requestedSize.y),
                                        std::min(ScaledLayoutValue(props.minimumHeight), availableHeight), availableHeight);
        const ImVec2 position = ResolveModalPosition(props.id, regionPosition, regionSize, {width, height});
        // Moving after Begin leaves its work/clip rectangles at the previous position.
        ImGui::SetNextWindowPos(position, ImGuiCond_Always);
        ImGui::SetNextWindowSize({width, height}, ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0F, 0.0F});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, Theme::GetActiveTokens().radii.modal);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0F);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, foregroundBorder_ ? Theme::Bg0() : Theme::Bg1());
        ImGui::PushStyleColor(ImGuiCol_Border, Theme::Border());
        constexpr ImGuiWindowFlags windowFlags = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove |
                                                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                                                 ImGuiWindowFlags_NoScrollWithMouse;
        if (modalPopup_) {
            ImGui::PushStyleColor(ImGuiCol_PopupBg, foregroundBorder_ ? Theme::Bg0() : Theme::Bg1());
            ImGui::OpenPopup(props.id);
            open_ = ImGui::BeginPopupModal(props.id, nullptr, windowFlags);
            if (!open_) {
                ImGui::PopStyleColor(3);
                ImGui::PopStyleVar(3);
                return;
            }
        } else {
            ImGui::Begin(props.id, nullptr, windowFlags);
        }

        const ImVec2 modalPosition = ImGui::GetWindowPos();
        const float headerPadding = ScaledLayoutValue(props.headerHorizontalPadding);
        constexpr float iconSize = 20.0F;
        constexpr ImVec2 closeSize{28.0F, 28.0F};
        const auto header = MeasureModalHeader(props, fonts, width);
        const float headerHeight = header.height;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{headerPadding, 0.0F});
        ImGui::PushStyleColor(ImGuiCol_ChildBg, foregroundBorder_ ? ImVec4{} : Theme::Bg0());
        ImGui::BeginChild("##ModalHeader", {0.0F, headerHeight}, false,
                          ImGuiWindowFlags_AlwaysUseWindowPadding | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

        ImGui::SetCursorPosY((headerHeight - header.titleHeight) * 0.5F);
        if (props.logo != 0) {
            ImGui::Image(props.logo, {iconSize, iconSize});
            ImGui::SameLine(0.0F, 10.0F);
        } else if (props.showBrandMark) {
            const ImVec2 mark = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddRectFilled({mark.x + 4.0F, mark.y + 4.0F}, {mark.x + 14.0F, mark.y + 14.0F},
                                                      Theme::U32(Theme::Accent()), 2.0F);
            ImGui::Dummy({iconSize, iconSize});
            ImGui::SameLine(0.0F, 10.0F);
        }
        {
            Theme::ScopedTextStyle titleStyle(fonts.sansEmphasis, props.titleFontSize, Theme::FontPx::SansEmphasis);
            ImGui::PushStyleColor(ImGuiCol_Text, Theme::Text());
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + header.titleWidth);
            ImGui::TextUnformatted(props.title);
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
        }

        bool closeHovered = false;
        if (props.showClose) {
            ImGui::SetCursorPos({ImGui::GetWindowWidth() - closeSize.x - header.closeRightInset, (headerHeight - closeSize.y) * 0.5F});
            closeRequested_ = IconCloseButton("##ModalClose", closeSize, props.closeButtonVariant);
            closeHovered = ImGui::IsItemHovered();
        }

        const ImVec2 headerPosition = ImGui::GetWindowPos();
        ImGui::GetWindowDrawList()->AddLine({headerPosition.x, headerPosition.y + headerHeight - 1.0F},
                                            {headerPosition.x + ImGui::GetWindowWidth(), headerPosition.y + headerHeight - 1.0F},
                                            Theme::U32(Theme::Border()), 1.0F);
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();

        const ImVec2 headerMax{modalPosition.x + width, modalPosition.y + headerHeight};
        ImGuiStorage *const windowStorage = ImGui::GetStateStorage();
        const ImGuiID draggingStateId = ImGui::GetID("##ModalHeaderDragging");
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && ImGui::IsMouseHoveringRect(modalPosition, headerMax, false) && !closeHovered) {
            windowStorage->SetBool(draggingStateId, true);
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
            windowStorage->SetBool(draggingStateId, false);
        bodyHeight_ = std::max(0.0F, ImGui::GetWindowHeight() - headerHeight - footerHeight_);
        footerStartY_ = ImGui::GetWindowContentRegionMax().y - footerHeight_;
        // Region placement is explicit, but descendants retain the active theme's
        // normal ItemSpacing. Modal chrome must not collapse form/list spacing.
        ImGui::SetCursorPos({0.0F, headerHeight});
    }

    /** @copydoc ScopedModalShell::~ScopedModalShell */
    ScopedModalShell::~ScopedModalShell() {
        if (!open_)
            return;
        if (footerOpen_)
            EndFooter();
        if (foregroundBorder_) {
            const ImVec2 min = ImGui::GetWindowPos();
            const ImVec2 size = ImGui::GetWindowSize();
            ImGui::GetForegroundDrawList()->AddRect({min.x + 0.5F, min.y + 0.5F}, {min.x + size.x - 0.5F, min.y + size.y - 0.5F},
                                                    Theme::U32(Theme::Border()), Theme::GetActiveTokens().radii.modal, 0, 1.0F);
        }
        if (modalPopup_)
            ImGui::EndPopup();
        else
            ImGui::End();
        ImGui::PopStyleColor(modalPopup_ ? 3 : 2);
        ImGui::PopStyleVar(3);
    }

    /** @copydoc ScopedModalShell::IsOpen */
    bool ScopedModalShell::IsOpen() const noexcept {
        return open_;
    }

    /** @copydoc ScopedModalShell::BodyHeight */
    float ScopedModalShell::BodyHeight() const noexcept {
        return bodyHeight_;
    }

    /** @copydoc ScopedModalShell::FooterStartY */
    float ScopedModalShell::FooterStartY() const noexcept {
        return footerStartY_;
    }

    /** @copydoc ScopedModalShell::CloseRequested */
    bool ScopedModalShell::CloseRequested() const noexcept {
        return closeRequested_;
    }

    /** @copydoc ScopedModalShell::BeginFooter */
    void ScopedModalShell::BeginFooter(const ImVec2 padding, const bool border) {
        IM_ASSERT(!footerOpen_);
        ImGui::SetCursorPosY(footerStartY_);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, padding);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, foregroundBorder_ ? ImVec4{} : Theme::Bg0());
        ImGui::BeginChild("##ModalFooter", {0.0F, footerHeight_}, border,
                          ImGuiWindowFlags_AlwaysUseWindowPadding | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        const ImVec2 position = ImGui::GetWindowPos();
        ImGui::GetWindowDrawList()->AddLine(position, {position.x + ImGui::GetWindowWidth(), position.y}, Theme::U32(Theme::Border()),
                                            1.0F);
        footerOpen_ = true;
    }

    /** @copydoc ScopedModalShell::EndFooter */
    void ScopedModalShell::EndFooter() {
        IM_ASSERT(footerOpen_);
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        footerOpen_ = false;
    }

}  // namespace Horo::Editor::Ui
