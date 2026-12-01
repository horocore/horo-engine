#pragma once

#include <memory>

namespace Horo::Editor {
    struct EditorGuiContext;
    class EditorModal;
    class EditorServiceRegistry;

    /** @brief Creates XR Setup with the exact application setup port, or the unavailable presentation when absent.
     * @param context Borrowed GUI services and rendering context.
     * @param services Application-owned registry that may provide the setup port.
     * @return Owned modal ready for normal shell admission.
     */
    [[nodiscard]] std::unique_ptr<EditorModal> CreateGuiScreenHostXrSetupModal(const EditorGuiContext &context,
                                                                               const EditorServiceRegistry &services);
}  // namespace Horo::Editor
