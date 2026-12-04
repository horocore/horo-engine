#include "Horo/Editor/EditorModalHost.h"
#include "editor/modals/prefab_review/PrefabReviewModals.h"
#include "helpers/editor_ui/HeadlessEditorGuiFixture.h"

#include <catch2/catch_test_macros.hpp>
#include <imgui_internal.h>
#include <string>

namespace {
    using namespace Horo::Editor;

    /** @brief Captures text submitted during one offscreen review frame. */
    std::string CaptureReviewText(Tests::EditorGuiContextFixture &gui, EditorModal &modal) {
        gui.imgui.BeginFrame();
        ImGui::LogToBuffer();
        static_cast<void>(modal.Draw());
        const std::string text{ImGui::GetCurrentContext()->LogBuffer.c_str()};
        ImGui::LogFinish();
        gui.imgui.EndFrame();
        return text;
    }

    TEST_CASE("Prefab recovery presents both captured paths before invoking its owner", "[unit][editor][prefab]") {
        Tests::EditorGuiContextFixture gui;
        int confirmations = 0;
        const auto modal = MakePrefabApplyRecoveryModal(gui.context, {"Assets/Door.horoprefab", "Assets/Room.horo"},
                                                       PrefabApplyRecoveryAction::RestoreOriginals, [&] {
                                                           ++confirmations;
                                                           return PrefabApplyRecoveryNotice::None;
                                                       });
        const auto text = CaptureReviewText(gui, *modal);
        CHECK(text.find("Assets/Door.horoprefab") != std::string::npos);
        CHECK(text.find("Assets/Room.horo") != std::string::npos);
        CHECK(confirmations == 0);
    }

    TEST_CASE("Prefab comparison retains and presents the selected differences", "[unit][editor][prefab]") {
        Tests::EditorGuiContextFixture gui;
        auto differences = std::make_shared<const PrefabExternalDifferences>(PrefabExternalDifferences{
            .members = {{.localObjectSlot = 7, .change = PrefabExternalChange::Modified, .draftName = "Draft Door", .diskName = "Disk Door"}},
        });
        int retained = 0;
        const auto modal = MakePrefabExternalComparisonModal(gui.context, differences, [&] { ++retained; });
        differences.reset();
        const auto text = CaptureReviewText(gui, *modal);
        CHECK(text.find("Draft Door") != std::string::npos);
        CHECK(text.find("Disk Door") != std::string::npos);
        CHECK(retained == 0);
    }
}
