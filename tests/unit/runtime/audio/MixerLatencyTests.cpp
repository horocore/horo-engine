#include "Horo/Audio/SidechainDuckNode.h"
#include "MixerTestFixture.h"

using namespace Horo::Tests::MixerFixture;

namespace {
    /** @brief Stereo impulse response with three silent frames, a direct tap and one trailing half-amplitude sample. */
    class DelayedTap final : public IAudioDSPNode {
    public:
        DelayedTap(const AudioProcessingFormat &format, bool &fault, const bool keyed = false) : fault_(fault) {
            descriptor_.inputs.push_back({AudioDSPPortKind::Main, format, 16, false});
            descriptor_.outputs = descriptor_.inputs;
            if (keyed)
                descriptor_.inputs.push_back({AudioDSPPortKind::Sidechain, format, 16, false});
            descriptor_.memory = {64, 64, 64};
            descriptor_.maximumFrames = 16;
            descriptor_.latencyFrames = 3;
            descriptor_.tailFrames = 1;
        }

        const AudioDSPNodeDescriptor &Descriptor() const noexcept override {
            return descriptor_;
        }

        Result<void> Prepare(const AudioDSPPrepareContext &context) override {
            return ValidateAudioDSPPreparation(descriptor_, context);
        }

        AudioDSPProcessResult Process(const AudioDSPProcessContext &context) noexcept override {
            if (fault_ || !ValidateAudioDSPProcess(descriptor_, context))
                return {AudioDSPProcessStatus::Fault, AudioDSPFault::InternalError};
            const bool bypass = context.bypass == AudioDSPBypassMode::CopyMainInput;
            for (std::size_t channel = 0; channel < history_.size(); ++channel) {
                auto &line = history_[channel];
                for (std::uint32_t frame = 0; frame < context.frames; ++frame) {
                    const auto input = context.inputs[0].block.planes[channel][frame];
                    context.outputs[0].block.planes[channel][frame] = bypass ? input : line[2] + line[3] * 0.5F;
                    // Each above-threshold detector frame triggers a fixed pulse, never a mix of the detector signal.
                    const bool triggered = context.inputs.size() == 2 && context.inputs[1].block.planes[channel][frame] > 0.25F;
                    line = {input + (triggered ? 0.25F : 0.0F), line[0], line[1], line[2]};
                }
            }
            return {bypass ? AudioDSPProcessStatus::Bypassed : AudioDSPProcessStatus::Processed, AudioDSPFault::None, context.frames};
        }

        void Reset() noexcept override {
            history_ = {};
        }

    private:
        AudioDSPNodeDescriptor descriptor_;
        std::array<std::array<float, 4>, 2> history_{};
        bool &fault_;
    };

    class DelayFactory final : public IMixerDSPFactory {
    public:
        Result<MixerDSPStrategy> Create(const MixerEffectDescriptor &effect, const AudioProcessingFormat &format) override {
            if (effect.id == IdOf<AudioEffectId>(23))
                return Result<MixerDSPStrategy>::Success({std::make_unique<DelayedTap>(format, fault, true), 32, IdOf<AudioBusId>(5)});
            if (effect.id == IdOf<AudioEffectId>(22)) {
                const SidechainDuckSettings settings{-6.0F, 6.0206F, 0.0F, 0.0F};
                return Result<MixerDSPStrategy>::Success(
                    {std::make_unique<SidechainDuckNode>(format, settings, 16), 256, IdOf<AudioBusId>(5)});
            }
            return Result<MixerDSPStrategy>::Success({std::make_unique<DelayedTap>(format, fault), 24, std::nullopt, 73});
        }

        bool fault{};
    };
}  // namespace

TEST_CASE("Mixer aligns routes and direct master voices through dry bypass and finite tails", "[mixer][latency]") {
    auto profile = Profile();
    profile.maximumLatencyFrames = 3;
    auto asset = Asset(true);
    bool dry{};
    SECTION("active") {}
    SECTION("bypass") {
        dry = true;
        asset.buses[1].effects.front().bypassed = true;
    }
    DelayFactory factory;
    auto plan = Plan(asset, 1, &factory, profile);
    REQUIRE(plan->DspLatencyFrames() == 3);
    REQUIRE(plan->Buses().back().tailFrames == (dry ? 0 : 1));
    Block impulse, output;
    impulse.left[0] = 1;
    impulse.right[0] = -1;
    const std::array voices{Voice(*plan, impulse, 2, 1), Voice(*plan, impulse, 3, 2), Voice(*plan, impulse, 1, 3)};
    auto runtime = Runtime(profile);
    auto staging = Staging();
    auto record = Publish(*runtime, staging, plan);
    const auto allocations = Horo::Tests::AllocationProbe::Count();
    const auto first = runtime->Render(Scope, &record, voices, output.View(1));
    const auto used = Horo::Tests::AllocationProbe::Count() - allocations;
    REQUIRE(used == 0);
    REQUIRE(first.status == MixerRenderStatus::Rendered);
    REQUIRE(first.drainFrames == (dry ? 3 : 4));
    REQUIRE(output.left[0] == 0);
    REQUIRE(runtime->Render(Scope, nullptr, {}, output.View(2)).drainFrames == (dry ? 1 : 2));
    REQUIRE(output.left[0] == 0);
    REQUIRE(output.left[1] == 0);
    REQUIRE(runtime->Render(Scope, nullptr, {}, output.View(1)).drainFrames == (dry ? 0 : 1));
    REQUIRE(output.left[0] == 3);
    REQUIRE(output.right[0] == -3);
    REQUIRE(runtime->Render(Scope, nullptr, {}, output.View()).drainFrames == 0);
    REQUIRE(output.left[0] == (dry ? 0 : 0.5F));
    REQUIRE(output.right[0] == (dry ? 0 : -0.5F));
    for (std::size_t i = 1; i < output.left.size(); ++i)
        REQUIRE(output.left[i] == 0);
    ShutDown(*runtime, output);
}

