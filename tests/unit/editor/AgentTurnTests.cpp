#include "AgentTurn.h"
#include "AgentTurnTestTools.h"

#include <catch2/catch_test_macros.hpp>
#include <new>
#include <stdexcept>
#include <thread>

namespace Horo::Agent {
    namespace {
        using namespace std::chrono_literals;

        /** @brief Supplies provider events without performing I/O or interpreting tool results. */
        struct Model final : IModelProvider {
            std::function<ModelOutcome(std::size_t, const ModelEventSink &, std::stop_token)> action;
            std::vector<ModelRequest> requests;

            ProviderDiscovery Discover(std::stop_token) override {
                return {};
            }

            ModelOutcome Stream(const ModelRequest &request, const ModelEventSink &sink, std::stop_token token) override {
                requests.push_back(request);
                return action(requests.size(), sink, token);
            }
        };

        /** @brief Emits until the collector cancels this scripted provider. */
        ModelOutcome Emit(const ModelEventSink &sink, const std::initializer_list<ModelEvent> events) {
            for (const auto &event : events)
                if (!sink(event))
                    return {ModelError{ModelErrorCode::Cancelled, "Stopped by callback", std::nullopt}};
            return {};
        }

        ModelRequest Request(bool useTool = false) {
            ModelRequest request{.model = "qualification", .messages = {{.role = ModelRole::User, .text = "Inspect the scene"}}};
            if (useTool) {
                request.tools.push_back({"scene.inspect", "Read a bounded engine-owned scene summary", R"({"type":"object"})"});
                request.requiredFeatures.bits |= static_cast<std::uint32_t>(ModelFeature::Tools);
            }
            return request;
        }

        using TestSupport::Tools;

        /** @brief Records whether the runtime crosses the tool dispatch boundary. */
        struct DispatchProbe final : IAgentTurnTools {
            bool ValidArguments(std::string_view) const override {
                return true;
            }

            AgentTurnStatus Run(std::uint64_t, std::size_t, const ModelToolIntent &, std::chrono::steady_clock::time_point,
                                std::stop_token, std::string &) const override {
                ++calls;
                return AgentTurnStatus::Completed;
            }

            mutable unsigned calls{};
        };

        /** @brief Forms one inert response intent for the registered query. */
        ModelEvent Intent(std::string id, std::string arguments = "{}") {
            return {.kind = ModelEventKind::ToolIntent, .tool = {std::move(id), "scene.inspect", std::move(arguments)}};
        }
    }  // namespace

    TEST_CASE("Editor Agent receives an exact MCP tool result before continuing the conversation", "[agent][turn]") {
        Tools tools;
        Model model;
        model.action = [](const std::size_t round, const ModelEventSink &sink, std::stop_token) {
            if (round == 1)
                return Emit(sink,
                            {Intent("inspect-1"), {.kind = ModelEventKind::Usage, .usage = {8, 3}}, {.kind = ModelEventKind::Completed}});
            return Emit(sink, {{.kind = ModelEventKind::TextDelta, .text = "Three objects"},
                               {.kind = ModelEventKind::Usage, .usage = {24, 2}},
                               {.kind = ModelEventKind::Completed}});
        };
        const auto result = tools.Run(model, Request(true));
        REQUIRE(result.status == AgentTurnStatus::Completed);
        REQUIRE(result.messages.size() == 4);
        REQUIRE(model.requests.size() == 2);
        CHECK(tools.scene->calls == 1);
        CHECK(model.requests.back().messages.back().toolCallId == "inspect-1");
        CHECK(model.requests.back().messages.back().text == R"({"count":3})");
        CHECK(result.messages.back().text == "Three objects");
        REQUIRE(result.finalUsage);
        CHECK(result.finalUsage->inputTokens == 24);
        CHECK(result.finalUsage->outputTokens == 2);
    }

    TEST_CASE("Editor Agent plans registered tool intents without creating operations", "[agent][turn][plan]") {
        using enum AgentTurnStatus;
        AgentTurnRuntime runtime;
        Model model;
        auto sibling = Intent("second");
        auto expected = Completed;
        std::stop_source stop;
        bool cancelDuringReview{};
        auto registryEffect = Mcp::McpToolEffect::Mutation;
        auto expectedEffect = AgentPlannedEffect::Mutation;
        SECTION("mutation proposals remain inert") {}
        SECTION("queries publish the registered read effect") {
            registryEffect = Mcp::McpToolEffect::Query;
            expectedEffect = AgentPlannedEffect::Read;
        }
        SECTION("viewport operations publish the registered presentation effect") {
            registryEffect = Mcp::McpToolEffect::PresentationSideEffect;
            expectedEffect = AgentPlannedEffect::Presentation;
        }
        SECTION("a registered tool rejects arguments that violate its schema") {
            sibling.tool.argumentsJson = R"({"unknown":true})";
            expected = InvalidModelResponse;
        }
        SECTION("a tool omitted by the host cannot appear in a plan") {
            sibling.tool.name = "scene.unregistered";
            expected = ToolDenied;
        }
        SECTION("cancellation during review discards the whole draft") {
            cancelDuringReview = true;
            expected = Cancelled;
        }
        Tools tools{registryEffect};
        std::chrono::steady_clock::duration inference{};
        std::chrono::steady_clock::duration inspection{};
        model.action = [&](std::size_t, const ModelEventSink &sink, std::stop_token) {
            const auto start = std::chrono::steady_clock::now();
            const auto outcome = Emit(sink, {Intent("first"), sibling, {.kind = ModelEventKind::Usage, .usage = {8, 2}},
                                            {.kind = ModelEventKind::Completed}});
            inference = std::chrono::steady_clock::now() - start;
            return outcome;
        };
        const auto result = runtime.Plan(model, 1, Request(true), {}, [&](const ModelToolIntent &intent) {
            const auto start = std::chrono::steady_clock::now();
            const auto inspected = InspectMcpPlanTool(*tools.snapshot, {}, intent);
            if (cancelDuringReview)
                stop.request_stop();
            inspection += std::chrono::steady_clock::now() - start;
            return inspected;
        }, stop.get_token());
        CHECK(result.status == expected);
        CHECK(model.requests.size() == 1);
        CHECK(tools.scene->calls == 0);
        REQUIRE(result.draft.has_value() == (expected == Completed));
        REQUIRE(result.timing);
        REQUIRE(result.timing->toolInspection);
        CHECK(result.timing->inference >= inference);
        CHECK(*result.timing->toolInspection >= inspection);
        if (result.draft) {
            CHECK(result.draft->toolIntents.size() == 2);
            REQUIRE(result.tools.size() == 2);
            CHECK(result.tools[0].effect == expectedEffect);
            CHECK(result.tools[1].effect == expectedEffect);
            REQUIRE(result.usage);
            CHECK(result.usage->outputTokens == 2);
        } else
            CHECK(result.tools.empty());
    }

