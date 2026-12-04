#include "WorldSourceTestSupport.h"
#include "editor/screens/workspace/panels/viewport/sources/WorldSourceShapeControls.h"
#include "helpers/editor_ui/WorldSourceViewportTestFixture.h"

#include <array>
#include <limits>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
    using namespace Horo::Editor::Tests::WorldSourceViewport;
    namespace WS = WorldStreaming;
    using Point = Math::WorldCoordinate64;

    /** @brief Draws actual shape widgets, optionally activating one scoped form action. */
    Result<void> ShapeFrame(Harness &harness, PartitionedWorldSource &source, std::optional<std::string_view> action = {},
                            std::optional<std::size_t> plane = {}) {
        ImGui::GetIO().DisplaySize = {1920, 2160};
        harness.Begin({900, 2000});
        if (action) {
            if (plane.has_value())
                ImGui::PushID(static_cast<int>(*plane));
            harness.Activate(*action, *ImGui::GetCurrentWindow());
            if (plane.has_value())
                ImGui::PopID();
        }
        auto result = DrawWorldSourceShapeControls(source, harness.context);
        harness.End();
        return result;
    }

    TEST_CASE("Shape-specific controls render valid detached fields at narrow and wide widths", "[unit][editor][gui][world_document]") {
        Harness harness;
        for (const float width : {260.0F, 900.0F}) {
            for (std::size_t kind = 0; kind < 4; ++kind) {
                auto source = WorldSourceTestSupport::Source();
                if (kind == 1)
                    source.shape = WS::StreamingSourceBox{{}, Point::FromMillimeters(1000, 1000, 1000)};
                if (kind == 2) {
                    WS::StreamingSourceFrustum frustum{.maximumExtentMillimeters = 1000};
                    const std::array<Math::Vec3, 6> normals{{{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}}};
                    for (std::size_t index = 0; index < normals.size(); ++index)
                        frustum.planes[index] = {normals[index], 500};
                    source.shape = frustum;
                }
                if (kind == 3) {
                    WS::StreamingSourcePathVolume path{.pointCount = 2, .halfExtentMillimeters = 100};
                    path.points[1] = Point::FromMillimeters(1000, 0, 0);
                    source.shape = path;
                }
                const auto before = source;
                harness.Begin({width, 700});
                const auto drawn = DrawWorldSourceShapeControls(source, harness.context);
                harness.End();
                CHECK(drawn.HasValue());
                CHECK(source == before);
                CHECK(ImGui::GetDrawData()->TotalVtxCount > 0);
            }
        }
    }

    TEST_CASE("Source popup without an admitted world cannot emit authoring commands", "[unit][editor][gui][world_document]") {
        Harness harness;
        const EditorViewportCamera camera;
        const std::optional<Error> error;
        const WorldSourceViewportTool::View view{.viewportCamera = camera, .worldSourceError = error, .sceneEditMode = true};
        WorldSourceViewportTool tool;
        OpenSources(harness, tool, view);
        const auto *popup = ImGui::GetCurrentContext()->OpenPopupStack.back().Window;
        REQUIRE(popup != nullptr);
        CHECK(popup->Size.x >= 176.0F * Theme::GetActiveTokens().sizes.uiScale);
        CHECK(popup->WindowPadding.x > 0.0F);
        CHECK(popup->Size.y < ImGui::GetTextLineHeight() * 8.0F);
        const auto result = PopupAction(harness, tool, view, "workspace.world_sources.sphere");
        CHECK_FALSE(result.intent.has_value());
    }

    TEST_CASE("Frustum plane normalization is explicit and failure preserves the authored draft", "[unit][editor][gui][world_document]") {
        Harness harness;
        auto source = WorldSourceTestSupport::Source();
        WS::StreamingSourceFrustum frustum{.maximumExtentMillimeters = 1000};
        const std::array<Math::Vec3, 6> normals{{{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}}};
        for (std::size_t index = 0; index < normals.size(); ++index)
            frustum.planes[index] = {normals[index], 500};
        frustum.planes[0].inwardNormal = {2, 0, 0};
        source.shape = frustum;
        const auto before = source;
        CHECK(ShapeFrame(harness, source).HasError());
        CHECK(source == before);
        REQUIRE(ShapeFrame(harness, source, "workspace.world_sources.normalize", 0).HasValue());
        CHECK(std::get<WS::StreamingSourceFrustum>(source.shape).planes[0].inwardNormal == normals[0]);
        std::get<WS::StreamingSourceFrustum>(source.shape).planes[0].inwardNormal = {};
        const auto invalid = source;
        CHECK(ShapeFrame(harness, source, "workspace.world_sources.normalize", 0).HasError());
        CHECK(source == invalid);
    }

    TEST_CASE("Path form adds removes and rejects overflowing vertices without a partial edit", "[unit][editor][gui][world_document]") {
        Harness harness;
        auto source = WorldSourceTestSupport::Source();
        WS::StreamingSourcePathVolume path{.pointCount = 2, .halfExtentMillimeters = 100};
        path.points[1] = Point::FromMillimeters(1000, 0, 0);
        source.shape = path;
        REQUIRE(ShapeFrame(harness, source).HasValue());
        REQUIRE(ShapeFrame(harness, source, "workspace.world_sources.add_point").HasValue());
        REQUIRE(std::get<WS::StreamingSourcePathVolume>(source.shape).pointCount == 3);
        CHECK(std::get<WS::StreamingSourcePathVolume>(source.shape).points[2] == Point::FromMillimeters(2000, 0, 0));
        REQUIRE(ShapeFrame(harness, source, "workspace.world_sources.remove_point").HasValue());
        CHECK(std::get<WS::StreamingSourcePathVolume>(source.shape).pointCount == 2);
        const auto minimum = source;
        REQUIRE(ShapeFrame(harness, source, "workspace.world_sources.remove_point").HasValue());
        CHECK(source == minimum);
        auto &geometry = std::get<WS::StreamingSourcePathVolume>(source.shape);
        geometry.points[1] = Point::FromMillimeters(std::numeric_limits<std::int64_t>::max(), 0, 0);
        const auto overflow = source;
        CHECK(ShapeFrame(harness, source, "workspace.world_sources.add_point").HasError());
        CHECK(source == overflow);
        geometry.pointCount = 1;
        const auto malformed = source;
        CHECK(ShapeFrame(harness, source).HasError());
        CHECK(source == malformed);
    }

    TEST_CASE("Detached viewport source data produces one edit with the captured world and view fences", "[editor][gui][world_document]") {
        Harness harness;
        WorldSourceViewportTool tool;
        const EditorViewportCamera camera;
        const std::optional<Error> error;
        const std::array sources{WorldSourceTestSupport::Source()};
        const auto initial = sources.front();
        const WorldDocumentFence fence{.owner = Assets::AssetId::FromBytes(std::array<std::uint8_t, 16>{42}),
                                       .generation = WorldDocumentGeneration::Create(1).Value(),
                                       .revision = WorldDocumentRevision::Create(7).Value()};
        const WorldSourceViewportTool::View view{.document = WorldSourceViewportTool::Document{fence, sources},
                                                 .viewRevision = 12,
                                                 .viewportCamera = camera,
                                                 .worldSourceError = error,
                                                 .sceneEditMode = true};
        static_cast<void>(harness.Step(tool, view, {320, 240}, false));
        REQUIRE(harness.Step(tool, view, {320, 240}, true).captured);
        const auto preview = harness.Step(tool, view, {340, 240}, true);
        CHECK(preview.captured);
        CHECK_FALSE(preview.intent);
        const auto released = harness.Step(tool, view, {340, 240}, false);
        REQUIRE(released.intent);
        REQUIRE(released.intent->draft);
        CHECK(released.intent->action == WorldSourceToolAction::Edit);
        CHECK(released.intent->expected == fence);
        CHECK(released.intent->viewRevision == view.viewRevision);
        CHECK(released.intent->source == initial.id);
        CHECK(released.intent->draft->shape != initial.shape);
        CHECK(sources.front() == initial);
        CHECK_FALSE(harness.Step(tool, view, {340, 240}, false).intent);
    }
}  // namespace
