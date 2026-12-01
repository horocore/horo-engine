#pragma once

#include "AssetBrowserLabels.h"
#include "Horo/Editor/Localization/LocalizedGui.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserCards.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserInteractionSession.h"

struct ImVec2;

namespace Horo::Editor {
    struct EditorGuiContext;
    struct EditorWorkspaceViewCommandData;
    struct EditorWorkspaceViewModel;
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

        /** @brief Draws the complete Assets tab content. */
        void Draw(const ImVec2 &contentOrigin, float contentWidth, const EditorWorkspaceViewModel &viewModel,
                  EditorWorkspaceViewCommandData &command, const EditorGuiContext &context);

    private:
        AssetBrowserInteractionSession m_interactionSession;
        AssetBrowserCardRenderer m_cardRenderer;
    };
}  // namespace Horo::Editor
