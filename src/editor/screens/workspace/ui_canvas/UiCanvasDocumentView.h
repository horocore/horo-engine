#pragma once

#include "Horo/Editor/UiCanvasEditTypes.h"
#include "Horo/Runtime/Ui/UiStyle.h"
#include "editor/ui/UiCanvasPreviewTypes.h"

#include <imgui.h>
#include <memory>
#include <optional>

namespace Horo::Editor {
    struct EditorGuiContext;
    struct UiCanvasWorkspaceAction;
    struct UiCanvasWorkspaceDocument;

    /** @brief Value-owned Canvas widget adapter; canonical documents and async actions remain with their existing owners. */
    class UiCanvasDocumentView final {
    public:
        /** @brief Borrow the workspace context and own the existing inspector widget for this view lifetime. */
        explicit UiCanvasDocumentView(const EditorGuiContext &context);
        ~UiCanvasDocumentView();

        /** @brief Draw the active immutable Canvas projection and emit one typed intent.
         * @param document Borrowed active projection, or null when the Canvas is inactive.
         * @param output Action selected during the current draw.
         * @return True when the active document belongs to the Canvas view.
         */
        bool Draw(const UiCanvasWorkspaceDocument *document, UiCanvasWorkspaceAction &output) const;
        /** @brief Retains the selected action until the workspace completes this draw.
         * @param action Owned action with the evidence captured when the gesture was selected.
         */
        void StageWorkspaceAction(UiCanvasWorkspaceAction &&action) const;
        /** @brief Moves the staged action into the caller's synchronous command scope.
         * @return The selected action or an empty action if the draw emitted none.
         */
        [[nodiscard]] UiCanvasWorkspaceAction TakeWorkspaceAction();
        /** @brief Revoke only the held pointer gesture when input admission is cancelled. */
        void CancelGesture() const noexcept;
        /** @brief Clear source-bound widget drafts and gesture state when the source session leaves. */
        void Reset() const noexcept;

    private:
        struct Gesture final {
            DocumentInstanceId document;
            UiCanvasDocumentStateId state;
            Runtime::Ui::UiElementId element;
            std::uint64_t selectionRevision{};
            ImVec2 start;
            ImVec2 viewportExtent;
            ImVec2 origin;
            float scale{};
            UiCanvasPreviewState presentation;
            bool pan{};
        };

        const EditorGuiContext &m_context;
        struct PresentationState;
        std::unique_ptr<PresentationState> m_presentation;
        mutable std::optional<Gesture> m_gesture;

        /** @brief Emits preview gestures and returns an inline override only for an explicit diagnostic click. */
        Runtime::Ui::UiStylePropertyId DrawPreview(const UiCanvasWorkspaceDocument &document, UiCanvasWorkspaceAction &output) const;
        /** @brief Begin an exact source/selection-fenced gesture or emit a bounded guide/selection intent. */
        void HandlePress(const UiCanvasWorkspaceDocument &document, ImVec2 viewportExtent, ImVec2 origin, float scale, bool changed,
                         UiCanvasWorkspaceAction &output) const;
        /** @brief Finish at captured scale, preserving source and selection publication fences. */
        void FinishGesture(const UiCanvasWorkspaceDocument &document, UiCanvasWorkspaceAction &output) const;
    };
}  // namespace Horo::Editor
