/** @file GamePanelXrProjectionTests.cpp
 * @brief Game panel image admission and Play command routing with offscreen rendering.
 */
#include "../../helpers/editor_ui/HeadlessEditorGuiFixture.h"
#include "EditorPlayState.h"
#include "Horo/AI/AiAgentInspection.h"
#include "Horo/Editor/WorkspacePanelContext.h"
#include "Horo/Runtime/Ui/UiCaptionSettings.h"
#include "editor/core/workspace/WorkspaceDockLayoutState.h"
#include "editor/gameplay/EditorPlayInspection.h"
#include "editor/renderer/EditorViewportSurface.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/gameplay/PlayWorkspaceInspection.h"
#include "editor/screens/workspace/panels/game/GamePanel.h"
#include "editor/screens/workspace/panels/input_mapping/InputMappingIdentity.h"
#include "editor/screens/workspace/panels/viewport/ViewportPlayCaptions.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cmath>
#include <filesystem>
#include <imgui_internal.h>
#include <limits>
#include <utility>

namespace Horo::Editor::Tests {
    namespace {
        class LogicalViewport final : public IEditorViewportSurface {
        public:
            void RequestExtent(EditorViewportExtent value) noexcept override {
                extent = value;
            }

            void RequestGrid(const EditorViewportGridOptions &) noexcept override {}

            void RequestLightVisualizer(const EditorViewportLightVisualizerOptions &) noexcept override {}

            Math::ClipDepthRange ClipDepthRange() const noexcept override {
                return Math::ClipDepthRange::ZeroToOne;
            }

            EditorViewportTextureView TextureView() const noexcept override {
                return {.textureId = identity};
            }

            bool IsReady() const noexcept override {
                return ready;
            }

            Result<void> RequestColorAccessibilityPreview(const std::optional<Accessibility::ColorblindSettings> &) override {
                return Result<void>::Success();
            }

            EditorViewportExtent extent;
            std::uintptr_t identity{std::numeric_limits<std::uintptr_t>::max()};
            bool ready{};
        };

        std::size_t DrawImages(EditorGuiContextFixture &gui, GamePanel &panel, const EditorWorkspaceViewModel &model,
                               const std::uintptr_t identity, const float width = 640.0F, const float height = 300.0F) {
            std::size_t images{};
            for (int frame = 0; frame != 2; ++frame) {
                gui.imgui.BeginFrame();
                ImGui::SetNextWindowPos({0, 0});
                ImGui::SetNextWindowSize({width, height});
                ImGui::Begin("Game projection", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
                EditorWorkspaceViewCommandData commands;
                panel.DrawPanel({0, 0}, ImGui::GetContentRegionAvail(), model, commands, gui.context);
                ImGui::End();
                gui.imgui.EndFrame();
                images = 0;
                REQUIRE(ImGui::GetDrawData());
                for (int list = 0; list != ImGui::GetDrawData()->CmdListsCount; ++list)
                    for (const auto &command : ImGui::GetDrawData()->CmdLists[list]->CmdBuffer)
                        if (command.ElemCount != 0 && static_cast<std::uintptr_t>(command.GetTexID()) == identity)
                            ++images;
            }
            return images;
        }
    }  // namespace

    TEST_CASE("Selected XR Game panel captures only logical identity before native acquisition", "[unit][editor][gui][xr]") {
        EditorGuiContextFixture gui;
        LogicalViewport viewport;
        GamePanel panel;
        PanelContext context{gui.editorEvents, nullptr, &viewport};
        panel.OnAttach(context);
        EditorWorkspaceViewModel model;
        model.playState = EditorPlayState::Playing;
        model.playViewSource = EditorPlayViewSource::SelectedXr;
        REQUIRE_FALSE(viewport.IsReady());
        REQUIRE_FALSE(viewport.TextureView().sampledView.IsValid());
        CHECK(DrawImages(gui, panel, model, viewport.identity, 160.0F) != 0);
        CHECK(viewport.extent.IsValid());
        CHECK_FALSE(viewport.IsReady());
        panel.OnDetach();
        CHECK(DrawImages(gui, panel, model, viewport.identity) == 0);
    }