    TEST_CASE("Editor Agent observes only accepted text deltas from a tool-free turn", "[agent][turn]") {
        Model model;
        model.action = [](std::size_t, const ModelEventSink &sink, std::stop_token) {
            return Emit(sink, {{.kind = ModelEventKind::TextDelta, .text = "First\n"},
                               {.kind = ModelEventKind::Usage, .usage = {4, 2}},
                               {.kind = ModelEventKind::TextDelta, .text = "Second"},
                               {.kind = ModelEventKind::Completed}});
        };
        AgentTurnRuntime runtime;
        std::vector<std::string> deltas;
        const AgentTurnTextObserver observe = [&](std::string_view delta) {
            deltas.emplace_back(delta);
        };
        const auto result = runtime.Run(model, nullptr, 1, Request(), {}, {}, nullptr, observe);
        REQUIRE(result.status == AgentTurnStatus::Completed);
        CHECK((deltas == std::vector<std::string>{"First\n", "Second"}));
        CHECK(runtime.Run(model, nullptr, 2, Request(true), {}, {}, nullptr, observe).status == AgentTurnStatus::InvalidRequest);
        CHECK(model.requests.size() == 1);
    }

    TEST_CASE("Editor Agent stops preview delivery as soon as reported output exceeds the round allowance", "[agent][turn]") {
        Model model;
        bool acceptedUsage{};
        model.action = [&](std::size_t call, const ModelEventSink &sink, std::stop_token) {
            acceptedUsage = sink({.kind = ModelEventKind::Usage, .usage = {8, call == 1 ? 3U : 2U}});
            if (!acceptedUsage)
                return ModelOutcome{ModelError{ModelErrorCode::Cancelled, "Stopped by callback", std::nullopt}};
            return Emit(sink, {{.kind = ModelEventKind::TextDelta, .text = "preview"}, {.kind = ModelEventKind::Completed}});
        };
        AgentTurnRuntime runtime;
        auto request = Request();
        request.maximumOutputTokens = 2;
        std::string preview;
        const AgentTurnTextObserver observe = [&](std::string_view delta) {
            preview.append(delta);
        };
        const auto rejected = runtime.Run(model, nullptr, 1, request, {}, {}, nullptr, observe);
        CHECK_FALSE(acceptedUsage);
        CHECK(rejected.status == AgentTurnStatus::BudgetExceeded);
        CHECK(rejected.messages.empty());
        CHECK(preview.empty());
        REQUIRE(model.requests.size() == 1);

        const auto exact = runtime.Run(model, nullptr, 2, request, {}, {}, nullptr, observe);
        CHECK(acceptedUsage);
        CHECK(exact.status == AgentTurnStatus::Completed);
        CHECK(preview == "preview");
    }

    TEST_CASE("Editor Agent withholds malformed model text before preview and recovers on the next turn", "[agent][turn]") {
        std::string rejected;
        SECTION("invalid UTF-8") {
            rejected.assign(1, '\xff');
        }
        SECTION("embedded NUL") {
            rejected = std::string{"visible\0hidden", 14};
        }
        Model model;
        const std::string validText{"T\xc3\xbcrk\xc3\xa7" "e"};
        model.action = [&](std::size_t call, const ModelEventSink &sink, std::stop_token) {
            if (call == 1)
                return Emit(sink, {{.kind = ModelEventKind::TextDelta, .text = "Approved prefix\n"},
                                   {.kind = ModelEventKind::TextDelta, .text = rejected},
                                   {.kind = ModelEventKind::Completed}});
            return Emit(sink, {{.kind = ModelEventKind::TextDelta, .text = validText},
                               {.kind = ModelEventKind::Completed}});
        };
        AgentTurnRuntime runtime;
        std::vector<std::string> deltas;
        const AgentTurnTextObserver observe = [&](std::string_view delta) { deltas.emplace_back(delta); };
        const auto failed = runtime.Run(model, nullptr, 1, Request(), {}, {}, nullptr, observe);
        CHECK(failed.status == AgentTurnStatus::InvalidModelResponse);
        CHECK(failed.messages.empty());
        CHECK(deltas == std::vector<std::string>{"Approved prefix\n"});

        const auto recovered = runtime.Run(model, nullptr, 2, Request(), {}, {}, nullptr, observe);
        REQUIRE(recovered.status == AgentTurnStatus::Completed);
        REQUIRE_FALSE(recovered.messages.empty());
        CHECK(recovered.messages.back().text == validText);
        REQUIRE(deltas.size() == 2);
        CHECK(deltas.back() == recovered.messages.back().text);
    }

    TEST_CASE("Editor Agent checks turn revocation after announcing and before dispatching a tool", "[agent][turn]") {
        Tools tools;
        const AgentTurnMcp bridge{tools.adapter};
        Model model;
        model.action = [](std::size_t, const ModelEventSink &sink, std::stop_token) {
            return Emit(sink, {Intent("inspect"), {.kind = ModelEventKind::Usage, .usage = {8, 3}}, {.kind = ModelEventKind::Completed}});
        };
        bool current = true;
        AgentTurnRuntime runtime{[&current] {
            return current;
        }};
        const auto result =
            runtime.Run(model, &bridge, 1, Request(true), {.timeout = 2s}, {}, nullptr, {}, [&](const AgentToolActivity &activity) {
            if (!activity.outcome)
                current = false;
        });
        CHECK_FALSE(current);
        CHECK(result.status == AgentTurnStatus::ContextDenied);
        CHECK(result.messages.empty());
        CHECK(tools.scene->calls == 0);
    }

