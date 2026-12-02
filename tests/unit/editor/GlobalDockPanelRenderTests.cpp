#include "Horo/Editor/DefaultWorkspacePanels.h"
#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Editor/EditorDataBus.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorSettingsService.h"
#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "Horo/Editor/PartitionedWorldWorkspace.h"
#include "Horo/Editor/WorkspacePanelContext.h"
#include "Horo/Editor/WorkspacePanelRegistry.h"
#include "Horo/Foundation/BuildOutputStore.h"
#include "Horo/Foundation/DataBus.h"
#include "Horo/Foundation/Logging/StructuredLogStore.h"
#include "Horo/Foundation/OperationStore.h"
#include "OwnedTestDirectory.h"
#include "WorldCompositionSourceTestSupport.h"
#include "assets/browser/ContentBrowserModel.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/world/WorldWorkspacePresentation.h"
#include "editor/screens/workspace/assets/browser/ContentBrowserWorkspacePresentation.h"
#include "editor/screens/workspace/docking/WorkspacePathText.h"
#include "editor/screens/workspace/panels/global_dock/GlobalDockBuiltInPanes.h"
#include "editor/screens/workspace/panels/global_dock/GlobalDockPaneChrome.h"
#include "editor/screens/workspace/panels/global_dock/GlobalDockPaneLayout.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/AssetBrowserWorkspaceCommand.h"
#include "editor/screens/workspace/panels/global_dock/panes/platform/PlatformDiagnosticsPane.h"
#include "editor/screens/workspace/panels/world_composition/WorldCompositionTab.h"
#include "runtime/assets/importer/builtin/obj_mesh/ObjMeshImporter.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <imgui.h>
#include <memory>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace {
    /** @brief Records presentation queries without any service, SDK or mutable queue ownership. */
    class TestPlatformDiagnostics final : public Horo::PlatformServices::IPlatformDiagnostics {
    public:
        mutable unsigned queries{};
        unsigned commands{};
        bool allowCommand{};

        [[nodiscard]] Horo::Result<Horo::PlatformServices::PlatformDiagnosticsSnapshot> Query() const override {
            ++queries;
            Horo::PlatformServices::PlatformDiagnosticsSnapshot snapshot;
            snapshot.offline.active = 17;
            snapshot.offline.activeCapacity = 64;
            snapshot.offline.retained = 23;
            snapshot.offline.retainedCapacity = 256;
            snapshot.canSuspendPending = allowCommand;
            return Horo::Result<Horo::PlatformServices::PlatformDiagnosticsSnapshot>::Success(snapshot);
        }

        [[nodiscard]] Horo::Result<std::size_t> SuspendPending(Horo::PlatformServices::PlatformProviderGeneration,
                                                               Horo::PlatformServices::PlatformOfflineQueueGeneration) override {
            ++commands;
            return Horo::Result<std::size_t>::Success(0);
        }
    };

    class TestGlobalDockPane final : public Horo::Editor::IGlobalDockPane {
    public:
        TestGlobalDockPane() : IGlobalDockPane("test.global_dock") {}

        [[nodiscard]] std::string_view Id() const noexcept override {
            return "test.global_dock.custom";
        }

        [[nodiscard]] std::string_view LabelKey() const noexcept override {
            return "workspace.global_dock.tab.custom";
        }

        void Draw(const Horo::Editor::GlobalDockPaneDrawContext &) override {}
    };

    class TestLocalization final : public Horo::Editor::ILocalizationService {
    public:
        [[nodiscard]] const std::string &Get(const std::string_view, const std::string_view localKey) const override {
            std::string_view value = localKey;
            if (localKey == "workspace.global_dock.tab.assets")
                value = "Assets";
            else if (localKey == "workspace.global_dock.tab.console")
                value = "Console";
            else if (localKey == "workspace.global_dock.tab.mcp")
                value = "MCP";
            else if (localKey == "workspace.global_dock.tab.performance")
                value = "Perf";
            else if (localKey == "workspace.global_dock.tab.physics")
                value = "Physics";
            else if (localKey == "workspace.global_dock.tab.audio")
                value = "Audio";
            else if (localKey == "workspace.global_dock.tab.network")
                value = "Net";
            else if (localKey == "workspace.global_dock.tab.localization")
                value = "L10n";

            const auto [entry, inserted] = values_.try_emplace(std::string(localKey), value);
            static_cast<void>(inserted);
            return entry->second;
        }

    private:
        mutable std::unordered_map<std::string, std::string> values_;
    };

    TEST_CASE("Global dock exposes the default tabs", "[unit][editor][gui]") {
        using namespace Horo::Editor;

        const std::array expected{
            GlobalDockTab::Assets,      GlobalDockTab::Console, GlobalDockTab::BuildOutput, GlobalDockTab::Operations, GlobalDockTab::Mcp,
            GlobalDockTab::Performance, GlobalDockTab::Physics, GlobalDockTab::Audio,       GlobalDockTab::Network,
        };
        REQUIRE((DefaultGlobalDockTabs() == expected));

        auto panel = MakeDefaultGlobalDockPanel();
        REQUIRE((panel.ActivePaneId() == BuiltInGlobalDockPaneId(GlobalDockTab::Assets)));
        REQUIRE((panel.ActivePaneId() == "horo.global_dock.assets"));
        REQUIRE(panel.RegisterPane(std::make_unique<TestGlobalDockPane>()));
        REQUIRE_FALSE(panel.RegisterPane(std::make_unique<TestGlobalDockPane>()));
        REQUIRE(panel.ActivatePane("test.global_dock.custom"));
        REQUIRE((panel.ActivePaneId() == "test.global_dock.custom"));
        REQUIRE_FALSE(panel.ActivatePane("test.global_dock.missing"));
    }

    TEST_CASE("Global dock layout gives the content all space below the toolbar", "[unit][editor][gui]") {
        using namespace Horo::Editor;

        const GlobalDockPaneRegions regions =
            ResolveGlobalDockPaneRegions({10.0F, 20.0F}, 800.0F, 300.0F, {.hasToolbar = true, .leftRailWidth = 42.0F});
        const GlobalDockPaneMetrics metrics = ResolveGlobalDockPaneMetrics();
        REQUIRE((regions.contentOrigin.x == 52.0F));
        REQUIRE((regions.contentOrigin.y == 20.0F + metrics.toolbarHeight));
        REQUIRE((regions.contentWidth == 758.0F));
        REQUIRE((regions.contentHeight == 300.0F - metrics.toolbarHeight));
        REQUIRE((regions.leftRailHeight == regions.contentHeight));
    }

    TEST_CASE("Global dock search yields space to trailing controls at every width", "[unit][editor][gui]") {
        using namespace Horo::Editor;

        REQUIRE((ResolveGlobalDockSearchWidth(800.0F, 500.0F) == 280.0F));
        REQUIRE((ResolveGlobalDockSearchWidth(400.0F, 500.0F) == 1.0F));
        REQUIRE((ResolveGlobalDockSearchWidth(800.0F, -20.0F) == 780.0F));
    }

    TEST_CASE("Default workspace composes module-provided global dock panes", "[unit][editor][gui]") {
        using namespace Horo::Editor;

        int factoryCalls = 0;
        const std::array<GlobalDockPaneFactory, 1> factories{
            [&factoryCalls] {
            ++factoryCalls;
            return std::make_unique<TestGlobalDockPane>();
        },
        };
        WorkspacePanelRegistry registry;
        RegisterDefaultWorkspacePanels(registry, factories);
        REQUIRE((factoryCalls == 1));
        const auto world = std::ranges::find_if(registry.GetAllPanels(), [](const auto &panel) {
            return panel->GetId() == "horo.world_composition";
        });
        REQUIRE(world != registry.GetAllPanels().end());
        CHECK((*world)->GetDefaultDockArea() == WorkspaceDockArea::Document);
        CHECK((*world)->GetDisplayName() == "workspace.panel.world_composition");

        const auto &panels = registry.GetAllPanels();
        REQUIRE(std::ranges::any_of(panels, [](const std::shared_ptr<IWorkspacePanel> &panel) {
            return panel->GetId() == "horo.input_mapping";
        }));
        const auto globalDock = std::ranges::find_if(panels, [](const std::shared_ptr<IWorkspacePanel> &panel) {
            return panel->GetId() == "horo.global_dock";
        });
        REQUIRE((globalDock != panels.end()));
        auto concreteDock = std::dynamic_pointer_cast<GlobalDockPanel>(*globalDock);
        REQUIRE(concreteDock);
        CHECK(concreteDock->ActivatePane("horo.global_dock.platform"));
        REQUIRE(concreteDock->ActivatePane("test.global_dock.custom"));
    }

    TEST_CASE("Content browser exposes absolute folders assets and breadcrumbs", "[unit][editor][gui]") {
        using namespace Horo;
        using namespace Horo::Assets;
        using namespace Horo::Editor;

        const std::filesystem::path projectRoot =
            std::filesystem::temp_directory_path() /
            ("horo-content-browser-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        const std::filesystem::path assetRoot = projectRoot / "assets";
        const std::filesystem::path shotguns = assetRoot / "Props/Guns/Shotguns";
        std::filesystem::create_directories(shotguns);
        {
            std::ofstream payload(assetRoot / "root.horoasset", std::ios::binary);
            payload << "asset";
        }

        AssetRegistry registry;
        const auto report = registry.Publish({
            AssetRecord{
                .id = AssetId::Parse("00112233-4455-6677-8899-aabbccddeeff").Value(),
                .type = AssetTypeId::Parse("core.mesh").Value(),
                .sourcePath = ProjectPath::Parse("assets/root.horoasset").Value(),
                .metadataPath = ProjectPath::Parse("assets/root.horoasset.horo").Value(),
            },
        });
        REQUIRE((report.status == AssetRegistryBuildStatus::Complete));

        const auto root = BuildContentBrowserDirectory(projectRoot, {}, registry.Snapshot());
        REQUIRE((std::filesystem::path{root.absoluteRootPath}.is_absolute()));
        REQUIRE((root.absoluteCurrentPath == root.absoluteRootPath));
        REQUIRE((root.entries.size() == 2));
        REQUIRE((root.entries[0].kind == ContentBrowserEntryKind::Directory));
        REQUIRE((root.entries[0].displayName == "Props"));
        REQUIRE((std::filesystem::path{root.entries[0].absolutePath}.is_absolute()));
        REQUIRE((root.entries[0].containedItemCount == 1));
        REQUIRE((root.entries[1].kind == ContentBrowserEntryKind::Asset));
        REQUIRE((root.entries[1].displayName == "root"));
        REQUIRE((root.entries[1].assetType == "core.mesh"));

        const auto nested = BuildContentBrowserDirectory(projectRoot, shotguns, registry.Snapshot());
        REQUIRE((nested.breadcrumbs.size() == 4));
        REQUIRE((nested.breadcrumbs[0].label == "assets"));
        REQUIRE((nested.breadcrumbs[1].label == "Props"));
        REQUIRE((nested.breadcrumbs[2].label == "Guns"));
        REQUIRE((nested.breadcrumbs[3].label == "Shotguns"));
        for (const auto &breadcrumb : nested.breadcrumbs) {
            REQUIRE((std::filesystem::path{breadcrumb.absolutePath}.is_absolute()));
            REQUIRE((breadcrumb.absolutePath.find("..") == std::string::npos));
        }
        REQUIRE((!IsContentBrowserDirectoryTargetAllowed(assetRoot, "Props")));
        REQUIRE((!IsContentBrowserDirectoryTargetAllowed(assetRoot, projectRoot)));

        std::error_code cleanupError;
        std::filesystem::remove_all(projectRoot, cleanupError);
    }

    TEST_CASE("Content browser defers mesh payload preview generation", "[unit][editor][gui]") {
        using namespace Horo;
        using namespace Horo::Editor;

        const std::filesystem::path projectRoot =
            std::filesystem::temp_directory_path() /
            ("horo-content-browser-legacy-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        const std::filesystem::path assetRoot = projectRoot / "assets/Meshes";
        std::filesystem::create_directories(assetRoot);
        const std::filesystem::path assetPath = assetRoot / "legacy.horoasset";

        {
            std::ofstream output(assetPath);
            output << "mesh payload is decoded by the asynchronous preview provider";
        }
        {
            std::ofstream metadata(assetPath.string() + ".meta");
            metadata << R"({"sourceFile":"/tmp/legacy.obj","type":"core.mesh"})";
        }

        Assets::AssetImporterCatalog importerCatalog;
        REQUIRE((Assets::RegisterObjMeshImporter(importerCatalog).HasValue()));
        auto publishedCatalog = importerCatalog.Publish();
        REQUIRE(publishedCatalog.HasValue());
        const ContentBrowserDirectory directory = BuildContentBrowserDirectory(projectRoot, assetRoot, {}, publishedCatalog.Value().get());
        REQUIRE((directory.readable));
        REQUIRE((directory.entries.size() == 1));
        REQUIRE((directory.entries[0].displayName == "legacy"));
        REQUIRE((directory.entries[0].assetType == "core.mesh"));
        REQUIRE((!directory.entries[0].registered));
        REQUIRE((std::filesystem::path{directory.entries[0].absoluteMetadataPath}.is_absolute()));
        REQUIRE((directory.entries[0].importerContributionId == "horo.asset-importer.obj-mesh"));
        REQUIRE((directory.entries[0].importerModuleId == "horo.builtin.assets.importer.obj"));
        REQUIRE((directory.entries[0].importerModuleVersion == "1.0.0"));
        REQUIRE((directory.entries[0].previewFallback == Assets::AssetPreviewFallback::Mesh));
        REQUIRE((!directory.entries[0].previewImage.IsValid()));

        std::error_code cleanupError;
        std::filesystem::remove_all(projectRoot, cleanupError);
    }

    Horo::Editor::EditorWorkspaceViewCommandData RenderAtWidth(
        const float width, const char *windowId, Horo::Editor::GlobalDockPanel &panel, const Horo::Editor::EditorGuiContext &context,
        const Horo::Editor::ContentBrowserLoadState loadState = Horo::Editor::ContentBrowserLoadState::Ready) {
        using namespace Horo::Editor;

        EditorWorkspaceViewModel viewModel;
        viewModel.ContentBrowser().directory = ContentBrowserDirectory{
            .absoluteRootPath = "/tmp/HoroProject/assets",
            .absoluteCurrentPath = "/tmp/HoroProject/assets/Props",
            .breadcrumbs =
                {
                    ContentBrowserBreadcrumb{.label = "assets", .absolutePath = "/tmp/HoroProject/assets"},
                    ContentBrowserBreadcrumb{.label = "Props", .absolutePath = "/tmp/HoroProject/assets/Props"},
                },
            .entries =
                {
                    ContentBrowserEntry{
                        .kind = ContentBrowserEntryKind::Directory,
                        .absolutePath = "/tmp/HoroProject/assets/Props/Guns",
                        .displayName = "Guns",
                    },
                    ContentBrowserEntry{
                        .kind = ContentBrowserEntryKind::Asset,
                        .absolutePath = "/tmp/HoroProject/assets/Props/crate.horoasset",
                        .displayName = "crate.horoasset",
                        .assetId = "00112233-4455-6677-8899-aabbccddeeff",
                        .assetType = "core.mesh",
                    },
                    ContentBrowserEntry{
                        .kind = ContentBrowserEntryKind::Asset,
                        .absolutePath = "/tmp/HoroProject/assets/Props/wall.horoasset",
                        .displayName = "wall.horoasset",
                        .assetId = "10112233-4455-6677-8899-aabbccddeeff",
                        .assetType = "core.texture",
                    },
                },
            .readable = true,
            .loadState = loadState,
        };
        EditorWorkspaceViewCommandData command;
        ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
        ImGui::SetNextWindowSize(ImVec2(width + 20.0F, 260.0F));
        ImGui::Begin(windowId, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove);
        panel.DrawPanel(ImGui::GetCursorScreenPos(), ImVec2(width, 220.0F), viewModel, command, context);
        ImGui::End();
        return command;
    }
}  // namespace

TEST_CASE("Content browser renders responsive layouts and every dock tab", "[unit][editor][gui]") {
    using namespace Horo;
    using namespace Horo::Editor;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280.0F, 720.0F);
    io.DeltaTime = 1.0F / 60.0F;
    io.Fonts->AddFontDefault();
    static_cast<void>(io.Fonts->Build());

    EngineDataBus engineEvents;
    EditorDataBus editorEvents;
    TestLocalization localization;
    ImFont *defaultFont = io.Fonts->Fonts.front();
    const Theme::Fonts fonts{.sans = defaultFont, .sansCompact = defaultFont, .sansEmphasis = defaultFont};
    const ThemeContext theme{.fonts = fonts};
    const EditorSettingsSnapshot settings{};
    const EditorGuiContext context{.engineEvents = engineEvents,
                                   .editorEvents = editorEvents,
                                   .localization = localization,
                                   .theme = theme,
                                   .settings = settings};
    auto panel = MakeDefaultGlobalDockPanel();

    ImGui::NewFrame();
    RenderAtWidth(600.0F, "ContentBrowserWide", panel, context);
    ImGui::Render();

    ImGui::NewFrame();
    RenderAtWidth(260.0F, "ContentBrowserNarrow", panel, context);
    ImGui::Render();

    ImGui::NewFrame();
    RenderAtWidth(600.0F, "ContentBrowserLoading", panel, context, ContentBrowserLoadState::Loading);
    ImGui::Render();

    ImGui::NewFrame();
    RenderAtWidth(600.0F, "ContentBrowserError", panel, context, ContentBrowserLoadState::Error);
    ImGui::Render();

    for (const GlobalDockTab tab : DefaultGlobalDockTabs()) {
        auto tabPanel = MakeDefaultGlobalDockPanel(tab);
        ImGui::NewFrame();
        RenderAtWidth(900.0F, "GlobalDockTabMatrix", tabPanel, context);
        ImGui::Render();
        ImGui::NewFrame();
        RenderAtWidth(260.0F, "GlobalDockNarrowTabMatrix", tabPanel, context);
        ImGui::Render();
        REQUIRE((tabPanel.ActivePaneId() == BuiltInGlobalDockPaneId(tab)));
    }

    TestPlatformDiagnostics platformDiagnostics;
    auto platformPanel = MakeDefaultGlobalDockPanel();
    REQUIRE(platformPanel.RegisterPane(std::make_unique<PlatformDiagnosticsPane>()));
    REQUIRE(platformPanel.ActivatePane("horo.global_dock.platform"));
    PanelContext platformContext{.dataBus = editorEvents, .platformDiagnostics = &platformDiagnostics};
    platformPanel.OnAttach(platformContext);
    for (const bool allowed : {false, true}) {
        platformDiagnostics.allowCommand = allowed;
        for (const float width : {260.0F, 900.0F}) {
            ImGui::NewFrame();
            RenderAtWidth(width, "PlatformDiagnosticsMatrix", platformPanel, context);
            ImGui::Render();
        }
    }
    CHECK(platformDiagnostics.queries == 4);
    CHECK(platformDiagnostics.commands == 0);
    platformPanel.OnDetach();
    ImGui::NewFrame();
    RenderAtWidth(260.0F, "PlatformDiagnosticsDetached", platformPanel, context);
    ImGui::Render();
    CHECK(platformDiagnostics.queries == 4);

    Log::StructuredLogStore logStore{8};
    for (std::size_t level = 0; level < 5; ++level) {
        logStore.Append(Log::StructuredLogRecord{
            .sequence = level + 1U,
            .timestampUtc = std::chrono::system_clock::now(),
            .level = static_cast<Log::Level>(level),
            .category = "editor.console.test",
            .message = "Live structured log row",
        });
    }
    auto liveConsole = MakeDefaultGlobalDockPanel(GlobalDockTab::Console);
    PanelContext panelContext{.dataBus = editorEvents, .logQuery = &logStore};
    liveConsole.OnAttach(panelContext);
    ImGui::NewFrame();
    RenderAtWidth(900.0F, "LiveConsoleRows", liveConsole, context);
    ImGui::Render();
    liveConsole.OnDetach();

    BuildOutputStore buildOutputStore{16};
    const std::array renderedBuildRecords{
        BuildOutputRecord{.timestampUtc = std::chrono::system_clock::now(),
                          .result = BuildOutputResult::Succeeded,
                          .stage = "compile",
                          .message = "Build succeeded"},
        BuildOutputRecord{.timestampUtc = std::chrono::system_clock::now(),
                          .result = BuildOutputResult::Failed,
                          .stage = "link",
                          .message = "Build failed"},
        BuildOutputRecord{.timestampUtc = std::chrono::system_clock::now(),
                          .result = BuildOutputResult::Cached,
                          .stage = "cook",
                          .message = "Cache hit"},
        BuildOutputRecord{.timestampUtc = std::chrono::system_clock::now(),
                          .result = BuildOutputResult::Cancelled,
                          .stage = "package",
                          .message = "Build cancelled"},
        BuildOutputRecord{.timestampUtc = std::chrono::system_clock::now(),
                          .result = BuildOutputResult::TimedOut,
                          .stage = "package",
                          .message = "Build timed out"},
        BuildOutputRecord{.timestampUtc = std::chrono::system_clock::now(),
                          .severity = DiagnosticSeverity::Error,
                          .stage = "validate",
                          .message = "Validation error"},
        BuildOutputRecord{.timestampUtc = std::chrono::system_clock::now(),
                          .severity = DiagnosticSeverity::Warning,
                          .stage = "compile",
                          .message = "Compiler warning"},
        BuildOutputRecord{.timestampUtc = std::chrono::system_clock::now(),
                          .severity = DiagnosticSeverity::Note,
                          .stage = "resolve",
                          .message = "Resolution note"},
        BuildOutputRecord{.timestampUtc = std::chrono::system_clock::now(),
                          .severity = DiagnosticSeverity::Fatal,
                          .stage = "compile",
                          .code = DiagnosticCode{"shader.compile.abort"},
                          .message = "Unable to compile shader",
                          .source = DiagnosticSourceLocation{.absolutePath = "/tmp/HoroProject/assets/shader.glsl", .line = 12}},
    };
    for (const BuildOutputRecord &record : renderedBuildRecords)
        buildOutputStore.Append(record);
    OperationStore operationStore{8, 8};
    const auto operationId = operationStore.Begin({.kind = OperationKind::Cook,
                                                   .title = "Cook assets",
                                                   .phase = "cook",
                                                   .message = "4 of 8",
                                                   .progress = 0.5F,
                                                   .cancellable = true,
                                                   .requestCancel = [] {
    }});
    REQUIRE(operationId.has_value());
    REQUIRE(
        operationStore.Update(*operationId, {.state = OperationState::Running, .phase = "cook", .message = "4 of 8", .progress = 0.5F}));

    PanelContext activityContext{.dataBus = editorEvents,
                                 .buildOutputQuery = &buildOutputStore,
                                 .operationQuery = &operationStore,
                                 .operationControl = &operationStore};
    BuildOutputStore clickableBuildOutputStore{4};
    const std::filesystem::path diagnosticPath{u8"/tmp/HoroProject/assets/g\u00f6lge-\u0131\u015f\u0131k.glsl"};
    clickableBuildOutputStore.Append(BuildOutputRecord{
        .timestampUtc = std::chrono::system_clock::now(),
        .severity = DiagnosticSeverity::Error,
        .stage = "compile",
        .message = "Clickable diagnostic",
        .source = DiagnosticSourceLocation{.absolutePath = WorkspacePathText(diagnosticPath), .line = 12, .column = 3},
    });
    PanelContext clickableActivityContext{.dataBus = editorEvents, .buildOutputQuery = &clickableBuildOutputStore};
    auto clickableBuild = MakeDefaultGlobalDockPanel(GlobalDockTab::BuildOutput);
    clickableBuild.OnAttach(clickableActivityContext);
    auto liveBuild = MakeDefaultGlobalDockPanel(GlobalDockTab::BuildOutput);
    liveBuild.OnAttach(activityContext);
    const GlobalDockPaneMetrics buildMetrics = ResolveGlobalDockPaneMetrics();
    const float buildRowClickY = ImGui::GetStyle().WindowPadding.y + 36.0F + buildMetrics.toolbarHeight + buildMetrics.tableHeaderHeight +
                                 buildMetrics.tableRowHeight * 0.5F;
    io.AddMousePosEvent(80.0F, buildRowClickY);
    ImGui::NewFrame();
    RenderAtWidth(900.0F, "ClickableBuildRow", clickableBuild, context);
    ImGui::Render();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    ImGui::NewFrame();
    RenderAtWidth(900.0F, "ClickableBuildRow", clickableBuild, context);
    ImGui::Render();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    ImGui::NewFrame();
    const EditorWorkspaceViewCommandData diagnosticCommand = RenderAtWidth(900.0F, "ClickableBuildRow", clickableBuild, context);
    ImGui::Render();
    REQUIRE((diagnosticCommand.command == EditorWorkspaceViewCommand::OpenDiagnosticSource));
    REQUIRE(diagnosticCommand.diagnosticSource.has_value());
    REQUIRE((diagnosticCommand.diagnosticSource->absolutePath == diagnosticPath));
    REQUIRE((diagnosticCommand.diagnosticSource->line == 12U));
    REQUIRE((diagnosticCommand.diagnosticSource->column == 3U));
    clickableBuild.OnDetach();
    clickableBuildOutputStore.Append(BuildOutputRecord{
        .timestampUtc = std::chrono::system_clock::now(),
        .severity = DiagnosticSeverity::Error,
        .stage = "compile",
        .message = "Diagnostic published while the panel is detached",
        .source = DiagnosticSourceLocation{.absolutePath = "/tmp/HoroProject/assets/reopened.glsl", .line = 27, .column = 9},
    });
    clickableBuild.OnAttach(clickableActivityContext);
    io.AddMousePosEvent(80.0F, buildRowClickY + buildMetrics.tableRowHeight);
    ImGui::NewFrame();
    RenderAtWidth(900.0F, "ReopenedBuildRow", clickableBuild, context);
    ImGui::Render();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    ImGui::NewFrame();
    RenderAtWidth(900.0F, "ReopenedBuildRow", clickableBuild, context);
    ImGui::Render();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    ImGui::NewFrame();
    const EditorWorkspaceViewCommandData reopenedCommand = RenderAtWidth(900.0F, "ReopenedBuildRow", clickableBuild, context);
    ImGui::Render();
    REQUIRE((reopenedCommand.command == EditorWorkspaceViewCommand::OpenDiagnosticSource));
    REQUIRE(reopenedCommand.diagnosticSource.has_value());
    REQUIRE((reopenedCommand.diagnosticSource->absolutePath == "/tmp/HoroProject/assets/reopened.glsl"));
    REQUIRE((reopenedCommand.diagnosticSource->line == 27U));
    REQUIRE((reopenedCommand.diagnosticSource->column == 9U));
    clickableBuild.OnDetach();
    ImGui::NewFrame();
    RenderAtWidth(900.0F, "LiveBuildRows", liveBuild, context);
    ImGui::Render();
    ImGui::NewFrame();
    RenderAtWidth(260.0F, "LiveBuildRowsNarrow", liveBuild, context);
    ImGui::Render();
    liveBuild.OnDetach();

    auto liveOperations = MakeDefaultGlobalDockPanel(GlobalDockTab::Operations);
    liveOperations.OnAttach(activityContext);
    ImGui::NewFrame();
    RenderAtWidth(900.0F, "LiveOperationRows", liveOperations, context);
    ImGui::Render();
    ImGui::NewFrame();
    RenderAtWidth(260.0F, "LiveOperationRowsNarrow", liveOperations, context);
    ImGui::Render();
    liveOperations.OnDetach();

    ImGui::DestroyContext();
}