    TEST_CASE("Admitted Game views paint current semantic captions inside their images", "[unit][editor][gui][xr][captions]") {
        using namespace Runtime::Ui;
        EditorGuiContextFixture gui;
        LogicalViewport viewport;
        GamePanel panel;
        PanelContext context{gui.editorEvents, nullptr, &viewport};
        panel.OnAttach(context);
        EditorWorkspaceViewModel model;
        model.playState = EditorPlayState::Playing;
        model.playViewSource = EditorPlayViewSource::SelectedXr;
        ImGui::GetIO().DisplayFramebufferScale = {1.5F, 1.5F};

        ConfigurationSchema schema;
        for (const auto &setting : MakeCaptionSettingsContribution().settings)
            REQUIRE(schema.Register(setting).HasValue());
        REQUIRE(schema.Seal().HasValue());
        constexpr ImU32 captionInk = IM_COL32(23, 117, 231, 255);
        const SettingKey enabled{"accessibility.captions.enabled"};
        const SettingKey fontSize{"accessibility.captions.font_size"};
        ConfigurationResolutionRequest settings;
        settings.user.emplace(enabled, ConfigurationInputValue{true, {}});
        settings.user.emplace(fontSize, ConfigurationInputValue{std::int64_t{1500}, {}});
        settings.user.emplace(SettingKey{"accessibility.captions.text_color"}, ConfigurationInputValue{std::int64_t{0x1775e7ff}, {}});
        ConfigurationService configuration{std::move(schema), nullptr, settings};

        CaptionTimeline timeline;
        REQUIRE(timeline.Reset(1).HasValue());
        auto message = LocalizedMessageRef::Create(UiMessageKey::Create("game.dialogue", "ready").Value(), "Ready.");
        REQUIRE(message.HasValue());
        auto queue = CaptionCueQueue::Create(1, {std::move(message).Value()});
        REQUIRE(queue.HasValue());
        REQUIRE(queue.Value()->TryEnqueue({{1, 1}, CaptionCueKind::Dialogue, 0, 0, 10, 20}) == CaptionAdmission::Accepted);
        REQUIRE(timeline.Drain(*queue.Value()) == 0);
        const EditorPlayCaptionPreview preview{timeline, configuration, gui.localization};
        gui.context.playCaptions = &preview;

        const auto identity = viewport.identity;
        std::size_t captionVertices{};
        const auto draw = [&]() -> std::optional<ImRect> {
            static_cast<void>(DrawImages(gui, panel, model, identity));
            const auto *output = ImGui::GetDrawData();
            captionVertices = 0;
            std::optional<ImRect> label;
            for (const auto *list : output->CmdLists) {
                std::optional<ImRect> image;
                for (const auto &command : list->CmdBuffer) {
                    for (unsigned index = command.IdxOffset; index < command.IdxOffset + command.ElemCount; ++index) {
                        const auto &vertex = list->VtxBuffer[command.VtxOffset + list->IdxBuffer[index]];
                        if (static_cast<std::uintptr_t>(command.GetTexID()) == identity) {
                            if (!image)
                                image.emplace(vertex.pos, vertex.pos);
                            image->Add(vertex.pos);
                        } else if (vertex.col == captionInk) {
                            ++captionVertices;
                            REQUIRE(image);
                            CHECK(image->Contains(vertex.pos));
                            if (!label)
                                label.emplace(vertex.pos, vertex.pos);
                            label->Add(vertex.pos);
                        }
                    }
                }
            }
            return label;
        };

        CHECK_FALSE(draw());
        timeline.BeginFrame(10);
        const auto enlarged = draw();
        REQUIRE(enlarged);
        settings.user.at(fontSize).value = std::int64_t{1000};
        REQUIRE(configuration.ResolveAndCommit(settings).HasValue());
        const auto normal = draw();
        REQUIRE(normal);
        CHECK(enlarged->GetHeight() > normal->GetHeight());
        const auto expectedVertices = captionVertices;

        settings.user.at(enabled).value = false;
        REQUIRE(configuration.ResolveAndCommit(settings).HasValue());
        CHECK_FALSE(draw());
        settings.user.at(enabled).value = true;
        REQUIRE(configuration.ResolveAndCommit(settings).HasValue());
        viewport.identity = 0;
        CHECK_FALSE(draw());
        viewport.identity = identity;
        model.playViewSource = EditorPlayViewSource::AuthoredCamera;
        CHECK_FALSE(draw());
        viewport.ready = true;
        CHECK(draw());
        CHECK(captionVertices == expectedVertices);

        model.playViewSource = EditorPlayViewSource::Simulator;
        CHECK_FALSE(draw());
        model.simulatorPreviewAvailable = true;
        CHECK(draw());
        CHECK(captionVertices == expectedVertices);
        model.playState = EditorPlayState::Paused;
        CHECK(draw());
        CHECK(captionVertices == expectedVertices);
        model.simulatorPreviewAvailable = false;
        CHECK_FALSE(draw());
        model.playState = EditorPlayState::Stopping;
        model.playViewSource = EditorPlayViewSource::SelectedXr;
        CHECK_FALSE(draw());
        model.playState = EditorPlayState::Playing;
        timeline.BeginFrame(30);
        CHECK_FALSE(draw());
        panel.OnDetach();
    }

