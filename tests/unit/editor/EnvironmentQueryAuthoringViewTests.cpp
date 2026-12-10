#include "Horo/AI/BuiltinQuerySchema.h"
#include "Horo/AI/EnvironmentQueryGameplayRegistry.h"
#include "Horo/Editor/DocumentRecoveryRecord.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "editor/screens/workspace/ai/queries/EnvironmentQueryAuthoringView.h"
#include "helpers/editor_ui/HeadlessImGuiFixture.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <format>
#include <imgui_internal.h>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace Horo::Editor {
    namespace {
        constexpr const char *Window = "Environment Query authoring test";

        /** @brief Keeps action IDs distinct while using the production localization call sites. */
        class QueryLabels final : public ILocalizationService {
        public:
            const std::string &Get(std::string_view, std::string_view key) const override {
                return labels_.try_emplace(std::string{key}, "Localized " + std::string{key}).first->second;
            }

        private:
            mutable std::map<std::string, std::string, std::less<>> labels_;
        };

        /** @brief Hosts the detached production form and drives its ImGui controls offscreen. */
        struct QueryAuthoringFixture final {
            Tests::HeadlessEditorGuiFixture imgui{{1000.0F, 980.0F}};
            QueryLabels labels;
            EnvironmentQueryAuthoringView view{labels, imgui.Fonts()};
            std::shared_ptr<const DocumentRecoveryRecord> recovery;

            QueryAuthoringFixture() {
                auto &io = ImGui::GetIO();
                io.IniFilename = nullptr;
                io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
                Theme::ApplyCurrentTheme();
            }

            EnvironmentQueryAuthoringOutput Draw(const EnvironmentQueryAuthoringFrame &frame) {
                imgui.BeginFrame();
                ImGui::SetNextWindowPos({0.0F, 0.0F});
                ImGui::SetNextWindowSize({540.0F, 940.0F});
                ImGui::Begin(Window, nullptr, ImGuiWindowFlags_NoSavedSettings);
                auto result = view.Draw(frame);
                ImGui::End();
                imgui.EndFrame();
                REQUIRE(ImGui::GetDrawData()->TotalVtxCount > 0);
                return result;
            }

            void Activate(const char *id, const EnvironmentQueryDocumentFence *fence = nullptr, const char *scope = nullptr) const {
                auto *window = ImGui::FindWindowByName(Window);
                REQUIRE(window);
                ImGui::FocusWindow(window);
                const auto settings = fence ? std::format("##EqsSettings/{}/{}", fence->instance.Value(), fence->revision) : std::string{};
                const auto seed = fence ? window->GetID(settings.c_str()) : window->ID;
                ImGui::ActivateItemByID(ImHashStr(id, 0, scope ? ImHashStr(scope, 0, seed) : seed));
            }

            void Press(std::string_view key, const EnvironmentQueryDocumentFence *fence = nullptr, const char *scope = nullptr) const {
                Activate(labels.Get("editor", key).c_str(), fence, scope);
            }
        };

        /** @brief Creates a bounded authored query with optional additional authored tests. */
        AI::EnvironmentQueryAsset MakeQuery(std::span<const AI::QueryAssetStage> tests = {}) {
            using namespace AI;
            QueryAssetSource source{.id = QueryId::Create(11).Value(),
                                    .displayName = "Authoring fixture",
                                    .result = {QueryResultSchemaId::Create(12).Value(), 1, BuiltinQueryPointItemType(), {1, 1}, 8},
                                    .stages = {{.id = QueryStageId::Create(13).Value(),
                                                .kind = QueryStageKind::Generator,
                                                .executionOrder = 1,
                                                .generator = QueryGeneratorId::Create(14).Value(),
                                                .descriptorVersion = {1, 1}}}};
            source.stages.insert(source.stages.end(), tests.begin(), tests.end());
            auto captured = EnvironmentQueryAsset::Capture(source);
            REQUIRE(captured.HasValue());
            return std::move(captured).Value();
        }
    }  // namespace

    TEST_CASE("EQS Perception form fences its typed settings and discards an earlier revision draft", "[unit][editor][ai][eqs]") {
        QueryAuthoringFixture fixture;
        const auto query = MakeQuery();
        const AI::BuiltinPerceptionQuerySettings settings{AI::QueryPerceptionMatch::CurrentlySensed, 8};
        EnvironmentQueryAuthoringFrame frame{.fence = {DocumentInstanceId::Create(21).Value(), 3},
                                             .query = query,
                                             .perception = &settings,
                                             .recovery = fixture.recovery};
        REQUIRE_FALSE(fixture.Draw(frame).edit);
        fixture.Press("workspace.environment_query.currently_sensed", &frame.fence);
        REQUIRE_FALSE(fixture.Draw(frame).edit);
        fixture.Press("workspace.environment_query.edit_apply", &frame.fence);
        const auto first = fixture.Draw(frame);
        REQUIRE(first.edit);
        CHECK(first.edit->action == EnvironmentQueryEditAction::Apply);
        CHECK(first.edit->fence == frame.fence);
        REQUIRE(first.edit->perception);
        CHECK(first.edit->perception->match == AI::QueryPerceptionMatch::Remembered);
        CHECK(first.edit->perception->maximumResults == 8);

        const auto previous = frame.fence;
        ++frame.fence.revision;
        fixture.Press("workspace.environment_query.edit_apply", &previous);
        REQUIRE_FALSE(fixture.Draw(frame).edit);
        fixture.Press("workspace.environment_query.edit_apply", &frame.fence);
        const auto second = fixture.Draw(frame);
        REQUIRE(second.edit);
        CHECK(second.edit->fence == frame.fence);
        REQUIRE(second.edit->perception);
        CHECK(second.edit->perception->match == AI::QueryPerceptionMatch::CurrentlySensed);
    }

    TEST_CASE("EQS native test form emits the exact stage and edited typed property from the displayed draft", "[unit][editor][ai][eqs]") {
        using namespace AI;
        QueryAuthoringFixture fixture;
        const auto property = QueryPropertyId::Create(31).Value();
        const auto test = QueryTestId::Create(32).Value();
        const auto stage = QueryStageId::Create(33).Value();
        const auto replacementTest = QueryTestId::Create(34).Value();
        const QueryDescriptorOrigin origin{QueryDescriptorSourceKind::Native, QueryProviderId::Create(35).Value(), 1};
        const std::array descriptors{QueryTestDescriptor{test,
                                                         origin,
                                                         BuiltinQueryPointItemType(),
                                                         {1, 1},
                                                         {},
                                                         {{property, QueryPropertyKind::Boolean, true}}},
                                     QueryTestDescriptor{replacementTest,
                                                         origin,
                                                         BuiltinQueryPointItemType(),
                                                         {1, 1},
                                                         {},
                                                         {{property, QueryPropertyKind::Boolean, true}}}};
        const auto schema = CaptureBuiltinQuerySchema({}, descriptors);
        REQUIRE(schema.HasValue());
        const std::array stages{QueryAssetStage{.id = stage,
                                                .kind = QueryStageKind::Test,
                                                .executionOrder = 2,
                                                .test = test,
                                                .descriptorVersion = {1, 1},
                                                .properties = {{property, false}}}};
        const auto query = MakeQuery(stages);
        const BuiltinPointQuerySettings settings{.lattice = {1000, 3}, .maximumResults = 8};
        EnvironmentQueryAuthoringFrame frame{.fence = {DocumentInstanceId::Create(22).Value(), 5},
                                             .query = query,
                                             .point = &settings,
                                             .schema = &schema.Value(),
                                             .recovery = fixture.recovery};
        REQUIRE_FALSE(fixture.Draw(frame).edit);
        fixture.Activate("##gameplay_test", &frame.fence);
        REQUIRE_FALSE(fixture.Draw(frame).edit);
        auto &popups = ImGui::GetCurrentContext()->OpenPopupStack;
        REQUIRE_FALSE(popups.empty());
        auto *popup = popups.back().Window;
        REQUIRE(popup);
        ImGui::FocusWindow(popup);
        const auto choice = std::format("{} {} / {}", fixture.labels.Get("editor", "workspace.environment_query.gameplay_test"),
                                        test.Value(), stage.Value());
        ImGui::ActivateItemByID(popup->GetID(choice.c_str()));
        REQUIRE_FALSE(fixture.Draw(frame).edit);
        REQUIRE(popups.empty());

        const auto propertyScope = std::to_string(property.Value());
        fixture.Press("workspace.environment_query.gameplay_value", &frame.fence, propertyScope.c_str());
        REQUIRE_FALSE(fixture.Draw(frame).edit);
        fixture.Press("workspace.environment_query.gameplay_apply", &frame.fence);
        const auto result = fixture.Draw(frame);
        REQUIRE(result.edit);
        CHECK(result.edit->action == EnvironmentQueryEditAction::Apply);
        CHECK(result.edit->fence == frame.fence);
        const auto *change = std::get_if<EnvironmentQueryGameplayStageEdit>(&result.edit->stageChange);
        REQUIRE(change);
        CHECK(change->test == test);
        CHECK(change->stage == stage);
        REQUIRE(change->properties);
        CHECK(*change->properties == std::vector<QueryPropertyValue>{{property, true}});

        auto fence = frame.fence;
        const auto checkPublication = [&](const EnvironmentQueryAsset &published, const DocumentInstanceId instance,
                                          const std::optional<bool> expected) {
            const auto previous = fence;
            fence = {instance, fence.revision + 1};
            const EnvironmentQueryAuthoringFrame current{.fence = fence,
                                                         .query = published,
                                                         .point = &settings,
                                                         .schema = &schema.Value(),
                                                         .recovery = fixture.recovery};
            fixture.Press("workspace.environment_query.gameplay_apply", &previous);
            CHECK_FALSE(fixture.Draw(current).edit);
            fixture.Press("workspace.environment_query.gameplay_apply", &fence);
            const auto fresh = fixture.Draw(current);
            if (!expected) {
                CHECK_FALSE(fresh.edit);
                return;
            }
            REQUIRE(fresh.edit);
            CHECK(fresh.edit->fence == fence);
            const auto *selected = std::get_if<EnvironmentQueryGameplayStageEdit>(&fresh.edit->stageChange);
            REQUIRE(selected);
            CHECK(selected->stage == stage);
            CHECK(selected->test == test);
            REQUIRE(selected->properties);
            CHECK(*selected->properties == std::vector<QueryPropertyValue>{{property, *expected}});
        };

        auto appliedStages = stages;
        appliedStages.front().properties.front().value = true;
        const auto applied = MakeQuery(appliedStages);
        checkPublication(applied, frame.fence.instance, true);
        checkPublication(query, frame.fence.instance, false);
        checkPublication(applied, frame.fence.instance, true);

        SECTION("a removed stage no longer has editable properties") {
            checkPublication(MakeQuery(), frame.fence.instance, std::nullopt);
        }
        SECTION("the same stage ID for a different test does not inherit selection") {
            auto replacement = appliedStages;
            replacement.front().test = replacementTest;
            checkPublication(MakeQuery(replacement), frame.fence.instance, std::nullopt);
        }
        SECTION("another document does not inherit the previous selection") {
            checkPublication(applied, DocumentInstanceId::Create(23).Value(), std::nullopt);
        }
    }

    TEST_CASE("EQS stage order offers a move only across an adjacent test in the displayed revision", "[unit][editor][ai][eqs]") {
        using namespace AI;
        QueryAuthoringFixture fixture;
        const auto first = QueryStageId::Create(33).Value();
        const auto last = QueryStageId::Create(25).Value();
        const auto test = QueryTestId::Create(32).Value();
        const QueryDescriptorOrigin origin{QueryDescriptorSourceKind::Native, QueryProviderId::Create(35).Value(), 1};
        const std::array descriptors{QueryTestDescriptor{test, origin, BuiltinQueryPointItemType(), {1, 1}}};
        const auto schema = CaptureBuiltinQuerySchema({}, descriptors);
        REQUIRE(schema.HasValue());
        const std::array stages{QueryAssetStage{.id = first,
                                                .kind = QueryStageKind::Test,
                                                .executionOrder = 2,
                                                .test = test,
                                                .descriptorVersion = {1, 1}},
                                QueryAssetStage{.id = last,
                                                .kind = QueryStageKind::Test,
                                                .executionOrder = 3,
                                                .test = test,
                                                .descriptorVersion = {1, 1}}};
        const auto query = MakeQuery(stages);
        const BuiltinPointQuerySettings settings{.lattice = {1000, 3}, .maximumResults = 8};
        EnvironmentQueryAuthoringFrame frame{.fence = {DocumentInstanceId::Create(22).Value(), 5},
                                             .query = query,
                                             .point = &settings,
                                             .schema = &schema.Value(),
                                             .recovery = fixture.recovery};
        const auto activate = [&](QueryStageId stage, std::string_view key, std::uint64_t revision) {
            auto *window = ImGui::FindWindowByName(Window);
            REQUIRE(window);
            const auto group = std::format("##EqsStageOrder/{}/{}", frame.fence.instance.Value(), revision);
            const auto row = std::to_string(stage.Value());
            const auto &label = fixture.labels.Get("editor", key);
            ImGui::FocusWindow(window);
            ImGui::ActivateItemByID(ImHashStr(label.c_str(), 0, ImHashStr(row.c_str(), 0, window->GetID(group.c_str()))));
        };
        const auto earlier = "workspace.environment_query.stage_run_earlier";
        const auto later = "workspace.environment_query.stage_run_later";
        REQUIRE_FALSE(fixture.Draw(frame).edit);
        activate(first, earlier, frame.fence.revision);
        CHECK_FALSE(fixture.Draw(frame).edit);
        activate(last, later, frame.fence.revision);
        CHECK_FALSE(fixture.Draw(frame).edit);
        activate(first, later, frame.fence.revision);
        ++frame.fence.revision;
        CHECK_FALSE(fixture.Draw(frame).edit);
        activate(first, later, frame.fence.revision);
        const auto reordered = fixture.Draw(frame);
        REQUIRE(reordered.edit);
        CHECK(reordered.edit->fence == frame.fence);
        CHECK(reordered.edit->action == EnvironmentQueryEditAction::Apply);
        CHECK_FALSE(reordered.edit->settings);
        CHECK_FALSE(reordered.edit->perception);
        const auto *move = std::get_if<EnvironmentQueryStageMove>(&reordered.edit->stageChange);
        REQUIRE(move);
        CHECK(move->stage == first);
        CHECK(move->adjacent == last);
    }

    TEST_CASE("EQS recovery actions preserve the displayed record and retain conflict admission", "[unit][editor][ai][eqs]") {
        QueryAuthoringFixture fixture;
        const auto query = MakeQuery();
        fixture.recovery = std::make_shared<const DocumentRecoveryRecord>();
        EnvironmentQueryAuthoringFrame frame{.fence = {DocumentInstanceId::Create(23).Value(), 6},
                                             .query = query,
                                             .recovery = fixture.recovery,
                                             .conflict = true};
        REQUIRE_FALSE(fixture.Draw(frame).edit);
        fixture.Press("workspace.decision_graph.restore_recovery");
        REQUIRE_FALSE(fixture.Draw(frame).edit);
        fixture.Press("workspace.decision_graph.reload_external");
        const auto reload = fixture.Draw(frame);
        REQUIRE(reload.edit);
        CHECK(reload.edit->action == EnvironmentQueryEditAction::ReloadExternal);
        CHECK(reload.skipPreview);

        frame.conflict = false;
        fixture.Press("workspace.decision_graph.restore_recovery");
        const auto restored = fixture.Draw(frame);
        REQUIRE(restored.edit);
        CHECK(restored.edit->action == EnvironmentQueryEditAction::RestoreRecovery);
        CHECK(restored.edit->fence == frame.fence);
        CHECK(restored.edit->recovery == fixture.recovery);
        CHECK(restored.skipPreview);
    }
}  // namespace Horo::Editor
