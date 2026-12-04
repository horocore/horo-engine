#include "Horo/Editor/PartitionedWorldWorkspace.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"
#include "Horo/Editor/WorkspacePanelContext.h"
#include "ViewportPanelRenderSupport.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/screen/EditorWorkspaceDependencies.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "EditorPlayState.h"
#include "editor/screens/workspace/world/WorldWorkspacePresentation.h"
#include "editor/screens/workspace/panels/viewport/ViewportPanel.h"
#include "editor/screens/workspace/viewport/WorldSourceToolCommand.h"
#include "helpers/editor_ui/WorldSourceViewportTestFixture.h"

#include <catch2/catch_test_macros.hpp>
#include <imgui.h>
#include <imgui_internal.h>
#include <limits>
#include <memory>
#include <string>
#include <string_view>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
    namespace WS = WorldStreaming;
    using Point = Math::WorldCoordinate64;

    using namespace Horo::Editor::Tests::WorldSourceViewport;

    WorldSourceViewportTool::View SourceView(const EditorWorkspaceViewModel &view) {
        const auto &binding = view.World().viewport;
        std::optional<WorldSourceViewportTool::Document> document;
        if (binding.snapshot)
            document = WorldSourceViewportTool::Document{binding.snapshot->fence, binding.snapshot->document.sources};
        return {.document = document,
                .globalOrigin = binding.globalOrigin,
                .viewRevision = binding.viewRevision,
                .viewportCamera = view.viewportCamera,
                .worldSourceError = view.World().sourceError,
                .sceneEditMode = view.playState == EditorPlayState::Idle};
    }

    /** @brief Reuses source-tool ImGui frames with the actual panel's routed input and presentation lifecycle. */
    struct PanelHarness : Harness {
        Horo::Editor::Tests::ViewportRenderSupport::FakeViewportSurface renderer;
        Input::RawInputCollector collector;
        Input::InputRouter router;
        Input::InputContextToken workspace =
            router.PushContext(Input::InputContextId{"editor.workspace"}, Input::InputContextKind::EditorWorkspace);
        ViewportPanel panel;
        Input::FrameNumber frame{1};

        PanelHarness() {
            PanelContext binding{.dataBus = editor,
                                 .viewportRenderer = &renderer,
                                 .inputRouter = &router,
                                 .workspaceInputContext = &workspace};
            panel.OnAttach(binding);
        }

        ~PanelHarness() {
            panel.OnDetach();
        }

        EditorWorkspaceViewCommandData StepPanel(const EditorWorkspaceViewModel &view, ImVec2 mouse, bool down) {
            auto &io = ImGui::GetIO();
            io.AddMousePosEvent(mouse.x, mouse.y);
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, down);
            Begin({640, 480});
            collector.BeginFrame(frame++);
            collector.SetPointerPosition(io.MousePos.x, io.MousePos.y);
            collector.SetPointerButton(Input::PointerButton::Primary, io.MouseDown[ImGuiMouseButton_Left]);
            router.BeginFrame(collector.Commit());
            EditorWorkspaceViewCommandData command;
            panel.DrawPanel({0, 0}, {640, 480}, view, command, context);
            End();
            return command;
        }
    };

    Assets::AssetId Owner() {
        std::array<std::uint8_t, 16> bytes{};
        bytes[0] = 42;
        return Assets::AssetId::FromBytes(bytes);
    }

    PartitionedWorldDocument Document() {
        PartitionedWorldDocument document{
            .settings = {.partition = WS::WorldPartitionId::Create(Owner().Bytes()).Value(),
                         .bounds = {},
                         .grid = WS::WorldCellQuantizationPolicy::Create({}, 1000, {-1, 1, -1, 1, -1, 1}, 1).Value()}};
        document.sources.push_back({.id = WS::StreamingSourceId::Create(1).Value(),
                                    .revision = WS::StreamingSourceRevision::Create(1).Value(),
                                    .shape = WS::StreamingSourceSphere{{}, 1000},
                                    .priority = WS::StreamingSourcePriority::Create(1).Value()});
        return document;
    }

    /** @brief Submits the typed source intent to the existing document dispatcher. */
    void ProcessSourceIntent(EditorWorkspaceController &controller, const Harness::StepResult &result) {
        REQUIRE(result.intent.has_value());
        controller.ProcessCommand({.command = EditorWorkspaceViewCommand::WorldSourceTool,
                                   .worldSource = std::make_shared<const WorldSourceToolCommand>(*result.intent)});
    }

    TEST_CASE("Actual viewport handle drag commits once through canonical source history", "[unit][editor][gui][world_document]") {
        Harness harness;
        PartitionedWorldWorkspace world{Owner()};
        const auto original = world.Open(Document()).Value();
        EditorWorkspaceViewModel view;
        view.World().viewport = {original, {}, 1};
        WorldSourceViewportTool tool;
        static_cast<void>(harness.Step(tool, SourceView(view), {320, 240}, false));
        CHECK(harness.Step(tool, SourceView(view), {320, 240}, true).captured);
        const auto preview = harness.Step(tool, SourceView(view), {340, 240}, true);
        CHECK(preview.captured);
        CHECK_FALSE(preview.intent);
        CHECK(world.Snapshot().Value() == original);
        const auto released = harness.Step(tool, SourceView(view), {340, 240}, false);
        REQUIRE(released.intent.has_value());
        CHECK(released.intent->action == WorldSourceToolAction::Edit);
        CHECK(released.intent->expected == original->fence);
        CHECK(released.intent->viewRevision == view.World().viewport.viewRevision);
        REQUIRE(released.intent->draft);
        const auto committed = world.EditSource({released.intent->expected, released.intent->source, *released.intent->draft});
        REQUIRE(committed.HasValue());
        CHECK(std::get<WS::StreamingSourceSphere>(committed.Value()->document.sources[0].shape).center != Point{});
        const auto undone = world.ReplaySources(committed.Value()->fence, false);
        REQUIRE(undone.HasValue());
        CHECK(std::get<WS::StreamingSourceSphere>(undone.Value()->document.sources[0].shape).center == Point{});
    }

    TEST_CASE("Hiding the actual viewport cancels a source drag before the same document is shown again",
              "[unit][editor][gui][world_document]") {
        PartitionedWorldWorkspace world{Owner()};
        const auto original = world.Open(Document()).Value();
        EditorWorkspaceViewModel view;
        view.World().viewport = {original, {}, 1};
        for (const bool hide : {false, true}) {
            PanelHarness harness;
            static_cast<void>(harness.StepPanel(view, {320, 240}, false));
            static_cast<void>(harness.StepPanel(view, {320, 240}, true));
            static_cast<void>(harness.StepPanel(view, {340, 240}, true));
            if (hide) {
                EditorWorkspaceViewCommandData route{.command = EditorWorkspaceViewCommand::SaveScene};
                harness.panel.OnPresentationHidden(route);
                CHECK(route.command == EditorWorkspaceViewCommand::SaveScene);
            }
            const auto released = harness.StepPanel(view, {340, 240}, false);
            CHECK(static_cast<bool>(released.worldSource) == !hide);
            if (!hide)
                CHECK(released.command == EditorWorkspaceViewCommand::WorldSourceTool);
            CHECK(world.Snapshot().Value() == original);
        }
    }

    TEST_CASE("Viewport play and revoked input never capture source gestures", "[unit][editor][gui][world_document]") {
        Harness harness;
        PartitionedWorldWorkspace world{Owner()};
        const auto original = world.Open(Document()).Value();
        EditorWorkspaceViewModel view;
        view.World().viewport = {original, {}, 1};
        bool eligible = true;
        SECTION("play") {
            view.playState = EditorPlayState::Playing;
        }
        SECTION("revoked input") {
            eligible = false;
        }
        WorldSourceViewportTool tool;
        static_cast<void>(harness.Step(tool, SourceView(view), {320, 240}, false, {.eligible = eligible}));
        const auto clicked = harness.Step(tool, SourceView(view), {320, 240}, true, {.eligible = eligible});
        CHECK_FALSE(clicked.captured);
        const auto released = harness.Step(tool, SourceView(view), {340, 240}, false, {.eligible = eligible});
        CHECK_FALSE(released.intent.has_value());
        CHECK(world.Snapshot().Value() == original);
    }

    TEST_CASE("Active source gesture cancels when its view origin or exact root changes", "[unit][editor][gui][world_document]") {
        Harness harness;
        PartitionedWorldWorkspace world{Owner()};
        const auto original = world.Open(Document()).Value();
        EditorWorkspaceViewModel view;
        view.World().viewport = {original, {}, 1};
        WorldSourceViewportTool tool;
        static_cast<void>(harness.Step(tool, SourceView(view), {320, 240}, false));
        REQUIRE(harness.Step(tool, SourceView(view), {320, 240}, true).captured);
        FrameOptions options;
        SECTION("origin") {
            view.World().viewport.globalOrigin = Point::FromMillimeters(1, 0, 0);
        }
        SECTION("view incarnation") {
            ++view.World().viewport.viewRevision;
        }
        SECTION("camera pose changes within the same view") {
            view.viewportCamera.position.x += 1;
            view.viewportCamera.target.x += 1;
        }
        SECTION("document replacement") {
            view.World().viewport.snapshot = world.Replace(Document(), original->fence).Value();
        }
        SECTION("input revocation") {
            options.eligible = false;
        }
        SECTION("focus loss") {
            options.focused = false;
        }
        SECTION("escape") {
            ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
        }
        SECTION("surface extent replacement") {
            options.size.x = 700;
        }
        SECTION("surface origin replacement") {
            options.origin.x = 10;
        }
        SECTION("depth convention replacement") {
            options.depth = Math::ClipDepthRange::ZeroToOne;
        }
        static_cast<void>(harness.Step(tool, SourceView(view), {340, 240}, true, options));
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
        const auto released = harness.Step(tool, SourceView(view), {340, 240}, false, options);
        CHECK_FALSE(released.intent.has_value());
        CHECK(world.Snapshot().Value()->document.sources == original->document.sources);
    }

    TEST_CASE("Actual source popup publishes every supported shape through the canonical controller",
              "[unit][editor][gui][world_document]") {
        Harness harness;
        PartitionedWorldWorkspace world{Owner()};
        auto document = Document();
        document.sources.clear();
        const auto original = world.Open(document).Value();
        Runtime::RuntimeSceneService runtime;
        EditorWorkspaceController controller{"test-project", runtime, {}, {.world = {.partitionedWorld = &world}}};
        const auto origin = Point::FromMillimeters(9'000'000'000'000'000, 0, 0);
        REQUIRE(controller.SetWorldViewportBinding({original, origin, 1}).HasValue());
        WorldSourceViewportTool tool;
        OpenSources(harness, tool, SourceView(controller.ViewModel()));
        const auto missing = PopupAction(harness, tool, SourceView(controller.ViewModel()), "workspace.world_sources.remove");
        CHECK_FALSE(missing.intent.has_value());
        constexpr std::array<const char *, 4> shapes{"sphere", "box", "frustum", "path"};
        for (std::size_t index = 0; index < shapes.size(); ++index) {
            const auto created =
                PopupAction(harness, tool, SourceView(controller.ViewModel()), std::string{"workspace.world_sources."} + shapes[index]);
            REQUIRE(created.intent.has_value());
            REQUIRE(created.intent->action == WorldSourceToolAction::Create);
            REQUIRE(created.intent->draft);
            CHECK(created.intent->draft->shape.index() == index);
            CHECK(created.intent->globalOrigin == origin);
            ProcessSourceIntent(controller, created);
            REQUIRE_FALSE(controller.ViewModel().World().sourceError.has_value());
            CHECK(world.Snapshot().Value()->document.sources.size() == index + 1);
        }
        CHECK(world.Snapshot().Value()->document.sources.size() == 4);
        CHECK(world.Snapshot().Value()->dirty);
    }

    TEST_CASE("Actual source popup preserves no-op edits removal history and cancellation", "[unit][editor][gui][world_document]") {
        Harness harness;
        PartitionedWorldWorkspace world{Owner()};
        const auto complete = world.Open(Document()).Value();
        Runtime::RuntimeSceneService runtime;
        EditorWorkspaceController controller{"test-project", runtime, {}, {.world = {.partitionedWorld = &world}}};
        REQUIRE(controller.SetWorldViewportBinding({complete, {}, 1}).HasValue());
        WorldSourceViewportTool tool;
        OpenSources(harness, tool, SourceView(controller.ViewModel()));
        const auto id = complete->document.sources.front().id;
        const auto selected = PopupAction(harness, tool, SourceView(controller.ViewModel()), std::to_string(id.Value()));
        CHECK_FALSE(selected.intent.has_value());
        const auto applied = PopupAction(harness, tool, SourceView(controller.ViewModel()), "workspace.world_sources.apply");
        REQUIRE(applied.intent.has_value());
        CHECK(applied.intent->action == WorldSourceToolAction::Edit);
        CHECK(applied.intent->source == id);
        ProcessSourceIntent(controller, applied);
        CHECK(world.Snapshot().Value() == complete);
        const auto removed = PopupAction(harness, tool, SourceView(controller.ViewModel()), "workspace.world_sources.remove");
        REQUIRE(removed.intent);
        CHECK_FALSE(removed.intent->draft);
        ProcessSourceIntent(controller, removed);
        CHECK(world.Snapshot().Value()->document.sources.empty());
        const auto undo = PopupAction(harness, tool, SourceView(controller.ViewModel()), "workspace.world_sources.undo");
        ProcessSourceIntent(controller, undo);
        CHECK(world.Snapshot().Value()->document.sources.size() == 1);
        const auto redo = PopupAction(harness, tool, SourceView(controller.ViewModel()), "workspace.world_sources.redo");
        ProcessSourceIntent(controller, redo);
        CHECK(world.Snapshot().Value()->document.sources.empty());
        const auto restored = PopupAction(harness, tool, SourceView(controller.ViewModel()), "workspace.world_sources.undo");
        ProcessSourceIntent(controller, restored);
        const auto retained = world.Snapshot().Value();
        const auto remaining = retained->document.sources.front().id;
        static_cast<void>(PopupAction(harness, tool, SourceView(controller.ViewModel()), std::to_string(remaining.Value())));
        const auto cancelled = PopupAction(harness, tool, SourceView(controller.ViewModel()), "workspace.world_sources.cancel");
        CHECK_FALSE(cancelled.intent.has_value());
        CHECK(world.Snapshot().Value() == retained);
    }

    TEST_CASE("Source popup rejects unrepresentable defaults without publishing partial geometry", "[unit][editor][gui][world_document]") {
        Harness harness;
        PartitionedWorldWorkspace world{Owner()};
        const auto root = world.Open(Document()).Value();
        EditorWorkspaceViewModel view;
        view.World().viewport = {root, Point::FromMillimeters(std::numeric_limits<std::int64_t>::max(), 0, 0), 1};
        WorldSourceViewportTool tool;
        OpenSources(harness, tool, SourceView(view));
        for (const auto *key : {"workspace.world_sources.box", "workspace.world_sources.path"}) {
            const auto rejected = PopupAction(harness, tool, SourceView(view), key);
            CHECK_FALSE(rejected.intent.has_value());
            CHECK(world.Snapshot().Value() == root);
        }
    }

    TEST_CASE("Invalid pointer release rolls back a previously valid source drag preview", "[unit][editor][gui][world_document]") {
        Harness harness;
        PartitionedWorldWorkspace world{Owner()};
        const auto root = world.Open(Document()).Value();
        EditorWorkspaceViewModel view;
        view.World().viewport = {root, {}, 1};
        WorldSourceViewportTool tool;
        static_cast<void>(harness.Step(tool, SourceView(view), {320, 240}, false));
        REQUIRE(harness.Step(tool, SourceView(view), {320, 240}, true).captured);
        REQUIRE(harness.Step(tool, SourceView(view), {340, 240}, true).captured);
        static_cast<void>(harness.Step(tool, SourceView(view), {1.0e9F, 240}, true));
        const auto rejected = harness.Step(tool, SourceView(view), {1.0e9F, 240}, false);
        CHECK_FALSE(rejected.intent.has_value());
        CHECK(world.Snapshot().Value() == root);
        static_cast<void>(harness.Step(tool, SourceView(view), {320, 240}, false));
        CHECK(harness.Step(tool, SourceView(view), {320, 240}, true).captured);
        tool.Cancel();
        const auto afterCancel = harness.Step(tool, SourceView(view), {340, 240}, false);
        CHECK_FALSE(afterCancel.intent.has_value());
        CHECK(world.Snapshot().Value() == root);
    }

}  // namespace