namespace {
    void DrawWorldCompositionFrame(Horo::Editor::WorldCompositionTab &tab, const Horo::Editor::EditorWorkspaceViewModel &vm,
                                   const Horo::Editor::EditorGuiContext &context, const float width) {
        ImGui::NewFrame();
        ImGui::SetNextWindowSize({width, 600});
        ImGui::Begin("WorldCompositionRender", nullptr, ImGuiWindowFlags_NoSavedSettings);
        Horo::Editor::EditorWorkspaceViewCommandData command;
        tab.DrawPanel(ImGui::GetWindowPos(), ImGui::GetWindowSize(), vm, command, context);
        ImGui::End();
        ImGui::Render();
        CHECK(command.command == Horo::Editor::EditorWorkspaceViewCommand::None);
    }
}  // namespace

TEST_CASE("World Composition renders empty populated filtered error and narrow localized states", "[unit][editor][gui][world_browser]") {
    using namespace Horo;
    using namespace Horo::Editor;
    ImGui::CreateContext();
    auto &io = ImGui::GetIO();
    io.DisplaySize = {1280, 720};
    io.DeltaTime = 1.0F / 60.0F;
    io.IniFilename = nullptr;
    io.Fonts->AddFontDefault();
    static_cast<void>(io.Fonts->Build());
    EngineDataBus engineEvents;
    EditorDataBus editorEvents;
    TestLocalization localization;
    auto *font = io.Fonts->Fonts.front();
    const Theme::Fonts fonts{.sans = font, .sansCompact = font, .sansEmphasis = font};
    const ThemeContext theme{.fonts = fonts};
    const EditorSettingsSnapshot settings{};
    const EditorGuiContext context{.engineEvents = engineEvents,
                                   .editorEvents = editorEvents,
                                   .localization = localization,
                                   .theme = theme,
                                   .settings = settings};
    const auto owner = Assets::AssetId::Parse("00000000-0000-0000-0000-000000000009").Value();
    PartitionedWorldWorkspace workspace{owner};
    const auto document = DecodePartitionedWorldDocument(WorldCompositionTests::WorldSource()).Value();
    const auto source = workspace.Open(document).Value();
    WorldCompositionTab tab;
    EditorWorkspaceViewModel vm;
    for (const int state : {0, 1, 2, 3, 4}) {
        if (state == 1) {
            vm.World().document = source;
            vm.World().browser = workspace.Browse({}, source->fence).Value();
        }
        if (state == 2) {
            vm.World().browserQuery.search = "no match";
            vm.World().browser = workspace.Browse(vm.World().browserQuery, source->fence).Value();
        }
        if (state == 3)
            vm.World().documentError = MakeError(WorldDocumentErrors::Capacity);
        if (state == 4) {
            vm.World().document.reset();
            vm.World().browser.reset();
        }
        for (const float width : {260.0F, 900.0F})
            DrawWorldCompositionFrame(tab, vm, context, width);
    }
    tab.OnDetach();
    ImGui::DestroyContext();
}

