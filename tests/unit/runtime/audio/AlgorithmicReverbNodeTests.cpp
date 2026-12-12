#include "Horo/Audio/AlgorithmicReverbNode.h"
#include "MixerTestFixture.h"

#include <catch2/catch_approx.hpp>

using namespace Horo::Tests::MixerFixture;

namespace {
    class ReverbFactory final : public IMixerDSPFactory {
    public:
        Result<MixerDSPStrategy> Create(const MixerEffectDescriptor &effect, const AudioProcessingFormat &format) override {
            auto node = std::make_unique<AlgorithmicReverbNode>(format, std::get<MixerReverbEffectParameters>(effect.parameters), quality);
            const auto operations = node->MaximumOperationsPerFrame();
            return Result<MixerDSPStrategy>::Success({std::move(node), operations});
        }

        ReverbQuality quality{ReverbQuality::Standard};
    };

    MixerAssetSchema WithReturn() {
        auto asset = Asset();
        asset.buses[2].role = MixerBusRole::Return;
        asset.buses[2].effects.push_back({IdOf<AudioEffectId>(20), MixerEffectKind::Reverb, false,
                                         MixerReverbEffectParameters{0.0625F, 0.4F, 1.0F}});
        asset.routes.push_back({IdOf<AudioRouteId>(80), IdOf<AudioBusId>(2), IdOf<AudioBusId>(3), MixerRouteKind::Send,
                                MixerSendTap::PostInsertPreFader, -6.0206F});
        return asset;
    }

    struct ReverbFixture final {
        Block input, output;
        AlgorithmicReverbNode node;
        alignas(64) std::array<std::byte, 65'536> storage{};
        std::array<AudioDSPPortBuffer, 1> inputs{{{true, input.View()}}};
        std::array<AudioDSPPortBuffer, 1> outputs{{{true, output.View()}}};
        std::array<AudioDSPParameterValue, 3> parameters{};
        AudioDSPProcessContext context{inputs, outputs, parameters, storage, {}, 16};