    TEST_CASE("Editor Agent stops dispatch when the final context check cancels the turn", "[agent][turn]") {
        DispatchProbe tools;
        Model model;
        model.action = [](std::size_t, const ModelEventSink &sink, std::stop_token) {
            return Emit(sink, {Intent("inspect"), {.kind = ModelEventKind::Completed}});
        };
        std::stop_source stop;
        bool dispatchPending{};
        AgentTurnRuntime runtime{[&] {
            if (dispatchPending)
                stop.request_stop();
            return true;
        }};
        std::vector<AgentToolActivity> activity;
        const auto result = runtime.Run(model, &tools, 1, Request(true), {}, stop.get_token(), nullptr, {},
                                        [&](const AgentToolActivity &event) {
                                            dispatchPending = !event.outcome;
                                            activity.push_back(event);
                                        });
        CHECK(result.status == AgentTurnStatus::Cancelled);
        CHECK(result.messages.empty());
        CHECK(tools.calls == 0);
        REQUIRE(activity.size() == 2);
        CHECK(activity.back().ordinal == activity.front().ordinal);
        CHECK(activity.back().outcome == AgentTurnStatus::Cancelled);
    }

    TEST_CASE("Editor Agent withholds a text delta if context validation cancels the turn", "[agent][turn]") {
        Model model;
        bool emitting{};
        model.action = [&](std::size_t, const ModelEventSink &sink, std::stop_token) {
            emitting = true;
            return Emit(sink, {{.kind = ModelEventKind::TextDelta, .text = "Withdrawn"}, {.kind = ModelEventKind::Completed}});
        };
        std::stop_source stop;
        unsigned checks{};
        AgentTurnRuntime runtime{[&] {
            if (emitting && ++checks == 2)
                stop.request_stop();
            return true;
        }};
        unsigned deltas{};
        const auto result = runtime.Run(model, nullptr, 1, Request(), {}, stop.get_token(), nullptr, [&](std::string_view) {
            ++deltas;
        });
        CHECK(result.status == AgentTurnStatus::Cancelled);
        CHECK(result.messages.empty());
        CHECK(deltas == 0);
    }

    TEST_CASE("Editor Agent stops a provider immediately when text delivery retires the turn", "[agent][turn][background]") {
        Model model;
        bool continued{};
        model.action = [&](std::size_t, const ModelEventSink &sink, std::stop_token) {
            continued = sink({.kind = ModelEventKind::TextDelta, .text = "Draft"});
            if (!continued)
                return ModelOutcome{ModelError{ModelErrorCode::Cancelled, "Stream stopped", std::nullopt}};
            return Emit(sink, {{.kind = ModelEventKind::Completed}});
        };

        std::stop_source stop;
        bool current = true;
        auto expected = AgentTurnStatus::ContextDenied;
        SECTION("the workspace is replaced") {}
        SECTION("the editor is shutting down") {
            expected = AgentTurnStatus::Cancelled;
        }
        AgentTurnRuntime runtime{[&] {
            return current;
        }};
        unsigned delivered{};
        const auto result = runtime.Run(model, nullptr, 1, Request(), {}, stop.get_token(), nullptr, [&](std::string_view) {
            ++delivered;
            if (expected == AgentTurnStatus::Cancelled)
                stop.request_stop();
            else
                current = false;
        });
        CHECK(delivered == 1);
        CHECK_FALSE(continued);
        CHECK(result.status == expected);
        CHECK(result.messages.empty());
    }

    TEST_CASE("Editor Agent preserves cancellation when a provider or callback runs out of memory", "[agent][turn]") {
        using enum AgentTurnStatus;
        AgentTurnRuntime runtime;
        std::stop_source stop;
        Model model;
        model.action = [](std::size_t, const ModelEventSink &sink, std::stop_token) {
            return Emit(sink, {{.kind = ModelEventKind::TextDelta, .text = "Draft"}, {.kind = ModelEventKind::Completed}});
        };
        SECTION("provider failure after cancellation") {
            model.action = [&](std::size_t, const ModelEventSink &, std::stop_token) -> ModelOutcome {
                stop.request_stop();
                throw std::bad_alloc{};
            };
            const auto result = runtime.Run(model, nullptr, 1, Request(), {}, stop.get_token());
            CHECK(result.status == Cancelled);
            CHECK(result.messages.empty());
            CHECK_FALSE(result.providerError);
        }
        SECTION("text observer failure with or without cancellation") {
            bool cancel{};
            SECTION("the owner already cancelled") {
                cancel = true;
            }
            SECTION("ordinary allocation failure remains a budget outcome") {}
            const auto result = runtime.Run(model, nullptr, 1, Request(), {}, stop.get_token(), nullptr, [&](std::string_view) {
                if (cancel)
                    stop.request_stop();
                throw std::bad_alloc{};
            });
            CHECK(result.status == (cancel ? Cancelled : BudgetExceeded));
            CHECK(result.messages.empty());
        }
        SECTION("tool inspection fails after cancellation") {
            model.action = [](std::size_t, const ModelEventSink &sink, std::stop_token) {
                return Emit(sink, {Intent("first"), Intent("second"), {.kind = ModelEventKind::Completed}});
            };
            unsigned inspected{};
            const auto result = runtime.Plan(model, 1, Request(true), {}, [&](const ModelToolIntent &) -> AgentPlanToolInspection {
                ++inspected;
                stop.request_stop();
                throw std::bad_alloc{};
            }, stop.get_token());
            CHECK(result.status == Cancelled);
            CHECK(inspected == 1);
            CHECK_FALSE(result.draft);
            CHECK(result.tools.empty());
        }
        REQUIRE(model.requests.size() == 1);
        model.action = [](std::size_t, const ModelEventSink &sink, std::stop_token) {
            return Emit(sink, {{.kind = ModelEventKind::TextDelta, .text = "Fresh"}, {.kind = ModelEventKind::Completed}});
        };
        const auto retry = runtime.Run(model, nullptr, 2, Request(), {});
        REQUIRE(retry.status == Completed);
        REQUIRE_FALSE(retry.messages.empty());
        CHECK(retry.messages.back().text == "Fresh");
    }

