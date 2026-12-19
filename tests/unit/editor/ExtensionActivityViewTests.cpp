#include "AllocationProbe.h"
#include "EditorActivityPackageSupport.h"
#include "Horo/Editor/EditorDataBus.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorSettingsService.h"
#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/Localization/LocalizationService.h"
#include "Horo/Extensions/EditorActivityAbi.h"
#include "Horo/Extensions/ExtensionManager.h"
#include "Horo/Foundation/DataBus.h"
#include "Horo/Foundation/JobSystem.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"
#include "SecurityTestSupport.h"
#include "editor/core/workspace/WorkspaceDockLayoutState.h"
#include "editor/design_system/components/EditorUiCustomResources.h"
#include "editor/input/EditorInputActions.h"
#include "editor/renderer/EditorGuiRenderer.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/extensions/activity/ExtensionActivityView.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <imgui.h>
#include <imgui_internal.h>
#include <memory>
#include <new>
#include <optional>
#include <thread>
#include <type_traits>

static_assert(!std::is_copy_constructible_v<Horo::Editor::ExtensionActivityView>);
static_assert(!std::is_copy_assignable_v<Horo::Editor::ExtensionActivityView>);
static_assert(!std::is_move_constructible_v<Horo::Editor::ExtensionActivityView>);
static_assert(!std::is_move_assignable_v<Horo::Editor::ExtensionActivityView>);

namespace {
    using namespace Horo;
    using namespace Horo::Editor;

    class RecordingRenderer final : public IEditorGuiRenderer {
    public:
        std::size_t creates{};
        std::size_t destroys{};
        bool failAfterUpload{};
        std::optional<Horo::Tests::AllocationProbe::ScopedFailure> uploadFailure;

        Result<void> Initialize() override {
            return Result<void>::Success();
        }

        Result<void> BeginFrame() override {
            return Result<void>::Success();
        }

        Result<void> RenderDrawData(const Render::GuiCompositionRequest &) override {
            return Result<void>::Success();
        }

        Result<std::uintptr_t> CreateTexture(const EditorRgba8ImageView &image) override {
            REQUIRE(image.IsValid());
            ++creates;
            if (failAfterUpload)
                uploadFailure.emplace();
            return Result<std::uintptr_t>::Success(42);
        }

        void DestroyTexture(std::uintptr_t texture) noexcept override {
            if (texture == 42)
                ++destroys;
        }

        void Shutdown() noexcept override {
            // This recorder owns no native renderer; texture withdrawal is checked through DestroyTexture.
        }
    };

    struct ImGuiContextDeleter {
        void operator()(ImGuiContext *context) const noexcept {
            ImGui::DestroyContext(context);
        }
    };

    struct Gui final {
        // Last destroyed, including on constructor failure: all borrowed font/context members expire first.
        std::unique_ptr<ImGuiContext, ImGuiContextDeleter> imgui{ImGui::CreateContext()};
        EngineDataBus engine;
        EditorDataBus editor;
        LocalizationService localization{LocaleTag{"tr-TR"}};
        Theme::Fonts fonts;
        ThemeContext theme{fonts};
        EditorSettingsSnapshot settings{.settings = DefaultEditorSettings()};
        EditorGuiContext context{engine, editor, localization, theme, settings};

        Gui() {
            auto &io = ImGui::GetIO();
            io.DisplaySize = {640, 480};
            io.DeltaTime = 1.0F / 60.0F;
            io.IniFilename = nullptr;
            io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
            io.Fonts->AddFontDefault();
            static_cast<void>(io.Fonts->Build());
            auto *font = io.Fonts->Fonts.front();
            fonts = {.sans = font, .sansCompact = font, .sansEmphasis = font, .icon = font};
            settings.settings.languageTag = "tr-TR";
        }

        Gui(const Gui &) = delete;
        Gui &operator=(const Gui &) = delete;
        Gui(Gui &&) = delete;
        Gui &operator=(Gui &&) = delete;
    };

