#pragma once

#include "Horo/Audio/AudioSpatialProviderRegistry.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <memory>

namespace Horo::Audio::SpatialTests {
    struct SpatialFixture final {
        AudioRuntimeId owner = AudioRuntimeId::Create(29).Value();
        AudioDeviceEpoch epoch{{owner, 1, 1}, 1, 1};
        AudioSpatialProviderRegistry registry{epoch};
        AudioSpatialRegistration offer{};
        AudioSpatialProfile profile{};

        SpatialFixture() {
            constexpr std::array<HrtfTap, 2> taps{{{0.25F, 0.5F}, {1, 0}}};
            auto bank = HrtfBank::Prepare({1, 2, 48'000, 2, 1, 1}, taps, sizeof(taps));
            REQUIRE(bank.HasValue());
            offer.epoch = epoch;
            offer.generation = 1;
            offer.bank = bank.Value();
            profile.voice = {.requested = HrtfProviderId(),
                             .required = SpatialVoiceCapability::BinauralHrtf,
                             .conversion = {AudioResamplerStage::ClipToMix, AudioResamplerQuality::Linear, 48'000, 48'000, 1, 16}};
            profile.bankProfile = 1;
            profile.bankRevision = 2;
            profile.productLimit = 100'000;
            profile.maximumCoefficientBytes = 64 * 1024;
        }

        void RequireAcoustics() {
            auto &caps = offer.acoustics.emplace();
            caps.provider = AudioAcousticProviderId::Create(1).Value();
            caps.generation = offer.generation;
            caps.features[0] = true;
            caps.minimumUpdateInterval = 2;
            caps.maximumOutstandingQueries = 3;
            caps.maximumSmoothingUpdates = 8;
            offer.acousticOwner = std::make_shared<int>(42);
            profile.requiredAcoustics = caps;
        }
    };
}  // namespace Horo::Audio::SpatialTests
