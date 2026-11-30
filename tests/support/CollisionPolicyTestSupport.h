#pragma once

#include "Horo/Application/ProjectCollisionSettings.h"

#include <array>
#include <cstdint>

namespace Horo::Tests::CollisionSettings {
    template <typename Id> Id IdOf(const std::uint8_t value) {
        std::array<std::uint8_t, 16> bytes{};
        bytes.back() = value;
        return Id::FromBytes(bytes);
    }

    inline Application::ProjectCollisionSettingsInput Input() {
        const auto layer = IdOf<Physics::CollisionLayerId>(1);
        const auto profile = IdOf<Physics::CollisionProfileId>(2);
        const auto spare = IdOf<Physics::CollisionProfileId>(3);
        const auto channel = IdOf<Physics::PhysicsQueryChannelId>(4);
        return {.projectId = "collision-project",
                .schema = {.defaultProfile = profile,
                           .layers = {{layer}},
                           .pairs = {{layer, layer, Physics::SimulationPairResponse::Block}},
                           .queryChannels = {{channel}},
                           .profiles = {{profile, layer, true, true, true, {{channel, Physics::CollisionQueryResponse::Block}}},
                                        {spare, layer, true, true, true, {{channel, Physics::CollisionQueryResponse::Overlap}}}}},
                .layers = {{layer, "World", "Shared layer"}},
                .profiles = {{profile, "Solid", {}}, {spare, "Sensor", {}}},
                .channels = {{channel, "Visibility", {}}}};
    }
}  // namespace Horo::Tests::CollisionSettings