        explicit ReverbFixture(const ReverbQuality quality = ReverbQuality::Standard)
            : node({48'000, input.layout}, {0.0625F, 0.4F, 1.0F}, quality, 16) {
            REQUIRE(node.Prepare({16, storage, {}}).HasValue());
            for (std::size_t index = 0; index < parameters.size(); ++index) {
                const auto &parameter = node.Descriptor().parameters[index];
                parameters[index] = {parameter.identity, parameter.defaultValue, parameter.defaultValue, 0};
            }
        }
    };
}  // namespace

TEST_CASE("Environment send drives a wet return after direct playback stops", "[audio][mixer][reverb]") {
    ReverbFactory factory;
    auto plan = Plan(WithReturn(), 1, &factory);
    Signal signal(plan, 0);
    signal.input.left[0] = 1.0F;
    REQUIRE(signal.AdoptAndRender().status == MixerRenderStatus::Rendered);
    REQUIRE(signal.output.left[0] == 1.0F);
    auto &runtime = *signal.publication.runtime;
    bool valid = true;
    float firstReflection{};
    double tailEnergy{};
    double afterDeadline{};
    const auto allocations = Horo::Tests::AllocationProbe::Count();
    const auto frees = Horo::Tests::AllocationProbe::FreeCount();
    for (std::uint32_t start = 16; start < 6'400; start += 16) {
        const auto result = runtime.Render(Scope, nullptr, {}, signal.output.View());
        valid = valid && result.status == MixerRenderStatus::Rendered;
        for (std::uint32_t frame = 0; frame < 16; ++frame) {
            const auto time = start + frame;
            const double value = signal.output.left[frame];
            valid = valid && signal.output.right[frame] == 0.0F && std::isfinite(value);
            if (time == 542)
                firstReflection = signal.output.left[frame];
            if (time > 3'000)
                tailEnergy += value * value;
            if (time > 3'000 + 1'493)
                afterDeadline += value * value;
        }
    }
    REQUIRE(Horo::Tests::AllocationProbe::Count() == allocations);
    REQUIRE(Horo::Tests::AllocationProbe::FreeCount() == frees);
    REQUIRE(valid);
    REQUIRE(firstReflection == Catch::Approx(0.125).margin(2e-6));
    REQUIRE(tailEnergy > 0.0);
    REQUIRE(afterDeadline == 0.0);
    ShutDown(runtime, signal.output);
}

TEST_CASE("Damped reflections repeat exactly across reset and different block partitions", "[audio][mixer][reverb]") {
    ReverbFixture fixture;
    const auto impulse = [&](const std::uint32_t frames) {
        fixture.node.Reset();
        fixture.input.left[0] = 1.0F;
        fixture.context.frames = frames;
        std::array<float, 1'120> response{};
        for (std::size_t offset = 0; offset < response.size(); offset += frames) {
            REQUIRE(fixture.node.Process(fixture.context).status == AudioDSPProcessStatus::Processed);
            std::copy_n(fixture.output.left.begin(), frames, response.begin() + offset);
            fixture.input.left[0] = 0.0F;
        }
        return response;
    };
    const auto reference = impulse(16);
    REQUIRE(impulse(7) == reference);
    REQUIRE(reference[542] == 0.25F);
    const double feedback = std::pow(0.001, 542.0 / 3'000.0);
    REQUIRE(reference[1'084] == Catch::Approx(0.125 * feedback * (1.0 - 0.95 * 0.4)).margin(2e-6));
    fixture.parameters[1].target = 0.0F;
    REQUIRE(impulse(16)[1'084] == Catch::Approx(0.125 * feedback).margin(2e-6));
}

TEST_CASE("Reverb admission charges the selected network density and rejects invalid settings", "[audio][mixer][reverb]") {
    ReverbFixture economy(ReverbQuality::Economy);
    ReverbFixture standard;
    REQUIRE(economy.node.Descriptor().memory.stateBytes < standard.node.Descriptor().memory.stateBytes);
    REQUIRE(economy.node.MaximumOperationsPerFrame() < standard.node.MaximumOperationsPerFrame());
    auto profile = Profile();
    profile.maximumSampleOperations = standard.node.MaximumOperationsPerFrame() * profile.maximumFrames;
    ReverbFactory factory;
    REQUIRE(CompileMixerGraph(WithReturn(), Identity(), profile, &factory).HasError());
    factory.quality = ReverbQuality::Economy;
    REQUIRE(CompileMixerGraph(WithReturn(), Identity(), profile, &factory).HasValue());
    AlgorithmicReverbNode invalid({48'000, economy.input.layout}, {9.0F, 0.5F, 1.0F});
    REQUIRE(invalid.Prepare({16, economy.storage, {}}).HasError());
    AlgorithmicReverbNode unknown({48'000, economy.input.layout}, {}, static_cast<ReverbQuality>(255));
    REQUIRE(unknown.Prepare({16, economy.storage, {}}).HasError());
}

TEST_CASE("Reverb tail counts silent frames exactly and bypass freezes its lifetime", "[audio][mixer][reverb]") {
    ReverbFixture fixture;
    fixture.context.frames = 1;
    fixture.input.left[0] = 1.0F;
    const auto active = fixture.node.Process(fixture.context);
    REQUIRE(active.remainingTailFrames == 3'000 + 1'493);
    REQUIRE(active.remainingTailFrames <= fixture.node.Descriptor().tailFrames);
    fixture.context.bypass = AudioDSPBypassMode::CopyMainInput;
    REQUIRE(fixture.node.Process(fixture.context).remainingTailFrames == active.remainingTailFrames);
    REQUIRE(fixture.output.left[0] == 1.0F);
    fixture.context.bypass = AudioDSPBypassMode::Process;
    fixture.input.Fill(0.0F);
    fixture.parameters[0].target = 8.0F;
    auto remaining = active.remainingTailFrames;
    bool exact = true;
    while (remaining > 0) {
        fixture.context.frames = std::min(16U, remaining);
        remaining -= fixture.context.frames;
        const auto result = fixture.node.Process(fixture.context);
        exact = exact && result.remainingTailFrames == remaining && result.status == AudioDSPProcessStatus::Processed;
    }
    REQUIRE(exact);
    fixture.context.frames = 16;
    REQUIRE(fixture.node.Process(fixture.context).remainingTailFrames == 0);
    REQUIRE(fixture.output.left == std::array<float, 16>{});
}

TEST_CASE("Reverb mix ramps and invalid inputs respect range, history and storage ownership", "[audio][mixer][reverb]") {
    ReverbFixture fixture;
    fixture.context.frames = 2;
    fixture.input.Fill(1.0F);
    fixture.output.Fill(7.0F);
    fixture.parameters[2] = {fixture.parameters[2].identity, 0.0F, 1.0F, 2};
    REQUIRE(fixture.node.Process(fixture.context).status == AudioDSPProcessStatus::Processed);
    REQUIRE(fixture.output.left[0] == 0.5F);
    REQUIRE(fixture.output.left[1] == 0.0F);
    REQUIRE(fixture.output.left[2] == 7.0F);
    fixture.output.planes[0] = fixture.input.left.data();
    REQUIRE(fixture.node.Process(fixture.context).status == AudioDSPProcessStatus::Rejected);
    fixture.output.planes[0] = fixture.output.left.data();
    fixture.input.right[1] = std::numeric_limits<float>::infinity();
    REQUIRE(fixture.node.Process(fixture.context).fault == AudioDSPFault::InvalidInput);
    REQUIRE(fixture.output.left[0] == 0.0F);
    REQUIRE(fixture.output.left[2] == 7.0F);
    fixture.input.Fill(0.0F);
    REQUIRE(fixture.node.Process(fixture.context).remainingTailFrames == 0);
}
