#include "Horo/Editor/Localization/LocalizationService.h"
#include "SequenceDocumentTestSupport.h"
#include "editor/screens/workspace/sequence/SequenceDocumentView.h"
#include "helpers/editor_ui/ComponentImGuiFixture.h"

#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <filesystem>
#include <imgui_internal.h>
#include <limits>
#include <optional>
#include <string>

TEST_CASE("Sequence document view emits scrub intent for the displayed instance", "[unit][editor][sequence][render]") {
    using namespace Horo::Editor;
    Tests::ImGuiTestContext imgui({640.0F, 800.0F});
    imgui.io->IniFilename = nullptr;
    Theme::ApplyCurrentTheme();
    const LocalizationService localization{LocaleTag{"en-US"}};
    const auto asset = SequenceDocumentTests::Asset();
    const auto authored = asset.Data();
    const auto first = DocumentInstanceId::Create(std::numeric_limits<std::uint64_t>::max()).Value();
    const auto reopened = DocumentInstanceId::Create(std::numeric_limits<std::uint32_t>::max()).Value();
    const SequenceTimelineState displayed{.firstFrame = 60, .playhead = 75, .zoom = 2.0};
    const SequenceTimelineState reset;
    ImGuiID tracksId{};

    const auto draw = [&](const DocumentInstanceId document, const SequenceTimelineState &timeline) {
        std::optional<SequenceTimelineIntent> intent;
        Tests::RenderImGuiFrame([&] {
            ImGui::SetNextWindowPos({0, 0});
            ImGui::SetNextWindowSize({540, 750});
            ImGui::Begin("Sequence document view", nullptr, ImGuiWindowFlags_NoSavedSettings);
            ImGui::PushID(std::to_string(document.Value()).c_str());
            tracksId = ImGui::GetID("##tracks");
            ImGui::PopID();
            intent = DrawSequenceDocumentView({document, asset, timeline}, localization, imgui.fonts);
            ImGui::End();
        });
        REQUIRE(ImGui::GetDrawData()->TotalVtxCount > 0);
        return intent;
    };

    CHECK_FALSE(draw(first, displayed));
    CHECK_FALSE(draw(first, displayed));
    const auto *tracks = ImGui::TableFindByID(tracksId);
    REQUIRE(tracks);
    REQUIRE(tracks->ColumnsCount == 2);
    REQUIRE(tracks->RowPosY2 > tracks->RowPosY1);
    const auto &lane = tracks->Columns[1];
    const float x = lane.WorkMinX + (lane.WorkMaxX - lane.WorkMinX) * 0.6F;
    const float y = tracks->RowPosY1 + tracks->RowCellPaddingY + 2.0F;
    REQUIRE(lane.ClipRect.Contains({x, y}));

    imgui.io->AddMousePosEvent(x, y);
    CHECK_FALSE(draw(first, displayed));
    imgui.io->AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    const auto scrub = draw(first, displayed);
    REQUIRE(scrub);
    CHECK(scrub->document == first);
    CHECK(scrub->timeline.firstFrame == displayed.firstFrame);
    CHECK(scrub->timeline.playhead > displayed.playhead);
    CHECK(scrub->timeline.playhead <= displayed.FrameAt(authored.durationFrames, 1.0));
    CHECK(scrub->timeline.zoom == displayed.zoom);

    // Reopening the same asset while a control is held must leave the new instance at its initial state.
    CHECK_FALSE(draw(reopened, reset));
    imgui.io->AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    CHECK_FALSE(draw(reopened, reset));
    CHECK(displayed.playhead == 75);
    CHECK(reset.playhead == 0);
    CHECK(asset.Data() == authored);
}

namespace {
    using namespace Horo::Editor;

    void CheckCurveLayout(LocalizationService &localization, const Horo::Cinematic::SequenceAsset &source,
                          const SequenceTimelineState &selection, int percent, float width) {
        const auto instance = DocumentInstanceId::Create(42).Value();
        const float scale = static_cast<float>(percent) / 100;
        Tests::ImGuiTestContext imgui({720 * scale, 960 * scale});
        imgui.io->IniFilename = nullptr;
        Theme::ApplyUiScale(percent, 1.0F);
        Theme::ApplyCurrentTheme();
        ImGuiID tracksId{};
        SequenceTimelineState timeline;
        const auto render = [&] {
            ImGui::SetNextWindowPos({0, 0});
            ImGui::SetNextWindowSize({width * scale, 900 * scale});
            ImGui::Begin("Scaled sequence", nullptr, ImGuiWindowFlags_NoSavedSettings);
            ImGui::PushID("42");
            tracksId = ImGui::GetID("##tracks");
            ImGui::PopID();
            CHECK_FALSE(DrawSequenceDocumentView({instance, source, timeline}, localization, imgui.fonts));
            ImGui::End();
        };
        Tests::RenderImGuiFrame(render);
        Tests::RenderImGuiFrame(render);
        const auto *tracks = ImGui::TableFindByID(tracksId);
        REQUIRE(tracks);
        REQUIRE(tracks->ColumnsCount == 2);
        const auto &lane = tracks->Columns[1];
        CHECK(lane.ClipRect.GetWidth() >= 120 * scale);
        CHECK(tracks->RowPosY2 - tracks->RowPosY1 >= Theme::TextPx::Label());
        CHECK(tracks->RowPosY1 < lane.ClipRect.Max.y);
        const auto collapsed = tracks->InnerWindow->ContentSize.y;
        timeline = selection;
        Tests::RenderImGuiFrame(render);
        Tests::RenderImGuiFrame(render);
        const auto *expanded = ImGui::TableFindByID(tracksId);
        REQUIRE(expanded);
        CHECK(expanded->InnerWindow->ContentSize.y > collapsed + 6 * Theme::TextPx::Label());
        const auto &controls = expanded->Columns[1];
        CHECK(controls.ClipRect.GetWidth() >= 120 * scale);
        CHECK(controls.ContentMaxXUnfrozen <= controls.ClipRect.Max.x);
        Theme::ApplyUiScale(100, 1.0F);
    }
}  // namespace

TEST_CASE("Localized sequence controls keep selectable lanes at desktop display scales", "[unit][editor][sequence][render]") {
    using namespace Horo::Editor;
    using namespace Horo::Cinematic;
    auto data = SequenceDocumentTests::Asset().Data();
    data.tracks[1].keys = {{0, 2, CurveInterpolation::CubicBezier, {}, {2, 3}}, {10, 4, CurveInterpolation::Linear, {-2, -3}}};
    data.tracks[1].keyframeCount = 2;
    const auto source = SequenceAsset::Create(std::move(data));
    REQUIRE(source.HasValue());
    const SequenceTimelineState selection{.selectedTrack = 11,
                                          .value = 2,
                                          .outgoing = 3,
                                          .outgoingFrames = 2,
                                          .interpolation = CurveInterpolation::CubicBezier};
    for (const auto locale : {"en-US", "tr-TR"}) {
        LocalizationService localization{LocaleTag{locale}};
        REQUIRE(localization.LoadCatalogFile(std::filesystem::path(HORO_PROJECT_SOURCE_DIR) / "assets/localization/editor" /
                                             (std::string(locale) + ".json")));
        REQUIRE(localization.Prepare(LocaleTag{locale}));
        REQUIRE(localization.ActivatePrepared());
        for (const int percent : {100, 150, 200}) {
            for (const float width : {260.0F, 540.0F}) {
                CAPTURE(locale, percent, width);
                CheckCurveLayout(localization, source.Value(), selection, percent, width);
            }
        }
    }
}