TEST_CASE("Content browser publishes real asset and native roots and hides source leases", "[editor][content-browser][source]") {
    using namespace Horo::Editor;
    Horo::Tests::OwnedTestDirectory owned{"content roots"};
    const auto project = owned.Path() / u8"My Game ö_日本";
    const auto assets = project / "Assets";
    const auto scripts = assets / "Scripts";
    const auto source = project / "source";
    std::filesystem::create_directories(scripts);
    std::ofstream(scripts / "Run.horo_script") << "return {}";
    std::ofstream(scripts / "Run.horo_script.meta") << "{}";
    std::ofstream(scripts / "Run.horo_script.horo-source.lock");
    const auto initial = BuildContentBrowserDirectory(project, {}, {});
    REQUIRE(initial.roots.size() == 1);
    CHECK(initial.roots.front().kind == ContentBrowserRootKind::Assets);
    REQUIRE(initial.entries.size() == 1);
    CHECK(initial.entries.front().containedItemCount == 1);
    std::filesystem::create_directories(source / "gameplay");
    std::ofstream(source / "gameplay/Slide.cpp") << "void slide() {}";
    std::ofstream(source / "gameplay/Slide.cpp.horo-source.lock");
    const auto native = BuildContentBrowserDirectory(project, source / "gameplay", {});
    REQUIRE(native.roots.size() == 2);
    CHECK(native.roots.back().kind == ContentBrowserRootKind::NativeSources);
    CHECK(native.rootKind == ContentBrowserRootKind::NativeSources);
    const auto expectedRoot = std::filesystem::weakly_canonical(source).u8string();
    CHECK(native.absoluteRootPath == std::string(expectedRoot.begin(), expectedRoot.end()));
    REQUIRE(native.entries.size() == 1);
    CHECK(native.entries.front().displayName == "Slide.cpp");
    CHECK_FALSE(native.entries.front().registered);
    CHECK(native.entries.front().assetId.empty());
    CHECK_FALSE(IsProjectContentBrowserDirectoryTargetAllowed(project, owned.Path()));
    CHECK(std::filesystem::exists(scripts / "Run.horo_script.horo-source.lock"));
    CHECK(std::filesystem::exists(source / "gameplay/Slide.cpp.horo-source.lock"));
}

