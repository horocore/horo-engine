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
                                                {1, AudioSpeakerPreset::Stereo, 48'000, 16}).Value();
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
    const std::array result{pool.Start(first.voice, 1), pool.Start(next, 2), pool.Render(first, 1, false), pool.Restart(first.voice),
                            pool.Retire(first.voice), pool.Start(first.voice, 1), pool.Start(next, 2), pool.Render(first, 1, false),
                            pool.Retire(first.voice), pool.Retire(next)};
    const auto acquired = Horo::Tests::AllocationProbe::Count() - allocations;
    const auto released = Horo::Tests::AllocationProbe::FreeCount() - frees;
    REQUIRE(acquired == 0);
    REQUIRE(released == 0);
    REQUIRE(result == std::array{Status::Ready, Status::Occupied, Status::Rendered, Status::Ready, Status::Ready,
                                 Status::Stale, Status::Ready, Status::Stale, Status::Stale, Status::Ready});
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
