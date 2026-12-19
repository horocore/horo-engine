#include "AllocationProbe.h"
#include "AudioSpatialTestFixture.h"
#include "Horo/Audio/AudioErrors.h"
#include "Horo/Audio/AudioExtensionLifetime.h"
#include "Horo/Audio/AudioSpatialProviderRegistry.h"

#include <catch2/catch_test_macros.hpp>

namespace Horo::Audio {
    using SpatialTests::SpatialFixture;

    TEST_CASE("Spatial activation rolls back a failed candidate without consuming its generation", "[audio][spatial][registration]") {
        SpatialFixture f;
        REQUIRE(f.registry.Register(f.offer, f.profile).HasValue());
        f.offer.generation = 2;
        f.RequireAcoustics();
        auto invalid = f.offer;
        SECTION("missing required provider") {
            invalid.acoustics.reset();
            invalid.acousticOwner.reset();
        }
        SECTION("stale callback epoch") {
            ++invalid.epoch.callbackEpoch;
        }
        SECTION("missing activation owner") {
            invalid.acousticOwner.reset();
        }
        SECTION("unowned alias") {
            invalid.acousticOwner = std::shared_ptr<const void>(std::shared_ptr<const void>{}, &f);
        }
        SECTION("stale acoustic binding") {
            --invalid.acoustics->generation;
        }
        SECTION("wrong provider") {
            invalid.acoustics->provider = AudioAcousticProviderId::Create(2).Value();
        }
        SECTION("missing feature") {
            f.profile.requiredAcoustics->features[1] = true;
        }
        SECTION("update rate") {
            ++invalid.acoustics->minimumUpdateInterval;
        }
        SECTION("quota") {
            --invalid.acoustics->maximumOutstandingQueries;
        }
        SECTION("smoothing") {
            --invalid.acoustics->maximumSmoothingUpdates;
        }
        SECTION("malformed optional contribution") {
            f.profile.requiredAcoustics.reset();
            invalid.acoustics->maximumOutstandingQueries = 0;
        }
        SECTION("missing required bank") {
            invalid.bank.reset();
        }
        SECTION("unowned bank") {
            invalid.bank = std::shared_ptr<const HrtfBank>(std::shared_ptr<const HrtfBank>{}, f.offer.bank.get());
        }
        SECTION("wrong revision") {
            ++f.profile.bankRevision;
        }
        SECTION("actual processor exceeds budget") {
            f.profile.productLimit = 0;
        }
        REQUIRE(f.registry.Register(invalid, f.profile).HasError());
        REQUIRE(f.registry.Prepare(1).HasValue());
        REQUIRE(f.registry.PinAcoustics(1).HasError());
        REQUIRE(f.registry.Prepare(2).HasError());
        f.profile.bankRevision = 2;
        f.profile.productLimit = 100'000;
        f.profile.requiredAcoustics = f.offer.acoustics;
        REQUIRE(f.registry.Register(f.offer, f.profile).HasValue());
        REQUIRE(f.registry.Prepare(1).HasError());
        REQUIRE(f.registry.Remove(1) == SpatialRemoval::Stale);
        REQUIRE(f.registry.Prepare(2).HasValue());
    }

    TEST_CASE("A spatial-only registration cannot retain a null alias of an acoustic activation", "[audio][spatial][registration]") {
        SpatialFixture f;
        auto lifetime = AudioExtensionLifetime::Create(1, std::make_shared<int>(17)).Value();
        f.offer.acousticOwner = std::shared_ptr<const void>{lifetime.Pin(1).Value(), nullptr};
        {
            const auto result = f.registry.Register(f.offer, f.profile);
            CHECK(result.HasError());
            if (result.HasError())
                CHECK(result.ErrorValue().code.Value() == AudioErrors::CapabilityUnavailable.code.Value());
        }
        f.offer.acousticOwner.reset();
        CHECK(lifetime.TryUnload(1) == AudioExtensionUnload::Retired);
        CHECK(f.registry.Prepare(1).HasError());
        CHECK(f.registry.Register(f.offer, f.profile).HasValue());
    }

