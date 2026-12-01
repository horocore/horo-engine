#pragma once

#include "AssetBrowserCommand.h"
#include "AssetBrowserLabels.h"
#include "Horo/Editor/Localization/LocalizedGui.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserCards.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserInteractionSession.h"

struct ImVec2;

namespace Horo::Editor {
    struct AssetBrowserDialogsView;
    struct AssetBrowserView;
    struct EditorGuiContext;
    class IEditorUiTextures;

    /** @brief Owns and draws the Assets story hosted by the global dock. */
    class AssetBrowserPane : public LocalizedGui {
    public:
        /** @brief Creates a pane with its required localization scope. */
        AssetBrowserPane() : LocalizedGui(AssetBrowserText) {}

        /** @brief Binds renderer services required by generated previews. */
        void Attach(IEditorUiTextures *textures) noexcept;

        /** @brief Releases every renderer-owned preview texture. */
        void Detach() noexcept;
        /** @brief Selects a canonical path and clears filters that might hide the result. */
        void Reveal(std::string_view absolutePath);

        /** @brief Draws the complete Assets tab content and emits requests in interaction order.
         * @param contentOrigin Top-left screen position of the pane.
         * @param contentWidth Available width of the pane.
         * @param view Borrowed directory, navigation and creation availability for the grid and toolbar.
         * @param dialogs Borrowed authoring choices for the creation dialogs.
         * @param emit Synchronous workspace request sink.
         * @param context Borrowed GUI services for the current frame.
         * @param textInputOwned Set when a dialog owns keyboard input. Earlier ownership is retained. */
        void Draw(const ImVec2 &contentOrigin, float contentWidth, const AssetBrowserView &view, const AssetBrowserDialogsView &dialogs,
                  const AssetBrowserCommandSink &emit, const EditorGuiContext &context, bool &textInputOwned);

    private:
        AssetBrowserInteractionSession m_interactionSession;
        AssetBrowserCardRenderer m_cardRenderer;
    };
}  // namespace Horo::Editor