    TEST_CASE("Editor Agent reports cancellation from the final context check", "[agent][turn]") {
        using enum AgentTurnStatus;
        std::stop_source stop;
        bool readyToSettle{};
        AgentTurnRuntime runtime{[&] {
            if (readyToSettle)
                stop.request_stop();
            return true;
        }};
        Model model;
        SECTION("a provider failure cannot replace cancellation") {
            model.action = [&](std::size_t, const ModelEventSink &, std::stop_token) {
                readyToSettle = true;
                return ModelOutcome{ModelError{ModelErrorCode::RateLimited, "Try again later", {}, 1s}};
            };
            const auto result = runtime.Run(model, nullptr, 1, Request(), {}, stop.get_token());
            CHECK(result.status == Cancelled);
            CHECK(result.messages.empty());
            CHECK_FALSE(result.providerError);
            CHECK_FALSE(result.retryAfter);
        }
        SECTION("a plan inspection denial cannot replace cancellation") {
            model.action = [](std::size_t, const ModelEventSink &sink, std::stop_token) {
                return Emit(sink, {Intent("inspect"), {.kind = ModelEventKind::Completed}});
            };
            const auto result = runtime.Plan(model, 1, Request(true), {}, [&](const ModelToolIntent &) {
                readyToSettle = true;
                return AgentPlanToolInspection{ToolDenied};
            }, stop.get_token());
            CHECK(result.status == Cancelled);
            CHECK_FALSE(result.draft);
            CHECK(result.tools.empty());
        }
    }

    TEST_CASE("Editor Agent synchronously fences provider settlement from withdrawn authority", "[agent][turn][plan]") {
        using enum AgentTurnStatus;
        const auto owner = std::this_thread::get_id();
        bool current{true};
        // Keep the timer's observation stale to exercise the owner-lane boundary independently of its polling interval.
        const AgentTurnFreshness authority = [&] { return std::this_thread::get_id() != owner || current; };
        AgentTurnRuntime runtime;
        Model model;
        unsigned inspections{};
        const AgentPlanToolValidator inspect = [&](const ModelToolIntent &) {
            ++inspections;
            current = false;
            return AgentPlanToolInspection{Completed, AgentPlannedTool{AgentPlannedEffect::Read}};
        };
        SECTION("a withdrawn provider cannot publish a throttle hint") {
            model.action = [&](std::size_t, const ModelEventSink &, std::stop_token) {
                current = false;
                return ModelOutcome{ModelError{ModelErrorCode::RateLimited, "Try again later", {}, 1s}};
            };
            const auto result = runtime.Plan(model, 1, Request(), {}, inspect, {}, nullptr, authority);
            CHECK(result.status == ContextDenied);
            CHECK_FALSE(result.providerError);
            CHECK_FALSE(result.retryAfter);
            CHECK(inspections == 0);
        }
        SECTION("the first stream event after withdrawal is declined") {
            model.action = [&](std::size_t, const ModelEventSink &sink, std::stop_token) {
                current = false;
                CHECK_FALSE(sink({.kind = ModelEventKind::TextDelta, .text = "Retired response"}));
                return ModelOutcome{};
            };
            const auto result = runtime.RunScopedText(model, 1, Request(), {}, {}, authority);
            CHECK(result.status == ContextDenied);
            CHECK(result.messages.empty());
        }
        SECTION("withdrawal during inspection stops the next sibling and withholds the draft") {
            model.action = [](std::size_t, const ModelEventSink &sink, std::stop_token) {
                return Emit(sink, {Intent("first"), Intent("second"), {.kind = ModelEventKind::Completed}});
            };
            const auto result = runtime.Plan(model, 1, Request(true), {}, inspect, {}, nullptr, authority);
            CHECK(result.status == ContextDenied);
            CHECK_FALSE(result.draft);
            CHECK(result.tools.empty());
            CHECK(inspections == 1);
        }
    }

    TEST_CASE("Editor Agent keeps argument names scoped to their containing object", "[agent][turn][plan]") {
        Tools tools;
        const AgentTurnMcp bridge{tools.adapter};
        CHECK(bridge.ValidArguments(R"({"edits":[{"object":17},{"object":42}]})"));
        CHECK_FALSE(bridge.ValidArguments(R"({"edits":[{"object":17,"object":42}]})"));
        CHECK(bridge.ValidArguments(R"({"a":)" + std::string(31, '[') + "0" + std::string(31, ']') + "}"));
        CHECK_FALSE(bridge.ValidArguments(R"({"a":)" + std::string(32, '[') + "0" + std::string(32, ']') + "}"));
    }

    TEST_CASE("Editor Agent discards malformed sibling intents before making any tool visible", "[agent][turn]") {
        Tools tools;
        Model model;
        auto sibling = Intent("second", "[]");
        SECTION("non-object arguments") {}
        SECTION("duplicate ID") {
            sibling = Intent("first");
        }
        SECTION("two spellings of the same target") {
            sibling.tool.argumentsJson = R"({"object":17,"\u006fbject":42})";
        }
        SECTION("ambiguous nested fields") {
            sibling.tool.argumentsJson = R"({"edits":[{"name":"first","name":"second"}]})";
        }
        model.action = [&](std::size_t, const ModelEventSink &sink, std::stop_token) {
            return Emit(sink, {Intent("first"), sibling, {.kind = ModelEventKind::Completed}});
        };
        const auto result = tools.Run(model, Request(true));
        CHECK(result.status == AgentTurnStatus::InvalidModelResponse);
        CHECK(result.messages.empty());
        CHECK_FALSE(result.finalUsage);
        CHECK(tools.scene->calls == 0);
    }

