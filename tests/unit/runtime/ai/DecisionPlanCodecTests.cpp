#include "DecisionGraphCompilerTestSupport.h"

#include <algorithm>

namespace Horo::AI {
    namespace {
        TEST_CASE("Blackboard schema wire round-trips exact typed defaults and rejects invalid framing", "[unit][ai][codec]") {
            using DecisionGraphTestSupport::MakeIdentity;
            BlackboardCollectionValue scores{.elementKind = BlackboardValueKind::SignedInteger, .count = 2};
            scores.elements[0] = std::int64_t{-17};
            scores.elements[1] = std::int64_t{91};
            const std::array keys{BlackboardKeyDescriptor{.key = MakeIdentity<BlackboardKeyId>(7),
                                                          .kind = BlackboardValueKind::SignedInteger,
                                                          .cardinality = BlackboardValueCardinality::Collection,
                                                          .maximumCollectionElements = 3,
                                                          .access = BlackboardKeyAccess::ReadOnly,
                                                          .defaultValue = BlackboardValue{scores}},
                                  BlackboardKeyDescriptor{.key = MakeIdentity<BlackboardKeyId>(3),
                                                          .kind = BlackboardValueKind::WorldCoordinate,
                                                          .defaultValue = BlackboardValue{BlackboardScalarValue{
                                                              Math::WorldCoordinate64::FromMillimeters(-1, 2, 49)}}},
                                  BlackboardKeyDescriptor{.key = MakeIdentity<BlackboardKeyId>(6),
                                                          .presence = BlackboardKeyPresence::Optional}};
            auto schema =
                BlackboardSchema::Capture({MakeIdentity<BlackboardSchemaId>(501), 9, BlackboardUnknownValuePolicy::PreserveOpaque, keys});
            REQUIRE(schema.HasValue());
            const auto encoded = BlackboardSchemaCodec::Encode(schema.Value());
            REQUIRE(encoded.HasValue());
            const auto decoded = BlackboardSchemaCodec::Decode(encoded.Value());
            REQUIRE(decoded.HasValue());
            CHECK(decoded.Value().Identity() == schema.Value().Identity());
            CHECK(decoded.Value().Version() == 9);
            CHECK(decoded.Value().UnknownValuePolicy() == BlackboardUnknownValuePolicy::PreserveOpaque);
            CHECK(std::ranges::equal(decoded.Value().Keys(), schema.Value().Keys()));
            CHECK(BlackboardSchemaCodec::Encode(decoded.Value()).Value() == encoded.Value());
            for (std::size_t n = 0; n < encoded.Value().size(); ++n)
                CHECK(BlackboardSchemaCodec::Decode(std::span{encoded.Value()}.first(n)).HasError());
            auto extra = encoded.Value();
            extra.push_back(0);
            CHECK(BlackboardSchemaCodec::Decode(extra).HasError());
        }

        using namespace DecisionGraphTestSupport;

        TEST_CASE("Decision source and cooked codecs canonicalize actual graph order and reproduce executable identity",
                  "[ai][decision-codec]") {
            Fixture fixture;
            std::array sources{CallingMachine(1, 2, DecisionPlanKind::BehaviorTree), TaskTree(2)};
            auto first = DecisionPlanCodec::EncodeSource(sources, Graph(1));
            REQUIRE(first.HasValue());
            std::ranges::reverse(sources);
            auto second = DecisionPlanCodec::EncodeSource(sources, Graph(1));
            REQUIRE(second.HasValue());
            CHECK(first.Value() == second.Value());
            DecisionGraphAssetId root;
            auto decoded = DecisionPlanCodec::DecodeSource(first.Value(), root);
            REQUIRE(decoded.HasValue());
            CHECK(root == Graph(1));
            auto plan = fixture.Compile(decoded.Value(), 1);
            auto cooked = DecisionPlanCodec::EncodeCooked(*plan);
            REQUIRE(cooked.HasValue());
            CHECK(plan->Digest() == ComputeSha256(std::as_bytes(std::span{cooked.Value()})));
            auto loaded = DecisionPlanCodec::DecodeCooked(cooked.Value(), fixture.Environment());
            REQUIRE(loaded.HasValue());
            REQUIRE(loaded.Value().plan);
            CHECK(loaded.Value().plan->Digest() == plan->Digest());
            CHECK(loaded.Value().plan->Storage().coreInstanceBytes == plan->Storage().coreInstanceBytes);
            auto instance = fixture.Instance(loaded.Value().plan);
            CHECK(fixture.Step(*instance, 1) == AiTaskState::Running);
            CHECK(fixture.Step(*instance, 2) == AiTaskState::Succeeded);
        }

