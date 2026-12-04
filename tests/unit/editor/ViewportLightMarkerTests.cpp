#include "editor/core/project_model/EditorViewportCamera.h"
#include "editor/screens/workspace/panels/viewport/visualizers/light/LightMarkerLayer.h"
#include "helpers/editor_ui/ComponentImGuiFixture.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

namespace Horo::Editor {
    TEST_CASE("Viewport light marker picks the projected object only when input is routed", "[unit][editor][viewport]") {
        Tests::ImGuiTestContext imgui{{320.0F, 240.0F}};
        const EditorViewportCamera camera;
        const SceneSource::SceneObjectId light{17};
        const std::array lights{ViewportLightPresentation{.object = light, .light = {.position = {0, 0, 0}}}};
        const bool acceptInput = GENERATE(true, false);
        imgui.io->AddMousePosEvent(80.0F, 60.0F);
        imgui.io->AddMouseButtonEvent(ImGuiMouseButton_Left, true);

        Tests::RenderImGuiFrame([&] {
            const ViewportLightMarkerContext frame{*ImGui::GetBackgroundDrawList(), {20.0F, 10.0F}, 120.0F, 100.0F, camera,
                                                    Math::ClipDepthRange::ZeroToOne, acceptInput};
            const auto picked = DrawViewportLightMarkers(frame, lights, {});
            REQUIRE(picked.HasValue());
            if (acceptInput)
                CHECK(picked.Value() == light);
            else
                CHECK_FALSE(picked.Value().has_value());
        });
    }
}  // namespace Horo::Editor
