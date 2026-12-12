#include "../../support/DecisionGraphCompilerTestSupport.h"
#include "Horo/AI/AiAgentInspection.h"
#include "Horo/AI/DecisionStepTrace.h"
#include "Horo/Editor/Localization/LocalizationService.h"
#include "editor/screens/workspace/panels/game/GamePanelView.h"
#include "editor_ui/HeadlessImGuiFixture.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cstdint>
#include <filesystem>
#include <format>
#include <imgui_internal.h>
#include <memory>
#include <string_view>
#include <utility>

namespace Horo::Editor::Tests {
    namespace {
        /** @brief Uses the catalog shipped to the Game panel for the requested locale. */
        void LoadCatalog(LocalizationService &localization, const char *locale) {
            REQUIRE(localization.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor" /
                                                 (std::string{locale} + ".json")));
            REQUIRE(localization.Prepare(LocaleTag{locale}));
            REQUIRE(localization.ActivatePrepared());
        }

        /** @brief Models one published tick of read-only evidence for the given agent. */
        EditorPlayAgentInspection Snapshot(const AI::AgentHandle agent, const std::uint64_t tick) {
            auto snapshot = std::make_shared<AI::AiAgentInspectionSnapshot>();
            snapshot->agent = agent;
            snapshot->decisionTick = tick;
            snapshot->blackboardRevision = tick;
            snapshot->keys.push_back({AI::BlackboardKeyId::Create(1).Value(),
                                      AI::BlackboardValueKind::SignedInteger,
                                      AI::BlackboardValueCardinality::Scalar,
                                      AI::AiInspectionValueStatus::Redacted,
                                      {}});
            return {.agent = agent, .tick = tick, .snapshot = std::move(snapshot), .navigation = EditorPlayAgentNavigation{7, 8, true}};
        }

        /** @brief Finds one rendered child whose controls can receive keyboard activation. */
        ImGuiWindow *FindInspectionChild(const ImGuiWindow *parent, const std::string_view identity = "##AgentInspection") {
            for (auto *window : ImGui::GetCurrentContext()->Windows) {
                const std::string_view name{window->Name};
                if (window->Active && window->ParentWindow == parent && name.find(identity) != std::string_view::npos)
                    return window;
            }
            return nullptr;
        }

        /** @brief Activates a named localized control through keyboard navigation. */
        void Activate(ImGuiWindow &window, const LocalizationService &localization, const std::string_view key) {
            ImGui::FocusWindow(&window);
            ImGui::ActivateItemByID(window.GetID(kGameTextScope.Text(localization, key).c_str()));
        }

        /** @brief Resolves the widget scope shared by controls for this exact displayed agent. */
        ImGuiID AgentControlScope(const ImGuiWindow &window, const AI::AgentHandle agent, ImGuiID scope = 0) {
            const auto incarnation = agent.incarnation.Value();
            const std::array parts{static_cast<int>(incarnation >> 32U), static_cast<int>(incarnation & 0xffffffffU),
                                   static_cast<int>(agent.slot.index), static_cast<int>(agent.slot.generation)};
            auto seed = scope == 0 ? window.IDStack.back() : scope;
            for (const auto part : parts)
                seed = ImHashData(&part, sizeof part, seed);
            return seed;
        }

        /** @brief Queues a keyboard activation scoped to an exact displayed debugger owner. */
        void ActivateDebugger(ImGuiWindow &window, const LocalizationService &localization, const AI::AgentHandle agent,
                              const std::string_view key, ImGuiID scope = 0) {
            ImGui::FocusWindow(&window);
            ImGui::ActivateItemByID(ImHashStr(kGameTextScope.Text(localization, key).c_str(), 0, AgentControlScope(window, agent, scope)));
        }

        /** @brief Queues activation of the control shown for one exact cooked plan. */
        void ActivateReload(ImGuiWindow &window, const EditorPlayDecisionReloadRequest &request) {
            const auto controller = request.controller.Value();
            const auto &artifact = request.artifact.Bytes();
            const auto agent = AgentControlScope(window, request.agent);
            auto seed = ImHashData(&controller, sizeof(controller), ImHashStr("##CookedDecisionReload", 0, agent));
            seed = ImHashData(artifact.data(), artifact.size(), seed);
            seed = ImHashData(request.currentPlan.bytes.data(), request.currentPlan.bytes.size(), seed);
            ImGui::FocusWindow(&window);
            ImGui::ActivateItemByID(ImHashStr("###ai_reload_plan", 0, seed));
        }

        /** @brief Opens the shared baseline picker for one displayed agent. */
        void ActivateComparisonPicker(ImGuiWindow &window, AI::AgentHandle agent) {
            constexpr const char *Combo = "##AgentBaseline";
            const auto fieldScope = ImHashStr(Combo, 0, AgentControlScope(window, agent));
            ImGui::FocusWindow(&window);
            ImGui::ActivateItemByID(ImHashStr(std::format("Combo###{}", Combo).c_str(), 0, fieldScope));
        }

        /** @brief Chooses the visible baseline by its retained fixed tick. */
        void ActivateComparisonTick(ImGuiWindow &popup, std::uint64_t tick) {
            ImGui::FocusWindow(&popup);
            ImGui::ActivateItemByID(ImHashStr("##combo_option", 0, popup.GetID(std::to_string(tick).c_str())));
        }

        /** @brief Produces committed redacted records through the cooked Decision owner. */
        std::shared_ptr<const AI::DecisionStepTrace> TraceAt(AI::DecisionGraphTestSupport::Fixture &runtime,
                                                             AI::DecisionGraphInstance &instance, std::uint64_t tick,
                                                             std::span<const AI::StateMachineEventId> events = {}) {
            const auto blackboard = runtime.blackboard->Snapshot();
            REQUIRE(blackboard.HasValue());
            auto trace = std::make_shared<AI::DecisionStepTrace>();
            REQUIRE(instance.StepWithTrace({tick, runtime.binding, blackboard.Value(), events}, *trace).HasValue());
            return trace;
        }

