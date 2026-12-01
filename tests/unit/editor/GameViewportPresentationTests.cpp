#include "editor/screens/workspace/panels/game/GameViewportPresentation.h"

#include <catch2/catch_test_macros.hpp>
#include <limits>

using namespace Horo::Editor;

TEST_CASE("Game viewport draws only active Play with a renderer and texture", "[editor][viewport]") {
    GameViewportFrame frame{.state = EditorPlayState::Playing, .hasRenderer = true, .hasTexture = true};
    CHECK(ResolveGameViewportImage(frame) == GameViewportImageRoute::NeedsReadyRenderer);
    frame.state = EditorPlayState::Paused;
    CHECK(ResolveGameViewportImage(frame) == GameViewportImageRoute::NeedsReadyRenderer);
    frame.hasRenderer = false;
    CHECK(ResolveGameViewportImage(frame) == GameViewportImageRoute::Hidden);
    frame.hasRenderer = true;
    frame.hasTexture = false;
    CHECK(ResolveGameViewportImage(frame) == GameViewportImageRoute::Hidden);
    frame.hasTexture = true;
    frame.state = EditorPlayState::Starting;
    CHECK(ResolveGameViewportImage(frame) == GameViewportImageRoute::Hidden);
}

TEST_CASE("Game viewport distinguishes explicit XR and simulator admission", "[editor][viewport][xr]") {
    GameViewportFrame frame{.state = EditorPlayState::Playing,
                            .source = EditorPlayViewSource::SelectedXr,
                            .hasRenderer = true,
                            .hasTexture = true};
    CHECK(ResolveGameViewportImage(frame) == GameViewportImageRoute::SelectedXr);
    CHECK(GameViewportPlaceholder(frame.source) == "idle");
    frame.source = EditorPlayViewSource::Simulator;
    CHECK(ResolveGameViewportImage(frame) == GameViewportImageRoute::Hidden);
    CHECK(GameViewportPlaceholder(frame.source) == "simulator_unavailable");
    frame.simulatorAvailable = true;
    CHECK(ResolveGameViewportImage(frame) == GameViewportImageRoute::NeedsReadyRenderer);
    frame.source = EditorPlayViewSource::MountedWorld;
    CHECK(ResolveGameViewportImage(frame) == GameViewportImageRoute::NeedsReadyRenderer);
}

TEST_CASE("Game viewport scales logical space to a drawable pixel extent", "[editor][viewport]") {
    CHECK(RequestGameViewportPixels(100.5F, 52.0F, 1.5F, 2.0F) == GameViewportPixelExtent{150, 104});
    CHECK(RequestGameViewportPixels(0.25F, 0.25F, 1.0F, 1.0F) == GameViewportPixelExtent{1, 1});
    CHECK(RequestGameViewportPixels(0.0F, 12.0F, 1.0F, 1.0F) == GameViewportPixelExtent{});
    CHECK(RequestGameViewportPixels(12.0F, -1.0F, 1.0F, 1.0F) == GameViewportPixelExtent{});
    CHECK(RequestGameViewportPixels(std::numeric_limits<float>::max(), 12.0F, 2.0F, 1.0F) == GameViewportPixelExtent{});
}
