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

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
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
            const auto seed = ImHashData(&index, sizeof(index), card->ID);
            ImGui::ActivateItemByID(ImHashStr(label.c_str(), 0, seed));
        };
        activate("workspace.decision_graph.open_diagnostic_key", 0);
        CHECK(draw().second.command == EditorWorkspaceViewCommand::None);
        activate("workspace.decision_graph.open_diagnostic_key", 2);
        const auto selected = draw().second.decisionDiagnosticKey;
        REQUIRE(selected);
        CHECK(selected->key == secondKey);
        CHECK(selected->fence.instance == document.identity.instance);
        CHECK(selected->fence.revision == document.revision);
        activate("workspace.decision_graph.locate_problem_node", 1);
        CHECK(draw().first == Node(1));

        const auto &next = fixture.labels.Get("editor", "workspace.blackboard.usage_next");
        ImGui::ActivateItemByID(card->GetID(next.c_str()));
        static_cast<void>(draw());
        static_cast<void>(draw());
        CHECK(fixture.labels.Used("workspace.global_dock.build_output.row_status.fatal"));
        CHECK(fixture.labels.Used("workspace.decision_graph.problem_node_missing"));
    }
}  // namespace Horo::Editor
