#include "helpers/editor_ui/ComponentImGuiFixture.h"
#include "editor/renderer/EditorUiTextures.h"
#include "editor/screens/workspace/assets/browser/ContentBrowserProjection.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserCards.h"

#include <catch2/catch_test_macros.hpp>

namespace Horo::Editor {
    namespace {
        /** @brief Records preview uploads and retirement without a GUI renderer or graphics device. */
        struct TestTextures final : IEditorUiTextures {
            /** @copydoc IEditorUiTextures::CreateTexture */
            Result<std::uintptr_t> CreateTexture(const EditorRgba8ImageView &image) override {
                REQUIRE(image.IsValid());
                return Result<std::uintptr_t>::Success(++uploaded);
            }

            /** @copydoc IEditorUiTextures::DestroyTexture */
            void DestroyTexture(const std::uintptr_t textureId) noexcept override {
                lastRetired = textureId;
                ++retired;
            }

            std::uintptr_t uploaded{};
            std::uintptr_t lastRetired{};
            unsigned retired{};
        };
    }  // namespace

    TEST_CASE("Asset cards reuse, replace, and retire textures through the UI texture capability", "[unit][editor][assets][headless]") {
        Tests::ImGuiTestContext imgui{{400.0F, 300.0F}};
        TestTextures textures;
        AssetBrowserCardRenderer cards;
        cards.Attach(&textures);
        ContentBrowserEntry entry{.absolutePath = "/assets/image.png",
                                  .displayName = "Image",
                                  .previewImage = {.width = 1, .height = 1, .pixels = {255, 0, 0, 255}}};
        const auto draw = [&] {
            ImGui::SetNextWindowSize({300.0F, 240.0F}, ImGuiCond_Always);
            ImGui::Begin("Asset Card");
            const auto origin = ImGui::GetCursorScreenPos();
            cards.Draw({.drawList = ImGui::GetWindowDrawList(),
                        .font = imgui.fonts.sans,
                        .iconFont = imgui.fonts.icon,
                        .fontSize = Theme::TextPx::Label(),
                        .cardMin = origin,
                        .cardWidth = 128.0F,
                        .cardHeight = 120.0F,
                        .previewWidth = 128.0F,
                        .previewHeight = 62.0F,
                        .secondaryText = "Image"},
                       entry);
            ImGui::Dummy({128.0F, 120.0F});
            ImGui::End();
        };

        Tests::RenderImGuiFrame(draw);
        Tests::RenderImGuiFrame(draw);
        REQUIRE(textures.uploaded == 1);
        CHECK(textures.retired == 0);

        entry.previewImage.pixels[0] = 100;
        Tests::RenderImGuiFrame(draw);
        REQUIRE(textures.uploaded == 2);
        REQUIRE(textures.retired == 1);
        CHECK(textures.lastRetired == 1);

        cards.RetainVisible({}, {});
        CHECK(textures.retired == 2);
        CHECK(textures.lastRetired == 2);
        cards.Detach();
        CHECK(textures.retired == 2);
    }
}  // namespace Horo::Editor
