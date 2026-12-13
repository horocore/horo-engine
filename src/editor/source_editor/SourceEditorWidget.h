#pragma once

/** @file SourceEditorWidget.h
 * @brief GUI-private, replaceable source interaction boundary. All offsets are exact document UTF-8 bytes.
 */
#include "Horo/Editor/SourceEditingCommand.h"
#include "SourceReviewOverlay.h"

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace Horo::Input {
    struct InputBindingProfile;
}

namespace Horo::Editor::Theme {
    struct Fonts;
}

namespace Horo::Editor {
    struct CodeEditorSettings;
    class SourceDocumentSnapshot;
    struct SourceEditingPublication;
    struct SourceSyntax;

    /** @brief Display status of the selected revision-bound source review. */
    enum class SourceReviewStatus : std::uint8_t {
        None,
        Ready,
        Conflicted
    };

    /** @brief Half-open, revision-relative document byte selection. */
    struct SourceWidgetSelection final {
        std::size_t anchor{};
        std::size_t caret{};
        auto operator<=>(const SourceWidgetSelection &) const = default;
    };

    /** @brief Presentation-only diagnostic style; language ownership stays outside the widget. */
    enum class SourceWidgetDecorationKind {
        Error,
        Warning,
        Information
    };

    /** @brief Bounded external decoration at an exact document range. */
    struct SourceWidgetDecoration final {
        std::size_t begin{};
        std::size_t end{};
        SourceWidgetDecorationKind kind{SourceWidgetDecorationKind::Information};
        std::string description;
    };

    /** @brief Frame-local logical extent and host focus policy, independent of native handles. */
    struct SourceWidgetFrame final {
        float width{};
        float height{};
        float dpiScale{1.0F};
        bool requestFocus{};
        bool inputEnabled{true};
        const Input::InputBindingProfile *keymap{}; /**< Borrowed only for this synchronous frame. */
        float fontSizePx{};                         /**< Logical code font size; zero inherits the current theme. */
        bool skipKeyboard{};                        /**< A host registry action already consumed this frame's text/navigation key. */
        const CodeEditorSettings *preferences{};    /**< Borrowed immutable settings for this frame. */
        std::string_view fontFamily;                /**< Host atlas family identity; unavailable families use bundled fallback. */
    };

