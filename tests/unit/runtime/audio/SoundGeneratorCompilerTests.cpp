#include "Horo/Audio/SoundGeneratorCompiler.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <limits>

namespace Horo::Audio {
    namespace {
        GeneratorNodeId NodeId(std::uint64_t id) {
            return GeneratorNodeId::Create(id).Value();
        }

        GeneratorLink Edge(std::uint64_t id, std::uint64_t from, std::uint64_t to, std::uint8_t port) {
            return {GeneratorLinkId::Create(id).Value(), NodeId(from), NodeId(to), port};
        }

        struct GraphFixture final {
            GeneratorAssetId asset =
                GeneratorAssetId::Create(Assets::AssetId::Parse("00000000-0000-0000-0000-000000000656").Value()).Value();
            GeneratorProfile profile{7, AudioSpeakerPreset::Mono, 48'000, 32};
            std::vector<GeneratorNode> nodes{{NodeId(4), GeneratorScale{}},
                                             {NodeId(2), GeneratorTone{}},
                                             {NodeId(3), GeneratorParameter{AudioParameterId::Create(2).Value(), 0, 1, 0.5F}},
                                             {NodeId(1), GeneratorConstant{440}}};
            std::vector<GeneratorLink> links{Edge(2, 2, 4, 0), Edge(1, 1, 2, 0), Edge(3, 3, 4, 1)};
            std::vector<GeneratorNodeId> outputs{NodeId(4)};

            Result<CompiledSoundGenerator> Compile(std::uint32_t schema = 1) const {
                return CompiledSoundGenerator::Compile({asset, 1, schema, nodes, links, outputs}, profile);
            }
        };

        /** @brief Descending IDs force topology to override source identity order. Both pins depend on the same cell. */
        void AppendProduct(GraphFixture &graph) {
            const auto previous = graph.nodes.back().id.Value();
            const auto next = previous - 1;
            const auto link = 2 * graph.nodes.size();
            graph.nodes.push_back({NodeId(next), GeneratorProduct{}});
            graph.links.push_back(Edge(link - 1, previous, next, 0));
            graph.links.push_back(Edge(link, previous, next, 1));
            graph.outputs.front() = NodeId(next);
        }
    }  // namespace

    TEST_CASE("Generator cook is invariant to source order and uses smallest ready identity", "[audio][generator-compiler]") {
        GraphFixture graph;
        const auto first = graph.Compile().Value();
        REQUIRE(first.Instructions().size() == 4);
        for (std::size_t i = 0; i < 4; ++i) {
            REQUIRE(first.Instructions()[i].node.id.Value() == i + 1);
            REQUIRE(first.Instructions()[i].stateOffset % 16 == 0);
        }
        REQUIRE(first.Outputs()[0] == 3);
        REQUIRE(first.Costs().parameters == 1);
        std::ranges::sort(graph.nodes, {}, &GeneratorNode::id);
        do {
            std::ranges::reverse(graph.links);
            const auto other = graph.Compile().Value();
            REQUIRE(std::ranges::equal(first.Bytes(), other.Bytes()));
        } while (std::ranges::next_permutation(graph.nodes, {}, &GeneratorNode::id).found);
        graph.nodes.front().payload = GeneratorConstant{220};
        REQUIRE_FALSE(std::ranges::equal(first.Bytes(), graph.Compile().Value().Bytes()));
        REQUIRE(std::get<GeneratorConstant>(first.Instructions()[0].node.payload).value == 440);
    }

    TEST_CASE("Generator compiler resolves both pins at maximum graph depth", "[audio][generator-compiler]") {
        GraphFixture graph;
        graph.nodes = {{NodeId(std::numeric_limits<std::uint64_t>::max()), GeneratorWhiteNoise{}}};
        graph.links.clear();
        while (graph.nodes.size() < MaximumGeneratorNodes)
            AppendProduct(graph);

        SECTION("A full chain is canonical even when every input is listed after its consumer") {
            const auto compiled = graph.Compile();
            REQUIRE(compiled.HasValue());
            const auto &plan = compiled.Value();
            REQUIRE(plan.Instructions().size() == MaximumGeneratorNodes);
            REQUIRE(plan.Outputs().size() == 1);
            REQUIRE(plan.Outputs().front() == MaximumGeneratorNodes - 1);
            for (std::size_t i = 1; i < MaximumGeneratorNodes; ++i) {
                const auto &step = plan.Instructions()[i];
                REQUIRE(step.node.id == graph.nodes[i].id);
                REQUIRE(step.inputs[0] == i - 1);
                REQUIRE(step.inputs[1] == i - 1);
            }
            std::ranges::reverse(graph.nodes);
            std::ranges::reverse(graph.links);
            const auto reordered = graph.Compile();
            REQUIRE(reordered.HasValue());
            CHECK(std::ranges::equal(plan.Bytes(), reordered.Value().Bytes()));
        }
        SECTION("A back edge through every product blocks activation") {
            graph.links.front().source = graph.outputs.front();
            CHECK(graph.Compile().HasError());
        }
        SECTION("One extra product exceeds only the node ceiling") {
            AppendProduct(graph);
            REQUIRE(graph.links.size() == graph.profile.maximumLinks);
            GeneratorBudgetRejection denial;
            const SoundGeneratorSource source{graph.asset, 1, 1, graph.nodes, graph.links, graph.outputs};
            REQUIRE(CompiledSoundGenerator::Compile(source, graph.profile, &denial).HasError());
            CHECK(denial.dimension == GeneratorBudget::Nodes);
            CHECK(denial.required == MaximumGeneratorNodes + 1);
            CHECK(denial.available == MaximumGeneratorNodes);
        }
    }

