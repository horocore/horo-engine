#pragma once

/** @file SaveLoadManagerModalFactory.h
 * @brief Presents one Play activation's Save / Load Manager through the editor modal host.
 */
#include "Horo/Editor/EditorModalHost.h"

#include <memory>

namespace Horo::Editor {
    struct EditorGuiContext;
    struct EditorPlayRuntimeBinding;

    /** @brief Creates a presentation for the supplied revocable Play binding.
     * @param context Borrowed GUI services that outlive the modal.
     * @param binding The active owner-lane binding. Expiry or revocation makes the workflow unavailable.
     * @return An unopened modal owned by the caller until it is transferred to the modal host.
     */
    [[nodiscard]] std::unique_ptr<EditorModal> MakeSaveLoadManagerModal(const EditorGuiContext &context,
                                                                        std::weak_ptr<EditorPlayRuntimeBinding> binding);
}  // namespace Horo::Editor
