#include "Horo/AI/DecisionAssetValidation.h"
#include "Horo/Editor/EditorDataBus.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorSettingsService.h"
#include "Horo/Foundation/DataBus.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/ai/decisions/DecisionGraphDocument.h"
#include "editor/screens/workspace/ai/decisions/panels/DecisionProblemsView.h"
#include "helpers/editor_ui/DecisionRenderFixture.h"
#include "support/DecisionGraphCompilerTestSupport.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <format>
#include <imgui_internal.h>
#include <memory>
#include <span>
#include <string_view>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Runs the production Problems card and collects commands after rendering its frame. */
        auto DrawProblemsFrame(const DecisionGraphWorkspaceDocument &document,
                               std::span<const AI::DecisionAssetValidationDiagnostic> findings, const EditorGuiContext &context) {
            ImGui::NewFrame();
            ImGui::SetNextWindowPos({0, 0});
            ImGui::SetNextWindowSize({480, 680});
            ImGui::Begin("Decision Problems test", nullptr, ImGuiWindowFlags_NoSavedSettings);
            EditorWorkspaceViewCommandData command;
            const auto node = DrawDecisionProblems(document, findings, context, command);
            ImGui::End();
            ImGui::Render();
            return std::pair{node, std::move(command)};
        }

        /** @brief Finds the active child window that owns native Problems button identities. */
        ImGuiWindow *FindProblemsCard() {
            for (auto *window : ImGui::GetCurrentContext()->Windows) {
                if (window->Active && std::string_view{window->Name}.find("/##DecisionProblems_") != std::string_view::npos)
                    return window;
            }
            return nullptr;
        }

        /** @brief Queues a keyboard action from the exact published diagnostic row. */
        void ActivateProblemAction(ImGuiWindow &card, const DecisionGraphWorkspaceDocument &document,
                                   const AI::DecisionAssetValidationDiagnostic &finding, const int row, const std::string &label) {
            const auto &target = finding.target;
            const auto identity = std::format("{}:{}:{}:{}:{}", document.revision, target.asset.Value(), target.node.Value(),
                                              target.blackboard.Value(), target.key.Value());
            const auto reportSeed = document.validation ? card.GetID(document.validation.get()) : card.ID;
            const auto rowSeed = ImHashData(&row, sizeof(row), reportSeed);
            const auto exactSeed = ImHashStr(identity.data(), identity.size(), rowSeed);
            ImGui::FocusWindow(&card);
            ImGui::ActivateItemByID(ImHashStr(label.c_str(), 0, exactSeed));
        }
    }  // namespace

    TEST_CASE("Decision Problems pages findings and routes exact targets across display scales", "[unit][editor][decision][canvas]") {
        using namespace AI::DecisionGraphTestSupport;
        const auto displayScale = GENERATE(1.0F, 1.25F, 2.0F);
        CAPTURE(displayScale);
        Tests::DecisionRenderFixture fixture;
        EngineDataBus engine;
        EditorDataBus editor;
        const ThemeContext theme{fixture.imgui.fonts};
        const EditorSettingsSnapshot settings{.settings = DefaultEditorSettings()};
        const EditorGuiContext context{engine, editor, fixture.labels, theme, settings};
        Theme::ApplyUiScale(100, displayScale);
        ImGui::GetIO().DisplayFramebufferScale = {displayScale, displayScale};
        const auto source = std::make_shared<const AI::DecisionGraphSource>(
            Tree(4, {TreeNode(1, AI::DecisionControlKind::Root), TreeNode(2, AI::DecisionControlKind::Task)}, {Edge(1, 1, 2)}));
        DecisionGraphWorkspaceDocument document;
        document.identity.instance = DocumentInstanceId::Create(21).Value();
        document.graph = source;
        document.revision = 3;
        std::array<AI::DecisionAssetValidationDiagnostic, 8> findings{};
        const auto firstKey = AI::BlackboardKeyId::Create(4).Value();
        const auto secondKey = AI::BlackboardKeyId::Create(6).Value();
        findings[0].target = {Graph(5), Node(1), source->blackboard, firstKey};
        findings[1].target = {source->asset, Node(1), source->blackboard, firstKey};
        findings[2].target = {source->asset, Node(2), source->blackboard, secondKey};
        findings[6].severity = DiagnosticSeverity::Fatal;
        findings[7].target = {source->asset, Node(99), {}, {}};

        const auto draw = [&] {
            return DrawProblemsFrame(document, findings, context);
        };
        auto initial = draw();
        const auto *drawData = ImGui::GetDrawData();
        REQUIRE(drawData);
        CHECK(drawData->TotalVtxCount > 0);
        CHECK(drawData->FramebufferScale.x == displayScale);
        CHECK(drawData->FramebufferScale.y == displayScale);
        CHECK(initial.second.command == EditorWorkspaceViewCommand::None);
        CHECK_FALSE(fixture.labels.Used("workspace.global_dock.build_output.row_status.fatal"));
        auto *card = FindProblemsCard();
        REQUIRE(card);
        ImGui::FocusWindow(card);
        const auto activate = [&](const char *key, int index) {
            const auto &label = fixture.labels.Get("editor", key);
            ActivateProblemAction(*card, document, findings[static_cast<std::size_t>(index)], index, label);
        };
        activate("workspace.decision_graph.open_diagnostic_key", 0);
        CHECK(draw().second.command == EditorWorkspaceViewCommand::None);
        activate("workspace.decision_graph.open_diagnostic_key", 2);
        CHECK(draw().second.command == EditorWorkspaceViewCommand::None);
        activate("workspace.decision_graph.locate_problem_node", 1);
        CHECK(draw().first == Node(1));

        const auto &next = fixture.labels.Get("editor", "workspace.blackboard.usage_next");
        ImGui::ActivateItemByID(card->GetID(next.c_str()));
        static_cast<void>(draw());
        static_cast<void>(draw());
        CHECK(fixture.labels.Used("workspace.global_dock.build_output.row_status.fatal"));
        CHECK(fixture.labels.Used("workspace.decision_graph.problem_node_missing"));
    }

    TEST_CASE("Decision Problems keyboard actions stay on the displayed revision and target", "[unit][editor][decision][canvas]") {
        using namespace AI::DecisionGraphTestSupport;
        const bool newerRevision = GENERATE(false, true);
        const bool openKey = GENERATE(false, true);
        CAPTURE(newerRevision, openKey);
        Tests::DecisionRenderFixture fixture;
        EngineDataBus engine;
        EditorDataBus editor;
        const ThemeContext theme{fixture.imgui.fonts};
        const EditorSettingsSnapshot settings{.settings = DefaultEditorSettings()};
        const EditorGuiContext context{engine, editor, fixture.labels, theme, settings};
        const auto source = std::make_shared<const AI::DecisionGraphSource>(
            Tree(4, {TreeNode(1, AI::DecisionControlKind::Root), TreeNode(2, AI::DecisionControlKind::Task)}, {Edge(1, 1, 2)}));
        DecisionGraphWorkspaceDocument document;
        document.identity.instance = DocumentInstanceId::Create(21).Value();
        document.graph = source;
        document.revision = 3;
        const auto firstKey = AI::BlackboardKeyId::Create(4).Value();
        const auto secondKey = AI::BlackboardKeyId::Create(6).Value();
        std::array<AI::DecisionAssetValidationDiagnostic, 1> findings{};
        findings.front().target = {source->asset, Node(1), source->blackboard, firstKey};
        const auto draw = [&] {
            return DrawProblemsFrame(document, findings, context);
        };
        const auto activate = [&] {
            auto *card = FindProblemsCard();
            REQUIRE(card);
            const auto &label = fixture.labels.Get("editor", openKey ? "workspace.decision_graph.open_diagnostic_key"
                                                                     : "workspace.decision_graph.locate_problem_node");
            ActivateProblemAction(*card, document, findings.front(), 0, label);
        };

        static_cast<void>(draw());
        activate();
        if (newerRevision)
            ++document.revision;
        else
            findings.front().target = {source->asset, Node(2), source->blackboard, secondKey};
        const auto [staleNode, staleCommand] = draw();
        CHECK_FALSE(staleNode.IsValid());
        CHECK(staleCommand.command == EditorWorkspaceViewCommand::None);

        activate();
        const auto [node, command] = draw();
        if (openKey) {
            CHECK_FALSE(command.decisionDiagnosticFinding);
        } else {
            CHECK(node == findings.front().target.node);
        }
    }

    TEST_CASE("Decision Problems offers a Blackboard key from a compiled subtree finding", "[unit][editor][decision][canvas]") {
        using namespace AI;
        using namespace AI::DecisionGraphTestSupport;
        Fixture providers;
        const auto key = BlackboardKeyId::Create(1).Value();
        auto task = TreeNode(2, DecisionControlKind::Task);
        task.requirements.push_back({.key = key, .kind = BlackboardValueKind::Scalar, .source = Location()});
        const std::array sources{CallTree(4, 5, DecisionPlanKind::BehaviorTree),
                                 Tree(5, {TreeNode(1, DecisionControlKind::Root), std::move(task)}, {Edge(1, 1, 2)})};
        auto compiled = DecisionGraphCompiler::Compile(sources.front().asset, sources, providers.Environment());
        REQUIRE(compiled.HasValue());
        REQUIRE(compiled.Value().validation.HasErrors());
        DecisionGraphWorkspaceDocument document;
        document.identity.instance = DocumentInstanceId::Create(21).Value();
        document.graph = std::make_shared<const DecisionGraphSource>(sources.front());
        document.revision = 3;
        document.validation = std::make_shared<const DecisionAssetValidationReport>(std::move(compiled).Value().validation);
        const auto findings = document.validation->Diagnostics();
        const auto child = std::ranges::find_if(findings, [&](const auto &finding) {
            return finding.target == DecisionDiagnosticTarget{sources.back().asset, Node(2), document.graph->blackboard, key};
        });
        REQUIRE(child != findings.end());
        const auto row = static_cast<int>(child - findings.begin());
        REQUIRE(row < 6);

        Tests::DecisionRenderFixture fixture;
        EngineDataBus engine;
        EditorDataBus editor;
        const ThemeContext theme{fixture.imgui.fonts};
        const EditorSettingsSnapshot settings{.settings = DefaultEditorSettings()};
        const EditorGuiContext context{engine, editor, fixture.labels, theme, settings};
        const auto draw = [&] {
            return DrawProblemsFrame(document, document.validation->Diagnostics(), context);
        };
        const auto activate = [&](const char *key) {
            auto *card = FindProblemsCard();
            REQUIRE(card);
            ActivateProblemAction(*card, document, document.validation->Diagnostics()[static_cast<std::size_t>(row)], row,
                                  fixture.labels.Get("editor", key));
        };
        CHECK(draw().second.command == EditorWorkspaceViewCommand::None);
        activate("workspace.decision_graph.open_diagnostic_key");
        const auto shown = document.validation;
        document.validation = std::make_shared<const DecisionAssetValidationReport>(*shown);
        const auto [staleNode, staleCommand] = draw();
        CHECK_FALSE(staleNode.IsValid());
        CHECK(staleCommand.command == EditorWorkspaceViewCommand::None);

        activate("workspace.decision_graph.open_diagnostic_key");
        const auto [node, command] = draw();
        CHECK_FALSE(node.IsValid());
        REQUIRE(command.decisionDiagnosticFinding);
        CHECK(command.decisionDiagnosticFinding->report.lock() == document.validation);
        CHECK(command.decisionDiagnosticFinding->finding == static_cast<std::size_t>(row));
        CHECK(command.decisionDiagnosticFinding->fence.instance == document.identity.instance);
        CHECK(command.decisionDiagnosticFinding->fence.revision == document.revision);
        CHECK(command.decisionDiagnosticFinding->destination == DecisionDiagnosticDestination::BlackboardKey);

        constexpr auto openNode = "workspace.decision_graph.open_diagnostic_node";
        activate(openNode);
        const auto replaced = document.validation;
        document.validation = std::make_shared<const DecisionAssetValidationReport>(*replaced);
        const auto [replacedNode, replacedCommand] = draw();
        CHECK_FALSE(replacedNode.IsValid());
        CHECK(replacedCommand.command == EditorWorkspaceViewCommand::None);
        activate(openNode);
        const auto [childNode, childCommand] = draw();
        CHECK_FALSE(childNode.IsValid());
        CHECK(childCommand.command == EditorWorkspaceViewCommand::OpenDecisionDiagnosticFinding);
        REQUIRE(childCommand.decisionDiagnosticFinding);
        const auto &request = *childCommand.decisionDiagnosticFinding;
        CHECK(request.report.lock() == document.validation);
        CHECK(request.finding == static_cast<std::size_t>(row));
        CHECK(request.fence.instance == document.identity.instance);
        CHECK(request.fence.revision == document.revision);
        CHECK(request.destination == DecisionDiagnosticDestination::SubtreeNode);
    }
}  // namespace Horo::Editor
