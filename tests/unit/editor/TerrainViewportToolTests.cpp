#include "../../helpers/editor_ui/HeadlessEditorGuiFixture.h"
#include "Horo/Editor/ProjectMutation.h"
#include "OwnedTestDirectory.h"
#include "TerrainWorkspaceTestAsset.h"
#include "editor/screens/workspace/terrain/viewport/TerrainViewportProjection.h"
#include "editor/screens/workspace/terrain/viewport/TerrainViewportTool.h"

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <imgui_internal.h>
#include <memory>
#include <optional>
#include <utility>

using namespace Horo;
using namespace Horo::Editor;

namespace {
    /** @brief Open and frame an actual terrain document without a running Scene or workspace controller. */
    struct TerrainPreviewProject final {
        Horo::Tests::OwnedTestDirectory directory{"terrain viewport İstanbul"};
        NativeDurableFileSystem files;
        ProjectMutationCoordinator mutations{files};
        DocumentIdentityRegistry identities;
        EditorViewportCamera camera;
        std::shared_ptr<TerrainDocumentHost> document;

        TerrainPreviewProject() {
            const auto path = Editor::Tests::WriteTerrainWorkspaceAsset(directory.Path(), files, TerrainRawImporterContribution());
            const auto source = SourceDocumentId::Parse(Editor::Tests::TerrainWorkspaceAssetPath);
            REQUIRE(source.HasValue());
            const auto identity = identities.Open({DocumentKind::Asset, source.Value()});
            REQUIRE(identity.HasValue());
            const auto workspace = Assets::AssetId::Parse("00000000-0000-0000-0000-000000000002").Value();
            auto opened = TerrainDocumentHost::Open(directory.Path(), path, Editor::Tests::TerrainWorkspaceAssetId(),
                                                    identity.Value().identity, workspace, mutations);
            REQUIRE(opened.HasValue());
            document = std::move(opened).Value();
            REQUIRE(document->BorrowSource() != nullptr);
            REQUIRE(FrameTerrainPreview(camera, *document->BorrowSource()).HasValue());
        }
    };
}  // namespace

TEST_CASE("Actual terrain overlay emits detached release commands and cancels camera replacement", "[terrain][gui]") {
    TerrainPreviewProject project;
    Editor::Tests::EditorGuiContextFixture gui;
    TerrainViewportTool tool;
    auto camera = project.camera;
    const auto held = project.document;
    std::optional<TerrainToolCommand> command;
    auto frame = [&](bool down, bool eligible = true, float width = 640) {
        auto &io = ImGui::GetIO();
        io.AddMousePosEvent(320, 300);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, down);
        gui.imgui.BeginFrame();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({800, 700});
        ImGui::Begin("Terrain##test", nullptr, ImGuiWindowFlags_NoDecoration);
        command.reset();
        static_cast<void>(
            tool.Draw({*ImGui::GetWindowDrawList(), {0, 0}, {width, 600}, camera, Math::ClipDepthRange::ZeroToOne, {}, *held, eligible},
                      command, gui.context));
        ImGui::End();
        gui.imgui.EndFrame();
    };
    frame(false);
    frame(true);
    REQUIRE_FALSE(command.has_value());
    REQUIRE_FALSE(held->View().dirty);
    frame(false);
    REQUIRE(command.has_value());
    REQUIRE(command->action == TerrainToolAction::Stroke);
    REQUIRE(command->stampCount > 0);
    REQUIRE_FALSE(held->View().dirty);
    frame(true);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    frame(false);
    REQUIRE_FALSE(command.has_value());
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
    frame(false);
    frame(true);
    ImGui::GetIO().AddFocusEvent(false);
    frame(false);
    REQUIRE_FALSE(command.has_value());
    REQUIRE_FALSE(held->View().dirty);
    ImGui::GetIO().AddFocusEvent(true);
    frame(false);
    frame(true);
    camera.position.x += 1;
    frame(false);
    REQUIRE_FALSE(command.has_value());
    frame(true);
    frame(false, false);
    REQUIRE_FALSE(command.has_value());
    frame(true);
    frame(false, true, 300);
    REQUIRE_FALSE(command.has_value());
    frame(true);
    REQUIRE(held->Close().HasValue());
    frame(false);
    REQUIRE_FALSE(command.has_value());
}

TEST_CASE("Terrain controls render localized narrow popups at normal and enlarged UI scale", "[terrain][gui][localization]") {
    TerrainPreviewProject project;
    Editor::Tests::EditorGuiContextFixture gui;
    TerrainViewportTool tool;

    struct ResetScale final {
        ~ResetScale() {
            Theme::SetUiScalePercent(100);
        }
    } reset;

    const auto catalogRoot = std::filesystem::path{PROJECT_SOURCE_DIR} / "assets/localization/editor";
    REQUIRE(gui.localization.LoadCatalogFile(catalogRoot / "en-US.json"));
    REQUIRE(gui.localization.LoadCatalogFile(catalogRoot / "tr-TR.json"));
    const char *locale = "en-US";
    int scale = 100;
    SECTION("English") {}
    SECTION("Turkish narrow") {
        locale = "tr-TR";
    }
    SECTION("Turkish enlarged") {
        locale = "tr-TR";
        scale = 200;
    }
    REQUIRE(gui.localization.Prepare(LocaleTag{locale}));
    REQUIRE(gui.localization.ActivatePrepared());
    REQUIRE(gui.localization.Get("editor", "terrain.tools.instructions").size() > 100);
    Theme::SetUiScalePercent(scale);
    gui.imgui.BeginFrame();
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize({320, 700});
    ImGui::Begin("Terrain controls##localized", nullptr, ImGuiWindowFlags_NoDecoration);
    ImGui::OpenPopup("##terrain_tools");
    std::optional<TerrainToolCommand> command;
    static_cast<void>(tool.Draw({*ImGui::GetWindowDrawList(),
                                 {0, 0},
                                 {300, 600},
                                 project.camera,
                                 Math::ClipDepthRange::ZeroToOne,
                                 {},
                                 *project.document,
                                 true},
                                command, gui.context));
    REQUIRE_FALSE(command.has_value());
    REQUIRE(ImGui::IsPopupOpen("##terrain_tools"));
    REQUIRE_FALSE(ImGui::GetCurrentContext()->OpenPopupStack.empty());
    const auto *popup = ImGui::GetCurrentContext()->OpenPopupStack.back().Window;
    REQUIRE(popup != nullptr);
    REQUIRE(popup->Size.x <= 284.1F);
    REQUIRE(popup->Size.y <= 584.1F);
    ImGui::End();
    gui.imgui.EndFrame();
    REQUIRE(ImGui::GetDrawData()->TotalVtxCount > 0);
    REQUIRE_FALSE(project.document->View().dirty);
}
