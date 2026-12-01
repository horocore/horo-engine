#include "../../helpers/editor_ui/HeadlessEditorGuiFixture.h"
#include "Horo/Foundation/JobSystem.h"
#include "editor/modals/scene_compare/SceneConflictCompareModalFactory.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <filesystem>
#include <future>
#include <imgui_internal.h>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
    using namespace std::chrono_literals;

    /** @brief Drives the production modal through the stack, job queue and offscreen ImGui presentation. */
    struct SceneConflictModalFixture {
        Tests::EditorGuiContextFixture gui{{900.0F, 680.0F}};
        JobSystem jobs{JobSystemConfig{.workerCount = 1, .maxQueuedJobs = 8, .maxRetainedTerminalJobs = 0}};
        EditorModalHost host{gui.editorEvents, gui.input};

        SceneConflictModalFixture() {
            REQUIRE(gui.localization.LoadCatalogFile(std::filesystem::path{HORO_TEST_LOCALIZATION_DIR} / "en-US.json"));
        }

        void Open(SceneConflictComparisonLoader load) {
            REQUIRE(host.OpenRoot(MakeSceneConflictCompareModal(gui.context, jobs, "Scenes/Room.horoscene", std::move(load))).HasValue());
            CHECK(host.InteractionScope().kind == EditorInteractionScopeKind::Modal);
        }

        [[nodiscard]] std::string Draw() {
            host.OnUpdate(0.0F);
            gui.imgui.BeginFrame();
            ImGui::LogToBuffer();
            host.Draw();
            const std::string text{ImGui::GetCurrentContext()->LogBuffer.c_str()};
            ImGui::LogFinish();
            gui.imgui.EndFrame();
            return text;
        }

        void WaitForComparison() {
            const auto barrier = jobs.Submit({}, [](const CancellationToken &) {
            });
            REQUIRE(barrier.HasValue());
            const JoinOptions wait{.waitPolicy = WaitPolicy::OwnerThreadBlockAllowed, .timeout = Duration::FromMilliseconds(3000)};
            REQUIRE(barrier.Value().Wait(wait).HasValue());
        }

        void CloseFromHeader() {
            const auto *modal = ImGui::FindWindowByName("SceneConflictCompare");
            REQUIRE(modal != nullptr);
            const auto &windows = ImGui::GetCurrentContext()->Windows;
            const auto header = std::ranges::find_if(windows, [modal](const ImGuiWindow *window) {
                return window->ParentWindow == modal && std::string_view{window->Name}.find("##ModalHeader") != std::string_view::npos;
            });
            REQUIRE(header != windows.end());
            ImGui::ActivateItemByID(ImHashStr("##close", 0, (*header)->GetID("##ModalClose")));
            static_cast<void>(Draw());
        }

        [[nodiscard]] const std::string &Label(std::string_view key) const {
            return gui.localization.Get("editor", std::string{"workspace.scene_compare."}.append(key));
        }
    };

    TEST_CASE("Scene conflict comparison keeps the workspace gated and renders the completed object rows", "[editor][scene][modal]") {
        SceneConflictModalFixture fixture;
        std::promise<void> release;
        fixture.Open([gate = release.get_future().share()](const CancellationToken &) {
            gate.wait();
            return Result<SceneConflictComparisonProjection>::Success({
                .objects = {{.id = {2},
                             .kind = SceneObjectComparisonKind::Modified,
                             .documentName = "Old Door",
                             .diskName = "New Door",
                             .fields = {.name = true}},
                            {.id = {4}, .kind = SceneObjectComparisonKind::RemovedFromDisk, .documentName = "Removed Window"},
                            {.id = {5}, .kind = SceneObjectComparisonKind::AddedOnDisk, .diskName = "Added Stair"}},
                .addedOnDisk = 1,
                .removedFromDisk = 1,
                .modified = 1,
                .hasDifferences = true,
            });
        });

        const auto loadingText = fixture.Draw();
        CHECK(loadingText.find(fixture.Label("title")) != std::string::npos);
        CHECK(loadingText.find("Scenes/Room.horoscene") != std::string::npos);
        CHECK(loadingText.find(fixture.Label("loading")) != std::string::npos);

        release.set_value();
        fixture.WaitForComparison();
        const auto comparisonText = fixture.Draw();
        CHECK(comparisonText.find("Old Door  ->  New Door") != std::string::npos);
        CHECK(comparisonText.find("Removed Window") != std::string::npos);
        CHECK(comparisonText.find("Added Stair") != std::string::npos);
        CHECK(comparisonText.find(fixture.Label("loading")) == std::string::npos);
        CHECK(comparisonText.find(fixture.Label("empty")) == std::string::npos);
        CHECK(fixture.host.InteractionScope().kind == EditorInteractionScopeKind::Modal);

        fixture.CloseFromHeader();
        CHECK_FALSE(fixture.host.HasOpenModal());
        CHECK(fixture.host.InteractionScope().kind == EditorInteractionScopeKind::Workspace);
    }

    TEST_CASE("Scene conflict comparison renders a durable terminal load failure", "[editor][scene][modal]") {
        SceneConflictModalFixture fixture;
        const std::string description = "The scene could not be decoded.";
        fixture.Open([description](const CancellationToken &) {
            return Result<SceneConflictComparisonProjection>::Failure({
                .code = ErrorCode{"test.scene.unreadable"},
                .domain = ErrorDomainId{"test.editor"},
                .message = description,
            });
        });
        fixture.host.OnUpdate(0.0F);
        fixture.WaitForComparison();

        const auto text = fixture.Draw();
        CHECK(text.find(fixture.Label("failed")) != std::string::npos);
        CHECK(text.find(description) != std::string::npos);
        CHECK(text.find(fixture.Label("loading")) == std::string::npos);
    }

    TEST_CASE("Scene conflict comparison preserves the empty state only for equivalent scenes", "[editor][scene][modal]") {
        const bool hasDifferences = GENERATE(false, true);
        SceneConflictModalFixture fixture;
        fixture.Open([hasDifferences](const CancellationToken &) {
            return Result<SceneConflictComparisonProjection>::Success({.hasDifferences = hasDifferences});
        });
        fixture.host.OnUpdate(0.0F);
        fixture.WaitForComparison();

        const auto text = fixture.Draw();
        const bool showsEmpty = text.find(fixture.Label("empty")) != std::string::npos;
        CHECK(showsEmpty == !hasDifferences);
        CHECK(text.find(fixture.Label("loading")) == std::string::npos);
    }

    TEST_CASE("Closing scene conflict comparison cancels and joins its active load", "[editor][scene][modal]") {
        SceneConflictModalFixture fixture;
        const auto started = std::make_shared<std::promise<void>>();
        const auto cancelled = std::make_shared<std::promise<bool>>();
        auto entered = started->get_future();
        auto cancellation = cancelled->get_future();
        fixture.Open([started, cancelled](const CancellationToken &token) {
            started->set_value();
            const auto deadline = std::chrono::steady_clock::now() + 3s;
            while (!token.IsCancellationRequested() && std::chrono::steady_clock::now() < deadline)
                std::this_thread::sleep_for(1ms);
            cancelled->set_value(token.IsCancellationRequested());
            return Result<SceneConflictComparisonProjection>::Success({});
        });

        static_cast<void>(fixture.Draw());
        REQUIRE(entered.wait_for(3s) == std::future_status::ready);
        fixture.CloseFromHeader();
        CHECK_FALSE(fixture.host.HasOpenModal());
        REQUIRE(cancellation.wait_for(0s) == std::future_status::ready);
        CHECK(cancellation.get());
    }
}  // namespace