    TEST_CASE("Authored-camera Game panel preserves physical readiness and stopped selection", "[unit][editor][gui][xr]") {
        EditorGuiContextFixture gui;
        LogicalViewport viewport;
        GamePanel panel;
        PanelContext context{gui.editorEvents, nullptr, &viewport};
        panel.OnAttach(context);
        EditorWorkspaceViewModel model;
        model.playState = EditorPlayState::Playing;
        REQUIRE(model.playViewSource == EditorPlayViewSource::AuthoredCamera);
        CHECK(DrawImages(gui, panel, model, viewport.identity) == 0);
        viewport.ready = true;
        CHECK(DrawImages(gui, panel, model, viewport.identity) != 0);
        model.playViewSource = EditorPlayViewSource::SelectedXr;
        model.playState = EditorPlayState::Stopping;
        CHECK(DrawImages(gui, panel, model, viewport.identity) == 0);
        panel.OnDetach();
    }

    TEST_CASE("Selected XR Game panel cannot draw an absent mirror identity", "[unit][editor][gui][xr]") {
        EditorGuiContextFixture gui;
        LogicalViewport viewport;
        const auto old = viewport.identity;
        viewport.identity = 0;
        GamePanel panel;
        PanelContext context{gui.editorEvents, nullptr, &viewport};
        panel.OnAttach(context);
        EditorWorkspaceViewModel model;
        model.playState = EditorPlayState::Paused;
        model.playViewSource = EditorPlayViewSource::SelectedXr;
        CHECK(DrawImages(gui, panel, model, old) == 0);
        panel.OnDetach();
    }

    TEST_CASE("Simulator Game panel hides stale texture when consumed view evidence disappears", "[unit][editor][gui][xr][simulator]") {
        EditorGuiContextFixture gui;
        LogicalViewport viewport;
        GamePanel panel;
        PanelContext context{gui.editorEvents, nullptr, &viewport};
        panel.OnAttach(context);
        EditorWorkspaceViewModel model;
        model.playState = EditorPlayState::Playing;
        model.playViewSource = EditorPlayViewSource::Simulator;
        model.simulatorPreviewAvailable = true;
        CHECK(DrawImages(gui, panel, model, viewport.identity) == 0);
        viewport.ready = true;
        CHECK(DrawImages(gui, panel, model, viewport.identity) != 0);
        model.simulatorPreviewAvailable = false;
        CHECK(DrawImages(gui, panel, model, viewport.identity) == 0);
        model.simulatorPreviewAvailable = true;
        CHECK(DrawImages(gui, panel, model, viewport.identity) != 0);
        panel.OnDetach();
    }

