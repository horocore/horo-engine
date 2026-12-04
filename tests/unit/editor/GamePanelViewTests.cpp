#include "Horo/Editor/Localization/LocalizationService.h"
#include "editor/screens/workspace/panels/game/GamePanelView.h"
#include "editor_ui/HeadlessImGuiFixture.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <filesystem>
#include <optional>

namespace Horo::Editor::Tests {
    namespace {
        /** @brief Records extent requests and readiness checks without a renderer or a Play runtime. */
        struct ViewportProbe final : GamePanelViewport {
            GamePanelImage image{.textureId = 0xfe01, .u0 = 0.25F, .v0 = 0.75F, .u1 = 0.875F, .v1 = 0.125F};
            GameViewportPixelExtent extent;
            bool ready{};
            mutable unsigned readinessChecks{};

            GamePanelImage RequestImage(const GameViewportPixelExtent pixels) noexcept override {
                extent = pixels;
                return image;
            }

            bool IsReady() const noexcept override {
                ++readinessChecks;
                return ready;
            }
        };

        /** @brief Reads the actual textured quad coordinates from the submitted ImGui command. */
        std::optional<std::array<ImVec2, 2>> FindImageUvs(const std::uintptr_t textureId) {
            const auto *drawData = ImGui::GetDrawData();
            REQUIRE(drawData);
            for (const auto *list : drawData->CmdLists)
                for (const auto &command : list->CmdBuffer) {
                    if (command.ElemCount == 0 || static_cast<std::uintptr_t>(command.GetTexID()) != textureId)
                        continue;
                    REQUIRE(command.ElemCount == 6);
                    return std::array{list->VtxBuffer[command.VtxOffset + list->IdxBuffer[command.IdxOffset]].uv,
                                      list->VtxBuffer[command.VtxOffset + list->IdxBuffer[command.IdxOffset + 2]].uv};
                }
            return std::nullopt;
        }
    }  // namespace

    TEST_CASE("Game view draws an admitted logical mirror and requests the remaining framebuffer area", "[unit][editor][game][xr]") {
        HeadlessEditorGuiFixture gui;
        LocalizationService localization{LocaleTag{"en-US"}};
        REQUIRE(localization.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor/en-US.json"));
        REQUIRE(localization.Prepare(LocaleTag{"en-US"}));
        REQUIRE(localization.ActivatePrepared());
        ImGui::GetIO().DisplayFramebufferScale = {1.5F, 2.0F};

        GameAgentInspection inspection;
        ViewportProbe viewport;
        GamePanelFrame frame{.state = EditorPlayState::Playing, .source = EditorPlayViewSource::SelectedXr};
        constexpr ImVec2 windowSize{180, 220};
        const auto draw = [&](GamePanelViewport *binding) {
            gui.BeginFrame();
            ImGui::SetNextWindowPos({0, 0});
            ImGui::SetNextWindowSize({230, 270});
            ImGui::Begin("Game presentation test", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
            static_cast<void>(DrawGamePanel(windowSize, frame, binding, inspection, {localization, gui.Fonts()}));
            ImGui::End();
            gui.EndFrame();
            return FindImageUvs(viewport.image.textureId);
        };

        static_cast<void>(draw(&viewport));
        const auto xrUvs = draw(&viewport);
        REQUIRE(xrUvs);
        CHECK((*xrUvs)[0].x == viewport.image.u0);
        CHECK((*xrUvs)[0].y == viewport.image.v0);
        CHECK((*xrUvs)[1].x == viewport.image.u1);
        CHECK((*xrUvs)[1].y == viewport.image.v1);
        CHECK(viewport.extent.width == 270);
        CHECK(viewport.extent.height > 0);
        CHECK(viewport.extent.height < 440);
        CHECK(viewport.readinessChecks == 0);

        frame.source = EditorPlayViewSource::Simulator;
        viewport.ready = true;
        CHECK_FALSE(draw(&viewport));
        CHECK(viewport.readinessChecks == 0);
        frame.simulatorAvailable = true;
        CHECK(draw(&viewport));
        CHECK(viewport.readinessChecks == 1);

        frame.source = EditorPlayViewSource::AuthoredCamera;
        viewport.ready = false;
        CHECK_FALSE(draw(&viewport));
        CHECK(viewport.readinessChecks == 2);
        viewport.ready = true;
        CHECK(draw(&viewport));
        CHECK(viewport.readinessChecks == 3);

        frame.state = EditorPlayState::Stopping;
        frame.source = EditorPlayViewSource::SelectedXr;
        CHECK_FALSE(draw(&viewport));
        CHECK(viewport.readinessChecks == 3);
        frame.state = EditorPlayState::Paused;
        CHECK_FALSE(draw(nullptr));
    }
}  // namespace Horo::Editor::Tests
