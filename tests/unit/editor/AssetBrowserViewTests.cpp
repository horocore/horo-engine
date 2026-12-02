#include "Horo/Foundation/ErrorCode.h"
#include "editor/renderer/EditorUiTextures.h"
#include "editor/screens/workspace/assets/AssetSceneDropFence.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/AssetBrowserPane.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/AssetBrowserPaneLayout.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/AssetBrowserView.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/commands/AssetBrowserDialogs.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserCards.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserGrid.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserInteractionSession.h"
#include "helpers/editor_ui/HeadlessEditorGuiFixture.h"

#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace Horo::Editor {
    struct AssetSceneDragPayload;

    namespace {
        template <typename T>
        concept CompleteType = requires { sizeof(T); };

        static_assert(!CompleteType<AssetSceneDragPayload>);

        /** @brief Records texture ownership through the pane's offscreen lifecycle. */
        struct AssetBrowserTestTextures final : IEditorUiTextures {
            /** @copydoc IEditorUiTextures::CreateTexture */
            Result<std::uintptr_t> CreateTexture(const EditorRgba8ImageView &image) override {
                CHECK(image.IsValid());
                return Result<std::uintptr_t>::Success(++uploaded);
            }

            /** @copydoc IEditorUiTextures::DestroyTexture */
            void DestroyTexture(const std::uintptr_t textureId) noexcept override {
                retired = textureId;
            }

            std::uintptr_t uploaded{};
            std::uintptr_t retired{};
        };
    }  // namespace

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

    TEST_CASE("Asset Browser pane forwards toolbar requests and detaches its textures", "[unit][editor][assets][headless]") {
        Tests::EditorGuiContextFixture gui;
        const auto root = std::filesystem::temp_directory_path() / "assets";
        const std::string source = (root / "preview.png").string();
        const ContentBrowserDirectory directory{.absoluteRootPath = root.string(),
                                                .absoluteCurrentPath = root.string(),
                                                .entries = {{.kind = ContentBrowserEntryKind::Asset,
                                                             .absolutePath = source,
                                                             .displayName = "Preview",
                                                             .previewImage = {.width = 1, .height = 1, .pixels = {255, 0, 0, 255}}}},
                                                .readable = true,
                                                .loadState = ContentBrowserLoadState::Ready};
        const ContentBrowserClipboardState clipboard{};
        const AssetSceneDropFence fence{};
        const ErrorCodeDescriptor migration{};
        const AssetBrowserView view{.directory = directory,
                                    .clipboard = clipboard,
                                    .dropFence = fence,
                                    .migrationRequired = migration,
                                    .canNavigateBack = true};
        const AssetBrowserDialogsView dialogs{.currentDirectory = directory.absoluteCurrentPath};
        std::vector<AssetBrowserCommand> commands;
        const AssetBrowserCommandSink emit = [&](AssetBrowserCommand command) {
            commands.push_back(std::move(command));
        };

        AssetBrowserTestTextures textures;
        AssetBrowserPane pane;
        pane.Attach(&textures);
        bool textInputOwned = true;
        constexpr ImVec2 origin{24.0F, 24.0F};
        const auto draw = [&] {
            gui.imgui.BeginFrame();
            ImGui::SetNextWindowPos({0.0F, 0.0F});
            ImGui::SetNextWindowSize({620.0F, 270.0F});
            ImGui::Begin("Asset Browser", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
            pane.Draw(origin, 560.0F, view, dialogs, emit, gui.context, textInputOwned);
            ImGui::End();
            gui.imgui.EndFrame();
        };
        draw();
        CHECK(commands.empty());
        ImGuiIO &io = ImGui::GetIO();
        io.AddMousePosEvent(origin.x + AssetBrowserLayout::ToolbarPaddingX + AssetBrowserLayout::ToolbarControlHeight * 0.5F,
                            origin.y + AssetBrowserLayout::ToolbarHeight * 0.5F);
        draw();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        draw();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        draw();
        REQUIRE(commands.size() == 1);
        REQUIRE(std::holds_alternative<AssetBrowserAction>(commands.front()));
        CHECK(std::get<AssetBrowserAction>(commands.front()) == AssetBrowserAction::Back);
        CHECK(textInputOwned);
        REQUIRE(textures.uploaded == 1);
        CHECK(textures.retired == 0);

        pane.Detach();
        CHECK(textures.retired == textures.uploaded);
        draw();
        CHECK(textures.uploaded == 1);
    }
}  // namespace Horo::Editor
