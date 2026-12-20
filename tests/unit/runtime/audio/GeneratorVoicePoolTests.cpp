#include "Horo/Audio/GeneratorVoicePool.h"
#include "MixerTestFixture.h"

using namespace Horo::Tests::MixerFixture;

namespace {
    using Status = GeneratorVoiceStatus;
    const auto AssetKey = Assets::AssetId::Parse("00000000-0000-0000-0000-000000000659").Value();
    const auto Clip = AudioClipId::Create(AssetKey).Value();

    CompiledSoundGenerator Program(GeneratorPayload payload = GeneratorWhiteNoise{}) {
        const auto id = IdOf<GeneratorNodeId>(1);
        const std::array nodes{GeneratorNode{id, payload}};
        const std::array outputs{id, id};
        return CompiledSoundGenerator::Compile({GeneratorAssetId::Create(AssetKey).Value(), 9, 1, nodes, {}, outputs},
                                               {1, AudioSpeakerPreset::Stereo, 48'000, 16})
            .Value();
    }

    GeneratorPoolLimits Limits() {
        return {Owner, 1, 2, 32'768, 1'000'000};
    }
}  // namespace

TEST_CASE("Generator pool advances virtual voices identically and mixes the realized block once", "[generator][pool]") {
    auto pool = GeneratorVoicePool::Prepare(Program(), {}, Limits()).Value();
    auto plan = Plan(Asset());
    Block virtualBlock, reference, output;
    const auto a = Voice(*plan, virtualBlock, 2, 1);
    const auto b = Voice(*plan, reference, 2, 2);
    REQUIRE(pool.Start(a.voice, 42) == Status::Ready);
    REQUIRE(pool.Start(b.voice, 42) == Status::Ready);
    REQUIRE(pool.Render(a, 1, true) == Status::Virtual);
    REQUIRE(pool.Render(b, 1, false) == Status::Rendered);
    const auto initial = reference.left;
    for (auto v : virtualBlock.left)
        REQUIRE(v == 0);
    REQUIRE(pool.Render(a, 1, false) == Status::Rendered);
    REQUIRE(pool.Render(b, 1, false) == Status::Rendered);
    REQUIRE(virtualBlock.left == reference.left);
    REQUIRE(virtualBlock.right == reference.right);
    REQUIRE(virtualBlock.left != initial);
    Publication publication(plan);
    REQUIRE(publication.AdoptAndRender(std::span(&a, 1), output.View()).status == MixerRenderStatus::Rendered);
    REQUIRE(output.left == reference.left);
    REQUIRE(pool.Restart(a.voice) == Status::Ready);
    REQUIRE(pool.Render(a, 1, false) == Status::Rendered);
    REQUIRE(virtualBlock.left == initial);
    ShutDown(*publication.runtime, output);
}

TEST_CASE("Generator pool rejects stale handles without allocating on start render restart or retirement", "[generator][pool]") {
    auto pool = GeneratorVoicePool::Prepare(Program(), {}, Limits()).Value();
    auto plan = Plan(Asset());
    Block block;
    auto first = Voice(*plan, block);
    auto next = first.voice;
    ++next.generation;
    const auto allocations = Horo::Tests::AllocationProbe::Count();
    const auto frees = Horo::Tests::AllocationProbe::FreeCount();
    const std::array result{pool.Start(first.voice, 1), pool.Start(next, 2),          pool.Render(first, 1, false),
                            pool.Restart(first.voice),  pool.Retire(first.voice),     pool.Start(first.voice, 1),
                            pool.Start(next, 2),        pool.Render(first, 1, false), pool.Retire(first.voice),
                            pool.Retire(next)};
    const auto acquired = Horo::Tests::AllocationProbe::Count() - allocations;
    const auto released = Horo::Tests::AllocationProbe::FreeCount() - frees;
    REQUIRE(acquired == 0);
    REQUIRE(released == 0);
    REQUIRE(result == std::array{Status::Ready, Status::Occupied, Status::Rendered, Status::Ready, Status::Ready, Status::Stale,
                                 Status::Ready, Status::Stale, Status::Stale, Status::Ready});
    REQUIRE(pool.Start({Owner, 3, 1}, 0) == Status::Stale);
}

TEST_CASE("Generator pool admits the entire bounded plan and exact pinned resources before rendering", "[generator][pool]") {
    auto program = Program(GeneratorSample{Clip, {1}, 3, true});
    std::array samples{1.0F, 2.0F, -3.0F};
    std::array resources{GeneratorResource{Clip, {1}, 48'000, samples}};
    auto limits = Limits();
    REQUIRE(GeneratorVoicePool::Prepare(program, {}, limits).HasError());
    resources[0].digest[0] = 2;
    REQUIRE(GeneratorVoicePool::Prepare(program, resources, limits).HasError());
    resources[0].digest[0] = 1;
    limits.maximumBytes = 1;
    REQUIRE(GeneratorVoicePool::Prepare(program, resources, limits).HasError());
    limits = Limits();
    limits.maximumBlockOperations = 2 * program.Costs().operationsPerBlock - 1;
    REQUIRE(GeneratorVoicePool::Prepare(program, resources, limits).HasError());
    ++limits.maximumBlockOperations;
    auto pool = GeneratorVoicePool::Prepare(program, resources, limits).Value();
    samples.fill(0);
    Block block;
    auto input = Voice(*Plan(Asset()), block);
    REQUIRE(pool.Start(input.voice, 1) == Status::Ready);
    input.samples.validFrames = 17;
    REQUIRE(pool.Render(input, 1, false) == Status::InvalidBlock);
    input.samples.validFrames = 5;
    block.left[5] = 9;
    REQUIRE(pool.Render(input, 0.5F, false) == Status::Rendered);
    REQUIRE(block.left[0] == 0.5F);
    REQUIRE(block.left[1] == 1);
    REQUIRE(block.right[2] == -1.5F);
    REQUIRE(block.left[3] == 0.5F);
    REQUIRE(block.left[5] == 9);
}

TEST_CASE("Generator gain overflow silences the entire block and retires only that generation", "[generator][pool]") {
    auto program = Program(GeneratorSample{Clip, {1}, 2, false});
    std::array samples{1.0F, std::numeric_limits<float>::max()};
    const std::array resources{GeneratorResource{Clip, {1}, 48'000, samples}};
    auto pool = GeneratorVoicePool::Prepare(program, resources, Limits()).Value();
    Block block;
    auto input = Voice(*Plan(Asset()), block);
    REQUIRE(pool.Start(input.voice, 9) == Status::Ready);
    REQUIRE(pool.Render(input, 2, false) == Status::Fault);
    REQUIRE(pool.Render(input, 1, false) == Status::Stale);
    for (auto v : block.left)
        REQUIRE(v == 0);
    ++input.voice.generation;
    REQUIRE(pool.Start(input.voice, 9) == Status::Ready);
    REQUIRE(pool.Render(input, 1, false) == Status::Rendered);
    REQUIRE(block.left[0] == 1);
}

namespace {
    const auto GateId = IdOf<AudioEventId>(12);
    const auto GainId = IdOf<AudioParameterId>(7);

    CompiledSoundGenerator ScheduledProgram() {
        const auto shape = IdOf<GeneratorNodeId>(1);
        const auto gain = IdOf<GeneratorNodeId>(2);
        const auto scale = IdOf<GeneratorNodeId>(3);
        const std::array nodes{GeneratorNode{shape, GeneratorShape{GateId, {0, 0, 1, 2}}},
                               GeneratorNode{gain, GeneratorParameter{GainId, 0, 1, 0}}, GeneratorNode{scale, GeneratorScale{}}};
        const std::array links{GeneratorLink{IdOf<GeneratorLinkId>(1), shape, scale, 0},
                               GeneratorLink{IdOf<GeneratorLinkId>(2), gain, scale, 1}};
        const std::array outputs{scale, scale};
        GeneratorProfile profile{1, AudioSpeakerPreset::Stereo, 48'000, 16};
        profile.maximumEvents = 3;
        return CompiledSoundGenerator::Compile({GeneratorAssetId::Create(AssetKey).Value(), 9, 1, nodes, links, outputs}, profile).Value();
    }
}  // namespace

TEST_CASE("Generator events apply before their exact sample and preserve ramps across split virtual blocks", "[generator][schedule]") {
    auto pool = GeneratorVoicePool::Prepare(ScheduledProgram(), {}, Limits()).Value();
    auto plan = Plan(Asset());
    Block first, second;
    auto a = Voice(*plan, first, 2, 1);
    auto b = Voice(*plan, second, 2, 2);
    REQUIRE(pool.Start(a.voice, 1) == Status::Ready);
    REQUIRE(pool.Start(b.voice, 1) == Status::Ready);
    std::array events{GeneratorEvent{a.voice, 1, 0, GateId, 1}, GeneratorEvent{a.voice, 1, 1, GainId, 1, 4},
                      GeneratorEvent{a.voice, 6, 0, GateId, 0}};
    a.samples.validFrames = 8;
    const auto allocations = Horo::Tests::AllocationProbe::Count();
    const auto status = pool.RenderScheduled(a, 1, false, events);
    const auto used = Horo::Tests::AllocationProbe::Count() - allocations;
    REQUIRE(status == Status::Rendered);
    REQUIRE(used == 0);
    const std::array expected{0.0F, 0.25F, 0.5F, 0.75F, 1.0F, 1.0F, 0.5F, 0.0F};
    REQUIRE(std::ranges::equal(expected, std::span(first.left).first(8)));
    for (auto &event : events)
        event.voice = b.voice;
    b.samples.validFrames = 3;
    REQUIRE(pool.RenderScheduled(b, 1, true, std::span(events).first(2)) == Status::Virtual);
    REQUIRE(second.left[2] == 0);
    b.samples.validFrames = 5;
    REQUIRE(pool.RenderScheduled(b, 1, false, std::span(events).last(1)) == Status::Rendered);
    REQUIRE(std::ranges::equal(std::span(expected).subspan(3), std::span(second.left).first(5)));
    REQUIRE(pool.RenderScheduled(b, 1, false, events) == Status::InvalidBlock);
}

TEST_CASE("Generator ramps accumulate sub-ULP steps across virtual blocks before retargeting", "[generator][schedule]") {
    auto pool = GeneratorVoicePool::Prepare(ScheduledProgram(), {}, Limits()).Value();
    auto plan = Plan(Asset());
    Block block;
    auto input = Voice(*plan, block, 2, 1);
    REQUIRE(pool.Start(input.voice, 1) == Status::Ready);
    constexpr float start = 0.5F;
    constexpr float delta = 0x1p-20F;  // 16 binary32 steps over 64 frames.
    const std::array events{GeneratorEvent{input.voice, 0, 0, GateId, 1}, GeneratorEvent{input.voice, 0, 1, GainId, start},
                            GeneratorEvent{input.voice, 1, 1, GainId, start + delta, 64}};
    input.samples.validFrames = 16;
    REQUIRE(pool.RenderScheduled(input, 1, true, events) == Status::Virtual);
    REQUIRE(pool.Render(input, 1, false) == Status::Rendered);
    CHECK(block.left[0] == start + delta / 4);
    input.samples.validFrames = 1;
    REQUIRE(pool.Render(input, 1, false) == Status::Rendered);
    CHECK(block.left[0] == start + delta / 2);
    const std::array retarget{GeneratorEvent{input.voice, 33, 1, GainId, 0, 2}};
    input.samples.validFrames = 2;
    REQUIRE(pool.RenderScheduled(input, 1, false, retarget) == Status::Rendered);
    CHECK(block.left[0] == (start + delta / 2) / 2);
    CHECK(block.left[1] == 0.0F);
}

TEST_CASE("Generator rejects a whole invalid event block before mutating state or output", "[generator][schedule]") {
    auto pool = GeneratorVoicePool::Prepare(ScheduledProgram(), {}, Limits()).Value();
    Block block;
    auto voice = Voice(*Plan(Asset()), block);
    REQUIRE(pool.Start(voice.voice, 4) == Status::Ready);
    block.Fill(7);
    std::vector events{GeneratorEvent{voice.voice, 0, 0, GateId, 1}, GeneratorEvent{voice.voice, 0, 1, GainId, 1}};
    SECTION("foreign generation") {
        ++events[1].voice.generation;
    }
    SECTION("unknown pin") {
        events[1].instruction = 4;
    }
    SECTION("not a control") {
        events[1].instruction = 2;
    }
    SECTION("duplicate pin") {
        events[1] = events[0];
    }
    SECTION("reverse order") {
        std::ranges::reverse(events);
    }
    SECTION("wrong identity") {
        events[1].target = IdOf<AudioParameterId>(8);
    }
    SECTION("out of range") {
        events[1].value = 1.1F;
    }
    SECTION("gate ramp") {
        events[0].rampFrames = 1;
    }
    SECTION("next block") {
        events[1].frame = 16;
    }
    SECTION("budget") {
        events.push_back({voice.voice, 1, 0, GateId, 0});
        events.push_back({voice.voice, 2, 0, GateId, 1});
    }
    REQUIRE(pool.RenderScheduled(voice, 1, false, events) == Status::InvalidBlock);
    REQUIRE(block.left[0] == 7);
    const std::array parameter{GeneratorEvent{voice.voice, 0, 1, GainId, 1}};
    REQUIRE(pool.RenderScheduled(voice, 1, false, parameter) == Status::Rendered);
    REQUIRE(block.left[0] == 0);
}

TEST_CASE("Generator rejection identifies the first unaffordable node and clears old details", "[generator][profile]") {
    const auto id = IdOf<GeneratorNodeId>(4);
    const std::array nodes{GeneratorNode{id, GeneratorWhiteNoise{}}};
    const std::array outputs{id, id};
    const SoundGeneratorSource source{GeneratorAssetId::Create(AssetKey).Value(), 9, 1, nodes, {}, outputs};
    auto profile = Program().Profile();
    GeneratorBudgetRejection failure;
    const auto reject = [&](GeneratorBudget axis) {
        REQUIRE(CompiledSoundGenerator::Compile(source, profile, &failure).HasError());
        REQUIRE(failure.dimension == axis);
        REQUIRE(failure.asset == source.asset);
        REQUIRE(failure.revision == 9);
        REQUIRE(failure.required > failure.available);
    };
    profile.maximumStateBytes = 0;
    reject(GeneratorBudget::State);
    REQUIRE(failure.node == id);
    profile.maximumStateBytes = static_cast<std::uint32_t>(failure.required);
    profile.maximumScratchBytes = 3;
    reject(GeneratorBudget::Scratch);
    REQUIRE(failure.node == id);
    profile.maximumScratchBytes = 4;
    profile.maximumOperations = Program().Costs().operationsPerBlock - 1;
    reject(GeneratorBudget::Work);
    REQUIRE(failure.node == id);
    profile.maximumOperations = 0;
    reject(GeneratorBudget::Work);
    REQUIRE_FALSE(failure.node.IsValid());
    profile = Program().Profile();
    const auto plan = CompiledSoundGenerator::Compile(source, profile, &failure).Value();
    REQUIRE(failure.dimension == GeneratorBudget::None);
    auto limits = Limits();
    limits.maximumBlockOperations = 2 * plan.Costs().operationsPerBlock - 1;
    const auto checkDenied = [&](GeneratorBudget axis, const char *code) {
        const auto denied = GeneratorVoicePool::Prepare(plan, {}, limits);
        REQUIRE(denied.HasError());
        REQUIRE(denied.ErrorValue().diagnostics.size() == 1);
        CHECK(denied.ErrorValue().diagnostics.front().code.Value() == code);
        REQUIRE(GeneratorVoicePool::Prepare(plan, {}, limits, &failure).HasError());
        REQUIRE(failure.dimension == axis);
        CHECK(failure.required > failure.available);
    };
    checkDenied(GeneratorBudget::PoolWork, "audio.budget.generator_operations");
    REQUIRE(failure.required == limits.maximumBlockOperations + 1);
    ++limits.maximumBlockOperations;
    limits.maximumBytes = 0;
    checkDenied(GeneratorBudget::PoolBytes, "audio.budget.generator_bytes");
    REQUIRE(failure.asset == plan.Asset());
    REQUIRE_FALSE(failure.node.IsValid());
    limits.maximumBytes = failure.required;
    REQUIRE_FALSE(GeneratorVoicePool::Prepare(plan, {}, limits, &failure).HasError());
    REQUIRE(failure.dimension == GeneratorBudget::None);
}

TEST_CASE("Generator profiling replays a separate voice without consuming live state", "[generator][profile]") {
    const auto a = IdOf<GeneratorNodeId>(1), b = IdOf<GeneratorNodeId>(2), c = IdOf<GeneratorNodeId>(3);
    const std::array nodes{GeneratorNode{a, GeneratorWhiteNoise{}}, GeneratorNode{b, GeneratorWhiteNoise{}},
                           GeneratorNode{c, GeneratorSum{}}};
    const std::array links{GeneratorLink{IdOf<GeneratorLinkId>(1), a, c, 0}, GeneratorLink{IdOf<GeneratorLinkId>(2), b, c, 1}};
    const std::array outputs{c, c};
    const auto plan =
        CompiledSoundGenerator::Compile({GeneratorAssetId::Create(AssetKey).Value(), 9, 1, nodes, links, outputs}, Program().Profile())
            .Value();
    auto pool = GeneratorVoicePool::Prepare(plan, {}, Limits()).Value();
    auto mixer = Plan(Asset());
    Block first, second;
    const auto input = Voice(*mixer, first, 2, 1);
    const auto reference = Voice(*mixer, second, 2, 2);
    REQUIRE(pool.Start(input.voice, 42) == Status::Ready);
    REQUIRE(pool.ProfileOffline(0, 7).HasError());
    REQUIRE(pool.ProfileOffline(17, 7).HasError());
    const auto report = pool.ProfileOffline(16, 7).Value();
    REQUIRE(report.asset == plan.Asset());
    REQUIRE(report.revision == plan.Revision());
    REQUIRE(report.profile.revision == plan.Profile().revision);
    REQUIRE(report.preparedVoices == 2);
    REQUIRE(report.activeVoices == 1);
    REQUIRE(report.nodes.size() == 3);
    REQUIRE(report.nodes.back().node == c);
    REQUIRE(report.elapsedSeconds >= 0);
    REQUIRE(report.overrun == (report.elapsedSeconds * report.profile.sampleRate > report.frames));
    REQUIRE(report.cpuSeconds.value_or(0) >= 0);
    std::uint32_t state{}, scratch{};
    for (const auto &node : report.nodes) {
        state += node.stateBytes;
        scratch += node.scratchBytes;
        REQUIRE(node.cpuSeconds.value_or(0) >= 0);
    }
    REQUIRE(state == plan.Costs().stateBytes);
    REQUIRE(scratch == plan.Costs().scratchBytes);
    REQUIRE(pool.Start(reference.voice, 42) == Status::Ready);
    REQUIRE(pool.Render(input, 1, false) == Status::Rendered);
    REQUIRE(pool.Render(reference, 1, false) == Status::Rendered);
    REQUIRE(first.left == second.left);
    REQUIRE(first.right == second.right);
}

TEST_CASE("Generator profile charges identify the first unaffordable instruction in execution order", "[generator][profile]") {
    const auto sum = IdOf<GeneratorNodeId>(1), first = IdOf<GeneratorNodeId>(2), second = IdOf<GeneratorNodeId>(3);
    const std::array nodes{GeneratorNode{sum, GeneratorSum{}}, GeneratorNode{second, GeneratorWhiteNoise{}},
                           GeneratorNode{first, GeneratorWhiteNoise{}}};
    const std::array links{GeneratorLink{IdOf<GeneratorLinkId>(1), second, sum, 0}, GeneratorLink{IdOf<GeneratorLinkId>(2), first, sum, 1}};
    const std::array outputs{sum, sum};
    const SoundGeneratorSource source{GeneratorAssetId::Create(AssetKey).Value(), 13, 1, nodes, links, outputs};
    auto profile = Program().Profile();
    const auto plan = CompiledSoundGenerator::Compile(source, profile).Value();
    const auto report = GeneratorVoicePool::Prepare(plan, {}, Limits()).Value().ProfileOffline(16, 7).Value();
    REQUIRE(report.nodes.size() == 3);
    REQUIRE(report.nodes.front().node == first);
    REQUIRE(report.nodes[1].node == second);
    REQUIRE(report.nodes.back().node == sum);

    const auto reject = [&](GeneratorBudget axis, GeneratorNodeId expected, std::uint64_t charge) {
        GeneratorBudgetRejection failure;
        REQUIRE(CompiledSoundGenerator::Compile(source, profile, &failure).HasError());
        CHECK(failure.asset == report.asset);
        CHECK(failure.revision == report.revision);
        CHECK(failure.dimension == axis);
        CHECK(failure.node == expected);
        CHECK(failure.required == charge);
        CHECK(failure.available == charge - 1);
    };
    const auto throughSecond = report.nodes[0].stateBytes + report.nodes[1].stateBytes;
    REQUIRE(throughSecond > 0);
    profile.maximumStateBytes = throughSecond - 1;
    reject(GeneratorBudget::State, second, throughSecond);
    profile.maximumStateBytes = report.perVoice.stateBytes;
    profile.maximumScratchBytes = report.perVoice.scratchBytes - 1;
    reject(GeneratorBudget::Scratch, sum, report.perVoice.scratchBytes);
    ++profile.maximumScratchBytes;
    profile.maximumOperations = report.perVoice.operationsPerBlock - 1;
    reject(GeneratorBudget::Work, sum, report.perVoice.operationsPerBlock);
    ++profile.maximumOperations;
    REQUIRE(CompiledSoundGenerator::Compile(source, profile).HasValue());
}
