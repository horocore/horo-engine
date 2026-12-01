#pragma once

/** @file EditorUiModal.h @brief Shared modal chrome and placement for editor workflows. */

#include "Horo/Editor/EditorTheme.h"

#include <optional>

namespace Horo::Editor::Ui {
    /** @brief Visual weight of a close icon inside its full-size hit target. */
    enum class CloseButtonVariant {
        Default,
        Compact
    };

    /** @brief Draws an icon-only close button using vector strokes, not glyph text. */
    [[nodiscard]] bool IconCloseButton(const char *id, ImVec2 size, CloseButtonVariant variant = CloseButtonVariant::Default);

    /** @brief Optional screen-space region in which a modal is centered and dragged. */
    struct ModalPlacementRegion {
        ImVec2 position{};
        ImVec2 size{};
    };

    /** @brief Shared geometry and chrome configuration for an editor workflow modal. */
    struct ModalShellProps {
        const char *id = "EditorModal"; /**< Stable ImGui window identity. */
        const char *title = "";         /**< Visible title-bar text. */
        ImVec2 requestedSize = {Theme::Layout::ModalW, Theme::Layout::ModalH};
        float viewportPadding = 48.0F;
        float minimumWidth = 360.0F;  /**< Preferred lower bound, limited by the usable placement region. */
        float minimumHeight = 360.0F; /**< Preferred lower bound, limited by the usable placement region. */
        float headerHeight = Theme::Layout::HeaderH;
        float headerHorizontalPadding = 22.0F; /**< Title inset; keeps the shared default unless a modal requests a compact header. */
        float footerHeight = Theme::Layout::FooterH;
        std::optional<ModalPlacementRegion> placementRegion; /**< Defaults to the main viewport's usable area. */
        ImTextureID logo = 0;
        bool showBrandMark = false;
        bool showClose = true;
        bool foregroundBorder = false; /**< Redraw the rounded outline above child chrome. */
        CloseButtonVariant closeButtonVariant = CloseButtonVariant::Default;
        float titleFontSize = Theme::TextPx::Title();
        DesignSystem::ComponentSize componentSize = DesignSystem::ComponentSize::Medium;
        bool modalPopup = false; /**< Use native ImGui modal blocking for host-owned confirmation workflows. */
    };

    /**
     * @brief RAII modal window with shared positioning, title bar, body geometry,
     *        footer surface, and close action.
     *
     * EditorModalHost normally owns exclusive focus. Host-owned leave confirmations may
     * opt into native popup blocking; their action/close policy remains with the host.
     */
    class ScopedModalShell {
    public:
        /**
         * @brief Begins a modal window and draws its shared title-bar chrome.
         * @param props Modal identity, geometry, title, and optional brand treatment.
         * @param fonts Editor typography handles.
         */
        ScopedModalShell(const ModalShellProps &props, const Theme::Fonts &fonts);

        /** @brief Ends any open footer and releases the modal ImGui style stack. */
        ~ScopedModalShell();

        ScopedModalShell(const ScopedModalShell &) = delete;
        ScopedModalShell &operator=(const ScopedModalShell &) = delete;

        /** @brief Returns whether the modal window opened; false requires skipping body/footer rendering. */
        [[nodiscard]] bool IsOpen() const noexcept;

        /** @brief Returns the vertical space between title bar and footer. */
        [[nodiscard]] float BodyHeight() const noexcept;

        /** @brief Returns the local Y coordinate where the footer begins. */
        [[nodiscard]] float FooterStartY() const noexcept;

        /** @brief Returns true when the title-bar close action was activated. */
        [[nodiscard]] bool CloseRequested() const noexcept;

        /**
         * @brief Begins the shared fixed footer surface.
         * @param padding Inner footer padding.
         * @param border Whether the footer child owns a border.
         */
        void BeginFooter(ImVec2 padding, bool border = false);

        /** @brief Ends the footer surface opened by @ref BeginFooter. */
        void EndFooter();

    private:
        float bodyHeight_{};
        float footerStartY_{};
        float footerHeight_{};
        bool closeRequested_{};
        bool footerOpen_{};
        bool foregroundBorder_{};
        bool modalPopup_{};
        bool open_{true};
    };
}  // namespace Horo::Editor::Ui
