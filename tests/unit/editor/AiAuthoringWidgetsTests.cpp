#include "Horo/AI/BlackboardUsageInspection.h"
#include "Horo/Editor/EditorDataBus.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorSettingsService.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "Horo/Foundation/DataBus.h"
#include "editor/screens/workspace/ai/blackboard/BlackboardKeyWidgets.h"
#include "editor/screens/workspace/ai/decisions/panels/DecisionTaskPalette.h"
#include "editor/screens/workspace/ai/decisions/panels/DecisionTaskPropertiesView.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/commands/AssetBrowserDialogs.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserInteractionSession.h"
#include "helpers/editor_ui/HeadlessImGuiFixture.h"
#include "support/DecisionGraphCompilerTestSupport.h"
#include "support/OwnedTestDirectory.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cstdint>
#include <fstream>
#include <imgui_internal.h>
#include <limits>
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
        /** @brief Provides long labels without any native localization/filesystem setup. */
        class AuthoringLabels final : public ILocalizationService {
        public:
            const std::string &Get(std::string_view, std::string_view key) const override {
                return labels_.try_emplace(std::string{key}, "Localized graph label " + std::string{key}).first->second;
            }

            bool Used(std::string_view key) const {
                return labels_.contains(std::string{key});
            }

        private:
            mutable std::map<std::string, std::string> labels_;
        };

        struct AuthoringWidgetsFixture final {
            Tests::HeadlessEditorGuiFixture imgui{{1024, 768}};
            EngineDataBus engine;
            EditorDataBus editor;
            AuthoringLabels labels;
            ThemeContext theme{imgui.Fonts()};
            EditorSettingsSnapshot settings{};
            EditorGuiContext context{engine, editor, labels, theme, settings};

            AuthoringWidgetsFixture() {
                auto &io = ImGui::GetIO();
                io.IniFilename = nullptr;
                io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
                Theme::ApplyCurrentTheme();
            }

            const DecisionTaskChoice *DrawPalette(const DecisionTaskPaletteCatalog &catalog, DecisionTaskPaletteDraft &draft,
                                                  ImGuiID *lastItem = nullptr) {
                bool textInputOwned{};
                imgui.BeginFrame();
                ImGui::SetNextWindowPos({0, 0});
                ImGui::SetNextWindowSize({220, 210});
                ImGui::Begin("Decision palette test", nullptr, ImGuiWindowFlags_NoSavedSettings);
                const auto *choice = DrawDecisionTaskPalette(catalog, draft, context, textInputOwned);
                if (lastItem)
                    *lastItem = ImGui::GetItemID();
                ImGui::End();
                imgui.EndFrame();
                REQUIRE(ImGui::GetDrawData()->TotalVtxCount > 0);
                return choice;
            }

            void ArmFirstPaletteRow(const DecisionTaskPaletteCatalog &catalog, DecisionTaskPaletteDraft &draft, ImGuiID field) {
                auto *window = ImGui::FindWindowByName("Decision palette test");
                REQUIRE(window);
                REQUIRE(field != 0);
                ImGui::FocusWindow(window);
                ImGui::ActivateItemByID(field);
                REQUIRE(DrawPalette(catalog, draft) == nullptr);
                const auto &popups = GImGui->OpenPopupStack;
                REQUIRE_FALSE(popups.empty());
                auto *popup = popups.back().Window;
                REQUIRE(popup);
                ImGui::FocusWindow(popup);
                ImGui::ActivateItemByID(ImHashStr("###combo_option_1", 0, popup->GetID(1)));
            }

            void DrawDialogs(AssetBrowserInteractionState &state, const AssetBrowserDialogsView &view, const AssetBrowserCommandSink &emit,
                             bool &textInputOwned) {
                imgui.BeginFrame();
                ImGui::SetNextWindowSize({600, 650});
                ImGui::Begin("AI asset creation test", nullptr, ImGuiWindowFlags_NoSavedSettings);
                DrawAssetBrowserDialogs(state, view, emit, context, textInputOwned);
                ImGui::End();
                imgui.EndFrame();
            }

            void DrawCreateDecisionModal(AssetBrowserInteractionState &state, const AssetBrowserDialogsView &view,
                                         const AI::DecisionNodeTypeId selected) {
                state.initialTaskPalette.selected = selected;
                bool textInputOwned{};
                DrawDialogs(state, view, [](AssetBrowserCommand) {
                    FAIL("unexpected asset command");
                }, textInputOwned);
            }
        };
    }  // namespace

    TEST_CASE("Decision task palette only offers an explicit visible selection from the current catalog",
              "[unit][editor][decision][palette]") {
        AuthoringWidgetsFixture fixture;
        const auto task = AI::DecisionNodeTypeId::Create(101).Value();
        const auto query = AI::DecisionNodeTypeId::Create(102).Value();
        const std::array choices{
            DecisionTaskChoice{task, AI::DecisionProviderId::Create(202).Value(), 3, "Native Movement (101)", false},
            DecisionTaskChoice{query, AI::DecisionProviderId::Create(203).Value(), 7, "Query Task (102)", true},
        };
        DecisionTaskPaletteDraft draft{.selected = query, .catalogRevision = 4};
        const auto draw = [&](std::span<const DecisionTaskChoice> catalog, std::uint64_t revision, std::string_view filter) {
            draft.search.fill('\0');
            std::ranges::copy(filter, draft.search.begin());
            return fixture.DrawPalette({catalog, revision}, draft);
        };

        CHECK(draw(choices, 4, "qUeRy") == &choices[1]);
        CHECK(fixture.labels.Used("workspace.source_edit.find"));
        CHECK(draw(choices, 4, "101") == nullptr);
        CHECK(draft.selected == query);
        CHECK(draw(choices, 4, "nonexistent") == nullptr);
        CHECK(fixture.labels.Used("workspace.source_edit.no_match"));
        CHECK(draw(choices, 4, "102") == &choices[1]);
        CHECK(draw(std::span{choices}.first(1), 4, "") == nullptr);
        CHECK(draw(choices, 5, "query") == nullptr);
        CHECK_FALSE(draft.selected.IsValid());
    }

    TEST_CASE("Decision search reports keyboard ownership before text changes", "[unit][editor][decision][palette]") {
        AuthoringWidgetsFixture fixture;
        const auto task = AI::DecisionNodeTypeId::Create(101).Value();
        const auto provider = AI::DecisionProviderId::Create(202).Value();
        const std::array choices{DecisionTaskChoice{task, provider, 1, "Starter"}};
        DecisionTaskPaletteDraft draft;
        bool textInputOwned{};
        const auto draw = [&](std::span<const DecisionTaskChoice> catalog) {
            fixture.imgui.BeginFrame();
            ImGui::SetNextWindowSize({280, 280});
            ImGui::Begin("Decision search input", nullptr, ImGuiWindowFlags_NoSavedSettings);
            CHECK(DrawDecisionTaskPalette({catalog, 1}, draft, fixture.context, textInputOwned) == nullptr);
            ImGui::End();
            fixture.imgui.EndFrame();
        };

        draw(choices);
        CHECK_FALSE(textInputOwned);
        auto *window = ImGui::FindWindowByName("Decision search input");
        REQUIRE(window);
        ImGui::FocusWindow(window);
        ImGui::ActivateItemByID(window->GetID("##DecisionTaskSearch"));
        draw(choices);
        CHECK(textInputOwned);
        CHECK(draft.search.front() == '\0');

        draw({});
        CHECK(textInputOwned);
    }

    TEST_CASE("An open Decision task palette cannot activate a replacement catalog row", "[unit][editor][decision][palette]") {
        using namespace AI;
        AuthoringWidgetsFixture fixture;
        constexpr std::uint64_t revision = 0x100000004;
        const auto first = DecisionNodeTypeId::Create(101).Value();
        const auto second = DecisionNodeTypeId::Create(102).Value();
        const auto provider = DecisionProviderId::Create(202).Value();
        const std::array original{DecisionTaskChoice{first, provider, 1, "Original task"}};
        const std::array replacement{DecisionTaskChoice{second, provider, 1, "Replacement task"}};
        const DecisionTaskPaletteCatalog initial{original, revision};
        const DecisionTaskPaletteCatalog current{replacement, revision + 0x100000000};
        DecisionTaskPaletteDraft draft;

        ImGuiID field{};
        REQUIRE(fixture.DrawPalette(initial, draft, &field) == nullptr);
        CHECK_FALSE(draft.selected.IsValid());
        fixture.ArmFirstPaletteRow(initial, draft, field);

        CHECK(fixture.DrawPalette(current, draft, &field) == nullptr);
        REQUIRE_FALSE(draft.selected.IsValid());
        fixture.ArmFirstPaletteRow(current, draft, field);
        CHECK(fixture.DrawPalette(current, draft) == &replacement.front());
        CHECK(draft.selected == second);
    }

    TEST_CASE("A saved Blackboard revision cannot retarget an open Decision palette row", "[unit][editor][decision][palette]") {
        using namespace AI;
        using namespace AI::DecisionGraphTestSupport;
        AuthoringWidgetsFixture fixture;
        Fixture providers;
        const auto firstKey = MakeIdentity<BlackboardKeyId>(1);
        const auto secondKey = MakeIdentity<BlackboardKeyId>(2);
        std::array registrations{Registration(providers.probe, 501), Registration(providers.probe, 502)};
        registrations[0].contract.descriptor.requirements = {
            {.key = firstKey, .kind = BlackboardValueKind::Boolean, .access = BlackboardKeyAccess::ReadWrite, .source = Location()}};
        registrations[1].contract.descriptor.requirements = {
            {.key = secondKey, .kind = BlackboardValueKind::Boolean, .access = BlackboardKeyAccess::ReadWrite, .source = Location()}};
        const auto nodes = DecisionNodeGeneration::Capture(registrations, providers.admission);
        REQUIRE(nodes.HasValue());
        const auto metadata = DecisionBlackboardProviderMetadata::Capture(*nodes.Value());
        REQUIRE(metadata.HasValue());
        const auto makeChoice = [](const DecisionNodeRegistration &entry, const char *label) {
            const auto &descriptor = entry.contract.descriptor;
            return DecisionTaskChoice{descriptor.type, descriptor.origin.provider, descriptor.origin.version, label};
        };
        const std::array choices{makeChoice(registrations[0], "First task"), makeChoice(registrations[1], "Replacement task")};

        const auto capture = [&](BlackboardKeyId available, BlackboardKeyId unavailable) {
            const std::array keys{BlackboardKeyDescriptor{.key = available, .kind = BlackboardValueKind::Boolean},
                                  BlackboardKeyDescriptor{.key = unavailable, .kind = BlackboardValueKind::SignedInteger}};
            return BlackboardSchema::Capture({SchemaId(), 1, BlackboardUnknownValuePolicy::Reject, keys});
        };
        const auto original = capture(firstKey, secondKey);
        const auto refreshed = capture(secondKey, firstKey);
        REQUIRE(original.HasValue());
        REQUIRE(refreshed.HasValue());
        REQUIRE(original.Value().Identity() == refreshed.Value().Identity());
        REQUIRE(original.Value().Version() == refreshed.Value().Version());

        constexpr std::uint64_t catalogRevision = 0x100000004;
        const DecisionTaskPaletteCatalog initial{choices, catalogRevision, metadata.Value().get(), &original.Value()};
        const DecisionTaskPaletteCatalog current{choices, catalogRevision, metadata.Value().get(), &refreshed.Value()};
        DecisionTaskPaletteDraft draft{.verifiedCompatibleOnly = true};
        ImGuiID field{};
        REQUIRE(fixture.DrawPalette(initial, draft, &field) == nullptr);
        fixture.ArmFirstPaletteRow(initial, draft, field);

        SECTION("the open row selects its original provider when the saved source is unchanged") {
            CHECK(fixture.DrawPalette(initial, draft) == &choices[0]);
            CHECK(draft.selected == choices[0].type);
        }
        SECTION("a newly compatible provider requires a fresh press") {
            CHECK(fixture.DrawPalette(current, draft, &field) == nullptr);
            REQUIRE_FALSE(draft.selected.IsValid());
            fixture.ArmFirstPaletteRow(current, draft, field);
            CHECK(fixture.DrawPalette(current, draft) == &choices[1]);
            CHECK(draft.selected == choices[1].type);
        }
        CHECK(providers.probe.factories == 0);
    }

    TEST_CASE("Decision task palette filters actual capability and provider declarations", "[unit][editor][decision][palette]") {
        using namespace AI;
        AuthoringWidgetsFixture fixture;
        const auto move = DecisionNodeTypeId::Create(101).Value();
        const auto sense = DecisionNodeTypeId::Create(102).Value();
        const auto provider = DecisionProviderId::Create(202).Value();
        const std::array choices{
            DecisionTaskChoice{move, provider, 1, "Move", false, AiCapabilitySet::Of(AiCapability::Navigation),
                               DecisionDescriptorSourceKind::Native},
            DecisionTaskChoice{sense, provider, 1, "Sense", false, AiCapabilitySet::Of(AiCapability::Perception),
                               DecisionDescriptorSourceKind::Package},
        };
        DecisionTaskPaletteDraft draft{.selected = sense, .catalogRevision = 4, .capability = AiCapability::Navigation};
        CHECK(fixture.DrawPalette({choices, 4}, draft) == nullptr);
        CHECK(draft.selected == sense);
        CHECK(fixture.labels.Used("workspace.decision_graph.task_filter_capability"));
        draft.capability = AiCapability::Perception;
        draft.origin = DecisionDescriptorSourceKind::Native;
        CHECK(fixture.DrawPalette({choices, 4}, draft) == nullptr);
        draft.origin = DecisionDescriptorSourceKind::Package;
        CHECK(fixture.DrawPalette({choices, 4}, draft) == &choices[1]);
        CHECK(fixture.labels.Used("workspace.decision_graph.task_filter_origin"));
        auto declared = choices;
        declared[1].role = DecisionNodeRole::Condition;
        declared[1].admission = DecisionPaletteAdmission::UnsupportedRole;
        draft.role = DecisionNodeRole::Condition;
        CHECK(fixture.DrawPalette({declared, 4}, draft) == nullptr);
        CHECK(fixture.labels.Used("workspace.decision_graph.task_filter_role"));
        CHECK(fixture.labels.Used("workspace.decision_graph.palette_role_unavailable"));
        CHECK(fixture.DrawPalette({std::span{choices}.first(1), 5}, draft) == nullptr);
        CHECK_FALSE(draft.capability);
        CHECK_FALSE(draft.origin);
        CHECK_FALSE(draft.role);
        CHECK_FALSE(draft.selected.IsValid());
    }

    TEST_CASE("An open Behavior Tree palette admits only descriptor versions its nodes can store", "[unit][editor][decision][palette]") {
        using namespace AI;
        using namespace AI::DecisionGraphTestSupport;
        AuthoringWidgetsFixture fixture;
        Fixture providers;
        constexpr std::uint32_t maximum = std::numeric_limits<std::uint16_t>::max();
        std::array registrations{Registration(providers.probe, 501), Registration(providers.probe, 502)};
        registrations[0].contract.descriptor.origin.version = maximum;
        registrations[1].contract.descriptor.origin.version = maximum + 1;
        const auto generation = DecisionNodeGeneration::Capture(registrations, providers.admission);
        REQUIRE(generation.HasValue());
        const auto metadata = DecisionBlackboardProviderMetadata::Capture(*generation.Value());
        REQUIRE(metadata.HasValue());
        const auto provider = registrations[0].contract.descriptor.origin.provider;
        const std::array choices{DecisionTaskChoice{Type(501), provider, maximum, "Tree-compatible task"},
                                 DecisionTaskChoice{Type(502), provider, maximum + 1, "Wide version task"}};
        DecisionTaskPaletteCatalog catalog{choices, 4, metadata.Value().get()};
        DecisionTaskPaletteDraft draft{.selected = Type(502), .catalogRevision = 4};
        CHECK(fixture.DrawPalette(catalog, draft) == nullptr);
        CHECK(fixture.labels.Used("workspace.decision_canvas.provider_version_mismatch"));

        draft.verifiedCompatibleOnly = true;
        CHECK(fixture.DrawPalette(catalog, draft) == nullptr);
        REQUIRE(draft.visibleTasks.size() == 1);
        CHECK(draft.visibleTasks.front() == Type(501));
        draft.selected = Type(501);
        CHECK(fixture.DrawPalette(catalog, draft) == &choices.front());

        catalog.family = DecisionPlanKind::Utility;
        draft.selected = Type(502);
        CHECK(fixture.DrawPalette(catalog, draft) == &choices.back());
        CHECK(providers.probe.factories == 0);
    }

    TEST_CASE("New Decision graph modal uses the shared palette and rejects incompatible starter tasks",
              "[unit][editor][decision][palette]") {
        using namespace AI;
        AuthoringWidgetsFixture fixture;
        const auto schema = Assets::AssetId::FromBytes({7});
        const std::array schemas{DecisionSchemaChoice{schema, "assets/guard.horo_bb"}};
        const auto task = DecisionNodeTypeId::Create(101).Value();
        const auto query = DecisionNodeTypeId::Create(102).Value();
        const auto largeVersion = DecisionNodeTypeId::Create(103).Value();
        const auto provider = DecisionProviderId::Create(202).Value();
        const std::array choices{
            DecisionTaskChoice{task, provider, 3, "Starter task"},
            DecisionTaskChoice{query, provider, 7, "Query output", true},
            DecisionTaskChoice{largeVersion, provider, std::uint32_t{std::numeric_limits<std::uint16_t>::max()} + 1, "Large version"},
        };
        AssetBrowserDialogsView view{.decisionSchemas = schemas,
                                     .taskChoices = choices,
                                     .taskCatalogRevision = 3,
                                     .packageTrustRequired = true};
        AssetBrowserInteractionSession browser;
        browser.OpenCreateTaskDecision("assets", DecisionPlanKind::BehaviorTree, view.taskCatalogRevision);
        auto &state = browser.State();
        state.createTaskDecision.name = "Guard";
        state.createTaskDecision.schema = schema;
        state.initialTaskPalette.catalogRevision = view.taskCatalogRevision;

        fixture.DrawCreateDecisionModal(state, view, task);
        CHECK(state.createTaskDecision.task == task);
        CHECK(state.createTaskDecision.provider == provider);
        CHECK(state.createTaskDecision.version == 3);
        CHECK(AssetBrowserInteractionSession::CanConfirmTaskDecision(state.createTaskDecision));
        CHECK(fixture.labels.Used("workspace.decision_graph.task_filter_verified_compatible"));
        CHECK(fixture.labels.Used("workspace.packages.execution_trust_required"));

        fixture.DrawCreateDecisionModal(state, view, query);
        CHECK_FALSE(AssetBrowserInteractionSession::CanConfirmTaskDecision(state.createTaskDecision));
        CHECK(fixture.labels.Used("workspace.decision_graph.palette_query_requires_wiring"));
        state.createTaskDecision.family = DecisionPlanKind::Utility;
        fixture.DrawCreateDecisionModal(state, view, query);
        CHECK_FALSE(state.createTaskDecision.task.IsValid());
        CHECK(fixture.labels.Used("workspace.decision_graph.palette_query_requires_tree"));
        state.createTaskDecision.family = DecisionPlanKind::BehaviorTree;
        fixture.DrawCreateDecisionModal(state, view, largeVersion);
        CHECK_FALSE(AssetBrowserInteractionSession::CanConfirmTaskDecision(state.createTaskDecision));
        CHECK(fixture.labels.Used("workspace.decision_canvas.provider_version_mismatch"));

        ++view.taskCatalogRevision;
        fixture.DrawCreateDecisionModal(state, view, task);
        CHECK_FALSE(state.initialTaskPalette.selected.IsValid());
        CHECK_FALSE(AssetBrowserInteractionSession::CanConfirmTaskDecision(state.createTaskDecision));
        CHECK(fixture.labels.Used("workspace.decision_graph.catalog_changed"));
    }

    TEST_CASE("New Utility modal binds only saved single scalar score keys", "[unit][editor][decision][palette]") {
        using namespace AI;
        AuthoringWidgetsFixture fixture;
        const auto asset = Assets::AssetId::FromBytes({7});
        const auto task = DecisionNodeTypeId::Create(101).Value();
        const auto provider = DecisionProviderId::Create(202).Value();
        const auto schemaId = BlackboardSchemaId::Create(21).Value();
        const auto boolean = BlackboardKeyId::Create(1).Value();
        const auto scalar = BlackboardKeyId::Create(2).Value();
        const std::array keys{BlackboardKeyDescriptor{.key = boolean},
                              BlackboardKeyDescriptor{.key = scalar, .kind = BlackboardValueKind::Scalar}};
        auto schema = BlackboardSchema::Capture({.identity = schemaId, .keys = keys});
        REQUIRE(schema.HasValue());
        const Sha256Digest savedDigest{{3}};
        const std::array schemas{DecisionSchemaChoice{asset, "assets/utility.horo_bb"}};
        const std::array choices{DecisionTaskChoice{task, provider, 1, "Starter"}};
        std::array blackboards{
            BlackboardWorkspaceDocument{.snapshot =
                                            {
                                                .source = std::make_shared<const BlackboardSchemaSource>(
                                                    BlackboardSchemaSource{.asset = asset,
                                                                           .schema = schemaId,
                                                                           .rows = {{keys[0], "Condition"}, {keys[1], "Score"}}}),
                                                .schema = std::make_shared<const BlackboardSchema>(std::move(schema).Value()),
                                                .sourceDigest = savedDigest,
                                            }},
        };
        const AssetBrowserDialogsView view{.decisionSchemas = schemas,
                                           .taskChoices = choices,
                                           .blackboards = blackboards,
                                           .taskCatalogRevision = 1};

        AssetBrowserInteractionSession browser;
        browser.OpenCreateTaskDecision("assets", DecisionPlanKind::Utility, view.taskCatalogRevision);
        auto &state = browser.State();
        auto &draft = state.createTaskDecision;
        draft.name = "Utility";
        draft.schema = asset;
        state.initialTaskPalette.catalogRevision = view.taskCatalogRevision;
        REQUIRE(draft.score);
        draft.score->key = scalar;
        fixture.DrawCreateDecisionModal(state, view, task);
        CHECK(draft.score->key == scalar);
        CHECK(draft.score->schemaSource == savedDigest);
        CHECK(AssetBrowserInteractionSession::CanConfirmTaskDecision(draft));

        draft.score->key = boolean;
        fixture.DrawCreateDecisionModal(state, view, task);
        CHECK_FALSE(draft.score->key.IsValid());
        CHECK_FALSE(AssetBrowserInteractionSession::CanConfirmTaskDecision(draft));

        blackboards.front().snapshot.dirty = true;
        draft.score->key = scalar;
        fixture.DrawCreateDecisionModal(state, view, task);
        CHECK_FALSE(draft.score->key.IsValid());
        CHECK(draft.score->schemaSource == Sha256Digest{});
    }

    TEST_CASE("New Behavior Tree can select the only registered query Task before its output is bound",
              "[unit][editor][decision][palette]") {
        using namespace AI;
        AuthoringWidgetsFixture fixture;
        const auto schema = Assets::AssetId::FromBytes({7});
        const auto query = Assets::AssetId::FromBytes({8});
        const auto task = DecisionNodeTypeId::Create(102).Value();
        const auto provider = DecisionProviderId::Create(202).Value();
        const auto key = BlackboardKeyId::Create(4).Value();
        const std::array schemas{DecisionSchemaChoice{schema, "assets/guard.horo_bb"}};
        const std::array queries{DecisionSchemaChoice{query, "assets/cover.horo_eqs"}};
        const std::array choices{DecisionTaskChoice{task, provider, 7, "Query output", true}};
        AssetBrowserDialogsView view{.decisionSchemas = schemas, .taskChoices = choices, .taskCatalogRevision = 3, .queries = queries};
        AssetBrowserInteractionSession browser;
        browser.OpenCreateTaskDecision("assets", DecisionPlanKind::BehaviorTree, view.taskCatalogRevision);
        auto &state = browser.State();
        auto &draft = state.createTaskDecision;
        draft.name = "Guard";
        draft.schema = schema;

        std::vector<AssetBrowserCommand> commands;
        const AssetBrowserCommandSink emit = [&](AssetBrowserCommand command) {
            commands.push_back(std::move(command));
        };
        bool textInputOwned{};
        const auto draw = [&] {
            fixture.DrawDialogs(state, view, emit, textInputOwned);
        };
        draw();
        CHECK_FALSE(draft.task.IsValid());
        CHECK_FALSE(AssetBrowserInteractionSession::CanConfirmTaskDecision(draft));

        auto *window = ImGui::FindWindowByName("##ContentBrowserCreateTaskDecision");
        REQUIRE(window);
        const auto revision = std::to_string(view.taskCatalogRevision);
        const auto visibility = std::to_string(state.initialTaskPalette.visibleRevision);
        const auto visibleScope = ImHashStr(visibility.c_str(), 0, window->GetID(revision.c_str()));
        const auto scope = ImHashStr("##DecisionTaskChoice", 0, visibleScope);
        ImGui::FocusWindow(window);
        ImGui::ActivateItemByID(ImHashStr("Combo#####DecisionTaskChoice", 0, scope));
        draw();
        const auto &popups = GImGui->OpenPopupStack;
        REQUIRE(popups.size() == 2);
        auto *picker = popups.back().Window;
        REQUIRE(picker);
        ImGui::FocusWindow(picker);
        ImGui::ActivateItemByID(ImHashStr("###combo_option_1", 0, picker->GetID(1)));
        draw();
        REQUIRE(draft.task == task);
        CHECK(draft.provider == provider);
        CHECK(draft.version == 7);
        CHECK_FALSE(AssetBrowserInteractionSession::CanConfirmTaskDecision(draft));

        const auto &confirm = fixture.labels.Get("editor", "workspace.decision_graph.create_task_graph");
        ImGui::FocusWindow(window);
        ImGui::ActivateItemByID(window->GetID(confirm.c_str()));
        draw();
        CHECK(commands.empty());

        const auto selectFirst = [&](const char *id) {
            const auto scope = window->GetID(id);
            const auto combo = std::string{"Combo###"} + id;
            ImGui::FocusWindow(window);
            ImGui::ActivateItemByID(ImHashStr(combo.c_str(), 0, scope));
            draw();
            REQUIRE(GImGui->OpenPopupStack.size() == 2);
            auto *choicesWindow = GImGui->OpenPopupStack.back().Window;
            REQUIRE(choicesWindow);
            ImGui::FocusWindow(choicesWindow);
            ImGui::ActivateItemByID(ImHashStr("###combo_option_1", 0, choicesWindow->GetID(1)));
            draw();
        };
        selectFirst("##NewTreeQuerySource");
        REQUIRE(draft.queryOutput);
        CHECK(draft.queryOutput->query == query);
        CHECK_FALSE(AssetBrowserInteractionSession::CanConfirmTaskDecision(draft));

        const auto &reviewLabel = fixture.labels.Get("editor", "workspace.decision_graph.review_query");
        ImGui::FocusWindow(window);
        ImGui::ActivateItemByID(window->GetID(reviewLabel.c_str()));
        draw();
        REQUIRE(commands.size() == 1);
        const auto *requested = std::get_if<InitialTreeQueryReviewRequest>(&commands.front());
        REQUIRE(requested);
        CHECK(*requested == InitialTreeQueryReviewRequest{schema, query, {task, provider, 7, 3}});
        const InitialTreeQueryReview reviewed{*requested, {}, {{key, "Cover position"}}};
        view.initialTreeQueryReview = &reviewed;
        draw();
        CHECK_FALSE(AssetBrowserInteractionSession::CanConfirmTaskDecision(draft));
        selectFirst("##NewTreeQueryKey");
        CHECK(AssetBrowserInteractionSession::CanConfirmTaskDecision(draft));
        ImGui::FocusWindow(window);
        ImGui::ActivateItemByID(window->GetID(confirm.c_str()));
        draw();
        REQUIRE(commands.size() == 2);
        const auto *created = std::get_if<TaskDecisionCreationRequest>(&commands.back());
        REQUIRE(created);
        REQUIRE(created->queryOutput);
        CHECK(created->queryOutput->key == key);
        CHECK(created->queryOutput->query == query);
        CHECK(created->queryOutput->timeoutTicks == 60);
        CHECK(created->queryOutput->reviewedSources.has_value());
    }

    TEST_CASE("Blackboard creation keeps numeric input ownership and emits a typed request", "[unit][editor][blackboard][assets]") {
        using namespace AI;
        const auto kind = GENERATE(BlackboardValueKind::SignedInteger, BlackboardValueKind::WorldCoordinate);
        const bool coordinate = kind == BlackboardValueKind::WorldCoordinate;
        AuthoringWidgetsFixture fixture;
        AssetBrowserInteractionSession browser;
        browser.OpenCreateBlackboard("assets");
        auto &state = browser.State();
        auto &draft = state.createBlackboard;
        draft.request.name = "Guard";
        draft.request.keyName = "Counter";
        draft.request.key.kind = kind;
        draft.request.key.presence = BlackboardKeyPresence::Required;
        draft.numericDefault = "9223372036854775807";
        draft.coordinateDefault = {"-9223372036854775808", "9007199254740993", "9223372036854775807"};

        std::vector<AssetBrowserCommand> commands;
        const AssetBrowserCommandSink emit = [&](AssetBrowserCommand command) {
            commands.push_back(std::move(command));
        };
        bool textInputOwned{};
        const auto draw = [&] {
            fixture.DrawDialogs(state, {}, emit, textInputOwned);
        };
        draw();
        draw();
        CHECK_FALSE(draft.request.key.defaultValue);
        CHECK_FALSE(textInputOwned);
        CHECK(commands.empty());

        auto *window = ImGui::FindWindowByName("##ContentBrowserCreateBlackboard");
        REQUIRE(window);
        ImGui::FocusWindow(window);
        ImGui::ActivateItemByID(window->GetID(coordinate ? "BlackboardCoordinateDefaultX" : "BlackboardNumericDefault"));
        draw();
        CHECK(textInputOwned);
        CHECK_FALSE(draft.request.key.defaultValue);

        auto &io = ImGui::GetIO();
        io.AddKeyEvent(ImGuiKey_Enter, true);
        draw();
        const BlackboardValue expected =
            coordinate ? BlackboardScalarValue{Math::WorldCoordinate64::FromMillimeters(std::numeric_limits<std::int64_t>::min(),
                                                                                        9'007'199'254'740'993LL,
                                                                                        std::numeric_limits<std::int64_t>::max())}
                       : BlackboardScalarValue{std::numeric_limits<std::int64_t>::max()};
        REQUIRE(draft.request.key.defaultValue == expected);
        io.AddKeyEvent(ImGuiKey_Enter, false);
        draw();

        const auto &confirm = fixture.labels.Get("editor", "workspace.blackboard.create_confirm");
        ImGui::ActivateItemByID(window->GetID(confirm.c_str()));
        draw();
        REQUIRE(commands.size() == 1);
        const auto *created = std::get_if<BlackboardCreationRequest>(&commands.front());
        REQUIRE(created);
        CHECK(created->directory == "assets");
        CHECK(created->name == "Guard");
        CHECK(created->keyName == "Counter");
        CHECK(created->key.defaultValue == expected);
        CHECK(textInputOwned);
    }

    TEST_CASE("New Blackboard confirms a required typed collection default within capacity", "[unit][editor][blackboard][assets]") {
        using namespace AI;
        const bool populate = GENERATE(false, true);
        AuthoringWidgetsFixture fixture;
        AssetBrowserInteractionSession browser;
        browser.OpenCreateBlackboard("assets");
        auto &state = browser.State();
        auto &draft = state.createBlackboard;
        draft.request.name = "Guard checks";
        draft.request.keyName = "Check results";
        draft.request.key.kind = BlackboardValueKind::Boolean;
        draft.request.key.cardinality = BlackboardValueCardinality::Collection;
        draft.request.key.maximumCollectionElements = 2;
        draft.request.key.presence = BlackboardKeyPresence::Required;

        std::vector<AssetBrowserCommand> commands;
        const AssetBrowserCommandSink emit = [&](AssetBrowserCommand command) {
            commands.push_back(std::move(command));
        };
        bool textInputOwned{};
        const auto draw = [&] {
            fixture.DrawDialogs(state, {}, emit, textInputOwned);
        };
        draw();
        auto *window = ImGui::FindWindowByName("##ContentBrowserCreateBlackboard");
        REQUIRE(window);
        const auto press = [&](std::string_view key) {
            ImGui::FocusWindow(window);
            ImGui::ActivateItemByID(window->GetID(fixture.labels.Get("editor", key).c_str()));
            draw();
        };
        CHECK_FALSE(draft.request.key.defaultValue);
        CHECK_FALSE(AssetBrowserInteractionSession::CanConfirmCreateBlackboard(draft));
        press("workspace.blackboard.create_confirm");
        CHECK(commands.empty());
        press("workspace.blackboard.use_empty_collection_default");
        const auto collection = [&]() -> const BlackboardCollectionValue & {
            REQUIRE(draft.request.key.defaultValue);
            const auto *typed = std::get_if<BlackboardCollectionValue>(&*draft.request.key.defaultValue);
            REQUIRE(typed);
            return *typed;
        };
        CHECK(collection().elementKind == BlackboardValueKind::Boolean);
        REQUIRE(collection().count == 0);
        CHECK(AssetBrowserInteractionSession::CanConfirmCreateBlackboard(draft));
        if (populate) {
            press("workspace.blackboard.add_default_element");
            REQUIRE(collection().count == 1);
            const auto &element = fixture.labels.Get("editor", "workspace.blackboard.collection_default_item");
            ImGui::FocusWindow(window);
            ImGui::ActivateItemByID(ImHashStr(element.c_str(), 0, window->GetID(0)));
            draw();
            REQUIRE(collection().elements.front() == BlackboardScalarValue{true});
            press("workspace.blackboard.add_default_element");
            REQUIRE(collection().count == 2);
            press("workspace.blackboard.add_default_element");
            CHECK(collection().count == 2);
            CHECK(collection().elements[0] == BlackboardScalarValue{true});
            CHECK(collection().elements[1] == BlackboardScalarValue{false});
            const auto &remove = fixture.labels.Get("editor", "workspace.blackboard.remove_default_element");
            ImGui::FocusWindow(window);
            ImGui::ActivateItemByID(ImHashStr(remove.c_str(), 0, window->GetID(0)));
            draw();
            CHECK(collection().count == 1);
            CHECK(collection().elements.front() == BlackboardScalarValue{false});
        }
        const auto expected = collection();
        press("workspace.blackboard.create_confirm");
        REQUIRE(commands.size() == 1);
        const auto *created = std::get_if<BlackboardCreationRequest>(&commands.front());
        REQUIRE(created);
        CHECK(created->key.presence == BlackboardKeyPresence::Required);
        CHECK(created->key.cardinality == BlackboardValueCardinality::Collection);
        CHECK(created->key.maximumCollectionElements == 2);
        CHECK(created->key.defaultValue == BlackboardValue{expected});
    }

    TEST_CASE("New Blackboard authors exact numeric and coordinate collection items", "[unit][editor][blackboard][assets]") {
        using namespace AI;
        using enum BlackboardValueKind;
        const auto kind = GENERATE(SignedInteger, Scalar, WorldCoordinate);
        const bool coordinate = kind == WorldCoordinate;
        AuthoringWidgetsFixture fixture;
        AssetBrowserInteractionSession browser;
        browser.OpenCreateBlackboard("assets");
        auto &state = browser.State();
        auto &draft = state.createBlackboard;
        draft.request.name = "Guard checks";
        draft.request.keyName = "Check results";
        draft.request.key.kind = kind;
        draft.request.key.cardinality = BlackboardValueCardinality::Collection;
        draft.request.key.maximumCollectionElements = 1;
        draft.request.key.presence = BlackboardKeyPresence::Required;
        const BlackboardCollectionValue empty{.elementKind = kind};
        draft.request.key.defaultValue = empty;

        std::vector<AssetBrowserCommand> commands;
        const AssetBrowserCommandSink emit = [&](AssetBrowserCommand command) {
            commands.push_back(std::move(command));
        };
        bool textInputOwned{};
        const auto draw = [&] {
            fixture.DrawDialogs(state, {}, emit, textInputOwned);
        };
        draw();
        auto *window = ImGui::FindWindowByName("##ContentBrowserCreateBlackboard");
        REQUIRE(window);
        const auto press = [&](std::string_view key) {
            ImGui::FocusWindow(window);
            ImGui::ActivateItemByID(window->GetID(fixture.labels.Get("editor", key).c_str()));
            draw();
        };
        const auto collection = [&]() -> const BlackboardCollectionValue & {
            return std::get<BlackboardCollectionValue>(*draft.request.key.defaultValue);
        };

        draft.numericDefault = kind == SignedInteger ? "9223372036854775808" : "NaN";
        draft.coordinateDefault = {"-9223372036854775808", "", "9223372036854775807"};
        press("workspace.blackboard.add_default_element");
        CHECK(collection() == empty);

        draft.numericDefault = kind == SignedInteger ? "9223372036854775807" : "0.10000000000000002";
        draft.coordinateDefault[1] = "9007199254740993";
        const BlackboardScalarValue exact =
            coordinate ? BlackboardScalarValue{Math::WorldCoordinate64::FromMillimeters(std::numeric_limits<std::int64_t>::min(),
                                                                                        9'007'199'254'740'993LL,
                                                                                        std::numeric_limits<std::int64_t>::max())}
            : kind == SignedInteger ? BlackboardScalarValue{std::numeric_limits<std::int64_t>::max()}
                                    : BlackboardScalarValue{0.10000000000000002};
        press("workspace.blackboard.add_default_element");
        REQUIRE(collection().count == 1);
        REQUIRE(collection().elements.front() == exact);
        press("workspace.blackboard.add_default_element");
        CHECK(collection().count == 1);
        CHECK(collection().elements.front() == exact);

        draft.numericDefault = kind == SignedInteger ? "17" : "-0.75";
        draft.coordinateDefault[1] = "42";
        draw();
        CHECK(collection().elements.front() == exact);
        press("workspace.blackboard.apply_default");
        const BlackboardScalarValue replacement =
            coordinate ? BlackboardScalarValue{Math::WorldCoordinate64::FromMillimeters(std::numeric_limits<std::int64_t>::min(), 42,
                                                                                        std::numeric_limits<std::int64_t>::max())}
            : kind == SignedInteger ? BlackboardScalarValue{std::int64_t{17}}
                                    : BlackboardScalarValue{-0.75};
        CHECK(collection().count == 1);
        CHECK(collection().elements.front() == replacement);

        press("workspace.blackboard.remove_default_element");
        CHECK(collection() == empty);
        CHECK(AssetBrowserInteractionSession::CanConfirmCreateBlackboard(draft));
        press("workspace.blackboard.create_confirm");
        REQUIRE(commands.size() == 1);
        const auto *created = std::get_if<BlackboardCreationRequest>(&commands.front());
        REQUIRE(created);
        CHECK(created->key.presence == BlackboardKeyPresence::Required);
        CHECK(created->key.maximumCollectionElements == 1);
        CHECK(created->key.defaultValue == BlackboardValue{empty});
    }

    TEST_CASE("Package Decision contributions follow shared theme tokens without calling provider code",
              "[unit][editor][decision][palette][theme]") {
        using namespace AI;
        using namespace AI::DecisionGraphTestSupport;
        AuthoringWidgetsFixture fixture;
        Fixture provider;
        auto registration = Registration(provider.probe);
        registration.contract.descriptor.origin.kind = DecisionDescriptorSourceKind::Package;
        registration.contract.descriptor.requirements = {{.key = MakeIdentity<BlackboardKeyId>(1),
                                                          .kind = BlackboardValueKind::Boolean,
                                                          .access = BlackboardKeyAccess::ReadWrite,
                                                          .source = Location()}};
        const auto generation = DecisionNodeGeneration::Capture({&registration, 1}, provider.admission);
        REQUIRE(generation.HasValue());
        const auto metadata = DecisionBlackboardProviderMetadata::Capture(*generation.Value());
        REQUIRE(metadata.HasValue());
        const auto &descriptor = registration.contract.descriptor;
        const std::array choices{DecisionTaskChoice{descriptor.type,
                                                    descriptor.origin.provider,
                                                    descriptor.origin.version,
                                                    "Package contribution",
                                                    false,
                                                    {},
                                                    DecisionDescriptorSourceKind::Package}};
        const DecisionTaskPaletteCatalog catalog{choices, 1, metadata.Value().get()};
        DecisionTaskPaletteDraft draft{.selected = descriptor.type, .catalogRevision = 1};
        const Horo::Tests::OwnedTestDirectory themes{"decision-package-theme"};
        const auto writeTheme = [&](const char *filename, const char *contents) {
            std::ofstream file{themes.Path() / filename};
            file << contents;
            REQUIRE(file.good());
        };
        writeTheme("a.json", R"({"colors":{"Text":"#E13865","TextDisabled":"#8CA321"}})");
        writeTheme("b.json", R"({"colors":{"Text":"#29A7D4","TextDisabled":"#D18C35"}})");

        struct RestoreTheme final {
            int index;

            ~RestoreTheme() {
                Theme::RefreshThemeList(nullptr);
                Theme::SelectThemeByIndex(index);
            }
        } restore{Theme::GetActiveThemeIndex()};

        Theme::RefreshThemeList(themes.Path().string().c_str());
        const auto count = static_cast<int>(Theme::GetThemeList().size());
        REQUIRE(count >= 2);
        const auto drawn = [](const ImU32 color) {
            const auto *data = ImGui::GetDrawData();
            for (const auto *list : data->CmdLists)
                if (std::ranges::any_of(list->VtxBuffer, [color](const auto &vertex) {
                    return vertex.col == color;
                }))
                    return true;
            return false;
        };
        const auto observe = [&](const int index) {
            Theme::SelectThemeByIndex(index);
            CHECK(fixture.DrawPalette(catalog, draft) == &choices[0]);
            CHECK(fixture.labels.Used("workspace.decision_graph.task_schema_unverified"));
            const auto foreground = Theme::U32(Theme::Text());
            const auto diagnostic = Theme::U32(Theme::Muted());
            CHECK(drawn(foreground));
            CHECK(drawn(diagnostic));
            return std::array{foreground, diagnostic};
        };
        CHECK(observe(count - 2) != observe(count - 1));
        CHECK(draft.selected == descriptor.type);
        CHECK(provider.probe.factories == 0);
    }

    TEST_CASE("Decision task palette explains exact saved schema incompatibilities without creating a provider",
              "[unit][editor][decision][palette]") {
        using namespace AI;
        using namespace AI::DecisionGraphTestSupport;
        AuthoringWidgetsFixture fixture;
        Fixture provider;
        auto registration = Registration(provider.probe);
        const auto key = MakeIdentity<BlackboardKeyId>(1);
        registration.contract.descriptor.requirements = {
            {.key = key, .kind = BlackboardValueKind::Boolean, .access = BlackboardKeyAccess::ReadWrite, .source = Location()},
        };
        const auto generation = DecisionNodeGeneration::Capture({&registration, 1}, provider.admission);
        REQUIRE(generation.HasValue());
        const auto metadata = DecisionBlackboardProviderMetadata::Capture(*generation.Value());
        REQUIRE(metadata.HasValue());
        const auto &descriptor = registration.contract.descriptor;
        const std::array choices{DecisionTaskChoice{descriptor.type, descriptor.origin.provider, descriptor.origin.version, "Task", true}};
        DecisionTaskPaletteDraft draft{.selected = descriptor.type, .catalogRevision = 1};
        DecisionTaskPaletteCatalog catalog{choices, 1, metadata.Value().get()};
        CHECK(fixture.DrawPalette(catalog, draft) == &choices[0]);
        CHECK(fixture.labels.Used("workspace.decision_graph.task_schema_unverified"));
        draft.verifiedCompatibleOnly = true;
        CHECK(fixture.DrawPalette(catalog, draft) == nullptr);
        CHECK(fixture.labels.Used("workspace.decision_graph.task_filter_verified_compatible"));
        CHECK(draft.selected == descriptor.type);

        const std::array readOnly{
            BlackboardKeyDescriptor{.key = key, .kind = BlackboardValueKind::Boolean, .access = BlackboardKeyAccess::ReadOnly}};
        const auto incompatible = BlackboardSchema::Capture({SchemaId(), 1, BlackboardUnknownValuePolicy::Reject, readOnly});
        REQUIRE(incompatible.HasValue());
        catalog.schema = &incompatible.Value();
        CHECK(fixture.DrawPalette(catalog, draft) == nullptr);
        CHECK(fixture.labels.Used("workspace.source_edit.no_match"));
        draft.verifiedCompatibleOnly = false;
        CHECK(fixture.DrawPalette(catalog, draft) == nullptr);
        CHECK(fixture.labels.Used("workspace.decision_graph.task_key_access"));

        const std::array writable{
            BlackboardKeyDescriptor{.key = key, .kind = BlackboardValueKind::Boolean, .access = BlackboardKeyAccess::ReadWrite}};
        const auto compatible = BlackboardSchema::Capture({SchemaId(), 2, BlackboardUnknownValuePolicy::Reject, writable});
        REQUIRE(compatible.HasValue());
        catalog.schema = &compatible.Value();
        CHECK(fixture.DrawPalette(catalog, draft) == &choices[0]);
        draft.verifiedCompatibleOnly = true;
        CHECK(fixture.DrawPalette(catalog, draft) == &choices[0]);
        catalog.family = DecisionPlanKind::Utility;
        CHECK(fixture.DrawPalette(catalog, draft) == nullptr);
        catalog.family = DecisionPlanKind::BehaviorTree;
        catalog.providers = nullptr;
        CHECK(fixture.DrawPalette(catalog, draft) == nullptr);
        CHECK(draft.selected == descriptor.type);
        catalog.providers = metadata.Value().get();
        CHECK(fixture.DrawPalette(catalog, draft) == &choices[0]);

        auto stale = choices;
        ++stale[0].version;
        catalog.choices = stale;
        CHECK(fixture.DrawPalette(catalog, draft) == nullptr);
        draft.verifiedCompatibleOnly = false;
        CHECK(fixture.DrawPalette(catalog, draft) == nullptr);
        CHECK(fixture.labels.Used("workspace.decision_canvas.provider_version_mismatch"));
        CHECK(provider.probe.factories == 0);
    }

    TEST_CASE("Decision package trust feedback is shown only for the current admitted denial evidence",
              "[unit][editor][decision][palette]") {
        AuthoringWidgetsFixture fixture;
        constexpr auto key = "workspace.packages.execution_trust_required";
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({195, 240});
        ImGui::Begin("Decision package trust test", nullptr, ImGuiWindowFlags_NoSavedSettings);
        DrawDecisionPackageTrustRequired(false, fixture.context);
        CHECK_FALSE(fixture.labels.Used(key));
        DrawDecisionPackageTrustRequired(true, fixture.context);
        CHECK(fixture.labels.Used(key));
        ImGui::End();
        ImGui::Render();
        REQUIRE(ImGui::GetDrawData()->TotalVtxCount > 0);
    }

    TEST_CASE("Decision provider property inspector renders authored typed values and preserves opaque data",
              "[unit][editor][decision][palette]") {
        using namespace AI;
        using AI::DecisionGraphTestSupport::MakeIdentity;
        AuthoringWidgetsFixture fixture;
        const std::array properties{
            BehaviorTreeProperty{MakeIdentity<BehaviorTreePropertyId>(1), "Enabled", BehaviorTreePropertyKind::Boolean, true},
            BehaviorTreeProperty{MakeIdentity<BehaviorTreePropertyId>(2), "Integer", BehaviorTreePropertyKind::SignedInteger,
                                 std::int64_t{-4'000'000'000}},
            BehaviorTreeProperty{MakeIdentity<BehaviorTreePropertyId>(3), "Scalar", BehaviorTreePropertyKind::Scalar, 0.125},
            BehaviorTreeProperty{MakeIdentity<BehaviorTreePropertyId>(4), "Long source label without a format",
                                 BehaviorTreePropertyKind::String, std::string{"Literal %d and ## characters"}},
            BehaviorTreeProperty{MakeIdentity<BehaviorTreePropertyId>(5), "Node", BehaviorTreePropertyKind::NodeReference,
                                 MakeIdentity<BehaviorTreeNodeId>(55)},
            BehaviorTreeProperty{MakeIdentity<BehaviorTreePropertyId>(6), "Preserved", BehaviorTreePropertyKind::Opaque,
                                 BehaviorTreeOpaqueProperty{7, {0, 0xFF, 0xA0}}},
            BehaviorTreeProperty{MakeIdentity<BehaviorTreePropertyId>(7), "Query", BehaviorTreePropertyKind::QueryOutput,
                                 BehaviorTreeQueryOutput{MakeIdentity<QueryId>(71), MakeIdentity<QueryResultSchemaId>(72), 2,
                                                         MakeIdentity<QueryItemTypeId>(73), MakeIdentity<BlackboardKeyId>(74), 24}},
        };
        const auto original = properties;
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({195, 580});
        ImGui::Begin("Decision task inspector test", nullptr, ImGuiWindowFlags_NoSavedSettings);
        DrawDecisionTaskProperties(properties, fixture.context);
        ImGui::End();
        ImGui::Render();

        REQUIRE(ImGui::GetDrawData()->TotalVtxCount > 0);
        CHECK(fixture.labels.Used("workspace.decision_graph.task_properties"));
        CHECK(fixture.labels.Used("workspace.blackboard.value_true"));
        CHECK(fixture.labels.Used("workspace.decision_graph.task_property_opaque"));
        CHECK(fixture.labels.Used("workspace.decision_graph.task_property_version"));
        CHECK(fixture.labels.Used("workspace.decision_graph.task_property_result"));
        CHECK(fixture.labels.Used("workspace.decision_graph.task_property_item"));
        CHECK(fixture.labels.Used("workspace.decision_graph.query_output_key"));
        CHECK(properties == original);
    }

}  // namespace Horo::Editor