        TEST_CASE("Decision cooked encoding enforces the requested closure limits", "[ai][decision-codec]") {
            Fixture fixture;
            const std::array sources{CallingMachine(1, 2, DecisionPlanKind::BehaviorTree), TaskTree(2)};
            const auto plan = fixture.Compile(sources, 1);
            const auto &storage = plan->Storage();
            const auto nodeCount = plan->Graphs()[0].bindings->Nodes().size() + plan->Graphs()[1].bindings->Nodes().size();
            const auto coreBytes = storage.compiledBytes + storage.coreInstanceBytes + storage.scratchBytes;
            const auto providerBytes = storage.nativeDeclaredBytes + storage.enforcedVmBytes;
            DecisionCodecLimits limits{.compilation = {.maximumAssets = sources.size(),
                                                       .maximumNodes = nodeCount,
                                                       .maximumCallDepth = storage.maximumCallDepth,
                                                       .maximumOccurrences = storage.occurrences,
                                                       .maximumExecutionDepth = storage.maximumExecutionDepth,
                                                       .maximumTaskSlots = storage.taskSlots,
                                                       .maximumCoreBytes = coreBytes,
                                                       .maximumProviderBytes = providerBytes,
                                                       .memoryPolicy = DecisionMemoryPolicy::IncludeTrustedDeclarations}};
            const auto encoded = DecisionPlanCodec::EncodeCooked(*plan, limits);
            REQUIRE(encoded.HasValue());
            const auto loaded = DecisionPlanCodec::DecodeCooked(encoded.Value(), fixture.Environment(), limits);
            REQUIRE(loaded.HasValue());
            REQUIRE(loaded.Value().plan);
            CHECK(loaded.Value().plan->Digest() == plan->Digest());

            SECTION("asset count") {
                --limits.compilation.maximumAssets;
            }
            SECTION("node count") {
                --limits.compilation.maximumNodes;
            }
            SECTION("call depth") {
                --limits.compilation.maximumCallDepth;
            }
            SECTION("occurrence count") {
                --limits.compilation.maximumOccurrences;
            }
            SECTION("execution depth") {
                --limits.compilation.maximumExecutionDepth;
            }
            SECTION("task slots") {
                --limits.compilation.maximumTaskSlots;
            }
            SECTION("core storage") {
                --limits.compilation.maximumCoreBytes;
            }
            SECTION("provider storage") {
                --limits.compilation.maximumProviderBytes;
            }
            auto expected = AIErrors::DecisionAssetLimitExceeded.code.Value();
            SECTION("provider memory policy") {
                limits.compilation.memoryPolicy = DecisionMemoryPolicy::EnforcedTotal;
                expected = AIErrors::RuntimeUnavailable.code.Value();
            }
            const auto refused = DecisionPlanCodec::EncodeCooked(*plan, limits);
            REQUIRE(refused.HasError());
            CHECK(refused.ErrorValue().code.Value() == expected);
        }