    TEST_CASE("Generator rejects cycles invalid pins and impossible source identities", "[audio][generator-compiler]") {
        GraphFixture graph;
        SECTION("self") {
            graph.links[0].source = NodeId(4);
        }
        SECTION("two-node cycle") {
            graph.nodes[1].payload = GeneratorScale{};
            graph.links = {Edge(1, 4, 2, 0), Edge(2, 1, 2, 1), Edge(3, 2, 4, 0), Edge(4, 3, 4, 1)};
        }
        SECTION("multiple writers") {
            graph.links.push_back(Edge(4, 1, 4, 1));
        }
        SECTION("duplicate link ID") {
            graph.links[0].id = graph.links[1].id;
        }
        SECTION("wrong rate") {
            graph.links[0].source = NodeId(1);
        }
        SECTION("absent port") {
            graph.links[1].input = 1;
        }
        SECTION("missing input") {
            graph.links.pop_back();
        }
        SECTION("unknown source") {
            graph.links[0].source = NodeId(100);
        }
        SECTION("ambiguous identity") {
            graph.nodes[0].id = graph.nodes[1].id;
        }
        SECTION("unreachable node") {
            graph.nodes.push_back({NodeId(8), GeneratorWhiteNoise{}});
        }
        SECTION("scalar output") {
            graph.outputs[0] = NodeId(3);
        }
        SECTION("frequency above Nyquist") {
            graph.nodes.back().payload = GeneratorConstant{24'001};
        }
        SECTION("nonfinite") {
            graph.nodes.back().payload = GeneratorConstant{std::numeric_limits<float>::infinity()};
        }
        SECTION("unknown layout") {
            graph.profile.layout = AudioSpeakerPreset::FivePointOne;
        }
        SECTION("zero identity") {
            graph.asset = {};
        }
        REQUIRE(graph.Compile().HasError());
    }

    TEST_CASE("Generator admits exact cost ceilings and rejects even a one-unit deficit", "[audio][generator-compiler]") {
        GraphFixture graph;
        const auto cost = graph.Compile().Value().Costs();
        graph.profile.maximumStateBytes = cost.stateBytes;
        graph.profile.maximumScratchBytes = cost.scratchBytes;
        graph.profile.maximumOperations = cost.operationsPerBlock;
        graph.profile.maximumNodes = 4;
        graph.profile.maximumLinks = 3;
        REQUIRE(graph.Compile().HasValue());
        REQUIRE(graph.Compile(2).HasError());
        SECTION("state") {
            --graph.profile.maximumStateBytes;
        }
        SECTION("scratch") {
            --graph.profile.maximumScratchBytes;
        }
        SECTION("work") {
            --graph.profile.maximumOperations;
        }
        SECTION("nodes") {
            --graph.profile.maximumNodes;
        }
        SECTION("edges") {
            --graph.profile.maximumLinks;
        }
        REQUIRE(graph.Compile().HasError());
    }

    TEST_CASE("Generator pins sample digest and envelope release across ordered stereo outputs", "[audio][generator-compiler]") {
        GraphFixture graph;
        graph.profile.layout = AudioSpeakerPreset::Stereo;
        const auto clip = AudioClipId::Create(graph.asset.Asset()).Value();
        graph.nodes = {{NodeId(1), GeneratorSample{clip, {1}, 123, false}},
                       {NodeId(2), GeneratorShape{AudioEventId::Create(5).Value(), {1, 2, 0.5F, 13}}},
                       {NodeId(3), GeneratorProduct{}}};
        graph.links = {Edge(1, 1, 3, 0), Edge(2, 2, 3, 1)};
        graph.outputs = {NodeId(3), NodeId(1)};
        const auto first = graph.Compile().Value();
        REQUIRE(first.Costs().tailFrames == 13);
        REQUIRE(first.Costs().resources == 1);
        REQUIRE(first.Costs().triggers == 1);
        REQUIRE(first.Outputs()[0] == 2);
        REQUIRE(first.Outputs()[1] == 0);
        auto &digest = std::get<GeneratorSample>(graph.nodes[0].payload).digest;
        digest[0] = 2;
        REQUIRE_FALSE(std::ranges::equal(first.Bytes(), graph.Compile().Value().Bytes()));
        digest.fill(0);
        REQUIRE(graph.Compile().HasError());
    }
}  // namespace Horo::Audio