        /** @brief Queues activation of the selectable node in the exact displayed cooked trace. */
        void ActivateBreakpoint(ImGuiWindow &window, const LocalizationService &localization, const AI::AgentHandle agent,
                                const AI::DecisionStepTrace &trace) {
            REQUIRE_FALSE(trace.Records().empty());
            const auto &record = trace.Records().front();
            const auto &digest = trace.Header().planDigest.bytes;
            const auto plan = ImHashData(digest.data(), digest.size(), window.GetID("##DecisionBreakpoint"));
            const std::array<std::uint64_t, 3> address{record.occurrence.graph.Value(), record.node.Value(), record.occurrence.occurrence};
            ActivateDebugger(window, localization, agent, "ai_debug_set_breakpoint", ImHashData(address.data(), sizeof(address), plan));
        }

        /** @brief Reads the actual inspector text through a headless ImGui frame. */
        std::string DrawInspectionText(HeadlessEditorGuiFixture &gui, const char *window, const ImVec2 size,
                                       GameAgentInspection &inspection, const std::span<const EditorPlayAgentInspection> history,
                                       const GameInspectionDrawContext &context) {
            gui.BeginFrame();
            ImGui::SetNextWindowSize(size);
            ImGui::Begin(window, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
            ImGui::LogToBuffer();
            const auto result = inspection.Draw(history, nullptr, false, context);
            const std::string output{ImGui::GetCurrentContext()->LogBuffer.c_str()};
            ImGui::LogFinish();
            ImGui::End();
            gui.EndFrame();
            CHECK_FALSE(result.action);
            return output;
        }
    }  // namespace