TEST_CASE("Asset Browser workspace routing retains independently queued actions", "[editor][content-browser]") {
    using namespace Horo::Editor;
    const auto directory = std::filesystem::temp_directory_path();
    const auto asset = directory / "sample.horo_script";
    EditorWorkspaceViewCommandData command;

    ApplyAssetBrowserCommand(AssetBrowserImportRequest{directory}, command);
    command.sourceTextInputOwned = true;
    ApplyAssetBrowserCommand(SourceOpenRequest{.path = asset, .origin = SourceOpenOrigin::AssetActivation}, command);
    REQUIRE(command.menuInvocation);
    CHECK(command.menuInvocation->action == EditorMenuAction::ImportAssets);
    CHECK(command.menuInvocation->assetDestination == directory);
    CHECK(command.sourceTextInputOwned);
    CHECK(command.command == EditorWorkspaceViewCommand::OpenSourceFile);
    REQUIRE(command.sourceOpenRequest);
    CHECK(command.sourceOpenRequest->path == asset);
    CHECK(command.sourceOpenRequest->origin == SourceOpenOrigin::AssetActivation);

    ApplyAssetBrowserCommand(AssetBrowserAction::Refresh, command);
    CHECK(command.command == EditorWorkspaceViewCommand::RefreshContentBrowser);
    CHECK_FALSE(command.menuInvocation);
    CHECK_FALSE(command.sourceOpenRequest);
}