    static_assert(!std::is_copy_constructible_v<Gui> && !std::is_move_constructible_v<Gui>);

    TEST_CASE("Activity texture candidates retire on allocation failure without stealing the published cache",
              "[unit][editor][Activity][ownership]") {
        Horo::Tests::EditorActivityPackage package;
        JobSystem jobs{JobSystemConfig{.workerCount = 1, .maxQueuedJobs = 8}};
        auto host = std::make_shared<Extensions::EditorActivityHost>(jobs, Horo::Tests::EditorCompositionPolicy());
        Extensions::ExtensionManager manager{nullptr,
                                             Extensions::ExtensionHostProfile::Interactive,
                                             {HORO_EDITOR_ACTIVITY_HOST_CAPABILITY, HORO_EDITOR_CUSTOM_UI_HOST_CAPABILITY},
                                             Horo::Tests::CreateAcceptingArtifactGate(),
                                             {},
                                             {},
                                             Extensions::ExtensionEditorHosts{.activities = host}};
        REQUIRE(manager.LoadExtension(package.root.string()).HasValue());
        host->Update();
        Gui gui;
        RecordingRenderer renderer;
        ExtensionActivityView view{gui.context, host.get(), &renderer};
        renderer.failAfterUpload = true;
        CHECK_THROWS_AS(view.Update(), std::bad_alloc);
        CHECK(renderer.creates == 1);
        CHECK(renderer.destroys == 1);
        CHECK(view.Count(false, 0) == 0);
        renderer.failAfterUpload = false;
        view.Update();
        REQUIRE(view.Count(false, 0) == 1);
        CHECK(renderer.creates == 2);
        gui.settings.settings.languageTag = "en-US";
        bool failed{};
        {
            const Horo::Tests::AllocationProbe::ScopedFailure failure;
            try {
                view.Update();
            } catch (const std::bad_alloc &) {
                failed = true;
            }
        }
        REQUIRE(failed);
        CHECK(view.Count(false, 0) == 1);
        CHECK(renderer.creates == 2);
        CHECK(renderer.destroys == 1);
        view.Update();
        CHECK(renderer.creates == 2);
        CHECK(renderer.destroys == 1);
    }