    TEST_CASE("Game reload uses only the displayed cooked controller and keeps its scoped status", "[unit][editor][game][ai]") {
        HeadlessEditorGuiFixture gui;

        const struct ScopedUiScale final {
            ScopedUiScale() {
                Theme::ApplyUiScale(200, 1.0F);
            }

            ~ScopedUiScale() {
                Theme::ApplyUiScale(100, 1.0F);
            }
        } scale;

        const auto *locale = GENERATE("en-US", "tr-TR");
        LocalizationService localization{LocaleTag{locale}};
        LoadCatalog(localization, locale);
        const GameInspectionDrawContext context{localization, gui.Fonts()};
        const auto label = [&](const char *key) -> const std::string & {
            return kGameTextScope.Text(localization, key);
        };
        GameAgentInspection inspection;
        const AI::AgentHandle agent{AI::AiRuntimeIncarnation::Create(7).Value(), {0, 1}};
        const Runtime::EntityRef entity{{19}, {1, 1}};
        const EditorPlayDecisionReloadRequest initial{entity, agent, AI::ControllerTypeId::Create(3).Value(),
                                                      Assets::AssetId::FromBytes({4}), Sha256Digest{{5}}};
        auto current = initial;
        current.currentPlan.bytes.front() = 6;
        auto selected = Snapshot(agent, 1);
        selected.owner = entity;
        const std::array history{selected};
        const auto draw = [&](GameDecisionReloadView reload, const bool canRequest = true) {
            gui.BeginFrame();
            ImGui::SetNextWindowSize({185, 650});
            ImGui::Begin("Game reload test", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
            ImGui::LogToBuffer();
            auto result = DrawGamePanel(ImGui::GetContentRegionAvail(),
                                        {.state = EditorPlayState::Playing,
                                         .agentHistory = history,
                                         .decisionReload = reload,
                                         .canRequestDecisionAction = canRequest},
                                        nullptr, inspection, context);
            std::string text{ImGui::GetCurrentContext()->LogBuffer.c_str()};
            ImGui::LogFinish();
            ImGui::End();
            gui.EndFrame();
            return std::pair{std::move(result), std::move(text)};
        };
        const auto withoutLayoutWhitespace = [](std::string value) {
            std::erase_if(value, [](const char byte) {
                return byte == ' ' || byte == '\n' || byte == '\r';
            });
            return value;
        };
        const auto shows = [&](const std::string &text, const char *key) {
            return withoutLayoutWhitespace(text).find(withoutLayoutWhitespace(label(key))) != std::string::npos;
        };
        static_cast<void>(draw({.request = &initial}));
        auto *window = ImGui::FindWindowByName("Game reload test");
        REQUIRE(window);
        auto *game = FindInspectionChild(window, "##GameContent");
        REQUIRE(game);
        Activate(*game, localization, "ai_inspection_title");
        CHECK_FALSE(shows(draw({}).second, "ai_reload_plan"));
        const auto narrow = draw({.request = &initial}).second;
        CHECK(shows(narrow, "ai_reload_plan"));
        CHECK(narrow.find(label("ai_reload_plan")) == std::string::npos);
        auto *child = FindInspectionChild(game);
        REQUIRE(child);
        ActivateReload(*child, initial);
        CHECK(std::holds_alternative<std::monostate>(draw({.request = &initial}, false).first.action));

        ActivateReload(*child, initial);
        const auto emitted = draw({.request = &initial});
        REQUIRE(std::holds_alternative<EditorPlayDecisionReloadRequest>(emitted.first.action));
        CHECK(std::get<EditorPlayDecisionReloadRequest>(emitted.first.action) == initial);

        const EditorPlayDecisionReloadOutcome queued{initial, EditorPlayDecisionReloadState::Queued};
        ActivateReload(*child, initial);
        const auto pending = draw({.request = &initial, .outcome = &queued});
        CHECK(std::holds_alternative<std::monostate>(pending.first.action));
        CHECK(shows(pending.second, "ai_reload_queued"));

        const EditorPlayDecisionReloadOutcome applied{initial, EditorPlayDecisionReloadState::Applied};
        ActivateReload(*child, initial);
        const auto replaced = draw({.request = &current, .outcome = &applied});
        CHECK(std::holds_alternative<std::monostate>(replaced.first.action));
        CHECK(shows(replaced.second, "ai_reload_applied"));

        auto other = initial;
        other.controller = AI::ControllerTypeId::Create(8).Value();
        const EditorPlayDecisionReloadOutcome unrelated{other, EditorPlayDecisionReloadState::Applied};
        CHECK_FALSE(shows(draw({.request = &current, .outcome = &unrelated}).second, "ai_reload_applied"));

        const EditorPlayDecisionReloadOutcome denied{current, EditorPlayDecisionReloadState::Rejected, ErrorCode{"ai.reload.fixture"}};
        const auto rejected = draw({.request = &current, .outcome = &denied}).second;
        CHECK(shows(rejected, "ai_reload_rejected"));
        CHECK(rejected.find("ai.reload.fixture") != std::string::npos);
    }

    TEST_CASE("Game inspection reports the visible agent while fencing debugger actions", "[unit][editor][game][ai]") {
        HeadlessEditorGuiFixture gui;
        LocalizationService localization{LocaleTag{"en-US"}};
        const auto *locale = GENERATE("en-US", "tr-TR");
        LoadCatalog(localization, locale);
        const GameInspectionDrawContext context{localization, gui.Fonts()};
        const auto &label = kGameTextScope.Text(localization, "ai_inspection_title");
        REQUIRE(label == (std::string_view{locale} == "en-US" ? "AI agent inspector" : "AI ajan denetleyicisi"));

        GameAgentInspection inspection;
        const auto incarnation = AI::AiRuntimeIncarnation::Create(7).Value();
        const AI::AgentHandle first{incarnation, {0, 1}};
        const AI::AgentHandle replacement{incarnation, {0, 2}};
        const std::array history{Snapshot(first, 1), Snapshot(first, 5)};
        const std::array newHistory{Snapshot(replacement, 6)};
        const EditorPlayDecisionDebugState debug{.agent = first};
        const EditorPlayDecisionDebugState replacementDebug{.agent = replacement};
        const auto draw = [&](const std::span<const EditorPlayAgentInspection> frames, const EditorPlayDecisionDebugState *state = nullptr,
                              const bool canRequestAction = true) {
            gui.BeginFrame();
            ImGui::SetNextWindowSize({190, 300});
            ImGui::Begin("Game inspection test", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
            const auto result = inspection.Draw(frames, state, canRequestAction, context);
            ImGui::End();
            gui.EndFrame();
            return result;
        };

        CHECK_FALSE(draw(history).visibleAgent);
        auto *window = ImGui::FindWindowByName("Game inspection test");
        REQUIRE(window);
        CHECK_FALSE(FindInspectionChild(window));
        Activate(*window, localization, "ai_inspection_title");
        const auto opened = draw(history);
        CHECK(opened.visibleAgent == first);
        CHECK_FALSE(opened.action);

        auto *child = FindInspectionChild(window);
        REQUIRE(child);
        ActivateDebugger(*child, localization, first, "ai_debug_pause");
        CHECK_FALSE(draw(history).action);

        static_cast<void>(draw(history, &debug));
        ActivateDebugger(*child, localization, first, "ai_debug_pause");
        const auto blocked = draw(history, &debug, false);
        CHECK(blocked.visibleAgent == first);
        CHECK_FALSE(blocked.action);

        ActivateDebugger(*child, localization, first, "ai_debug_pause");
        const auto paused = draw(history, &debug);
        CHECK(paused.visibleAgent == first);
        REQUIRE(paused.action);
        CHECK(paused.action->action == EditorPlayDecisionDebugAction::Pause);
        CHECK(paused.action->agent == first);

        ActivateDebugger(*child, localization, first, "ai_debug_pause");
        const auto changed = draw(newHistory, &debug);
        CHECK(changed.visibleAgent == replacement);
        CHECK_FALSE(changed.action);

        static_cast<void>(draw(history, &debug));
        ActivateDebugger(*child, localization, first, "ai_debug_pause");
        const auto rebound = draw(newHistory, &replacementDebug);
        CHECK(rebound.visibleAgent == replacement);
        CHECK_FALSE(rebound.action);
        ActivateDebugger(*child, localization, replacement, "ai_debug_pause");
        const auto explicitlyPaused = draw(newHistory, &replacementDebug);
        REQUIRE(explicitlyPaused.action);
        CHECK(explicitlyPaused.action->agent == replacement);
        CHECK(explicitlyPaused.action->action == EditorPlayDecisionDebugAction::Pause);

        CHECK_FALSE(draw({}).visibleAgent);
        CHECK_FALSE(FindInspectionChild(window));
        CHECK_FALSE(draw(newHistory).visibleAgent);
    }

    TEST_CASE("Game reports that the exact selected Decision step is pending", "[unit][editor][game][ai]") {
        const bool narrow = GENERATE(false, true);
        const char *status = narrow ? "Adım, ajan çalışmaya hazır olana kadar bekliyor." : "Step pending until the agent can run.";
        HeadlessEditorGuiFixture gui;
        LocalizationService localization{LocaleTag{"en-US"}};
        LoadCatalog(localization, narrow ? "tr-TR" : "en-US");
        const GameInspectionDrawContext context{localization, gui.Fonts()};
        GameAgentInspection inspection;
        const auto incarnation = AI::AiRuntimeIncarnation::Create(7).Value();
        const AI::AgentHandle agent{incarnation, {0, 1}};
        const AI::AgentHandle replacement{incarnation, {0, 2}};
        const std::array selected{Snapshot(agent, 1), Snapshot(agent, 5)};
        const std::array replaced{Snapshot(replacement, 5)};
        const EditorPlayDecisionDebugState ready{.agent = agent, .paused = true};
        const EditorPlayDecisionDebugState pending{.agent = agent, .paused = true, .stepPending = true};

        constexpr const char *Window = "Pending AI step test";
        const auto draw = [&](std::span<const EditorPlayAgentInspection> history, const EditorPlayDecisionDebugState *state) {
            gui.BeginFrame();
            ImGui::SetNextWindowSize({narrow ? 225.0F : 410.0F, 650.0F});
            ImGui::Begin(Window, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
            ImGui::LogToBuffer();
            auto result = inspection.Draw(history, state, true, context);
            const std::string text{ImGui::GetCurrentContext()->LogBuffer.c_str()};
            ImGui::LogFinish();
            ImGui::End();
            gui.EndFrame();
            return std::pair{std::move(result), text};
        };

        static_cast<void>(draw(selected, nullptr));
        auto *window = ImGui::FindWindowByName(Window);
        REQUIRE(window);
        Activate(*window, localization, "ai_inspection_title");
        CHECK(draw(selected, &ready).second.find(status) == std::string::npos);
        auto *child = FindInspectionChild(window);
        REQUIRE(child);

        ActivateDebugger(*child, localization, agent, "ai_debug_step");
        const auto [started, before] = draw(selected, &ready);
        REQUIRE(started.action);
        CHECK(started.action->action == EditorPlayDecisionDebugAction::Step);
        CHECK(started.action->agent == agent);
        CHECK(before.find(status) == std::string::npos);

        ActivateDebugger(*child, localization, agent, "ai_debug_step");
        const auto [waiting, waitingText] = draw(selected, &pending);
        CHECK(waiting.visibleAgent == agent);
        CHECK_FALSE(waiting.action);
        CHECK(waitingText.find(status) != std::string::npos);

        ActivateDebugger(*child, localization, agent, "ai_debug_resume");
        const auto resuming = draw(selected, &pending).first;
        REQUIRE(resuming.action);
        CHECK(resuming.action->action == EditorPlayDecisionDebugAction::Resume);
        CHECK(resuming.action->agent == agent);
        CHECK(draw(selected, &ready).second.find(status) == std::string::npos);

        const auto [changed, otherText] = draw(replaced, &pending);
        CHECK(changed.visibleAgent == replacement);
        CHECK_FALSE(changed.action);
        CHECK(otherText.find(status) == std::string::npos);
    }

    TEST_CASE("Game distinguishes repeated cooked Decision occurrences in a passive trace", "[unit][editor][game][ai]") {
        using namespace AI;
        using namespace AI::DecisionGraphTestSupport;
        const bool narrow = GENERATE(false, true);
        const bool transitions = GENERATE(false, true);
        Fixture runtime;
        const std::array sources{ParallelCalls(1, 2, DecisionPlanKind::StateMachine), CallingMachine(2, 3, DecisionPlanKind::BehaviorTree),
                                 TaskTree(3)};
        const auto plan = runtime.Compile(sources, 1);
        auto instance = runtime.Instance(plan);
        auto trace = TraceAt(runtime, *instance, 1);
        if (transitions)
            trace = TraceAt(runtime, *instance, 2);
        REQUIRE(trace->Header().planDigest == plan->Digest());
        REQUIRE(trace->Header().blackboard == runtime.binding);
        REQUIRE(trace->Header().outcome == (transitions ? AiTaskState::Succeeded : AiTaskState::Running));
        REQUIRE(trace->DroppedRecords() == 0);
        REQUIRE(runtime.probe.starts == 2);

        const auto expectedKind = transitions ? DecisionStepRecordKind::StateMachineTransition : DecisionStepRecordKind::BehaviorNode;
        const auto expectedGraph = transitions ? Graph(2) : Graph(3);
        const auto expectedNode = transitions ? Node(3) : Node(2);
        std::array<DecisionTraceOccurrence, 2> occurrences;
        std::size_t count{};
        for (const auto &record : trace->Records()) {
            if (record.kind != expectedKind || record.occurrence.graph != expectedGraph || record.node != expectedNode)
                continue;
            if (!transitions)
                CHECK(record.state == AiTaskState::Running);
            REQUIRE(count < occurrences.size());
            occurrences[count++] = record.occurrence;
        }
        REQUIRE(count == occurrences.size());
        CHECK(occurrences[0].caller.IsValid());
        CHECK(occurrences[1].caller.IsValid());
        CHECK(occurrences[0].occurrence != occurrences[1].occurrence);
        if (transitions)
            CHECK(occurrences[0].parent == occurrences[1].parent);
        else
            CHECK(occurrences[0].parent != occurrences[1].parent);

        HeadlessEditorGuiFixture gui;
        LocalizationService localization{LocaleTag{"en-US"}};
        LoadCatalog(localization, narrow ? "tr-TR" : "en-US");
        const GameInspectionDrawContext context{localization, gui.Fonts()};
        GameAgentInspection inspection;
        auto observation = Snapshot(runtime.binding.agent, trace->Header().tick);
        auto snapshot = std::make_shared<AiAgentInspectionSnapshot>(*observation.snapshot);
        snapshot->blackboard = trace->Header().blackboard;
        snapshot->blackboardRevision = trace->Header().blackboardRevision;
        observation.snapshot = std::move(snapshot);
        observation.decisionTrace = trace;
        const std::array history{std::move(observation)};

        constexpr const char *Window = "Read-only repeated Decision trace";
        const auto draw = [&] {
            gui.BeginFrame();
            ImGui::SetNextWindowSize({narrow ? 225.0F : 440.0F, 760.0F});
            ImGui::Begin(Window, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
            ImGui::LogToBuffer();
            const auto view = inspection.Draw(history, nullptr, true, context);
            std::string text{ImGui::GetCurrentContext()->LogBuffer.c_str()};
            ImGui::LogFinish();
            ImGui::End();
            gui.EndFrame();
            return std::pair{view, std::move(text)};
        };
        CHECK_FALSE(draw().first.visibleAgent);
        auto *window = ImGui::FindWindowByName(Window);
        REQUIRE(window);
        Activate(*window, localization, "ai_inspection_title");
        const auto [visible, text] = draw();
        CHECK(visible.visibleAgent == runtime.binding.agent);
        CHECK_FALSE(visible.action);

        const auto &graph = kGameTextScope.Text(localization, "ai_problem_graph");
        const auto &nodeName = kGameTextScope.Text(localization, "ai_problem_node");
        const auto &kind = transitions ? kGameTextScope.Text(localization, "ai_inspection_transition") : nodeName;
        const auto node = std::format("{} {} · {} {}", graph, expectedGraph.Value(), kind, expectedNode.Value());
        const auto *label = narrow ? "Çağrı örneği" : "Occurrence";
        CHECK(text.find(node) != std::string::npos);
        for (const auto &occurrence : occurrences)
            CHECK(text.find(std::format("{} · {} {} · ", node, label, occurrence.occurrence)) != std::string::npos);
        CHECK(text.find(std::format("{} {} · {} {} · {}", graph, Graph(1).Value(), nodeName, Node(1).Value(), label)) == std::string::npos);
    }

    TEST_CASE("Game inspector cannot arm a replacement breakpoint from an old trace row", "[unit][editor][game][ai]") {
        using namespace AI;
        using namespace AI::DecisionGraphTestSupport;
        Fixture runtime;
        const auto agent = runtime.binding.agent;
        const std::array events{MakeIdentity<StateMachineEventId>(1)};
        auto source = TerminalMachine(1);
        std::get<StateMachineAssetDescriptor>(
            source.body) = {.initial = Node(1),
                            .states = {{.id = Node(1)}, {.id = Node(2)}},
                            .transitions = {{.id = Node(3), .source = Node(1), .target = Node(2), .event = events.front()}}};
        auto machine = runtime.Instance(runtime.Compile({&source, 1}, 1));
        const auto previous = TraceAt(runtime, *machine, 1);
        const auto transition = TraceAt(runtime, *machine, 2, events);
        REQUIRE(transition->Records().size() == 2);
        REQUIRE(transition->Records().front().kind == DecisionStepRecordKind::StateMachineTransition);
        const auto current = TraceAt(runtime, *machine, 3);
        const auto nextTick = TraceAt(runtime, *machine, 4);
        REQUIRE(previous->Records().size() == 1);
        REQUIRE(current->Records().size() == 1);
        REQUIRE(previous->Records().front().node == Node(1));
        REQUIRE(current->Records().front().node == Node(2));
        REQUIRE(current->Header().planDigest == previous->Header().planDigest);

        HeadlessEditorGuiFixture gui;
        LocalizationService localization{LocaleTag{"en-US"}};
        LoadCatalog(localization, "en-US");
        const GameInspectionDrawContext context{localization, gui.Fonts()};
        GameAgentInspection inspection;
        const auto draw = [&](const std::shared_ptr<const DecisionStepTrace> &trace) {
            const std::array history{Snapshot(agent, trace->Header().tick)};
            const EditorPlayDecisionDebugState debug{.agent = agent, .trace = trace};
            gui.BeginFrame();
            ImGui::SetNextWindowSize({440, 760});
            ImGui::Begin("Decision breakpoint test", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
            const auto result = inspection.Draw(history, &debug, true, context);
            ImGui::End();
            gui.EndFrame();
            return result;
        };

        CHECK_FALSE(draw(previous).visibleAgent);
        auto *window = ImGui::FindWindowByName("Decision breakpoint test");
        REQUIRE(window);
        Activate(*window, localization, "ai_inspection_title");
        REQUIRE(draw(previous).visibleAgent == agent);
        auto *child = FindInspectionChild(window);
        REQUIRE(child);
        ActivateBreakpoint(*child, localization, agent, *previous);
        CHECK_FALSE(draw(transition).action);
        ActivateBreakpoint(*child, localization, agent, *transition);
        const auto committed = draw(transition);
        REQUIRE(committed.action);
        CHECK(committed.action->action == EditorPlayDecisionDebugAction::SetBreakpoint);
        const EditorPlayDecisionBreakpoint expected{Graph(1), Node(3), 0, transition->Header().planDigest};
        CHECK(committed.action->breakpoint == expected);
        ActivateBreakpoint(*child, localization, agent, *transition);
        CHECK_FALSE(draw(current).action);
        ActivateBreakpoint(*child, localization, agent, *current);
        const auto fresh = draw(nextTick);
        REQUIRE(fresh.action);
        REQUIRE(fresh.action->breakpoint);
        CHECK(fresh.action->action == EditorPlayDecisionDebugAction::SetBreakpoint);
        CHECK(fresh.action->breakpoint->node == Node(2));
        CHECK(fresh.action->breakpoint->planDigest == nextTick->Header().planDigest);

        auto replacementSource = source;
        ++std::get<StateMachineAssetDescriptor>(replacementSource.body).maximumTransitionsPerStep;
        auto replacementMachine = runtime.Instance(runtime.Compile({&replacementSource, 1}, 1));
        static_cast<void>(TraceAt(runtime, *replacementMachine, 5, events));
        const auto replacement = TraceAt(runtime, *replacementMachine, 6);
        REQUIRE(replacement->Records().size() == 1);
        REQUIRE(replacement->Records().front().node == current->Records().front().node);
        REQUIRE(replacement->Records().front().occurrence == current->Records().front().occurrence);
        REQUIRE(replacement->Header().planDigest != current->Header().planDigest);
        ActivateBreakpoint(*child, localization, agent, *nextTick);
        CHECK_FALSE(draw(replacement).action);
        ActivateBreakpoint(*child, localization, agent, *replacement);
        const auto afterReplacement = draw(replacement);
        REQUIRE(afterReplacement.action);
        REQUIRE(afterReplacement.action->breakpoint);
        CHECK(afterReplacement.action->breakpoint->node == Node(2));
        CHECK(afterReplacement.action->breakpoint->planDigest == replacement->Header().planDigest);
    }

    TEST_CASE("Game AI policy shows the admitted scheduler limits on a narrow panel", "[unit][editor][game][ai]") {
        const auto *locale = GENERATE("en-US", "tr-TR");
        CAPTURE(locale);
        HeadlessEditorGuiFixture gui;
        LocalizationService localization{LocaleTag{"en-US"}};
        LoadCatalog(localization, locale);
        const GameInspectionDrawContext context{localization, gui.Fonts()};
        EditorPlayAiPolicy policy{.scheduler = {.maximumAgents = 271,
                                                .evaluationsPerTick = 38,
                                                .workUnitsPerTick = 702,
                                                .commandsPerTick = 83,
                                                .workerSubmissionsPerTick = 17,
                                                .pendingWorkers = 42,
                                                .starvationTicks = 23}};
        GamePanelFrame frame{.state = EditorPlayState::Playing, .aiPolicy = &policy};
        GameAgentInspection inspection;
        const auto draw = [&] {
            gui.BeginFrame();
            ImGui::SetNextWindowSize({225, 710});
            ImGui::Begin("AI policy inspection test", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
            ImGui::LogToBuffer();
            const auto result = DrawGamePanel({225, 710}, frame, nullptr, inspection, context);
            const std::string output{ImGui::GetCurrentContext()->LogBuffer.c_str()};
            ImGui::LogFinish();
            ImGui::End();
            gui.EndFrame();
            CHECK_FALSE(result.visibleAgent);
            CHECK(std::holds_alternative<std::monostate>(result.action));
            return output;
        };
        const auto &title = kGameTextScope.Text(localization, "ai_policy_title");
        const auto collapsed = draw();
        CHECK(collapsed.find(title) != std::string::npos);
        CHECK(collapsed.find("271") == std::string::npos);
        auto *window = ImGui::FindWindowByName("AI policy inspection test");
        REQUIRE(window);
        auto *child = FindInspectionChild(window, "##GameContent");
        REQUIRE(child);
        ImGui::FocusWindow(child);
        ImGui::ActivateItemByID(child->GetID(std::format("{}###PlayAiPolicy", title).c_str()));
        const auto text = draw();
        REQUIRE(text.find("702") != std::string::npos);
        const std::array english{"Agent capacity 271", "Commands per tick 83", "Worker submissions per tick 17",
                                 "Pending worker capacity 42", "Starvation threshold (ticks) 23"};
        const std::array turkish{"Ajan kapasitesi 271", "Adım başına komut 83", "Adım başına işçi görevi 17",
                                 "Bekleyen işçi görevi kapasitesi 42", "Çalışma bekleme eşiği (adım) 23"};
        for (const auto *row : std::string_view{locale} == "en-US" ? english : turkish)
            CHECK(text.find(row) != std::string::npos);
        const bool englishLocale = std::string_view{locale} == "en-US";
        CHECK(text.find(englishLocale ? "Read-only" : "Salt okunur") != std::string::npos);
        CHECK(text.find(englishLocale ? "No live EQS query source" : "Canlı EQS sorgu kaynağı yok") != std::string::npos);
        const auto *values = FindInspectionChild(child, "##PlayAiPolicyValues");
        REQUIRE(values);
        CHECK(values->ScrollMax.x == 0.0F);

        const AI::AgentHandle selected{AI::AiRuntimeIncarnation::Create(7).Value(), {0, 1}};
        const std::array history{Snapshot(selected, 7)};
        frame.agentHistory = history;
        const auto *capacity = std::string_view{locale} == "en-US" ? english.front() : turkish.front();
        CHECK(draw().find(capacity) != std::string::npos);
        frame.agentHistory = {};
        CHECK(draw().find(capacity) != std::string::npos);

        policy.debugAccess = EditorPlayDecisionDebugAccess::DeniedByProject;
        policy.queryInspectionAccess = EditorPlayQueryInspectionAccess::DeniedByProject;
        const auto denied = draw();
        CHECK(denied.find(englishLocale ? "Controls denied by project policy" : "Proje ilkesi denetimlere izin vermiyor") !=
              std::string::npos);
        CHECK(denied.find(englishLocale ? "Denied by project policy" : "Proje ilkesi izin vermiyor") != std::string::npos);

        policy.debugAccess = EditorPlayDecisionDebugAccess::ControlsGranted;
        policy.queryInspectionAccess = EditorPlayQueryInspectionAccess::AllowedByProject;
        const auto granted = draw();
        CHECK(granted.find(englishLocale ? "Controls granted" : "Denetimlere izin verildi") != std::string::npos);
        CHECK(granted.find(englishLocale ? "Allowed by project policy" : "Proje ilkesi izin veriyor") != std::string::npos);

        frame.state = EditorPlayState::Stopping;
        CHECK(draw().find(title) == std::string::npos);
    }

    TEST_CASE("Game AI policy identifies effective Decision timing independently of scheduler mode", "[unit][editor][game][ai]") {
        const bool narrow = GENERATE(false, true);
        const char *relevance = narrow ? "Karar zamanlaması · Mesafeye göre planlama" : "Decision timing · Relevance scheduling";
        HeadlessEditorGuiFixture gui;
        LocalizationService localization{LocaleTag{"en-US"}};
        LoadCatalog(localization, narrow ? "tr-TR" : "en-US");
        const GameInspectionDrawContext context{localization, gui.Fonts()};
        EditorPlayAiPolicy policy;
        GamePanelFrame frame{.state = EditorPlayState::Playing, .aiPolicy = &policy};
        GameAgentInspection inspection;
        constexpr const char *Window = "Effective Decision timing test";
        const auto draw = [&] {
            gui.BeginFrame();
            const ImVec2 size{narrow ? 225.0F : 410.0F, 710.0F};
            ImGui::SetNextWindowSize(size);
            ImGui::Begin(Window, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
            ImGui::LogToBuffer();
            const auto view = DrawGamePanel(size, frame, nullptr, inspection, context);
            const std::string text{ImGui::GetCurrentContext()->LogBuffer.c_str()};
            ImGui::LogFinish();
            ImGui::End();
            gui.EndFrame();
            CHECK_FALSE(view.visibleAgent);
            CHECK(std::holds_alternative<std::monostate>(view.action));
            return text;
        };
        const auto &title = kGameTextScope.Text(localization, "ai_policy_title");
        CHECK(draw().find(title) != std::string::npos);
        auto *window = ImGui::FindWindowByName(Window);
        REQUIRE(window);
        auto *child = FindInspectionChild(window, "##GameContent");
        REQUIRE(child);
        ImGui::FocusWindow(child);
        ImGui::ActivateItemByID(child->GetID(std::format("{}###PlayAiPolicy", title).c_str()));
        const auto baseline = draw();
        CHECK(baseline.find(kGameTextScope.Text(localization, "ai_policy_deterministic")) != std::string::npos);
        CHECK(baseline.find(relevance) == std::string::npos);

        policy.scheduler.mode = AI::AiSchedulingMode::BestEffort;
        policy.scheduler.simulationProfile = AI::AiDecisionSimulationProfile{1200, 3600, 8400, 3, 5};
        policy.decisionTiming = EditorPlayDecisionTiming::SimulationRelevance;
        const auto active = draw();
        CHECK(active.find(kGameTextScope.Text(localization, "ai_policy_best_effort")) != std::string::npos);
        CHECK(active.find("1200/3600/8400") != std::string::npos);
        CHECK(active.find(relevance) != std::string::npos);

        policy.decisionTiming = EditorPlayDecisionTiming::ReactivePerception;
        const auto reactive = draw();
        CHECK(reactive.find(kGameTextScope.Text(localization, "ai_policy_best_effort")) != std::string::npos);
        CHECK(reactive.find(narrow ? "Karar zamanlaması · Tepkisel algı" : "Decision timing · Reactive Perception") != std::string::npos);
        CHECK(reactive.find(relevance) == std::string::npos);
    }

    TEST_CASE("Game inspection distinguishes current and remembered Perception at the same age", "[unit][editor][game][ai]") {
        HeadlessEditorGuiFixture gui;
        LocalizationService localization{LocaleTag{"en-US"}};
        const auto *locale = GENERATE("en-US", "tr-TR");
        LoadCatalog(localization, locale);
        const GameInspectionDrawContext context{localization, gui.Fonts()};
        const bool english = std::string_view{locale} == "en-US";
        const auto sensed = english ? "Currently sensed" : "Şu anda algılanıyor";
        const auto remembered = english ? "Remembered" : "Hatırlanıyor";

        const AI::AgentHandle agent{AI::AiRuntimeIncarnation::Create(7).Value(), {0, 1}};
        auto current = Snapshot(agent, 7);
        auto snapshot = std::make_shared<AI::AiAgentInspectionSnapshot>(*current.snapshot);
        const auto memory = [](const std::uint64_t stimulus, const bool sensed) -> AI::AiInspectionStimulus {
            return {{AI::PerceptionListenerTypeId::Create(3).Value(),
                     AI::SenseTypeId::Create(7).Value(),
                     AI::StimulusTypeId::Create(stimulus).Value(),
                     {13, 5, 1}},
                    1,
                    5,
                    1.25,
                    sensed};
        };
        snapshot->stimuli = {memory(31, true), memory(32, false)};
        current.snapshot = std::move(snapshot);
        const std::array history{std::move(current)};

        GameAgentInspection inspection;
        const auto draw = [&] {
            return DrawInspectionText(gui, "Perception inspection test", {225, 710}, inspection, history, context);
        };
        static_cast<void>(draw());
        auto *window = ImGui::FindWindowByName("Perception inspection test");
        REQUIRE(window);
        Activate(*window, localization, "ai_inspection_title");
        const auto output = draw();
        const auto &age = kGameTextScope.Text(localization, "ai_inspection_age");
        CHECK(output.find(std::format("31 · {} · {} 1.25", sensed, age)) != std::string::npos);
        CHECK(output.find(std::format("32 · {} · {} 1.25", remembered, age)) != std::string::npos);
    }

    TEST_CASE("Game Blackboard comparison respects the current row's read status", "[unit][editor][game][ai]") {
        using enum AI::AiInspectionValueStatus;
        const auto status = GENERATE(Present, Unset, Redacted, Unavailable);
        constexpr std::int64_t EarlierValue = 81963742;
        HeadlessEditorGuiFixture gui;
        LocalizationService localization{LocaleTag{"en-US"}};
        LoadCatalog(localization, "en-US");
        const GameInspectionDrawContext context{localization, gui.Fonts()};
        const AI::AgentHandle agent{AI::AiRuntimeIncarnation::Create(7).Value(), {0, 1}};
        const AI::BlackboardInstanceBinding binding{agent, AI::BlackboardSchemaId::Create(3).Value(), 1, 1, 1};
        const auto observation = [&](const std::uint64_t tick, const AI::AiInspectionValueStatus disposition,
                                     std::optional<AI::BlackboardValue> value) {
            auto snapshot = std::make_shared<AI::AiAgentInspectionSnapshot>();
            snapshot->agent = agent;
            snapshot->decisionTick = tick;
            snapshot->blackboard = binding;
            snapshot->blackboardRevision = tick;
            snapshot->keys.push_back({AI::BlackboardKeyId::Create(1).Value(), AI::BlackboardValueKind::SignedInteger,
                                      AI::BlackboardValueCardinality::Scalar, disposition, std::move(value)});
            return EditorPlayAgentInspection{.agent = agent, .tick = tick, .snapshot = std::move(snapshot)};
        };
        const auto after =
            status == Present ? std::optional<AI::BlackboardValue>{AI::BlackboardScalarValue{std::int64_t{42}}} : std::nullopt;
        const std::array history{observation(1, Present, AI::BlackboardScalarValue{EarlierValue}), observation(5, status, after)};
        GameAgentInspection inspection;
        const auto draw = [&] {
            return DrawInspectionText(gui, "Blackboard comparison test", {410, 500}, inspection, history, context);
        };
        static_cast<void>(draw());
        auto *window = ImGui::FindWindowByName("Blackboard comparison test");
        REQUIRE(window);
        Activate(*window, localization, "ai_inspection_title");
        CHECK(draw().find(std::to_string(EarlierValue)) == std::string::npos);

        auto *child = FindInspectionChild(window);
        REQUIRE(child);
        ActivateComparisonPicker(*child, agent);
        static_cast<void>(draw());
        auto &stack = ImGui::GetCurrentContext()->OpenPopupStack;
        REQUIRE_FALSE(stack.empty());
        auto *popup = stack.back().Window;
        REQUIRE(popup);
        ActivateComparisonTick(*popup, history.front().tick);
        const auto output = draw();
        REQUIRE(stack.empty());

        if (status == Present || status == Unset) {
            const auto value = status == Present ? "42" : kGameTextScope.Text(localization, "ai_inspection_unset");
            CHECK(output.find(std::format("{} → {}", EarlierValue, value)) != std::string::npos);
        } else {
            const auto &label =
                kGameTextScope.Text(localization, status == Redacted ? "ai_inspection_redacted" : "ai_inspection_unavailable");
            CHECK(output.find(label) != std::string::npos);
            CHECK(output.find(std::to_string(EarlierValue)) == std::string::npos);
        }
    }

    TEST_CASE("Game Blackboard comparison keeps the exact tick as live history rolls", "[unit][editor][game][ai]") {
        constexpr std::int64_t FirstValue = 81'963'742;
        constexpr std::int64_t SecondValue = 81'963'759;
        constexpr std::int64_t ThirdValue = 81'963'763;
        const bool narrow = GENERATE(false, true);
        HeadlessEditorGuiFixture gui;
        LocalizationService localization{LocaleTag{"en-US"}};
        LoadCatalog(localization, narrow ? "tr-TR" : "en-US");
        const GameInspectionDrawContext context{localization, gui.Fonts()};
        const AI::AgentHandle agent{AI::AiRuntimeIncarnation::Create(7).Value(), {0, 1}};
        const AI::BlackboardInstanceBinding binding{agent, AI::BlackboardSchemaId::Create(3).Value(), 1, 1, 1};
        const auto observation = [&](std::uint64_t tick, std::int64_t value) {
            auto snapshot = std::make_shared<AI::AiAgentInspectionSnapshot>();
            snapshot->agent = agent;
            snapshot->decisionTick = tick;
            snapshot->blackboard = binding;
            snapshot->blackboardRevision = tick;
            snapshot->keys.push_back({AI::BlackboardKeyId::Create(1).Value(), AI::BlackboardValueKind::SignedInteger,
                                      AI::BlackboardValueCardinality::Scalar, AI::AiInspectionValueStatus::Present,
                                      AI::BlackboardScalarValue{value}});
            return EditorPlayAgentInspection{.agent = agent, .tick = tick, .snapshot = std::move(snapshot)};
        };
        constexpr std::size_t Retained = 8;
        const std::array published{observation(1, FirstValue), observation(5, SecondValue), observation(9, ThirdValue),
                                   observation(13, 42),        observation(17, 42),         observation(21, 42),
                                   observation(25, 42),        observation(29, 42),         observation(33, 42)};
        auto history = std::span<const EditorPlayAgentInspection>{published}.first(Retained);
        GameAgentInspection inspection;
        constexpr const char *Window = "Rolling Blackboard comparison test";
        const auto draw = [&] {
            return DrawInspectionText(gui, Window, {narrow ? 225.0F : 410.0F, 500.0F}, inspection, history, context);
        };
        static_cast<void>(draw());
        auto *window = ImGui::FindWindowByName(Window);
        REQUIRE(window);
        Activate(*window, localization, "ai_inspection_title");
        CHECK(draw().find(" → ") == std::string::npos);

        auto *child = FindInspectionChild(window);
        REQUIRE(child);
        ActivateComparisonPicker(*child, agent);
        static_cast<void>(draw());
        const auto &stack = ImGui::GetCurrentContext()->OpenPopupStack;
        REQUIRE_FALSE(stack.empty());
        auto *popup = stack.back().Window;
        REQUIRE(popup);

        SECTION("unchanged history selects the displayed tick") {
            ActivateComparisonTick(*popup, published[0].tick);
            CHECK(draw().find(std::format("{} → 42", FirstValue)) != std::string::npos);
        }
        SECTION("an evicted tick is never replaced by the current first ordinal") {
            ActivateComparisonTick(*popup, published[0].tick);
            history = std::span<const EditorPlayAgentInspection>{published}.last(Retained);
            const auto output = draw();
            CHECK(output.find(std::format("{} → 42", SecondValue)) == std::string::npos);
            CHECK(output.find(" → ") == std::string::npos);
        }
        SECTION("a still-retained tick remains selectable after moving to another ordinal") {
            ActivateComparisonTick(*popup, published[1].tick);
            history = std::span<const EditorPlayAgentInspection>{published}.last(Retained);
            const auto output = draw();
            CHECK(output.find(std::format("{} → 42", SecondValue)) != std::string::npos);
            CHECK(output.find(std::format("{} → 42", ThirdValue)) == std::string::npos);
        }
        SECTION("a replacement agent at the same tick cannot receive the old selection") {
            ActivateComparisonTick(*popup, published[0].tick);
            const AI::AgentHandle replacement{agent.incarnation, {agent.slot.index, agent.slot.generation + 1}};
            auto next = published;
            for (auto &entry : next) {
                auto snapshot = std::make_shared<AI::AiAgentInspectionSnapshot>(*entry.snapshot);
                snapshot->agent = replacement;
                snapshot->blackboard.agent = replacement;
                entry.agent = replacement;
                entry.snapshot = std::move(snapshot);
            }
            history = std::span<const EditorPlayAgentInspection>{next}.first(Retained);
            CHECK(draw().find(" → ") == std::string::npos);
        }
    }

    TEST_CASE("Game diagnostic navigation honors the current problem evidence and command slot", "[unit][editor][game][ai]") {
        HeadlessEditorGuiFixture gui;
        LocalizationService localization{LocaleTag{"en-US"}};
        LoadCatalog(localization, "en-US");
        const GameInspectionDrawContext context{localization, gui.Fonts()};
        EditorPlayDecisionProblem problem{.scene = {13},
                                          .tick = 7,
                                          .agent = AI::AgentId::Create(2).Value(),
                                          .phase = EditorPlayDecisionPhase::Commit,
                                          .error = {.code = ErrorCode{"ai.inspection.fixture"}},
                                          .entity = Runtime::EntityRef{{13}, {5, 1}},
                                          .graph = AI::DecisionGraphAssetId::Create(4).Value(),
                                          .node = AI::DecisionNodeId::Create(8).Value()};
        const auto draw = [&](const bool graphUnavailable, const bool objectAvailable, const bool canRequestAction = true) {
            gui.BeginFrame();
            ImGui::SetNextWindowSize({320, 420});
            ImGui::Begin("Game diagnostic test", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
            const auto result = DrawGameDecisionProblem({problem, graphUnavailable, objectAvailable}, canRequestAction, context);
            ImGui::End();
            gui.EndFrame();
            return result;
        };
        using enum GameDecisionProblemAction;
        CHECK(draw(false, true) == None);
        auto *window = ImGui::FindWindowByName("Game diagnostic test");
        REQUIRE(window);

        Activate(*window, localization, "ai_problem_open_graph");
        CHECK(draw(false, true, false) == None);
        Activate(*window, localization, "ai_problem_open_graph");
        CHECK(draw(false, true) == OpenGraph);
        Activate(*window, localization, "ai_problem_select_object");
        CHECK(draw(false, true) == SelectObject);
        Activate(*window, localization, "ai_problem_select_object");
        CHECK(draw(false, false) == None);

        problem.node = {};
        Activate(*window, localization, "ai_problem_open_graph");
        CHECK(draw(true, true) == None);
        problem.entity.reset();
        Activate(*window, localization, "ai_problem_select_object");
        CHECK(draw(true, true) == None);
    }
}  // namespace Horo::Editor::Tests
