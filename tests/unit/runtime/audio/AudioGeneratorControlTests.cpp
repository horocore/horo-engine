#include "Horo/Audio/AudioFrontend.h"
#include "Horo/Audio/GeneratorVoicePool.h"
#include "Horo/Audio/ScheduledAudioCommandBatch.h"
#include "MixerTestFixture.h"

using namespace Horo::Tests::MixerFixture;

namespace {
    const auto AssetKey = Assets::AssetId::Parse("00000000-0000-0000-0000-000000000660").Value();
    const auto Gate = IdOf<AudioEventId>(12);
    const auto Gain = IdOf<AudioParameterId>(12);
    const AudioCommandTarget Target{AudioCommandTargetKind::ExactSampleFrame, 128, 2, 1};
    const AudioSampleClock Clock{Owner, Scope.epoch, 2, 1, 128, 48'000, {1, 1}};
    const AudioGeneratorRequest Request{{Owner, 1, 3}, AssetKey, 9, 15};
    const std::array Controls{AudioGeneratorValue{Gain, 1, 2}, AudioGeneratorValue{Gate, 1, 0}};

    CompiledSoundGenerator Program() {
        const auto shape = IdOf<GeneratorNodeId>(1);
        const auto gain = IdOf<GeneratorNodeId>(2);
        const auto scale = IdOf<GeneratorNodeId>(3);
        const std::array nodes{GeneratorNode{shape, GeneratorShape{Gate, {0, 0, 1, 0}}},
                               GeneratorNode{gain, GeneratorParameter{Gain, 0, 1, 0}}, GeneratorNode{scale, GeneratorScale{}}};
        const std::array links{GeneratorLink{IdOf<GeneratorLinkId>(1), shape, scale, 0},
                               GeneratorLink{IdOf<GeneratorLinkId>(2), gain, scale, 1}};
        const std::array outputs{scale, scale};
        return CompiledSoundGenerator::Compile({GeneratorAssetId::Create(AssetKey).Value(), 9, 1, nodes, links, outputs},
                                               {1, AudioSpeakerPreset::Stereo, 48'000, 16})
            .Value();
    }
}  // namespace

TEST_CASE("Generator control stages one exact numeric request and produces one accepted result", "[audio][generator-control]") {
    auto program = Program();
    auto pool = GeneratorVoicePool::Prepare(program, {}, {Owner, 1, 1, 4096, 100'000}).Value();
    auto staging = Staging();
    ScheduledAudioCommandBatch batch;
    REQUIRE(AudioFrontend::PrepareGeneratorBatch(program, Scope, Request, Controls, Target, batch));
    REQUIRE(batch.commandCount == 2);
    REQUIRE(std::get<AudioGeneratorCommand>(batch.commands[0].payload).instruction == 0);
    AudioCommand reference;
    const AudioMemoryHandle handle{Owner, IdOf<AudioMemoryPoolId>(45), 1, 1};
    REQUIRE(MakeScheduledAudioBatchCommand(batch, handle, reference) == ScheduledAudioCommandBatchStatus::Ok);
    REQUIRE(staging.Submit(reference).status == AudioCommandStagingStatus::Ok);
    auto record = ConsumePublished(staging);
    REQUIRE(std::get<AudioScheduledBatchCommand>(record.command.payload).storage == handle);
    REQUIRE(pool.Start(Request.voice, 8) == GeneratorVoiceStatus::Ready);
    Block block;
    const MixerVoiceInput output{Request.voice, 1, 0, block.View(2)};
    const auto allocations = Horo::Tests::AllocationProbe::Count();
    const auto result = pool.ApplyBatch(Scope, Clock, batch);
    const auto render = pool.Render(output, 1, false);
    const auto used = Horo::Tests::AllocationProbe::Count() - allocations;
    REQUIRE(used == 0);
    REQUIRE(result.status == GeneratorVoiceStatus::Ready);
    REQUIRE(result.request == Request);
    REQUIRE(result.sampleFrame == 128);
    REQUIRE(render == GeneratorVoiceStatus::Rendered);
    REQUIRE(block.left[0] == 0.5F);
    REQUIRE(block.right[1] == 1);
    REQUIRE(pool.ApplyBatch(Scope, Clock, batch).status == GeneratorVoiceStatus::Stale);
}

TEST_CASE("Generator frontend rejects unbound out-of-range and conflicting targets atomically", "[audio][generator-control]") {
    auto request = Request;
    auto values = Controls;
    auto target = Target;
    SECTION("foreign asset") {
        request.asset = {};
    }
    SECTION("stale revision") {
        ++request.revision;
    }
    SECTION("missing request") {
        request.requestId = 0;
    }
    SECTION("duplicate") {
        values[1] = values[0];
    }
    SECTION("unknown parameter") {
        values[0].target = IdOf<AudioParameterId>(13);
    }
    SECTION("gate smoothing") {
        values[1].rampFrames = 2;
    }
    SECTION("invalid gate") {
        values[1].value = 0.1F;
    }
    SECTION("invalid gain") {
        values[0].value = 2;
    }
    SECTION("missing exact clock") {
        target.clockGeneration = 0;
    }
    ScheduledAudioCommandBatch batch;
    batch.commandCount = 9;
    REQUIRE_FALSE(AudioFrontend::PrepareGeneratorBatch(Program(), Scope, request, values, target, batch));
    REQUIRE(batch.commandCount == 9);
}

TEST_CASE("Generator callback validates every operation and rejects clock changes before mutation", "[audio][generator-control]") {
    const auto program = Program();
    auto pool = GeneratorVoicePool::Prepare(program, {}, {Owner, 1, 1, 4096, 100'000}).Value();
    REQUIRE(pool.Start(Request.voice, 8) == GeneratorVoiceStatus::Ready);
    ScheduledAudioCommandBatch batch;
    REQUIRE(AudioFrontend::PrepareGeneratorBatch(program, Scope, Request, Controls, Target, batch));
    auto clock = Clock;
    auto invalid = batch;
    auto &last = std::get<AudioGeneratorCommand>(invalid.commands[1].payload);
    SECTION("new device clock") {
        ++clock.generation;
    }
    SECTION("later boundary") {
        ++clock.sampleFrame;
    }
    SECTION("foreign scope") {
        ++invalid.commands[1].scope.scene.generation;
    }
    SECTION("mixed occurrences") {
        ++last.request.requestId;
    }
    SECTION("changed pin") {
        last.instruction = 2;
    }
    SECTION("corrupt value") {
        last.control.value = 2;
    }
    const auto rejected = pool.ApplyBatch(Scope, clock, invalid);
    REQUIRE(rejected.status == GeneratorVoiceStatus::InvalidBlock);
    REQUIRE(rejected.request == Request);
    REQUIRE(pool.ApplyBatch(Scope, Clock, batch).status == GeneratorVoiceStatus::Ready);
}
