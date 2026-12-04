#include "GameplayRetirementTestSupport.h"
#include "Horo/Editor/EditorConfiguration.h"
#include "Horo/Editor/EditorModalHost.h"
#include "Horo/Editor/GuiScreenHost.h"
#include "Horo/Editor/ProjectCreationService.h"
#include "Horo/Gameplay/GameModuleRetirement.h"
#include "editor/project_model/RendererAvailability.h"
#include "editor/screens/GuiScreenHostGameplayRetirement.h"
#include "helpers/editor_ui/HeadlessEditorGuiFixture.h"

#include <catch2/catch_test_macros.hpp>
#include <future>
#include <memory>
#include <utility>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;

    struct RetirementScreenStats {
        int leaves{};
        int destructions{};
    };

    class RetirementScreen final : public GuiScreen {
    public:
        explicit RetirementScreen(RetirementScreenStats &stats) : GuiScreen("test.NativeRetirement"), stats_(stats) {}

        ~RetirementScreen() override {
            ++stats_.destructions;
        }

        [[nodiscard]] ScreenId Id() const override {
            return 1;
        }

        [[nodiscard]] Result<void> OnEnter(const GuiRoute &) override {
            return Result<void>::Success();
        }

        void OnUpdate(float) override {}

        void Draw(const GuiContentRegion &) override {}

        [[nodiscard]] LeaveDecision CanLeave(const LeaveTarget &) const override {
            return {.disposition = LeaveDisposition::Allow};
        }

        [[nodiscard]] Result<LeaveDecision> ResolveLeave(const LeaveTarget &, const LeaveResolution &) override {
            return Result<LeaveDecision>::Success({.disposition = LeaveDisposition::Allow});
        }

        void OnLeave() override {
            ++stats_.leaves;
        }

    private:
        RetirementScreenStats &stats_;
    };
}  // namespace

TEST_CASE("Application close retains a failed native callback until its worker completes", "[unit][editor][gui][retirement]") {
    Horo::Editor::Tests::EditorGuiContextFixture fixture;
    JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 8}};
    ProjectCreationService creation{jobs, fixture.engineEvents};
    auto configuration = CreateEditorConfigurationService(DefaultEditorSettings());
    EditorSettingsService settings{DefaultEditorSettings(), configuration, fixture.editorEvents, fixture.localization};
    EditorModalHost modals{fixture.editorEvents, fixture.input};
    const RendererAvailabilitySnapshot renderers{{{"opengl", "OpenGL", RendererAvailabilityState::Active, {}}}, "opengl"};
    RetirementScreenStats stats;
    ScreenRegistry screens;
    screens.Register(GuiRouteKind::Welcome, [&](const EditorServiceRegistry &, const GuiRoute &) {
        return std::make_unique<RetirementScreen>(stats);
    });
    GuiScreenHostGameplayRetirement retirement;
    GuiScreenHost host{fixture.context, GuiScreenHostComposition{.modalHost = modals,
                                                                 .settingsService = settings,
                                                                 .localization = fixture.localization,
                                                                 .engineEvents = fixture.engineEvents,
                                                                 .creationService = creation,
                                                                 .jobs = jobs,
                                                                 .inputRouter = fixture.input,
                                                                 .rendererAvailability = renderers,
                                                                 .screenRegistry = std::move(screens),
                                                                 .workspacePanelRegistry = {},
                                                                 .retirement = &retirement}};
    REQUIRE(host.Start({GuiRouteKind::Welcome, WelcomeRouteParameters{}}).HasValue());

    Horo::Tests::NativeGameplayFailureControl native{2};
    auto queue = host.GameplayRetirements();
    REQUIRE(queue);
    auto reserved = queue->Reserve();
    REQUIRE(reserved.HasValue());
    Gameplay::GameModuleHost loader;
    auto loaded = loader.Load(HORO_TEST_GAME_MODULE_PATH, Horo::Tests::NativeRetirementExpectation());
    REQUIRE(loaded.HasValue());
    auto candidate = std::move(loaded).Value();
    REQUIRE(candidate.diagnostic);
    REQUIRE(native.callback);
    auto admission = std::move(reserved).Value();
    admission.Retain(std::move(candidate.owner));
    CHECK(host.RequestCloseApplication().HasError());
    CHECK_FALSE(host.IsApplicationCloseRequested());
    CHECK(stats.leaves == 1);
    CHECK(stats.destructions == 1);
    CHECK(native.control.destroyed == 0);
    std::async(std::launch::async, [callback = std::move(native.callback)]() mutable {
        callback.reset();
    }).get();
    CHECK(native.control.destroyed == 0);
    host.OnFixedUpdate(1, 1.0 / 60.0);
    CHECK(host.IsApplicationCloseRequested());
    CHECK(queue->Close().HasValue());
    CHECK(native.control.destroyed == 1);
    host.Shutdown();
    CHECK(host.IsShutdown());
    CHECK(stats.leaves == 1);
    CHECK(stats.destructions == 1);
    CHECK(host.Services().Empty());
    jobs.Shutdown(ShutdownPolicy::Cancel);
}