    /** @brief Match the workspace rail so window decorations cannot intercept the first activity button. */
    void BeginActivityRail() {
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({42, 480});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 6});
        ImGui::Begin("rail", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                         ImGuiWindowFlags_NoSavedSettings);
        ImGui::PopStyleVar();
    }

    void CheckDrawerFocusAndNarrowFrames(ExtensionActivityView &view) {
        for (int frame = 0; frame < 3; ++frame) {
            ImGui::NewFrame();
            if (frame == 1) {
                REQUIRE(GImGui->NavWindow);
                CHECK(std::string_view{GImGui->NavWindow->Name} == "##ExtensionLeftDrawer");
            }
            BeginActivityRail();
            CHECK_FALSE((ImGui::GetCurrentWindow()->Flags & ImGuiWindowFlags_NoNavInputs) != 0);
            ImGui::SetKeyboardFocusHere();
            static_cast<void>(view.DrawItems(false, 0, {1, 8}, 40, 470));
            CHECK(GImGui->LastItemData.ID != 0);
            CHECK_FALSE((GImGui->LastItemData.ItemFlags & ImGuiItemFlags_Disabled) != 0);
            ImGui::End();
            view.DrawDrawer(Extensions::EditorActivitySide::Left, {42, 0}, {80, 120});
            ImGui::Render();
            REQUIRE(ImGui::GetDrawData());
            CHECK(ImGui::GetDrawData()->TotalVtxCount > 0);
            view.Update();
        }
    }

    /** @brief Draws the real native fixture through palette changes without rebuilding the provider. */
    void CheckCustomPlotThemes(ExtensionActivityView &view) {
        struct RestoreTheme {
            Theme::Preset previous{Theme::GetThemePreset()};

            ~RestoreTheme() {
                Theme::SetThemePreset(previous);
                Theme::ApplyCurrentTheme();
            }
        } restore;

        for (const auto preset : {Theme::Preset::HoroDark, Theme::Preset::Light}) {
            Theme::SetThemePreset(preset);
            Theme::ApplyCurrentTheme();
            view.Update();
            ImGui::NewFrame();
            view.DrawDrawer(Extensions::EditorActivitySide::Left, {42, 0}, {320, 420});
            const auto accent = ImGui::GetColorU32(Theme::Accent());
            ImGui::Render();
            const auto *data = ImGui::GetDrawData();
            REQUIRE(data);
            bool found{};
            for (int list = 0; list < data->CmdListsCount; ++list)
                for (const auto &vertex : data->CmdLists[list]->VtxBuffer)
                    found = found || vertex.col == accent;
            CHECK(found);  // The specialized line adopts the live host accent in the same surface as the Horo button.
        }
    }

    /** @brief Reads the same live semantic hooks exposed to a host accessibility adapter. */
    void CheckPlotAccessibility(const ExtensionActivityView &view) {
        const auto semantic = view.Accessibility("fixture.activity");
        REQUIRE(semantic.size() == 4);
        const auto plot = std::ranges::find(semantic, Extensions::EditorUiAccessibleRole::Plot, &Extensions::EditorUiAccessibleNode::role);
        REQUIRE(plot != semantic.end());
        CHECK(plot->name.value == "fixture.label");
        CHECK(plot->itemCount == 4);
        CHECK(plot->focusable);
        REQUIRE(plot->value);
        CHECK(std::get<Extensions::EditorUiVectorValue>(*plot->value).dimension == 2);
    }

    /** @brief Fractional DPI must not turn a stable physical-width cache into per-frame layout allocations. */
    void CheckStableLayoutCache(ExtensionActivityView &view) {
        struct RestoreScale {
            int previous{static_cast<int>(std::lround(Theme::GetActiveTokens().sizes.uiScale * 100))};

            ~RestoreScale() {
                Theme::SetUiScalePercent(previous);
                Theme::ApplyCurrentTheme();
            }
        } restore;

        Theme::SetUiScalePercent(133);
        Theme::ApplyCurrentTheme();
        for (int warmup = 0; warmup < 3; ++warmup) {
            view.Update();
            ImGui::NewFrame();
            view.DrawDrawer(Extensions::EditorActivitySide::Left, {42, 0}, {259, 420});
            ImGui::Render();
        }
        view.Update();
        bool retained{true};
        {
            Horo::Tests::AllocationProbe::ScopedFailure failure;
            try {
                view.Update();
            } catch (const std::bad_alloc &) {
                retained = false;
            }
        }
        CHECK(retained);
        CHECK_FALSE(view.Accessibility("fixture.activity").empty());
    }

    /** @brief The actual rail controls obey the same modal input admission as their custom drawer content. */
    void CheckActivityModalInput(ExtensionActivityView &view) {
        view.SetInputAdmitted(false);
        ImGui::NewFrame();
        BeginActivityRail();
        CHECK_FALSE(view.DrawItems(false, 0, {1, 8}, 40, 470));
        CHECK((GImGui->LastItemData.ItemFlags & ImGuiItemFlags_Disabled) != 0);
        ImGui::End();
        view.DrawDrawer(Extensions::EditorActivitySide::Left, {42, 0}, {320, 420});
        ImGui::Render();
        view.SetInputAdmitted(true);
    }

    void CheckRailKeyboardFocus(ExtensionActivityView &view) {
        // ImGui applies focus API navigation results at the following NewFrame.
        ImGuiID railControl{};
        for (int phase = 0; phase < 2; ++phase) {
            ImGui::NewFrame();
            BeginActivityRail();
            if (phase == 0)
                ImGui::SetKeyboardFocusHere();
            static_cast<void>(view.DrawItems(false, 0, {1, 8}, 40, 470));
            if (phase == 0)
                railControl = GImGui->LastItemData.ID;
            else {
                CHECK(GImGui->NavId == railControl);
                CHECK(GImGui->NavWindow == ImGui::GetCurrentWindow());
                CHECK(GImGui->LastItemData.ID == railControl);
            }
            ImGui::End();
            ImGui::Render();
        }
    }

    void CheckPlacementAndStaleMove(ExtensionActivityView &view, const std::shared_ptr<Extensions::EditorActivityHost> &host,
                                    const Extensions::EditorSurfaceProviderIdentity &provider, EditorWorkspaceController &workspace,
                                    const std::string_view leftPanel) {
        REQUIRE(view.QueueMove(provider, "fixture.activity", {Extensions::EditorActivitySide::Right, 1, 0}));
        CHECK(view.Count(false, 0) == 1);  // Draw-side command only queues; Update owns publication.
        view.Update();
        CHECK(view.Count(true, 1) == 1);
        CHECK(view.HasDrawer(Extensions::EditorActivitySide::Right));
        REQUIRE(view.TakeNativePanelClear() == Extensions::EditorActivitySide::Right);
        REQUIRE(view.QueueMove(provider, "fixture.activity", {Extensions::EditorActivitySide::Bottom, 2, 0}));
        REQUIRE(host->Registry().PublishActivity(provider, "fixture.activity", {true, true, 3}).HasValue());
        host->Update();
        view.Update();  // An intervening revision invalidates the queued drag.
        CHECK(view.Count(true, 1) == 1);
        CHECK_FALSE(view.TakeNativePanelClear().has_value());
        REQUIRE(view.QueueMove(provider, "fixture.activity", {Extensions::EditorActivitySide::Bottom, 2, 0}));
        view.Update();
        const auto destination = view.TakeNativePanelClear();
        REQUIRE(destination == Extensions::EditorActivitySide::Bottom);
        workspace.ProcessCommand({.command = EditorWorkspaceViewCommand::ChangeActivePanel,
                                  .targetIndex = static_cast<int>(*destination),
                                  .stringPayload = std::string{}});
        CHECK(workspace.ViewModel().DockLayout().bottom.full.empty());
        CHECK(workspace.ViewModel().DockLayout().left.full == leftPanel);
        CHECK(view.HasDrawer(Extensions::EditorActivitySide::Bottom));
    }

    void CheckBottomMouseActivation(ExtensionActivityView &view, const std::shared_ptr<Extensions::EditorActivityHost> &host,
                                    EditorWorkspaceController &workspace, const std::string_view leftPanel) {
        REQUIRE(host->Registry().Close("fixture.activity").HasValue());
        host->Update();
        view.Update();
        workspace.ProcessCommand(
            {.command = EditorWorkspaceViewCommand::ChangeActivePanel, .targetIndex = 2, .stringPayload = "horo.global_dock"});
        REQUIRE_FALSE(workspace.ViewModel().DockLayout().bottom.full.empty());
        bool clicked{};
        auto &io = ImGui::GetIO();
        for (int step = 0; step < 3; ++step) {
            if (step > 0)
                io.AddMouseButtonEvent(0, step == 1);
            ImGui::NewFrame();
            BeginActivityRail();
            clicked = view.DrawItems(false, 2, {1, 8}, 40, 470) || clicked;
            if (step == 0) {
                const auto center = GImGui->LastItemData.Rect.GetCenter();
                io.AddMousePosEvent(center.x, center.y);
            }
            ImGui::End();
            ImGui::Render();
        }
        REQUIRE(clicked);
        const auto clickedDestination = view.TakeNativePanelClear();
        REQUIRE(clickedDestination == Extensions::EditorActivitySide::Bottom);
        workspace.ProcessCommand({.command = EditorWorkspaceViewCommand::ChangeActivePanel,
                                  .targetIndex = static_cast<int>(*clickedDestination),
                                  .stringPayload = std::string{}});
        CHECK(workspace.ViewModel().DockLayout().bottom.full.empty());
        CHECK(workspace.ViewModel().DockLayout().left.full == leftPanel);
    }

    void CheckQueuedMoveRetirement(ExtensionActivityView &view, const std::shared_ptr<Extensions::EditorActivityHost> &host,
                                   const Extensions::EditorSurfaceProviderIdentity &provider, Extensions::ExtensionManager &manager,
                                   const RecordingRenderer &renderer) {
        host->Update();
        view.Update();
        static_cast<void>(view.TakeNativePanelClear());
        REQUIRE(view.QueueMove(provider, "fixture.activity", {Extensions::EditorActivitySide::Left, 0, 0}));
        manager.UnloadExtension("fixture.package");
        CHECK_FALSE(view.HasDrawer(Extensions::EditorActivitySide::Left));
        host->Update();
        view.Update();
        CHECK(view.Count(false, 0) == 0);
        CHECK(renderer.destroys == 1);
        CHECK_FALSE(view.TakeNativePanelClear().has_value());
        CHECK(renderer.creates == 1);
        CHECK_FALSE(view.QueueMove(provider, "fixture.activity", {Extensions::EditorActivitySide::Left, 0, 0}));
    }

    TEST_CASE("Actual activity GUI retains uploaded SVG textures across frames and withdraws them after provider retirement",
              "[unit][editor][Activity][ABI]") {
        Horo::Tests::EditorActivityPackage package;
        JobSystem jobs;
        auto host = std::make_shared<Extensions::EditorActivityHost>(jobs, Horo::Tests::EditorCompositionPolicy());
        Extensions::ExtensionManager manager{nullptr,
                                             Extensions::ExtensionHostProfile::Interactive,
                                             {HORO_EDITOR_ACTIVITY_HOST_CAPABILITY, HORO_EDITOR_CUSTOM_UI_HOST_CAPABILITY},
                                             Horo::Tests::CreateAcceptingArtifactGate(),
                                             {},
                                             {},
                                             Extensions::ExtensionEditorHosts{.activities = host}};
        REQUIRE(manager.LoadExtension(package.root.string()).HasValue());
        host->Update();
        Runtime::RuntimeSceneService runtimeScene;
        CancellationSource runtimeCancellation;
        REQUIRE(runtimeScene.Startup(runtimeCancellation.Token()).HasValue());
        EditorWorkspaceController workspace{package.root, runtimeScene};
        const auto leftPanel = workspace.ViewModel().DockLayout().left.full;
        REQUIRE_FALSE(leftPanel.empty());
        REQUIRE_FALSE(workspace.ViewModel().DockLayout().bottom.full.empty());
        Gui gui;
        RecordingRenderer renderer;
        ExtensionActivityView view{gui.context, host.get(), &renderer};
        view.Update();
        CHECK(renderer.creates == 1);
        CHECK(view.Count(false, 0) == 1);
        const auto provider = host->Prepared().front().surface.descriptor.provider;
        REQUIRE(host->Registry().ToggleActivity(provider, "fixture.activity").HasValue());
        host->Update();
        view.Update();
        REQUIRE(view.HasDrawer(Extensions::EditorActivitySide::Left));
        REQUIRE(view.TakeNativePanelClear() == Extensions::EditorActivitySide::Left);
        CheckDrawerFocusAndNarrowFrames(view);
        CheckCustomPlotThemes(view);
        CheckPlotAccessibility(view);
        CheckActivityModalInput(view);
        CheckStableLayoutCache(view);
        view.Update();
        CheckRailKeyboardFocus(view);
        CHECK(renderer.creates == 1);
        CHECK(renderer.destroys == 0);
        CheckPlacementAndStaleMove(view, host, provider, workspace, leftPanel);
        CheckBottomMouseActivation(view, host, workspace, leftPanel);
        CheckQueuedMoveRetirement(view, host, provider, manager, renderer);
    }

    TEST_CASE("Native custom identities retain every provider generation and owner epoch bit", "[editor][Composition][Identity]") {
        Gui gui;
        ImGui::NewFrame();
        ImGui::Begin("identity");
        const auto outer = ImGui::GetID("outside");
        Extensions::EditorSurfaceProviderIdentity provider{"identity.package", "identity.module", 1};
        const auto identity = [&](const auto &owner, std::string_view surface, std::uint64_t epoch) {
            const Ui::ScopedEditorUiIdentity scope{owner, surface, epoch};
            return ImGui::GetID("widget");
        };
        const auto first = identity(provider, "surface", 1);
        CHECK(first == identity(provider, "surface", 1));
        CHECK(first != identity(provider, "other.surface", 1));
        CHECK(first != identity(provider, "surface", (std::uint64_t{1} << 32) + 1));
        provider.activationGeneration = (std::uint64_t{1} << 32) + 1;
        CHECK(first != identity(provider, "surface", 1));
        provider = {"other.package", "identity.module", 1};
        CHECK(first != identity(provider, "surface", 1));
        provider = {"identity.package", "other.module", 1};
        CHECK(first != identity(provider, "surface", 1));
        CHECK(ImGui::GetID("outside") == outer);
        ImGui::End();
        ImGui::Render();
    }

}  // namespace