    /** @brief Editor-thread RAII presentation mirror; never reads or writes files or owns a document/language service.
     * @details Each instance owns its own interaction state. Publish the authoritative snapshot before every Draw,
     * including after rejected edits. Retains no queued edits across frames. Destruction needs no GUI context.
     */
    class SourceEditorWidget final {
    public:
        /** @brief Creates a view mirror with a host-issued, session-unique nonzero identity.
         * @param viewIdentity Never reused within the document owner's project session, including after close/reopen.
         */
        explicit SourceEditorWidget(SourceEditingViewId viewIdentity);
        ~SourceEditorWidget();
        SourceEditorWidget(const SourceEditorWidget &) = delete;
        SourceEditorWidget &operator=(const SourceEditorWidget &) = delete;
        /** @brief Reconciles a document publication; rejection/external changes reset obsolete interaction caches.
         * @param snapshot Authoritative immutable lease; an inert lease detaches the widget.
         * @pre An initialized GUI context with a populated font atlas exists; its first frame may start later.
         */
        void Publish(const SourceDocumentSnapshot &snapshot);
        /** @brief Draws inside the current GUI window and emits at most one revision-fenced operation.
         * @param frame Host extent, scale and focus permission. @param fonts Optional borrowed host atlas faces.
         * @return Owned edit intent or no text change.
         */
        [[nodiscard]] std::optional<SourceEditingCommand> Draw(const SourceWidgetFrame &frame, const Theme::Fonts *fonts = nullptr);
        /** @brief Projects validated lexical spans for this exact authoritative publication.
         * @param revision Current source revision. @param syntax Original document-byte lexical spans.
         * @return False without replacement for stale, invalid or pending-edit inputs.
         */
        [[nodiscard]] bool Highlight(std::uint64_t revision, const SourceSyntax &syntax);
        /** @brief Checks whether the unchanged current mirror already has this publication's lexical projection.
         * @param revision Authoritative source revision. @return True only while both publication and mirror remain unchanged.
         */
        [[nodiscard]] bool HasHighlight(std::uint64_t revision) const noexcept;
        /** @brief Returns exact document-byte selection. @return Empty selection if detached. */
        [[nodiscard]] SourceWidgetSelection Selection() const;
        /** @brief Reads a nonempty selected range only from the unchanged mirror of this exact current source. */
        [[nodiscard]] std::optional<SourceContextRange> ReadSelection(const SourceDocumentSnapshot &snapshot) const;
        /** @brief Captures this view's current presentation state for semantic editing/search commands.
         * @return Exact document byte offsets, scroll and host-issued view identity.
         */
        [[nodiscard]] SourceEditingView View() const;
        /** @brief Returns the host-issued presentation identity without inspecting source bytes. @return Session-unique view ID. */
        [[nodiscard]] SourceEditingViewId Identity() const noexcept;
        /** @brief Reports current-frame keyboard/text ownership, including no-op input on a newly focused view.
         * @return True only when the actual enabled surface owns this frame's input.
         */
        [[nodiscard]] bool OwnsInput() const noexcept;
        /** @brief Selects a validated document range. @param selection UTF-8/BOM/newline-aligned boundaries.
         * @return False without mutation for an invalid range or a detached widget.
         */
        [[nodiscard]] bool Select(SourceWidgetSelection selection);
        /** @brief Applies a history view result only to this presentation instance and exact document publication.
         * @param publication Authoritative history result with originating view metadata. @return True only when consumed by this view.
         */
        [[nodiscard]] bool Restore(const SourceEditingPublication &publication);
        /** @brief Sets a bounded view-local font zoom without changing document bytes or the Settings base size.
         * @param steps Pixel steps relative to the configured code font; zero resets zoom.
         */
        void SetFontZoom(int steps);
        /** @brief Returns view-local font zoom. @return Signed logical pixel steps. */
        [[nodiscard]] int FontZoom() const noexcept;

        /** @brief Scrolls this instance through the same path as a mouse wheel. @param lines Signed logical display-line delta; positive
         * scrolls down. */
        void Scroll(float lines);
        /** @brief Validates a complete external decoration projection before replacing it for the exact current revision.
         * @param revision Published document revision. @param decorations At most 4096 valid document ranges.
         * @return False without mutation for stale, invalid or oversized input.
         */
        [[nodiscard]] bool Decorate(std::uint64_t revision, std::span<const SourceWidgetDecoration> decorations);

        /** @brief Presents one exact proposal overlay without modifying the editing mirror or selection. */
        [[nodiscard]] bool PresentReview(const SourceReviewOverlay &overlay);
        /** @brief Removes only the review projection, preserving ordinary diagnostics. */
        void ClearReview();
        /** @brief Shows a conflict for a selected review that no longer matches the source publication. */
        void ShowReviewConflict();
        /** @brief Reads the active review state against the current document publication. */
        [[nodiscard]] SourceReviewStatus ReviewStatus() const noexcept;
        /** @brief Borrows the file operation for the exact current review. @return Null for stale or text-only reviews. */
        [[nodiscard]] const SourceReviewStructuralChange *ReviewStructure() const noexcept;

        /** @brief Identifies the selected review presentation for controls that can receive queued input. */
        [[nodiscard]] std::uint64_t ReviewPresentationRevision() const noexcept {
            return reviewPresentationRevision_;
        }

        /** @brief Whether the displayed review has source text locations for caret navigation. */
        [[nodiscard]] bool HasReviewLocations() const noexcept;
        /** @brief Selects and reveals the previous or next review location, wrapping around the file. */
        [[nodiscard]] bool NavigateReview(bool forward);

        /** @brief Borrows the last navigated location's bounded excerpt while the exact review remains current. */
        [[nodiscard]] std::string_view ReviewReadout() const noexcept;
        /** @brief Releases the navigated excerpt when the review toolbar no longer owns focus. */
        void ClearReviewReadout() noexcept;

    private:
        struct Storage;
        std::unique_ptr<Storage> storage_;
        std::uint64_t reviewPresentationRevision_{};
    };
}  // namespace Horo::Editor