        TEST_CASE("Unknown authored nodes and opaque values remain inspectable but cannot become an executable plan",
                  "[ai][decision-codec]") {
            Fixture fixture;
            auto unknown = TreeNode(2, DecisionControlKind::Task);
            unknown.kind = BehaviorTreeNodeKind::Unknown;
            unknown.control.kind = DecisionControlKind::Unspecified;
            unknown.type = MakeIdentity<BehaviorTreeNodeTypeId>(777);
            unknown.task = {};
            unknown.properties.push_back({MakeIdentity<BehaviorTreePropertyId>(9), "unknown", BehaviorTreePropertyKind::Opaque,
                                          BehaviorTreeOpaqueProperty{1, {1, 2, 3}}});
            const auto graph = Tree(1, {TreeNode(1, DecisionControlKind::Root), unknown}, {Edge(1, 1, 2)});
            auto encoded = DecisionPlanCodec::EncodeSource(std::span{&graph, 1}, Graph(1));
            REQUIRE(encoded.HasValue());
            DecisionGraphAssetId root;
            auto decoded = DecisionPlanCodec::DecodeSource(encoded.Value(), root);
            REQUIRE(decoded.HasValue());
            const auto &inspected = *std::get<std::shared_ptr<const BehaviorTreeAsset>>(decoded.Value()[0].body);
            CHECK(inspected.UnknownNodeCount() == 1);
            CHECK(inspected.UnknownPropertyCount() == 1);
            CHECK(inspected.Nodes().size() == 2);
            auto candidate = DecisionGraphCompiler::Compile(root, decoded.Value(), fixture.Environment());
            REQUIRE(candidate.HasValue());
            CHECK_FALSE(candidate.Value().plan);
            CHECK(candidate.Value().validation.HasErrors());
            CHECK(fixture.probe.factories == 0);
            auto preserved = DecisionPlanCodec::EncodeSource(decoded.Value(), root);
            REQUIRE(preserved.HasValue());
            CHECK(preserved.Value() == encoded.Value());
        }

        TEST_CASE("Decision source preserves typed EQS output through cook and requires a writable declaration", "[ai][decision-codec]") {
            Fixture fixture;
            const auto key = MakeIdentity<BlackboardKeyId>(4);
            const BehaviorTreeQueryOutput output{MakeIdentity<QueryId>(20),
                                                 MakeIdentity<QueryResultSchemaId>(21),
                                                 2,
                                                 MakeIdentity<QueryItemTypeId>(23),
                                                 key,
                                                 90};
            const BehaviorTreeProperty property{MakeIdentity<BehaviorTreePropertyId>(9), "Query output",
                                                BehaviorTreePropertyKind::QueryOutput, output};
            auto task = TreeNode(2, DecisionControlKind::Task);
            task.properties.push_back(property);
            bool writable{};
            bool explicitlyAuthored{true};
            const auto addWritable = [&] {
                task.requirements.push_back({.key = key,
                                             .kind = BlackboardValueKind::WorldCoordinate,
                                             .access = BlackboardKeyAccess::ReadWrite,
                                             .source = Location()});
            };
            SECTION("the task declares its writable output") {
                writable = true;
                addWritable();
            }
            SECTION("the task cannot assume an undeclared output") {
                CHECK(task.requirements.empty());
            }
            SECTION("a registered default cannot stand in for the authored binding") {
                writable = true;
                explicitlyAuthored = false;
                task.properties.clear();
                addWritable();
            }
            const auto graph = Tree(1, {TreeNode(1, DecisionControlKind::Root), task}, {Edge(1, 1, 2)});
            const auto encoded = DecisionPlanCodec::EncodeSource(std::span{&graph, 1}, Graph(1));
            REQUIRE(encoded.HasValue());
            DecisionGraphAssetId root;
            const auto decoded = DecisionPlanCodec::DecodeSource(encoded.Value(), root);
            REQUIRE(decoded.HasValue());
            CHECK(DecisionPlanCodec::EncodeSource(decoded.Value(), root).Value() == encoded.Value());
            const auto &tree = *std::get<std::shared_ptr<const BehaviorTreeAsset>>(decoded.Value().front().body);
            CHECK(tree.Nodes().back().properties == task.properties);

            auto registration = Registration(fixture.probe);
            registration.contract.properties.push_back(property);
            const auto generation = DecisionNodeGeneration::Capture(std::span{&registration, 1}, fixture.admission);
            REQUIRE(generation.HasValue());
            const std::array keys{BlackboardKeyDescriptor{.key = key,
                                                          .kind = BlackboardValueKind::WorldCoordinate,
                                                          .presence = BlackboardKeyPresence::Optional}};
            auto schema = BlackboardSchema::Capture({.identity = SchemaId(), .keys = keys});
            REQUIRE(schema.HasValue());
            const DecisionCompilationEnvironment environment{generation.Value(),
                                                             {std::make_shared<const BlackboardSchema>(std::move(schema).Value())}};
            const auto compiled = DecisionGraphCompiler::Compile(root, decoded.Value(), environment);
            REQUIRE(compiled.HasValue());
            if (writable && explicitlyAuthored) {
                const auto plan = compiled.Value().plan;
                REQUIRE(plan);
                const auto graphs = plan->Graphs();
                REQUIRE(graphs.size() == 1);
                const auto &configuration = graphs.front().providerProperties;
                REQUIRE(configuration.size() == 1);
                CHECK(configuration.front().properties == std::vector{property});
                auto cooked = DecisionPlanCodec::EncodeCooked(*plan);
                REQUIRE(cooked.HasValue());
                const auto reopened = DecisionPlanCodec::DecodeCooked(cooked.Value(), environment);
                REQUIRE(reopened.HasValue());
                REQUIRE(reopened.Value().plan);
                CHECK(reopened.Value().plan->Digest() == plan->Digest());
            } else {
                CHECK_FALSE(compiled.Value().plan);
                CHECK(compiled.Value().validation.HasErrors());
            }
            CHECK(fixture.probe.factories == 0);
        }

