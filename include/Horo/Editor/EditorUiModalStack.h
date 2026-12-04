#pragma once

/** @file EditorUiModalStack.h @brief Responsive form layout inside a modal shell. */

#include "Horo/Editor/EditorUiModal.h"
#include "Horo/Editor/EditorUiStack.h"

namespace Horo::Editor::Ui {
    /**
     * @brief Draws an ordered, scrollable stack in the space reserved for the modal body.
     * @param modal Active shell. Call immediately after constructing it and before drawing its footer.
     * @param props Stack appearance and width policy. The shell supplies the viewport height.
     * @param items Callable draw functions, in visual order.
     */
    template <typename... Items>
    void ModalBodyStack(const ScopedModalShell &modal, VerticalStackProps props, const Items &...items) {
        if (!modal.IsOpen() || modal.BodyHeight() <= 0.0F)
            return;

        props.viewportHeight = modal.BodyHeight();
        VerticalStack(props, items...);
    }
}  // namespace Horo::Editor::Ui