    TEST_CASE("Editor Agent refuses malformed tool text before dispatch and recovers on the next turn", "[agent][turn]") {
        auto malformed = Intent("second");
        SECTION("invalid UTF-8 in the result correlation ID") {
            malformed.tool.callId.push_back('\xff');
        }
        SECTION("embedded NUL in the result correlation ID") {
            malformed.tool.callId.push_back('\0');
        }
        SECTION("invalid UTF-8 in the tool name") {
            malformed.tool.name.push_back('\xff');
        }
        SECTION("embedded NUL after an argument object") {
            malformed.tool.argumentsJson.push_back('\0');
        }
        Model model;
        model.action = [&](std::size_t round, const ModelEventSink &sink, std::stop_token) {
            if (round == 1)
                return Emit(sink, {Intent("first"), malformed, {.kind = ModelEventKind::Completed}});
            if (round == 2)
                return Emit(sink, {Intent("fresh"), {.kind = ModelEventKind::Completed}});
            return Emit(sink, {{.kind = ModelEventKind::Completed}});
        };
        DispatchProbe bridge;
        AgentTurnRuntime runtime;
        const auto failed = runtime.Run(model, &bridge, 1, Request(true), {});
        REQUIRE(failed.status == AgentTurnStatus::InvalidModelResponse);
        CHECK(failed.messages.empty());
        CHECK(bridge.calls == 0);
        REQUIRE(model.requests.size() == 1);

        const auto recovered = runtime.Run(model, &bridge, 2, Request(true), {});
        REQUIRE(recovered.status == AgentTurnStatus::Completed);
        CHECK(bridge.calls == 1);
        REQUIRE(model.requests.size() == 3);
        REQUIRE_FALSE(model.requests.back().messages.empty());
        CHECK(model.requests.back().messages.back().toolCallId == "fresh");
    }

    TEST_CASE("Editor Agent tool denial and exhaustion produce one terminal outcome", "[agent][turn]") {
        auto expected = AgentTurnStatus::BudgetExceeded;
        auto effect = Mcp::McpToolEffect::Query;
        auto budgets = AgentTurnLimits{.maximumRounds = 1};
        SECTION("bound stops before tool effects when no continuation would be possible") {}
        SECTION("mutation needs separate host approval") {
            effect = Mcp::McpToolEffect::Mutation;
            expected = AgentTurnStatus::ToolDenied;
            budgets.maximumRounds = 2;
        }
        Tools tools{effect};
        Model model;
        model.action = [](std::size_t, const ModelEventSink &sink, std::stop_token) {
            return Emit(sink, {Intent("inspect-1"), {.kind = ModelEventKind::Completed}});
        };
        const auto result = tools.Run(model, Request(true), budgets);
        CHECK(result.status == expected);
        CHECK(result.messages.empty());
        CHECK(model.requests.size() == 1);
        CHECK(tools.scene->calls == 0);
    }

    TEST_CASE("Editor Agent stops on a provider rate limit or output overrun before dispatching tools", "[agent][turn]") {
        Tools tools;
        Model model;
        auto expected = AgentTurnStatus::BudgetExceeded;
        std::optional<ModelErrorCode> providerError;
        model.action = [](std::size_t, const ModelEventSink &sink, std::stop_token) {
            return Emit(sink, {Intent("inspect-1"), {.kind = ModelEventKind::Usage, .usage = {8, 3}},
                               {.kind = ModelEventKind::Completed}});
        };
        SECTION("provider reports output above the reserved allowance") {}
        SECTION("rate limit after a streamed intent") {
            expected = AgentTurnStatus::ProviderFailed;
            providerError = ModelErrorCode::RateLimited;
            model.action = [](std::size_t, const ModelEventSink &sink, std::stop_token) {
                if (auto output = Emit(sink, {Intent("inspect-1")}); !output.Succeeded())
                    return output;
                return ModelOutcome{ModelError{ModelErrorCode::RateLimited, "Rate limited", 429}};
            };
        }
        const auto result = tools.Run(model, Request(true), AgentTurnLimits{.maximumOutputTokens = 2});
        CHECK(result.status == expected);
        CHECK(result.providerError == providerError);
        CHECK(result.messages.empty());
        CHECK(tools.scene->calls == 0);
        REQUIRE(model.requests.size() == 1);
        CHECK(model.requests.front().maximumOutputTokens == 2);
    }

    TEST_CASE("Editor Agent cancels cooperative providers and charges emitted data before retaining it", "[agent][turn]") {
        Model model;
        std::stop_source parent;
        AgentTurnLimits limits;
        auto expected = AgentTurnStatus::ProviderFailed;
        model.action = [](std::size_t, const ModelEventSink &, std::stop_token) {
            return ModelOutcome{ModelError{ModelErrorCode::Unavailable, "Provider unavailable", std::nullopt}};
        };
        SECTION("cancellation before admission") {
            expected = AgentTurnStatus::Cancelled;
            parent.request_stop();
        }
        SECTION("deadline during inference") {
            expected = AgentTurnStatus::TimedOut;
            limits.timeout = 30ms;
            model.action = [](std::size_t, const ModelEventSink &, const std::stop_token token) {
                const auto failsafe = std::chrono::steady_clock::now() + 2s;
                while (!token.stop_requested() && std::chrono::steady_clock::now() < failsafe)
                    std::this_thread::sleep_for(1ms);
                return ModelOutcome{ModelError{ModelErrorCode::Cancelled, "Stopped", std::nullopt}};
            };
        }
        SECTION("oversized output") {
            expected = AgentTurnStatus::BudgetExceeded;
            limits.maximumHistoryBytes = 40;
            model.action = [](std::size_t, const ModelEventSink &sink, std::stop_token) {
                return Emit(sink, {{.kind = ModelEventKind::TextDelta, .text = std::string(40, 'a')}});
            };
        }
        SECTION("provider failure") {}
        AgentTurnRuntime runtime;
        const auto result = runtime.Run(model, nullptr, 23, Request(), limits, parent.get_token());
        CHECK(result.status == expected);
        CHECK(result.messages.empty());
    }

