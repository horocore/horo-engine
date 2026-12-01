#include "Horo/Foundation/ErrorCode.h"
#include "editor/screens/workspace/assets/AssetSceneDrop.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/AssetBrowserView.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserCards.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserGrid.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserInteractionSession.h"
#include "helpers/editor_ui/HeadlessEditorGuiFixture.h"

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <string>

namespace Horo::Editor {
    TEST_CASE("Asset Browser draws its focused directory view and retains selection across widths", "[unit][editor][assets][headless]") {
        Tests::EditorGuiContextFixture gui;
        const auto root = std::filesystem::temp_directory_path() / "assets";
        const std::string source = (root / "example.horoasset").string();
        ContentBrowserDirectory directory{.absoluteRootPath = root.string(),
                                          .absoluteCurrentPath = root.string(),
                                          .entries = {{.kind = ContentBrowserEntryKind::Asset,
                                                       .absolutePath = source,
                                                       .displayName = "Example asset"}},
                                          .readable = true,
                                          .loadState = ContentBrowserLoadState::Ready};
        const ContentBrowserClipboardState clipboard{};
        const AssetSceneDropFence fence{};
        const ErrorCodeDescriptor migration{};
        const AssetBrowserView view{.directory = directory, .clipboard = clipboard, .dropFence = fence, .migrationRequired = migration};
        AssetBrowserInteractionSession interaction;
        AssetBrowserCardRenderer cards;
        interaction.State().browse.Select(source);
        unsigned commandCount{};
        const AssetBrowserCommandSink emit = [&](AssetBrowserCommand) {
            ++commandCount;
        };

        for (const float width : {600.0F, 260.0F}) {
            gui.imgui.BeginFrame();
            ImGui::SetNextWindowPos({0.0F, 0.0F});
            ImGui::SetNextWindowSize({width + 20.0F, 270.0F});
            ImGui::Begin("Asset Browser", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
            const int start = ImGui::GetWindowDrawList()->VtxBuffer.Size;
            DrawAssetBrowserGrid(ImGui::GetCursorScreenPos(), width, view, emit, gui.context, interaction, cards);
            CHECK(ImGui::GetWindowDrawList()->VtxBuffer.Size > start);
            ImGui::End();
            gui.imgui.EndFrame();
            CHECK(interaction.State().browse.SelectedPath() == source);
        }
        CHECK(commandCount == 0);
    }
}  // namespace Horo::Editor