TEST_CASE("An unrequested insert bypass cannot leak an early impulse ahead of compensated voices", "[mixer][latency]") {
    auto profile = Profile();
    profile.maximumLatencyFrames = 3;
    Probe probe;
    probe.status = AudioDSPProcessStatus::Bypassed;
    Factory factory(probe);
    factory.latency = 3;
    auto asset = Asset(true);
    std::get<MixerGainEffectParameters>(asset.buses[1].effects.front().parameters).gainDb = 0;
    auto plan = Plan(asset, 1, &factory, profile);
    Block impulse, output;
    impulse.left[0] = 1;
    const std::array voices{Voice(*plan, impulse, 2, 1), Voice(*plan, impulse, 1, 2)};
    auto runtime = Runtime(profile);
    auto staging = Staging();
    auto record = Publish(*runtime, staging, plan);
    const auto result = runtime->Render(Scope, &record, voices, output.View(1));
    CHECK(result.status == MixerRenderStatus::DSPFault);
    CHECK(result.drainFrames == 0);
    CHECK(output.left[0] == 0);

    probe.status = AudioDSPProcessStatus::Processed;
    REQUIRE(runtime->Render(Scope, nullptr, {}, output.View()).status == MixerRenderStatus::Rendered);
    for (const auto sample : output.left)
        CHECK(sample == 0);
    ShutDown(*runtime, output);
}

TEST_CASE("Mixer rejects cumulative delay above profile and sums serial tails", "[mixer][latency]") {
    auto profile = Profile();
    auto asset = Asset(true);
    asset.buses[0].effects.push_back({IdOf<AudioEffectId>(21), MixerEffectKind::Gain, false, MixerGainEffectParameters{}});
    DelayFactory factory;
    profile.maximumLatencyFrames = 5;
    REQUIRE(CompileMixerGraph(asset, Identity(), profile, &factory).HasError());
    profile.maximumLatencyFrames = 6;
    auto plan = Plan(asset, 1, &factory, profile);
    REQUIRE(plan->DspLatencyFrames() == 6);
    REQUIRE(plan->Buses().back().tailFrames == 2);
}

TEST_CASE("Mixer faults invalidate pending direct and route history", "[mixer][latency]") {
    auto profile = Profile();
    profile.maximumLatencyFrames = 3;
    DelayFactory factory;
    auto plan = Plan(Asset(true), 1, &factory, profile);
    Block impulse, output;
    impulse.Fill(1);
    const std::array voices{Voice(*plan, impulse, 3, 1), Voice(*plan, impulse, 1, 2)};
    auto runtime = Runtime(profile);
    auto staging = Staging();
    auto record = Publish(*runtime, staging, plan);
    REQUIRE(runtime->Render(Scope, &record, voices, output.View(2)).drainFrames == 4);
    factory.fault = true;
    const auto fault = runtime->Render(Scope, nullptr, {}, output.View(1));
    REQUIRE(fault.status == MixerRenderStatus::DSPFault);
    REQUIRE(fault.drainFrames == 0);
    factory.fault = false;
    REQUIRE(runtime->Render(Scope, nullptr, {}, output.View()).status == MixerRenderStatus::Rendered);
    for (auto sample : output.left)
        REQUIRE(sample == 0);
    ShutDown(*runtime, output);
}

