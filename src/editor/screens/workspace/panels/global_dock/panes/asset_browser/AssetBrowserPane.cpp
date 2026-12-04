#include "AssetBrowserPane.h"

#include "commands/AssetBrowserDialogs.h"
#include "grid/AssetBrowserGrid.h"

namespace Horo::Editor {
    /** @copydoc AssetBrowserPane::Attach */
    void AssetBrowserPane::Attach(IEditorUiTextures *textures) noexcept {
        m_cardRenderer.Attach(textures);
    }

    /** @copydoc AssetBrowserPane::Detach */
    void AssetBrowserPane::Detach() noexcept {
        m_cardRenderer.Detach();
    }

    /** @copydoc AssetBrowserPane::Reveal */
    void AssetBrowserPane::Reveal(const std::string_view absolutePath) {
        m_interactionSession.State().browse.RevealSelection(absolutePath);
    }

    /** @copydoc AssetBrowserPane::Draw */
    void AssetBrowserPane::Draw(const ImVec2 &contentOrigin, const float contentWidth, const AssetBrowserView &view,
                                const AssetBrowserDialogsView &dialogs, const AssetBrowserCommandSink &emit,
                                const EditorGuiContext &context, bool &textInputOwned) {
        DrawAssetBrowserGrid(contentOrigin, contentWidth, view, emit, context, m_interactionSession, m_cardRenderer);
        DrawAssetBrowserDialogs(m_interactionSession.State(), dialogs, emit, context, textInputOwned);
    }
}  // namespace Horo::Editor