        TEST_CASE("Decision source transport rejects malformed typed property values without altering authored input",
                  "[ai][decision-codec]") {
            Fixture fixture;
            auto source = TerminalMachine(1);
            auto &state = std::get<StateMachineAssetDescriptor>(source.body).states[0];
            state.entry = MakeIdentity<TaskId>(6001);
            state.entryProvider = StateMachineProviderAction{{.id = Node(10), .type = Type(501), .source = Location()},
                                                             {{MakeIdentity<BehaviorTreePropertyId>(4), "invalid",
                                                               BehaviorTreePropertyKind::Boolean, std::int64_t{1}}}};
            auto encoded = DecisionPlanCodec::EncodeSource(std::span{&source, 1}, Graph(1));
            CHECK(encoded.HasError());
            CHECK(std::get<std::int64_t>(state.entryProvider->properties[0].value) == 1);
            CHECK(fixture.probe.factories == 0);
        }

        TEST_CASE("Decision saves refuse state machine references that would disappear or fail on reload", "[ai][decision-codec]") {
            auto source = CallingMachine(1, 2, DecisionPlanKind::BehaviorTree);
            auto &machine = std::get<StateMachineAssetDescriptor>(source.body);
            auto &state = machine.states.front();
            auto &transition = machine.transitions.front();
            SECTION("entry") {
                state.entry = TaskId{};
            }
            SECTION("update") {
                state.update = TaskId{};
            }
            SECTION("exit") {
                state.exit = TaskId{};
            }
            SECTION("event must not become an unconditional transition") {
                transition.event = StateMachineEventId{};
            }
            SECTION("idle child outcome cannot be reopened") {
                transition.childOutcome = AiTaskState::Idle;
            }
            const auto encoded = DecisionPlanCodec::EncodeSource(std::span{&source, 1}, Graph(1));
            TestSupport::ExpectError(encoded, AIErrors::DecisionAssetSchemaInvalid);
        }

        TEST_CASE("Decision saves preserve present and absent state machine references", "[ai][decision-codec]") {
            auto source = CallingMachine(1, 2, DecisionPlanKind::BehaviorTree);
            auto &machine = std::get<StateMachineAssetDescriptor>(source.body);
            machine.states.front().entry = MakeIdentity<TaskId>(6001);
            machine.transitions.front().event = MakeIdentity<StateMachineEventId>(42);
            const auto encoded = DecisionPlanCodec::EncodeSource(std::span{&source, 1}, Graph(1));
            REQUIRE(encoded.HasValue());
            DecisionGraphAssetId root;
            const auto decoded = DecisionPlanCodec::DecodeSource(encoded.Value(), root);
            REQUIRE(decoded.HasValue());
            const auto &reopened = std::get<StateMachineAssetDescriptor>(decoded.Value().front().body);
            CHECK(reopened.states.front().entry == machine.states.front().entry);
            CHECK_FALSE(reopened.states.front().update.has_value());
            CHECK_FALSE(reopened.states.front().exit.has_value());
            CHECK(reopened.transitions.front().event == machine.transitions.front().event);
            CHECK(reopened.transitions.front().childOutcome == AiTaskState::Succeeded);
        }