    TEST_CASE("Spatial loss gates both paths and retires only after voice detachment and job join", "[audio][spatial][registration]") {
        SpatialFixture f;
        f.RequireAcoustics();
        std::weak_ptr<const void> owner = f.offer.acousticOwner;
        auto lifetime = AudioExtensionLifetime::Create(1, std::move(f.offer.acousticOwner)).Value();
        f.offer.acousticOwner = lifetime.Pin(1).Value();
        {
            REQUIRE(f.registry.Register(f.offer, f.profile).HasValue());
            auto job = f.registry.PinAcoustics(1);
            REQUIRE(job.HasValue());
            AudioAcousticQueryLedger ledger(f.owner);
            REQUIRE(job.Value().Capabilities());
            REQUIRE(ledger.ConfigureProvider(*job.Value().Capabilities()) == AudioAcousticStatus::Ok);
            f.offer.acousticOwner.reset();
            {
                auto prepared = f.registry.Prepare(1);
                REQUIRE(prepared.HasValue());
                auto voice = std::move(prepared).Value();
                REQUIRE(voice.Selected() == HrtfProviderId());
                REQUIRE(voice.Fallback() == SpatialFallbackReason::None);
                auto mono = MakeAudioSpeakerLayout(AudioSpeakerPreset::Mono);
                auto stereo = MakeAudioSpeakerLayout(AudioSpeakerPreset::Stereo);
                alignas(64) std::array<float, 16> input{1}, left{}, right{};
                std::array<float *, 1> source{input.data()};
                std::array<float *, 2> destination{left.data(), right.data()};
                AudioPlanarBlockView in{ViewAudioChannelLayout(mono), 48'000, source, 1, 16};
                AudioPlanarBlockView out{ViewAudioChannelLayout(stereo), 48'000, destination, 0, 16};
                const auto allocations = Tests::AllocationProbe::Count();
                const auto frees = Tests::AllocationProbe::FreeCount();
                const auto result = voice.ProcessHrtf(in, out, {});
                const auto allocated = Tests::AllocationProbe::Count() - allocations;
                const auto freed = Tests::AllocationProbe::FreeCount() - frees;
                REQUIRE(result.accepted);
                REQUIRE(allocated == 0);
                REQUIRE(freed == 0);
                REQUIRE(left[0] == 0.25F);
                REQUIRE(right[0] == 0.5F);
                REQUIRE(f.registry.Remove(1) == SpatialRemoval::Pending);
                CHECK(lifetime.TryUnload(1) == AudioExtensionUnload::InUse);
                left[0] = 9;
                REQUIRE_FALSE(voice.ProcessHrtf(in, out, {}).accepted);
                REQUIRE(left[0] == 9);
                REQUIRE_FALSE(job.Value().Capabilities());
                REQUIRE(f.registry.PinAcoustics(1).HasError());
                REQUIRE(f.registry.Prepare(1).HasError());
            }
            REQUIRE(f.registry.Remove(1) == SpatialRemoval::Pending);
            REQUIRE_FALSE(owner.expired());
            CHECK(lifetime.TryUnload(1) == AudioExtensionUnload::InUse);
        }
        REQUIRE(f.registry.Remove(1) == SpatialRemoval::Removed);
        REQUIRE(owner.expired());
        CHECK(lifetime.TryUnload(1) == AudioExtensionUnload::Retired);
        f.RequireAcoustics();
        REQUIRE(f.registry.Register(f.offer, f.profile).HasError());
        ++f.offer.generation;
        f.RequireAcoustics();
        REQUIRE(f.registry.Register(f.offer, f.profile).HasValue());
    }

    TEST_CASE("Spatial activation pins only the selected processor bank alongside acoustic jobs", "[audio][spatial][registration]") {
        SpatialFixture f;
        f.RequireAcoustics();
        std::weak_ptr<const HrtfBank> bank = f.offer.bank;
        std::weak_ptr<const void> owner = f.offer.acousticOwner;
        auto selected = CoreStereoProviderId();
        SECTION("Direct stereo") {
            f.profile.voice.requested = CoreStereoProviderId();
            f.profile.voice.required = SpatialVoiceCapability::StereoPanning;
        }
        SECTION("Incompatible HRTF profile falls back to stereo") {
            f.profile.voice.required = SpatialVoiceCapability::StereoPanning;
            f.profile.voice.policy = SpatialVoicePolicy::AllowCoreStereoFallback;
            ++f.profile.bankRevision;
        }
        SECTION("Selected HRTF remains available for later preparations") {
            selected = HrtfProviderId();
        }
        {
            auto voice = f.registry.Register(f.offer, f.profile);
            REQUIRE(voice.HasValue());
            REQUIRE(voice.Value().Selected() == selected);
            auto job = f.registry.PinAcoustics(1);
            REQUIRE(job.HasValue());
            f.offer.bank.reset();
            f.offer.acousticOwner.reset();
            CHECK(bank.expired() == (selected == CoreStereoProviderId()));
            CHECK_FALSE(owner.expired());
            REQUIRE(f.registry.Prepare(1).HasValue());
            REQUIRE(f.registry.Remove(1) == SpatialRemoval::Pending);
            CHECK_FALSE(job.Value().Capabilities());
        }
        REQUIRE(f.registry.Remove(1) == SpatialRemoval::Removed);
        CHECK(bank.expired());
        CHECK(owner.expired());
    }

    TEST_CASE("Registry teardown leaves only inert core voice pins", "[audio][spatial][registration]") {
        SpatialFixture f;
        f.profile.voice.requested = CoreStereoProviderId();
        f.profile.voice.required = SpatialVoiceCapability::StereoPanning;
        auto open = [&] {
            AudioSpatialProviderRegistry registry(f.epoch);
            return registry.Register(f.offer, f.profile);
        };
        auto result = open();
        REQUIRE(result.HasValue());
        auto detached = std::move(result).Value();
        REQUIRE(detached.Fallback() == SpatialFallbackReason::None);
        REQUIRE_FALSE(detached.ApplyPreparedTarget({.matrix = {1, 0, 1, 0}}, 0, true));
    }

    TEST_CASE("Explicit fallback keeps hard capabilities and freezes the selected path", "[audio][spatial][registration]") {
        SpatialFixture f;
        f.profile.voice.policy = SpatialVoicePolicy::AllowCoreStereoFallback;
        SpatialFallbackReason expected{};
        SECTION("missing") {
            f.offer.bank.reset();
            expected = SpatialFallbackReason::Unavailable;
        }
        SECTION("wrong profile") {
            ++f.profile.bankProfile;
            expected = SpatialFallbackReason::BankMismatch;
        }
        SECTION("insufficient processing budget") {
            f.profile.productLimit = 0;
            expected = SpatialFallbackReason::PreparationFailed;
        }
        REQUIRE(f.registry.Register(f.offer, f.profile).HasError());
        f.profile.voice.required = SpatialVoiceCapability::StereoPanning;
        auto first = f.registry.Register(f.offer, f.profile);
        REQUIRE(first.HasValue());
        REQUIRE(first.Value().Fallback() == expected);
        REQUIRE(first.Value().Selected() == CoreStereoProviderId());
        ++f.offer.generation;
        REQUIRE(f.registry.Register(f.offer, f.profile).HasError());
        auto other = f.registry.Prepare(1);
        REQUIRE(other.HasValue());
        REQUIRE(other.Value().Fallback() == expected);
        auto voice = std::move(other).Value();
        REQUIRE(voice.ApplyPreparedTarget({.matrix = {1, 0, 1, 0}}, 0, true));
        alignas(64) std::array<float, 32> source{}, left{}, right{};
        source.fill(1);
        std::array<std::span<const float>, 1> inputs{source};
        std::array<std::span<float>, 2> outputs{left, right};
        REQUIRE(voice.ProcessStereo({inputs, 17, false}, {outputs, 16}).fault == SpatialVoiceFault::None);
        REQUIRE(left[0] == 1);
        REQUIRE(f.registry.Remove(1) == SpatialRemoval::Pending);
        REQUIRE(voice.ProcessStereo({inputs, 17, false}, {outputs, 16}).fault == SpatialVoiceFault::InvalidState);
    }
}  // namespace Horo::Audio