    TEST_CASE("Editor Agent settles cancellation and bridge failure within a tool round", "[agent][turn]") {
        struct Bridge final : IAgentTurnTools {
            explicit Bridge(std::stop_source &parent) : parent(parent) {}

            std::stop_source &parent;
            bool cancelDuringAdmission{};
            bool retireDuringAdmission{};
            mutable std::size_t inspections{};
            enum class Dispatch {
                Cancel,
                Fail,
                Exhaust,
                CancelThenExhaust
            };
            Dispatch dispatch{Dispatch::Cancel};
            mutable std::size_t calls{};

            bool ValidArguments(std::string_view) const override {
                ++inspections;
                if (cancelDuringAdmission)
                    parent.request_stop();
                return true;
            }

            AgentTurnStatus Run(std::uint64_t, std::size_t, const ModelToolIntent &, std::chrono::steady_clock::time_point, std::stop_token,
                                std::string &result) const override {
                ++calls;
                if (dispatch == Dispatch::Fail)
                    throw std::runtime_error("Bridge failed");
                if (dispatch == Dispatch::Exhaust)
                    throw std::bad_alloc{};
                parent.request_stop();
                if (dispatch == Dispatch::CancelThenExhaust)
                    throw std::bad_alloc{};
                result = "{}";
                return AgentTurnStatus::Completed;
            }
        };

        std::stop_source parent;
        Bridge bridge{parent};
        auto expected = AgentTurnStatus::Cancelled;
        std::size_t expectedCalls = 1;
        bool observerThrows{};
        bool cancelAtStart{};
        SECTION("cancellation during admission stops before dispatch") {
            bridge.cancelDuringAdmission = true;
            expectedCalls = 0;
        }
        SECTION("withdrawal during validation stops before inspecting a sibling") {
            bridge.retireDuringAdmission = true;
            expected = AgentTurnStatus::ContextDenied;
            expectedCalls = 0;
        }
        SECTION("cancellation during dispatch prevents further tools") {}
        SECTION("presentation exceptions do not change tool settlement") {
            observerThrows = true;
        }
        SECTION("cancellation after admission prevents bridge execution") {
            cancelAtStart = true;
            expectedCalls = 0;
        }
        SECTION("allocation failure settles the tool and turn with the same budget outcome") {
            bridge.dispatch = Bridge::Dispatch::Exhaust;
            expected = AgentTurnStatus::BudgetExceeded;
        }
        SECTION("cancellation during allocation failure wins for both tool and turn") {
            bridge.dispatch = Bridge::Dispatch::CancelThenExhaust;
        }
        SECTION("a throwing bridge produces one tool failure") {
            bridge.dispatch = Bridge::Dispatch::Fail;
            expected = AgentTurnStatus::ToolFailed;
        }

        Model model;
        model.action = [](std::size_t, const ModelEventSink &sink, std::stop_token) {
            return Emit(sink, {Intent("first"), Intent("second"), {.kind = ModelEventKind::Completed}});
        };
        AgentTurnRuntime runtime{[&] {
            return !bridge.retireDuringAdmission || bridge.inspections == 0;
        }};
        std::vector<AgentToolActivity> activity;
        const auto result =
            runtime.Run(model, &bridge, 51, Request(true), {}, parent.get_token(), nullptr, {}, [&](const AgentToolActivity event) {
            activity.push_back(event);
            if (cancelAtStart && !event.outcome)
                parent.request_stop();
            if (observerThrows)
                throw std::runtime_error("Presentation failed");
        });
        CHECK(result.status == expected);
        CHECK(result.messages.empty());
        CHECK(bridge.inspections == (bridge.cancelDuringAdmission || bridge.retireDuringAdmission ? 1U : 2U));
        CHECK(bridge.calls == expectedCalls);
        CHECK(model.requests.size() == 1);
        const bool observed = expectedCalls != 0 || cancelAtStart;
        REQUIRE(activity.size() == (observed ? 2 : 0));
        if (observed) {
            CHECK(activity.front().ordinal == 1);
            CHECK_FALSE(activity.front().outcome);
            CHECK(activity.back().ordinal == 1);
            CHECK(activity.back().outcome == expected);
        }
    }

    TEST_CASE("Editor Agent stops announcing siblings when the settlement observer retires the context", "[agent][turn]") {
        Model model;
        model.action = [](std::size_t, const ModelEventSink &sink, std::stop_token) {
            return Emit(sink, {Intent("first"), Intent("second"), {.kind = ModelEventKind::Completed}});
        };
        bool current = true;
        AgentTurnRuntime runtime{[&] {
            return current;
        }};
        DispatchProbe bridge;
        std::vector<AgentToolActivity> events;
        const auto result = runtime.Run(model, &bridge, 52, Request(true), {}, {}, nullptr, {}, [&](AgentToolActivity event) {
            events.push_back(event);
            if (event.outcome)
                current = false;
        });
        CHECK(result.status == AgentTurnStatus::ContextDenied);
        CHECK(result.messages.empty());
        CHECK(model.requests.size() == 1);
        CHECK(bridge.calls == 1);
        REQUIRE(events.size() == 2);
        CHECK_FALSE(events.front().outcome);
        CHECK(events.back().outcome == AgentTurnStatus::Completed);
    }