    TEST_CASE("The Game panel keeps simulator recovery guidance readable in a narrow dock", "[unit][editor][gui][xr][simulator]") {
        const auto locale = GENERATE("en-US", "tr-TR");
        CAPTURE(locale);
        EditorGuiContextFixture gui;
        const auto catalogs = std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor";
        REQUIRE(gui.localization.LoadCatalogFile(catalogs / (std::string{locale} + ".json")));
        REQUIRE(gui.localization.Prepare(LocaleTag{locale}));
        REQUIRE(gui.localization.ActivatePrepared());
        ImGui::GetStyle().Colors[ImGuiCol_Text] = Theme::Text();

        LogicalViewport viewport;
        viewport.ready = true;
        GamePanel panel;
        PanelContext context{gui.editorEvents, nullptr, &viewport};
        panel.OnAttach(context);
        EditorWorkspaceViewModel model;
        model.playState = EditorPlayState::Playing;
        model.playViewSource = EditorPlayViewSource::Simulator;
        model.simulatorPreviewAvailable = true;
        REQUIRE(DrawImages(gui, panel, model, viewport.identity) != 0);
        model.simulatorPreviewAvailable = false;

        const auto readGuidance = [&](const float width, const float height) {
            REQUIRE(DrawImages(gui, panel, model, viewport.identity, width, height) == 0);
            const auto textColor = ImGui::ColorConvertFloat4ToU32(Theme::Text());
            std::size_t glyphIndices{};
            std::optional<ImRect> bounds;
            for (const auto *list : ImGui::GetDrawData()->CmdLists) {
                for (const auto &command : list->CmdBuffer) {
                    const ImRect clipped{command.ClipRect.x, command.ClipRect.y, command.ClipRect.z, command.ClipRect.w};
                    for (unsigned index = command.IdxOffset; index < command.IdxOffset + command.ElemCount; ++index) {
                        const auto &vertex = list->VtxBuffer[command.VtxOffset + list->IdxBuffer[index]];
                        if (vertex.col != textColor || vertex.pos.y < 55.0F || !clipped.Contains(vertex.pos))
                            continue;
                        ++glyphIndices;
                        if (!bounds)
                            bounds.emplace(vertex.pos, vertex.pos);
                        bounds->Add(vertex.pos);
                    }
                }
            }
            REQUIRE(bounds);
            return std::pair{glyphIndices, *bounds};
        };

        const auto [visible, wide] = readGuidance(900.0F, 300.0F);
        CHECK(std::abs(wide.GetCenter().x - 450.0F) < 10.0F);
        for (const auto dock : std::array{ImVec2{220, 195}, ImVec2{174, 315}}) {
            const auto [narrowVisible, narrow] = readGuidance(dock.x, dock.y);
            CHECK(narrowVisible == visible);
            CHECK(narrow.GetHeight() > wide.GetHeight());
        }

        model.playState = EditorPlayState::Idle;
        model.playViewSource = EditorPlayViewSource::AuthoredCamera;
        const auto [idleCount, idle] = readGuidance(900.0F, 300.0F);
        model.playViewSource = EditorPlayViewSource::SelectedXr;
        const auto [xrIdleCount, xrIdle] = readGuidance(900.0F, 300.0F);
        CHECK(idleCount == xrIdleCount);
        CHECK(std::abs(idle.GetCenter().x - 450.0F) < 10.0F);
        CHECK(std::abs(xrIdle.GetCenter().x - 450.0F) < 10.0F);

        model.playState = EditorPlayState::Failed;
        model.playError = GamePanel::kTextScope.Text(gui.localization, "simulator_unavailable");
        const auto [errorCount, error] = readGuidance(174.0F, 315.0F);
        CHECK(errorCount == visible);
        CHECK(error.GetHeight() > wide.GetHeight());
        panel.OnDetach();
    }

