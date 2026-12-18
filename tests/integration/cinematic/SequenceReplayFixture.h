#pragma once

#include "Horo/Cinematic/SequencePackage.h"
#include "Horo/Cinematic/SequenceScene.h"

#include <array>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <utility>

namespace SequenceReplay {
    using namespace Horo;
    using namespace Horo::Cinematic;

    template <typename T> T Require(Result<T> result) {
        if (result.HasError())
            throw std::runtime_error(result.ErrorValue().message);
        return std::move(result).Value();
    }

    inline Assets::AssetId Identity() {
        return Require(Assets::AssetId::Parse("00000000-0000-0000-0000-000000000075"));
    }

    inline Assets::AssetId ParentIdentity() {
        return Require(Assets::AssetId::Parse("00000000-0000-0000-0000-000000000076"));
    }

    inline AssetCookTargetId Target() {
        return Require(AssetCookTargetId::Parse("headless-null"));
    }

    /** @brief The 48 fps parent lasts 21 frames. Each odd frame holds the preceding 24 fps pose. */
    inline void VerifyFrame(const SequenceAsset &asset, const CompositeClipPlan *plan, std::uint32_t parentFrame) {
        const auto expected = parentFrame / 2;
        auto local = expected;
        if (plan) {
            std::array<CompositeClipSlot, 1> slots{};
            if (plan->Sample(parentFrame, slots).HasError() || !slots.front().sample)
                throw std::runtime_error("Missing nested take");
            const auto &sample = *slots.front().sample;
            if (sample.reference.asset != asset.Data().asset || sample.frame != expected)
                throw std::runtime_error("Mounted take selected the wrong asset or frame");
            local = sample.frame;
        }
        const auto pose = Require(SampleSequenceObject(asset, 7, {}, local));
        if (!pose.local || !pose.lightIntensity || pose.local->translation.x != static_cast<float>(expected) || *pose.lightIntensity != 3)
            throw std::runtime_error("Sequence pose did not match the recorded take");
        std::cout << parentFrame << ' ' << local << ' ' << pose.local->translation.x << ' ' << *pose.lightIntensity << '\n';
    }

    /** @brief Traverse every parent sample in both directions, then seek across the endpoints and interior. */
    inline void Replay(const SequenceAsset &asset, const CompositeClipPlan *plan = nullptr) {
        constexpr std::uint32_t frameCount = 21;
        for (std::uint32_t frame = 0; frame < frameCount; ++frame)
            VerifyFrame(asset, plan, frame);
        for (auto remaining = frameCount; remaining > 0; --remaining)
            VerifyFrame(asset, plan, remaining - 1);
        for (const auto frame : {0U, 10U, 20U, 6U, 0U})
            VerifyFrame(asset, plan, frame);
    }
}  // namespace SequenceReplay