TEST_CASE("Mixer compensates only the earlier sidechain input and keeps the routed detector intact", "[mixer][latency]") {
    auto profile = Profile();
    profile.maximumLatencyFrames = 3;
    auto asset = Asset();
    SECTION("late detector") {
        asset.buses[4].effects.push_back({IdOf<AudioEffectId>(20), MixerEffectKind::Gain, false, MixerGainEffectParameters{}});
    }
    SECTION("late music") {
        asset = Asset(true);
    }
    asset.buses[1].effects.push_back({IdOf<AudioEffectId>(22), MixerEffectKind::Gain, false, MixerGainEffectParameters{}});
    DelayFactory factory;
    auto plan = Plan(asset, 1, &factory, profile);
    Block music, speech, output;
    music.left[0] = 0.5F;
    speech.right[0] = 1.0F;
    const std::array voices{Voice(*plan, music, 2, 1), Voice(*plan, speech, 5, 2)};
    auto runtime = Runtime(profile);
    auto staging = Staging();
    auto record = Publish(*runtime, staging, plan);
    REQUIRE(runtime->Render(Scope, &record, voices, output.View()).status == MixerRenderStatus::Rendered);
    REQUIRE(output.left[0] == 0);
    REQUIRE(output.right[0] == 0);
    REQUIRE(std::abs(output.left[3] - 0.25F) < 1e-6F);
    REQUIRE(output.right[3] == 1);
    ShutDown(*runtime, output);
}

TEST_CASE("Compatible reload keeps delayed routes and insert tails after old storage retirement", "[mixer][reload]") {
    auto profile = Profile();
    profile.maximumLatencyFrames = 3;
    DelayFactory factory;
    auto plan = Plan(Asset(true), 1, &factory, profile);
    Block impulse, output;
    impulse.left[0] = 1;
    const std::array voices{Voice(*plan, impulse, 2, 1), Voice(*plan, impulse, 3, 2)};
    auto runtime = Runtime(profile);
    auto staging = Staging();
    auto record = Publish(*runtime, staging, plan);
    REQUIRE(runtime->Render(Scope, &record, voices, output.View(1)).drainFrames == 4);
    REQUIRE(runtime->Reconcile().generation == 1);
    auto next = Plan(Asset(true), 2, &factory, profile);
    REQUIRE(runtime->PublishReload(next, Identity(2), staging, 1, 0).status == AudioCommandStagingStatus::Ok);
    auto swap = ConsumePublished(staging);
    REQUIRE(runtime->Render(Scope, &swap, {}, output.View(2)).drainFrames == 2);
    REQUIRE(runtime->Reconcile().generation == 2);
    REQUIRE(runtime->Render(Scope, nullptr, {}, output.View()).drainFrames == 0);
    REQUIRE(output.left[0] == 2);
    REQUIRE(output.left[1] == 0.5F);
    REQUIRE(output.left[2] == 0);
    ShutDown(*runtime, output);
}

TEST_CASE("A detector's final arrival can start another insert tail before natural retirement", "[mixer][latency][sidechain]") {
    auto profile = Profile();
    profile.maximumLatencyFrames = 6;
    auto asset = Asset();
    bool bypass{};
    SECTION("active keyed insert") {}
    SECTION("dry bypass ignores the detector") {
        bypass = true;
    }
    asset.buses[4].effects.push_back({IdOf<AudioEffectId>(20), MixerEffectKind::Gain, false, MixerGainEffectParameters{}});
    asset.buses[1].effects.push_back({IdOf<AudioEffectId>(23), MixerEffectKind::Gain, bypass, MixerGainEffectParameters{}});
    DelayFactory factory;
    auto plan = Plan(asset, 1, &factory, profile);
    REQUIRE(plan->DspLatencyFrames() == 6);
    Block music, speech, output;
    music.left[0] = 0.25F;
    speech.left[0] = 1;
    const std::array voices{Voice(*plan, music, 2, 1), Voice(*plan, speech, 5, 2)};
    CHECK(plan->Buses()[voices[0].busIndex].tailFrames == (bypass ? 0 : 2));
    auto runtime = Runtime(profile);
    auto staging = Staging();
    auto record = Publish(*runtime, staging, plan);
    const auto first = runtime->Render(Scope, &record, voices, output.View(1));
    REQUIRE(first.status == MixerRenderStatus::Rendered);
    CHECK(first.drainFrames == (bypass ? 7 : 8));
    REQUIRE(output.left[0] == 0);
    const auto drain = runtime->Render(Scope, nullptr, {}, output.View(7));
    REQUIRE(drain.status == MixerRenderStatus::Rendered);
    for (std::size_t frame = 0; frame < 5; ++frame)
        CHECK(output.left[frame] == 0);
    CHECK(output.left[5] == (bypass ? 1.25F : 1.5F));
    CHECK(output.left[6] == (bypass ? 0.5F : 1.0F));
    CHECK(drain.drainFrames == (bypass ? 0 : 1));
    REQUIRE(runtime->Render(Scope, nullptr, {}, output.View()).drainFrames == 0);
    CHECK(output.left[0] == (bypass ? 0.0F : 0.125F));
    for (std::size_t frame = 1; frame < output.left.size(); ++frame)
        CHECK(output.left[frame] == 0);
    ShutDown(*runtime, output);
}
