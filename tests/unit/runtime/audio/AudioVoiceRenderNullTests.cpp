#include "AudioVoiceRenderTestFixture.h"

namespace Horo::Tests::VoiceRenderFixture {
    TEST_CASE("Actual stereo Null callbacks execute retained voice state staging and production mixer", "[audio][voice_render][null]") {
        using namespace Audio;
        Rig rig;
        auto mixer = Runtime();
        REQUIRE(rig.voice->Publish(Request(), *rig.plan, rig.staging).Value().status == AudioCommandStagingStatus::Ok);
        REQUIRE(mixer->Publish(rig.plan, Identity(), rig.staging).status == AudioCommandStagingStatus::Ok);
        REQUIRE(rig.staging.Submit({Scope, AudioStartVoiceCommand{rig.voice->Voice()}}).status == AudioCommandStagingStatus::Ok);
        REQUIRE(rig.staging.Pump(4).published == 3);
        auto backend = std::move(Backend::CreateNullAudioBackend({Owner, 1, 1, 1}).Value());
        const AudioDeviceEpoch epoch{{Owner, 1, 1}, 1, Scope.epoch};
        NullVoicePort port{*rig.voice, *mixer, rig.staging};
        StartStereo(*backend, epoch, port);
        const auto allocations = AllocationProbe::Count();
        const auto frees = AllocationProbe::FreeCount();
        const auto rendered = backend->AdvanceCallback();
        const auto allocationEnd = AllocationProbe::Count();
        const auto freeEnd = AllocationProbe::FreeCount();
        REQUIRE(rendered.HasValue());
        CHECK(allocationEnd == allocations);
        CHECK(freeEnd == frees);
        CHECK(port.rendered);
        REQUIRE(rig.voice->Reconcile().applied);
        CHECK(mixer->Reconcile().generation == 1);
        StopStereo(*backend, epoch);
        rig.voice->Close();
        REQUIRE(rig.voice->CompleteShutdown(true));
        mixer->Close();
        REQUIRE(mixer->CompleteShutdown(Scope, true) == MixerRenderStatus::Quiesced);
    }
}  // namespace Horo::Tests::VoiceRenderFixture