    TEST_CASE("Editor Agent reserves conversation space before executing a tool round", "[agent][turn]") {
        Model model;
        model.action = [](std::size_t round, const ModelEventSink &sink, std::stop_token) {
            if (round == 1)
                return Emit(sink, {Intent("first"), {.kind = ModelEventKind::Usage, .usage = {1, 1}}, {.kind = ModelEventKind::Completed}});
            return Emit(sink, {{.kind = ModelEventKind::TextDelta, .text = "Done"}, {.kind = ModelEventKind::Completed}});
        };
        DispatchProbe bridge;
        auto request = Request(true);
        AgentTurnRuntime runtime;
        SECTION("one slot remains for the result message at the exact boundary") {
            request.messages.resize(ModelRequest::MaximumMessages - 3, request.messages.front());
            const auto result = runtime.Run(model, &bridge, 58, std::move(request), {});
            CHECK(result.status == AgentTurnStatus::Completed);
            CHECK(result.messages.size() == ModelRequest::MaximumMessages);
            CHECK(bridge.calls == 1);
            CHECK(model.requests.size() == 2);
        }
        SECTION("the tool round would fill the next request and leave no room for the final answer") {
            request.messages.resize(ModelRequest::MaximumMessages - 2, request.messages.front());
            const auto result = runtime.Run(model, &bridge, 58, std::move(request), {});
            CHECK(result.status == AgentTurnStatus::BudgetExceeded);
            CHECK(result.messages.empty());
            CHECK(bridge.calls == 0);
            CHECK(model.requests.size() == 1);
        }
        SECTION("the assistant cannot append a text-only answer to a full conversation") {
            request = Request();
            request.messages.resize(ModelRequest::MaximumMessages, request.messages.front());
            model.action = [](std::size_t, const ModelEventSink &sink, std::stop_token) {
                return Emit(sink, {{.kind = ModelEventKind::TextDelta, .text = "Done"}, {.kind = ModelEventKind::Completed}});
            };
            const auto result = runtime.Run(model, nullptr, 58, std::move(request), {});
            CHECK(result.status == AgentTurnStatus::BudgetExceeded);
            CHECK(result.messages.empty());
            CHECK(model.requests.empty());
        }
    }

    TEST_CASE("Editor Agent enforces the argument budget before inspecting or dispatching any sibling", "[agent][turn][provider-budget]") {
        using enum AgentTurnStatus;
        Model model;
        AgentTurnRuntime runtime;
        std::string arguments(ModelToolIntent::MaximumArgumentBytes - 2, ' ');
        arguments += "{}";
        model.action = [&](std::size_t round, const ModelEventSink &sink, std::stop_token) {
            if (round == 1)
                return Emit(sink, {Intent("first"), Intent("second", arguments), {.kind = ModelEventKind::Completed}});
            return Emit(sink, {{.kind = ModelEventKind::Completed}});
        };

        DispatchProbe bridge;
        SECTION("the exact argument limit fits the next provider round") {
            REQUIRE(runtime.Run(model, &bridge, 58, Request(true), {}).status == Completed);
            CHECK(bridge.calls == 2);
            CHECK(model.requests.size() == 2);
        }
        SECTION("one excess byte stops the entire tool round without retry") {
            arguments.push_back(' ');
            const auto result = runtime.Run(model, &bridge, 58, Request(true), {});
            CHECK(result.status == BudgetExceeded);
            CHECK(result.messages.empty());
            CHECK(bridge.calls == 0);
            CHECK(model.requests.size() == 1);
        }
        SECTION("an oversized proposal never reaches the host inspector") {
            arguments.push_back(' ');
            unsigned inspections{};
            const auto plan = runtime.Plan(model, 58, Request(true), {}, [&](const ModelToolIntent &) {
                ++inspections;
                return AgentPlanToolInspection{Completed, AgentPlannedTool{}};
            });
            CHECK(plan.status == BudgetExceeded);
            CHECK_FALSE(plan.draft);
            CHECK(plan.tools.empty());
            CHECK(inspections == 0);
            CHECK(model.requests.size() == 1);
        }
    }

    TEST_CASE("Editor Agent reserves result correlation and completion before dispatching siblings", "[agent][turn]") {
        using enum AgentTurnStatus;
        const auto request = Request(true);
        const auto first = Intent("first");
        const auto second = Intent("second");
        const auto &tool = request.tools.front();
        const auto retainedIntentBytes = [](const ModelToolIntent &intent) {
            return 2 * intent.callId.size() + intent.name.size() + intent.argumentsJson.size();
        };
        AgentTurnLimits limits{.maximumEvents = 4,
                               .maximumHistoryBytes = request.messages.front().text.size() + tool.name.size() + tool.description.size() +
                                                      tool.parametersJson.size() + retainedIntentBytes(first.tool) +
                                                      retainedIntentBytes(second.tool)};
        auto expected = Completed;
        SECTION("exact reservation admits both tools and one terminal event") {}
        SECTION("one missing byte for a result identifier prevents all dispatch") {
            --limits.maximumHistoryBytes;
            expected = BudgetExceeded;
        }
        SECTION("no room for the follow-up terminal event prevents all dispatch") {
            --limits.maximumEvents;
            expected = BudgetExceeded;
        }

        Model model;
        model.action = [&](const std::size_t round, const ModelEventSink &sink, std::stop_token) {
            if (round == 1)
                return Emit(sink, {first, second, {.kind = ModelEventKind::Completed}});
            return Emit(sink, {{.kind = ModelEventKind::Completed}});
        };
        DispatchProbe bridge;
        AgentTurnRuntime runtime;
        std::vector<AgentToolActivity> activity;
        const auto result = runtime.Run(model, &bridge, 58, request, limits, {}, nullptr, {}, [&](const AgentToolActivity event) {
            activity.push_back(event);
        });

        REQUIRE(result.status == expected);
        if (expected == Completed) {
            CHECK(bridge.calls == 2);
            CHECK(activity.size() == 4);
            REQUIRE(model.requests.size() == 2);
            CHECK(model.requests.back().messages[2].toolCallId == first.tool.callId);
            CHECK(model.requests.back().messages[3].toolCallId == second.tool.callId);
        } else {
            CHECK(bridge.calls == 0);
            CHECK(activity.empty());
            CHECK(result.messages.empty());
            CHECK(model.requests.size() == 1);
        }
    }

