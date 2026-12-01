#include "GuiScreenHostXrSetup.h"

#include "../modals/xr_setup/XrSetupModal.h"
#include "Horo/Editor/EditorServiceRegistry.h"

namespace Horo::Editor {
    /** @copydoc CreateGuiScreenHostXrSetupModal */
    std::unique_ptr<EditorModal> CreateGuiScreenHostXrSetupModal(const EditorGuiContext &context, const EditorServiceRegistry &services) {
        return std::make_unique<XrSetupModal>(context, services.TryGet<IEditorXrSetup>());
    }
}  // namespace Horo::Editor
