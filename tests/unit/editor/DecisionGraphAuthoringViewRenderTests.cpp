#include "editor/screens/workspace/ai/decisions/panels/BehaviorTreeQueryReview.h"
#include "editor/screens/workspace/ai/decisions/panels/DecisionGraphAuthoringView.h"
#include "helpers/editor_ui/DecisionRenderFixture.h"
#include "support/DecisionGraphCompilerTestSupport.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <format>
#include <imgui_internal.h>
#include <memory>
#include <string>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Drives the detached production view and the shared ImGui controls. */
        struct AuthoringFixture final {
            Tests::DecisionRenderFixture ui;
            DecisionGraphAuthoringView view{ui.labels, ui.imgui.fonts};
            bool textInputOwned{};

            std::optional<BehaviorTreeEditRequest> Draw(const BehaviorTreeAuthoringFrame &frame) {
                ImGui::NewFrame();
                ImGui::SetNextWindowPos({0, 0});
                ImGui::SetNextWindowSize({540, 750});
                ImGui::Begin("Decision authoring test", nullptr, ImGuiWindowFlags_NoSavedSettings);
                textInputOwned = false;
                auto result = view.DrawBehaviorTree(frame, textInputOwned);
                ImGui::End();
                ImGui::Render();
                REQUIRE(ImGui::GetDrawData()->TotalVtxCount > 0);
                return result;
            }

            /** @brief Focuses the owner and activates a control in an optional draft ID scope. */
            void Activate(const char *id, const char *scope = nullptr) const {
                auto *window = ImGui::FindWindowByName("Decision authoring test");
                REQUIRE(window);
                ImGui::FocusWindow(window);
                const auto seed = scope ? window->GetID(scope) : window->ID;
                ImGui::ActivateItemByID(ImHashStr(id, 0, seed));
            }

            /** @brief Opens a shared combo and selects a specific rendered row. */
            void Select(const BehaviorTreeAuthoringFrame &frame, const char *id, int row) {
                const auto combo = std::format("Combo###{}", id);
                Activate(combo.c_str(), id);
                REQUIRE_FALSE(Draw(frame));
                auto &stack = ImGui::GetCurrentContext()->OpenPopupStack;
                REQUIRE_FALSE(stack.empty());
                auto *popup = stack.back().Window;
                REQUIRE(popup);
                const auto item = std::format("###combo_option_{}", row);
                ImGui::FocusWindow(popup);
                ImGui::ActivateItemByID(ImHashStr(item.c_str(), 0, popup->GetID(row)));
                REQUIRE_FALSE(Draw(frame));
                REQUIRE(stack.empty());
            }

            /** @brief Activates a localized action in an optional draft ID scope. */
            void Press(const char *key, const char *scope = nullptr) const {
                Activate(ui.labels.Get("editor", key).c_str(), scope);
            }
        };
    }  // namespace

    TEST_CASE("Behavior Tree authoring emits the displayed revision and admits only the matching query review",
              "[unit][editor][decision][authoring]") {
        using namespace AI;
        using namespace AI::DecisionGraphTestSupport;
        AuthoringFixture fixture;
        const auto key = MakeIdentity<BlackboardKeyId>(4);
        auto task = TreeNode(2, DecisionControlKind::Task);
        task.properties = {{MakeIdentity<BehaviorTreePropertyId>(1), "Output", BehaviorTreePropertyKind::QueryOutput,
                            BehaviorTreeQueryOutput{MakeIdentity<QueryId>(9), MakeIdentity<QueryResultSchemaId>(11), 1,
                                                    MakeIdentity<QueryItemTypeId>(12), key, 13}}};
        const auto source = Tree(29, {TreeNode(1, DecisionControlKind::Root), std::move(task)}, {Edge(1, 1, 2)});
        const auto &tree = *std::get<std::shared_ptr<const BehaviorTreeAsset>>(source.body);
        const auto instance = MakeIdentity<DocumentInstanceId>(21);
        const auto asset = Assets::AssetId::FromBytes({7});
        const std::array queries{DecisionSchemaChoice{asset, "queries/saved.horo_eqs"}};
        BehaviorTreeAuthoringFrame frame{.fence = {instance, 3}, .tree = tree, .queries = queries};
        fixture.view.SelectBehaviorTreeNode(instance, Node(2));
        CHECK(fixture.view.SelectedBehaviorTreeNode(instance) == Node(2));
        REQUIRE_FALSE(fixture.Draw(frame));
        fixture.Select(frame, "##BehaviorTreeQuery", 1);

        fixture.Press("workspace.decision_graph.review_query");
        const auto reviewRequest = fixture.Draw(frame);
        REQUIRE(reviewRequest);
        CHECK(reviewRequest->operation == BehaviorTreeEditOperation::ReviewQueryOutput);
        CHECK(reviewRequest->instance == instance);
        CHECK(reviewRequest->revision == frame.fence.revision);
        CHECK(reviewRequest->node == Node(2));
        REQUIRE(reviewRequest->queryOutput);
        CHECK(reviewRequest->queryOutput->asset == asset);

        BehaviorTreeQueryReview review{.asset = asset, .node = Node(2), .documentRevision = 2, .keys = {{key, "Destination"}}};
        frame.queryReview = &review;
        fixture.Activate("##BehaviorTreeQueryTimeout", "21/3/2/0/0");
        CHECK_FALSE(fixture.Draw(frame));
        CHECK_FALSE(fixture.textInputOwned);
        fixture.Press("workspace.decision_graph.apply_query_output");
        CHECK_FALSE(fixture.Draw(frame));
        review.documentRevision = frame.fence.revision;
        REQUIRE_FALSE(fixture.Draw(frame));
        fixture.Activate("##BehaviorTreeQueryTimeout", "21/3/2/0/0");
        CHECK_FALSE(fixture.Draw(frame));
        CHECK(fixture.textInputOwned);
        fixture.Press("workspace.decision_graph.apply_query_output");
        const auto applied = fixture.Draw(frame);
        REQUIRE(applied);
        CHECK(applied->operation == BehaviorTreeEditOperation::SetQueryOutput);
        CHECK(applied->instance == instance);
        CHECK(applied->revision == frame.fence.revision);
        CHECK(applied->node == Node(2));
        REQUIRE(applied->queryOutput);
        CHECK(applied->queryOutput->asset == asset);
        CHECK(applied->queryOutput->key == key);
        CHECK(applied->queryOutput->timeoutTicks == 13);

        ++frame.fence.revision;
        fixture.Select(frame, "##BehaviorTreeQuery", 1);
        fixture.Activate("##BehaviorTreeQueryTimeout", "21/4/2/0/0");
        CHECK_FALSE(fixture.Draw(frame));
        CHECK_FALSE(fixture.textInputOwned);
        fixture.Press("workspace.decision_graph.apply_query_output");
        CHECK_FALSE(fixture.Draw(frame));
    }

    TEST_CASE("Task property authoring discards drafts on publication changes and emits an exact typed override",
              "[unit][editor][decision][authoring]") {
        using namespace AI;
        using namespace AI::DecisionGraphTestSupport;
        AuthoringFixture fixture;
        const auto source = TaskTree(29);
        const auto &tree = *std::get<std::shared_ptr<const BehaviorTreeAsset>>(source.body);
        const auto instance = MakeIdentity<DocumentInstanceId>(21);
        const auto property = MakeIdentity<BehaviorTreePropertyId>(7);
        const auto provider = MakeIdentity<DecisionProviderId>(50);
        const std::array choices{
            DecisionTaskChoice{.type = Type(501),
                               .provider = provider,
                               .version = 1,
                               .label = "Task",
                               .editableProperties = {{property, "Enabled", BehaviorTreePropertyKind::Boolean, false}}}};
        BehaviorTreeAuthoringFrame frame{.fence = {instance, 11}, .tree = tree, .propertyChoices = choices, .palette = {.revision = 4}};
        fixture.view.SelectBehaviorTreeNode(instance, Node(2));
        REQUIRE_FALSE(fixture.Draw(frame));
        fixture.Select(frame, "##DecisionTaskProperty", 1);
        fixture.Press("workspace.decision_graph.edit_property_enabled", "21/2/11/4/7");
        REQUIRE_FALSE(fixture.Draw(frame));

        ++frame.fence.revision;
        fixture.Press("workspace.decision_graph.edit_property_apply", "21/2/11/4/7");
        REQUIRE_FALSE(fixture.Draw(frame));
        fixture.Select(frame, "##DecisionTaskProperty", 1);
        fixture.Press("workspace.decision_graph.edit_property_enabled", "21/2/12/4/7");
        REQUIRE_FALSE(fixture.Draw(frame));

        ++frame.palette.revision;
        fixture.Press("workspace.decision_graph.edit_property_apply", "21/2/12/4/7");
        REQUIRE_FALSE(fixture.Draw(frame));
        fixture.Select(frame, "##DecisionTaskProperty", 1);
        fixture.Press("workspace.decision_graph.edit_property_enabled", "21/2/12/5/7");
        REQUIRE_FALSE(fixture.Draw(frame));
        fixture.Press("workspace.decision_graph.edit_property_apply", "21/2/12/5/7");
        const auto applied = fixture.Draw(frame);
        REQUIRE(applied);
        CHECK(applied->operation == BehaviorTreeEditOperation::SetTaskProperty);
        CHECK(applied->instance == instance);
        CHECK(applied->revision == frame.fence.revision);
        CHECK(applied->node == Node(2));
        CHECK(applied->task == DecisionTaskSelection{Type(501), provider, 1, 5});
        REQUIRE(applied->property);
        CHECK(applied->property->property == property);
        CHECK(applied->property->value == BehaviorTreePropertyValue{true});
    }
}  // namespace Horo::Editor
