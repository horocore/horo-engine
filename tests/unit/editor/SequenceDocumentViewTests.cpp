#include "Horo/Editor/Localization/LocalizationService.h"
#include "SequenceDocumentTestSupport.h"
#include "editor/screens/workspace/sequence/SequenceDocumentView.h"
#include "helpers/editor_ui/ComponentImGuiFixture.h"

#include <catch2/catch_test_macros.hpp>
#include <cstdint>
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