        TEST_CASE("Every truncated decision source or cooked prefix rejects without returning partial authority", "[ai][decision-codec]") {
            Fixture fixture;
            const std::array sources{TaskTree(1)};
            auto source = DecisionPlanCodec::EncodeSource(sources, Graph(1));
            REQUIRE(source.HasValue());
            auto plan = fixture.Compile(sources, 1);
            auto cooked = DecisionPlanCodec::EncodeCooked(*plan);
            REQUIRE(cooked.HasValue());
            for (std::size_t count = 0; count < source.Value().size(); ++count) {
                auto root = Graph(999);
                auto result = DecisionPlanCodec::DecodeSource(std::span{source.Value()}.first(count), root);
                CHECK(result.HasError());
                CHECK(root == Graph(999));
            }
            for (std::size_t count = 0; count < cooked.Value().size(); ++count)
                CHECK(DecisionPlanCodec::DecodeCooked(std::span{cooked.Value()}.first(count), fixture.Environment()).HasError());
            CHECK(fixture.probe.factories == 0);
        }

        TEST_CASE("Decision cooked admission rejects forged layout even after its transport digest was recomputed",
                  "[ai][decision-codec]") {
            Fixture fixture;
            const std::array sources{TaskTree(1)};
            auto plan = fixture.Compile(sources, 1);
            auto encoded = DecisionPlanCodec::EncodeCooked(*plan);
            REQUIRE(encoded.HasValue());
            auto forged = encoded.Value();
            REQUIRE(forged.size() > 48);
            forged.back() ^= 1;  // The final canonical layout field is the task-slot declaration.
            const auto digest = ComputeSha256(std::as_bytes(std::span{forged}.subspan(48)));
            std::ranges::copy(digest.bytes, forged.begin() + 12);
            CHECK(DecisionPlanCodec::DecodeCooked(forged, fixture.Environment()).HasError());
            CHECK(fixture.probe.factories == 0);
        }

        TEST_CASE("Decision codec rejects future versions trailing bytes and mismatched actual runtime environment",
                  "[ai][decision-codec]") {
            Fixture fixture;
            const std::array sources{TaskTree(1)};
            auto source = DecisionPlanCodec::EncodeSource(sources, Graph(1));
            REQUIRE(source.HasValue());
            auto plan = fixture.Compile(sources, 1);
            auto cooked = DecisionPlanCodec::EncodeCooked(*plan);
            REQUIRE(cooked.HasValue());
            SECTION("future source version") {
                auto future = source.Value();
                future[8] = 2;
                auto root = Graph(999);
                CHECK(DecisionPlanCodec::DecodeSource(future, root).HasError());
                CHECK(root == Graph(999));
            }
            SECTION("future cooked version") {
                auto future = cooked.Value();
                future[8] = 2;
                CHECK(DecisionPlanCodec::DecodeCooked(future, fixture.Environment()).HasError());
            }
            SECTION("trailing bytes") {
                auto trailing = cooked.Value();
                trailing.push_back(0);
                CHECK(DecisionPlanCodec::DecodeCooked(trailing, fixture.Environment()).HasError());
            }
            SECTION("incompatible runtime layout") {
                auto environment = fixture.Environment();
                ++environment.runtimeLayoutVersion;
                CHECK(DecisionPlanCodec::DecodeCooked(cooked.Value(), environment).HasError());
            }
            SECTION("no provider authority recovered from bytes") {
                auto environment = fixture.Environment();
                environment.nodes.reset();
                CHECK(DecisionPlanCodec::DecodeCooked(cooked.Value(), environment).HasError());
            }
        }
    }  // namespace
}  // namespace Horo::AI