TEST_CASE("Workspace module shortcuts use committed overrides and suspend during modal input withdrawal", "[editor][extensions][keymap]") {
    using namespace Horo;
    using namespace Horo::Editor;
    Horo::Tests::EditorActivityPackage package{true};
    JobSystem jobs{JobSystemConfig{.workerCount = 1, .maxQueuedJobs = 8}};
    auto host = std::make_shared<Extensions::EditorActivityHost>(jobs, Horo::Tests::EditorCompositionPolicy());
    Extensions::ExtensionManager manager{nullptr,
                                         Extensions::ExtensionHostProfile::Interactive,
                                         {HORO_EDITOR_ACTIVITY_HOST_CAPABILITY, HORO_EDITOR_CUSTOM_UI_HOST_CAPABILITY,
                                          HORO_EDITOR_COMMAND_HOST_CAPABILITY},
                                         Horo::Tests::CreateAcceptingArtifactGate(),
                                         {},
                                         {},
                                         Extensions::ExtensionEditorHosts{.activities = host}};
    REQUIRE(manager.LoadExtension(package.root.string()).HasValue());
    host->Update();
    const auto initial = host->Prepared().front().revision;
    Gui gui;
    gui.settings.settings.keymap.profile.overrides.push_back({Input::ActionId{"fixture.command.run"}, {*ParseEditorShortcut("Ctrl+F3")}});
    ++gui.settings.revision;
    RecordingRenderer renderer;
    ExtensionActivityView view{gui.context, host.get(), &renderer};
    const auto frame = [&](const bool admitted) {
        ImGui::NewFrame();
        ImGui::Begin("Module command workspace");
        view.Update();
        view.SetInputAdmitted(admitted);
        ImGui::End();
        ImGui::Render();
    };
    frame(false);
    auto &io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    io.AddKeyEvent(ImGuiKey_F3, true);
    frame(false);
    host->Update();
    CHECK(host->Prepared().front().revision == initial);
    io.AddKeyEvent(ImGuiKey_F3, false);
    frame(true);
    io.AddKeyEvent(ImGuiKey_F3, true);
    frame(true);
    CHECK(host->QueueCommand("fixture.command.run").HasError());
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{2};
    do {
        host->Update();
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    } while (host->Prepared().front().revision == initial && std::chrono::steady_clock::now() < deadline);
    CHECK(host->Prepared().front().revision > initial);
    io.AddKeyEvent(ImGuiKey_F3, false);
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    frame(true);
}
