#include "Horo/Editor/EditorConfiguration.h"
#include "Horo/Editor/EditorModalHost.h"
#include "Horo/Editor/GuiScreen.h"
#include "Horo/Editor/GuiScreenHost.h"
#include "Horo/Editor/ProjectCreationService.h"
#include "editor/status_bar/EditorStatusBar.h"
#include "editor/project_model/RendererAvailability.h"
#include "helpers/editor_ui/HeadlessEditorGuiFixture.h"

#include <catch2/catch_test_macros.hpp>
#include <imgui_internal.h>
#include <memory>
#include <optional>
#include <utility>

TEST_CASE("Project wizard uses the full route and restores shell status on exit", "[unit][editor][gui][project-creation-chrome]") {
    using namespace Horo;
    using namespace Horo::Editor;
    Tests::EditorGuiContextFixture fixture;
    JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 8}};
    ProjectCreationService creation{jobs, fixture.engineEvents};
    auto configuration = CreateEditorConfigurationService(DefaultEditorSettings());
    EditorSettingsService settings{DefaultEditorSettings(), configuration, fixture.editorEvents, fixture.localization};
    EditorModalHost modals{fixture.editorEvents, fixture.input};
    const RendererAvailabilitySnapshot renderers{{{"opengl", "OpenGL", RendererAvailabilityState::Active, {}}}, "opengl"};
    GuiContentRegion received;

    class RecordingScreen final : public GuiScreen {
    public:
        RecordingScreen(GuiContentRegion &region, GuiRouteKind kind) : GuiScreen("test.wizardChrome"), region{region}, kind{kind} {}

        ScreenId Id() const override {
            return static_cast<ScreenId>(kind);
        }

        Result<void> OnEnter(const GuiRoute &) override {
            return Result<void>::Success();
        }

        void OnUpdate(float) override {}

        void Draw(const GuiContentRegion &content) override {
            region = content;
        }

        LeaveDecision CanLeave(const LeaveTarget &) const override {
            return {LeaveDisposition::Allow, std::nullopt};
        }

        Result<LeaveDecision> ResolveLeave(const LeaveTarget &, const LeaveResolution &) override {
            return Result<LeaveDecision>::Success({LeaveDisposition::Allow, std::nullopt});
        }

        void OnLeave() override {}

        GuiContentRegion &region;
        GuiRouteKind kind;
    };

    ScreenRegistry screens;
    for (auto kind : {GuiRouteKind::Welcome, GuiRouteKind::ProjectCreation})
        screens.Register(kind, [&](const EditorServiceRegistry &, const GuiRoute &route) {
            return std::make_unique<RecordingScreen>(received, route.kind);
        });
    GuiScreenHost host{fixture.context, GuiScreenHostComposition{.modalHost = modals,
                                                                 .settingsService = settings,
                                                                 .localization = fixture.localization,
                                                                 .engineEvents = fixture.engineEvents,
                                                                 .creationService = creation,
                                                                 .jobs = jobs,
                                                                 .inputRouter = fixture.input,
                                                                 .rendererAvailability = renderers,
                                                                 .screenRegistry = std::move(screens),
                                                                 .workspacePanelRegistry = WorkspacePanelRegistry{}}};
    REQUIRE(host.Start({GuiRouteKind::ProjectCreation, ProjectCreationRouteParameters{}}).HasValue());
    for (bool wizard : {true, false, true}) {
        if (wizard != (host.ActiveRoute().kind == GuiRouteKind::ProjectCreation)) {
            const GuiRoute route = wizard ? GuiRoute{GuiRouteKind::ProjectCreation, ProjectCreationRouteParameters{}}
                                          : GuiRoute{GuiRouteKind::Welcome, WelcomeRouteParameters{}};
            REQUIRE(host.Navigate(route).HasValue());
        }
        fixture.imgui.BeginFrame();
        host.Draw();
        const auto *status = ImGui::FindWindowByName("##EditorStatusBar");
        CHECK((status && status->Active) == !wizard);
        CHECK(received.height == ImGui::GetMainViewport()->WorkSize.y - (wizard ? 0.0F : EditorStatusBar::Height));
        fixture.imgui.EndFrame();
    }
}