    TEST_CASE("Editor Agent withdraws completed tool evidence when the context expires during dispatch", "[agent][turn]") {
        struct Bridge final : IAgentTurnTools {
            bool &current;
            mutable unsigned calls{};

            explicit Bridge(bool &authority) : current(authority) {}

            bool ValidArguments(std::string_view) const override {
                return true;
            }

            AgentTurnStatus Run(std::uint64_t, std::size_t, const ModelToolIntent &, std::chrono::steady_clock::time_point,
                                std::stop_token, std::string &result) const override {
                ++calls;
                result = "{}";
                current = false;
                return AgentTurnStatus::Completed;
            }
        };
        bool current = true;
        Bridge bridge{current};
        Model model;
        model.action = [](std::size_t, const ModelEventSink &sink, std::stop_token) {
            return Emit(sink, {Intent("first"), Intent("second"), {.kind = ModelEventKind::Completed}});
        };
        AgentTurnRuntime runtime{[&] { return current; }};
        std::vector<AgentToolActivity> events;
        const auto result = runtime.Run(model, &bridge, 59, Request(true), {}, {}, nullptr, {}, [&](AgentToolActivity activity) {
            events.push_back(activity);
        });
        CHECK(result.status == AgentTurnStatus::ContextDenied);
        CHECK(result.messages.empty());
        CHECK(bridge.calls == 1);
        REQUIRE(events.size() == 2);
        CHECK_FALSE(events.front().outcome);
        CHECK(events.back().outcome == AgentTurnStatus::ContextDenied);
    }

    TEST_CASE("Editor MCP operation observation cannot run a queued tool after authority is withdrawn", "[agent][turn]") {
        Tools tools;
        std::stop_source stop;
        unsigned pumps{};
        std::uint64_t observed{};
        auto expected = AgentTurnStatus::Cancelled;
        bool disconnect{};
        SECTION("the observer cancels the queued request") {}
        SECTION("the observer retires the MCP session") {
            disconnect = true;
            expected = AgentTurnStatus::ToolDenied;
        }
        const auto pump = [&] {
            ++pumps;
            const auto pumped = tools.owner->Pump(Mcp::McpOwnerContext::Editor);
            return pumped.HasError() ? Result<void>::Failure(pumped.ErrorValue()) : Result<void>::Success();
        };
        const auto observe = [&](const std::uint64_t operation) {
            observed = operation;
            if (disconnect)
                tools.adapter->Disconnect();
            else
                stop.request_stop();
        };
        const AgentTurnMcp bridge{tools.adapter, {}, pump, observe};
        std::string result;
        const ModelToolIntent intent{"inspect", "scene.inspect", "{}"};
        CHECK(bridge.Run(60, 1, intent, std::chrono::steady_clock::now() + 2s, stop.get_token(), result) == expected);
        CHECK(observed != 0);
        CHECK(pumps == 0);
        CHECK(result.empty());
        REQUIRE(tools.owner->Pump(Mcp::McpOwnerContext::Editor).HasValue());
        CHECK(tools.scene->calls == 0);
    }

    TEST_CASE("Editor Agent cancels queued MCP work when the owner pump throws", "[agent][turn]") {
        Tools tools;
        Model model;
        model.action = [](std::size_t, const ModelEventSink &sink, std::stop_token) {
            return Emit(sink, {Intent("inspect-1"), Intent("inspect-2"), {.kind = ModelEventKind::Completed}});
        };
        auto expected = AgentTurnStatus::ToolFailed;
        SECTION("owner failure") {}
        SECTION("allocation failure") {
            expected = AgentTurnStatus::BudgetExceeded;
        }
        unsigned pumps{};
        const AgentTurnMcp bridge{tools.adapter, {}, [&]() -> Result<void> {
            ++pumps;
            if (expected == AgentTurnStatus::BudgetExceeded)
                throw std::bad_alloc{};
            throw std::runtime_error("Owner pump failed");
        }};
        AgentTurnRuntime runtime;
        std::vector<AgentToolActivity> activity;
        const auto result = runtime.Run(model, &bridge, 61, Request(true), {}, {}, nullptr, {}, [&](const AgentToolActivity event) {
            activity.push_back(event);
        });
        CHECK(result.status == expected);
        CHECK(result.messages.empty());
        CHECK(pumps == 1);
        REQUIRE(activity.size() == 2);
        CHECK_FALSE(activity.front().outcome);
        CHECK(activity.back().outcome == expected);
        REQUIRE(tools.owner->Pump(Mcp::McpOwnerContext::Editor).HasValue());
        CHECK(tools.scene->calls == 0);
    }

    TEST_CASE("Editor Agent deadline cancels the exact still queued authoring tool", "[agent][turn]") {
        Tools tools;
        Model model;
        model.action = [](std::size_t, const ModelEventSink &sink, std::stop_token) {
            return Emit(sink, {Intent("inspect-1"), {.kind = ModelEventKind::Completed}});
        };
        const AgentTurnMcp bridge{tools.adapter};
        AgentTurnRuntime runtime;
        std::vector<AgentToolActivity> activity;
        const auto result = runtime.Run(model, &bridge, 52, Request(true), AgentTurnLimits{.timeout = 30ms}, {}, nullptr, {},
                                        [&](const AgentToolActivity event) {
            activity.push_back(event);
        });
        CHECK(result.status == AgentTurnStatus::TimedOut);
        CHECK(result.messages.empty());
        REQUIRE(activity.size() == 2);
        CHECK_FALSE(activity.front().outcome);
        CHECK(activity.back().outcome == AgentTurnStatus::TimedOut);
        REQUIRE(tools.owner->Pump(Mcp::McpOwnerContext::Editor).HasValue());
        CHECK(tools.scene->calls == 0);
    }

    TEST_CASE("Editor Agent rejects overlapping authoring turns and releases admission on completion", "[agent][turn]") {
        AgentTurnRuntime runtime;
        Model model;
        AgentTurnStatus nested{};
        model.action = [&](std::size_t, const ModelEventSink &sink, std::stop_token) {
            nested = runtime.Run(model, nullptr, 24, Request(), {}).status;
            return Emit(sink, {{.kind = ModelEventKind::TextDelta, .text = "Ready"}, {.kind = ModelEventKind::Completed}});
        };
        CHECK(runtime.Run(model, nullptr, 23, Request(), {}).status == AgentTurnStatus::Completed);
        CHECK(nested == AgentTurnStatus::Busy);
        CHECK(runtime.Run(model, nullptr, 25, Request(), {}).status == AgentTurnStatus::Completed);
        CHECK(model.requests.size() == 2);
    }
}  // namespace Horo::Agent