    TEST_CASE("Paused Game routes to the existing localized Input Mapping panel at its current dock", "[unit][editor][gui][input]") {
        EditorGuiContextFixture gui;
        const auto *locale = GENERATE("en-US", "tr-TR");
        REQUIRE(gui.localization.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor" /
                                                 (std::string{locale} + ".json")));
        REQUIRE(gui.localization.Prepare(LocaleTag{locale}));
        REQUIRE(gui.localization.ActivatePrepared());
        const auto &label = kInputMappingTextScope.Text(gui.localization, "title");
        REQUIRE(label == (std::string_view{locale} == "en-US" ? "Input Mapping" : "Girdi Eşleme"));

        GamePanel panel;
        EditorWorkspaceViewModel model;
        constexpr auto placement = WorkspaceDockArea::Left;
        const std::string panelId{kInputMappingPanelId};
        model.DockLayout().panelDockAreas.emplace(panelId, placement);
        const auto draw = [&](const EditorPlayState state, const EditorWorkspaceViewCommand current = EditorWorkspaceViewCommand::None) {
            model.playState = state;
            EditorWorkspaceViewCommandData command;
            command.command = current;
            gui.imgui.BeginFrame();
            ImGui::SetNextWindowSize({160, 180});
            ImGui::Begin("Game pause", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
            panel.DrawPanel({}, ImGui::GetContentRegionAvail(), model, command, gui.context);
            ImGui::End();
            gui.imgui.EndFrame();
            return command;
        };

        static_cast<void>(draw(EditorPlayState::Paused));
        ImGuiWindow *content = nullptr;
        for (ImGuiWindow *window : ImGui::GetCurrentContext()->Windows)
            if (window->Active && window->ParentWindow && std::string_view{window->Name}.find("##GameContent") != std::string_view::npos)
                content = window;
        REQUIRE(content != nullptr);
        ImGui::FocusWindow(content);

        ImGui::ActivateItemByID(content->GetID(label.c_str()));
        const auto playing = draw(EditorPlayState::Playing);
        CHECK(playing.command == EditorWorkspaceViewCommand::None);
        ImGui::ActivateItemByID(content->GetID(label.c_str()));
        const auto paused = draw(EditorPlayState::Paused, EditorWorkspaceViewCommand::NavigatePlayDecisionProblem);
        CHECK(paused.command == EditorWorkspaceViewCommand::ChangeActivePanel);
        CHECK(paused.targetIndex == static_cast<int>(placement));
        CHECK(paused.stringPayload == panelId);
    }

    TEST_CASE("Workspace presentation copies own independent Play inspection state", "[unit][editor][ai]") {
        EditorWorkspaceViewModel original;
        original.PlayInspection().decisionGraphUnavailable = true;
        const EditorWorkspaceViewModel snapshot{original};
        original.PlayInspection() = {};
        CHECK(snapshot.PlayInspection().decisionGraphUnavailable);
        CHECK_FALSE(original.PlayInspection().decisionGraphUnavailable);
    }

    TEST_CASE("Game panel routes exact Play Decision problem identities through workspace commands", "[unit][editor][gui][ai]") {
        EditorGuiContextFixture gui;
        REQUIRE(gui.localization.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor/en-US.json"));
        REQUIRE(gui.localization.Prepare(LocaleTag{"en-US"}));
        REQUIRE(gui.localization.ActivatePrepared());

        GamePanel panel;
        EditorWorkspaceViewModel model;
        model.playState = EditorPlayState::Playing;
        model.PlayInspection().decisionProblem = EditorPlayDecisionProblem{.scene = {13},
                                                                           .tick = 7,
                                                                           .agent = AI::AgentId::Create(2).Value(),
                                                                           .phase = EditorPlayDecisionPhase::Commit,
                                                                           .error = {.code = ErrorCode{"ai.inspection.fixture"}},
                                                                           .entity = Runtime::EntityRef{{13}, {5, 1}},
                                                                           .graph = AI::DecisionGraphAssetId::Create(4).Value(),
                                                                           .node = AI::DecisionNodeId::Create(8).Value()};
        model.PlayInspection().decisionObjectAvailable = true;
        const auto draw = [&](const EditorWorkspaceViewCommand current = EditorWorkspaceViewCommand::None) {
            EditorWorkspaceViewCommandData command;
            command.command = current;
            gui.imgui.BeginFrame();
            ImGui::SetNextWindowSize({320, 420});
            ImGui::Begin("Game decision problem", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
            panel.DrawPanel({}, ImGui::GetContentRegionAvail(), model, command, gui.context);
            ImGui::End();
            gui.imgui.EndFrame();
            return command;
        };
        CHECK(draw().command == EditorWorkspaceViewCommand::None);
        ImGuiWindow *content = nullptr;
        for (auto *window : ImGui::GetCurrentContext()->Windows)
            if (window->Active && window->ParentWindow && std::string_view{window->Name}.find("##GameContent") != std::string_view::npos)
                content = window;
        REQUIRE(content);
        ImGui::FocusWindow(content);
        const auto &openGraph = GamePanel::kTextScope.Text(gui.localization, "ai_problem_open_graph");
        const auto &selectObject = GamePanel::kTextScope.Text(gui.localization, "ai_problem_select_object");

        ImGui::ActivateItemByID(content->GetID(openGraph.c_str()));
        CHECK(draw(EditorWorkspaceViewCommand::ChangeActivePanel).command == EditorWorkspaceViewCommand::ChangeActivePanel);

        ImGui::ActivateItemByID(content->GetID(openGraph.c_str()));
        const auto graph = draw();
        const auto &problem = *model.PlayInspection().decisionProblem;
        CHECK(graph.command == EditorWorkspaceViewCommand::NavigatePlayDecisionGraphProblem);
        REQUIRE(graph.playDecisionGraphNavigation);
        CHECK(graph.playDecisionGraphNavigation->scene == problem.scene);
        CHECK(graph.playDecisionGraphNavigation->tick == problem.tick);
        CHECK(graph.playDecisionGraphNavigation->agent == problem.agent);
        CHECK(graph.playDecisionGraphNavigation->graph == problem.graph);
        CHECK(graph.playDecisionGraphNavigation->node == problem.node);

        ImGui::ActivateItemByID(content->GetID(selectObject.c_str()));
        const auto object = draw();
        CHECK(object.command == EditorWorkspaceViewCommand::NavigatePlayDecisionProblem);
        REQUIRE(object.playDecisionNavigation);
        CHECK(object.playDecisionNavigation->tick == problem.tick);
        CHECK(object.playDecisionNavigation->agent == problem.agent);
        CHECK(object.playDecisionNavigation->entity == *problem.entity);
    }

    TEST_CASE("Game panel opens read-only AI inspection and clears it when the selected agent expires", "[unit][editor][gui][ai]") {
        EditorGuiContextFixture gui;
        const auto *locale = GENERATE("en-US", "tr-TR");
        REQUIRE(gui.localization.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor" /
                                                 (std::string{locale} + ".json")));
        REQUIRE(gui.localization.Prepare(LocaleTag{locale}));
        REQUIRE(gui.localization.ActivatePrepared());
        const auto &label = GamePanel::kTextScope.Text(gui.localization, "ai_inspection_title");
        REQUIRE(label == (std::string_view{locale} == "en-US" ? "AI agent inspector" : "AI ajan denetleyicisi"));

        GamePanel panel;
        EditorWorkspaceViewModel model;
        model.playState = EditorPlayState::Playing;
        const AI::AgentHandle handle{AI::AiRuntimeIncarnation::Create(7).Value(), {0, 1}};
        const auto key = AI::BlackboardKeyId::Create(1).Value();
        for (const std::uint64_t tick : {1, 5}) {
            auto snapshot = std::make_shared<AI::AiAgentInspectionSnapshot>();
            snapshot->agent = handle;
            snapshot->decisionTick = tick;
            snapshot->blackboardRevision = tick;
            snapshot->keys.push_back({key,
                                      AI::BlackboardValueKind::SignedInteger,
                                      AI::BlackboardValueCardinality::Scalar,
                                      AI::AiInspectionValueStatus::Redacted,
                                      {}});
            model.PlayInspection().agents.push_back({{}, handle, tick, std::move(snapshot), EditorPlayAgentNavigation{7, 8, true}});
        }
        const auto draw = [&] {
            EditorWorkspaceViewCommandData command;
            gui.imgui.BeginFrame();
            ImGui::SetNextWindowSize({190, 300});
            ImGui::Begin("Game AI", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
            panel.DrawPanel({}, ImGui::GetContentRegionAvail(), model, command, gui.context);
            ImGui::End();
            gui.imgui.EndFrame();
            return command;
        };
        const auto find = [](const std::string_view suffix) {
            for (auto *window : ImGui::GetCurrentContext()->Windows)
                if (window->Active && window->ParentWindow && std::string_view{window->Name}.find(suffix) != std::string_view::npos)
                    return window;
            return static_cast<ImGuiWindow *>(nullptr);
        };
        CHECK_FALSE(draw().visiblePlayDecisionInspector);
        const auto content = find("##GameContent");
        REQUIRE(content);
        CHECK_FALSE(find("##AgentInspection"));
        ImGui::FocusWindow(content);
        ImGui::ActivateItemByID(content->GetID(label.c_str()));
        const auto opened = draw();
        CHECK(opened.command == EditorWorkspaceViewCommand::None);
        CHECK(opened.visiblePlayDecisionInspector == handle);
        auto *inspector = find("##AgentInspection");
        REQUIRE(inspector);

        const auto &pauseLabel = GamePanel::kTextScope.Text(gui.localization, "ai_debug_pause");
        const auto incarnation = handle.incarnation.Value();
        const std::array scope{static_cast<int>(incarnation >> 32U), static_cast<int>(incarnation & 0xffffffffU),
                               static_cast<int>(handle.slot.index), static_cast<int>(handle.slot.generation)};
        auto seed = inspector->IDStack.back();
        for (const auto part : scope)
            seed = ImHashData(&part, sizeof part, seed);
        const auto pauseId = ImHashStr(pauseLabel.c_str(), 0, seed);
        ImGui::FocusWindow(inspector);
        ImGui::ActivateItemByID(pauseId);
        CHECK_FALSE(draw().playDecisionDebugCommand);

        model.PlayInspection().decisionDebug = EditorPlayDecisionDebugState{.agent = handle};
        static_cast<void>(draw());
        ImGui::ActivateItemByID(pauseId);
        const auto pause = draw();
        CHECK(pause.command == EditorWorkspaceViewCommand::ControlPlayDecision);
        REQUIRE(pause.playDecisionDebugCommand);
        CHECK(pause.playDecisionDebugCommand->action == EditorPlayDecisionDebugAction::Pause);
        CHECK(pause.playDecisionDebugCommand->agent == handle);

        ImGui::FocusWindow(content);
        ImGui::ActivateItemByID(content->GetID(label.c_str()));
        CHECK_FALSE(draw().visiblePlayDecisionInspector);
        CHECK_FALSE(find("##AgentInspection"));
        model.PlayInspection().agents.clear();
        CHECK_FALSE(draw().visiblePlayDecisionInspector);
        CHECK_FALSE(find("##AgentInspection"));
    }
}  // namespace Horo::Editor::Tests
