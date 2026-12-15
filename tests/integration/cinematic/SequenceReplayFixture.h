#pragma once

#include "Horo/Cinematic/SequencePackage.h"
#include "Horo/Cinematic/SequenceScene.h"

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

    inline AssetCookTargetId Target() {
        return Require(AssetCookTargetId::Parse("headless-null"));
    }

    /** @brief Include reverse seeks and an interior key interpolation in the process transcript. */
    inline void Replay(const SequenceAsset &asset) {
        for (const auto frame : {0, 5, 10, 3, 0}) {
            const auto pose = Require(SampleSequenceObject(asset, 7, {}, frame));
            if (!pose.local || !pose.lightIntensity || pose.local->translation.x != static_cast<float>(frame) || *pose.lightIntensity != 3)
                throw std::runtime_error("Sequence pose did not match the recorded take");
            std::cout << frame << ' ' << pose.local->translation.x << ' ' << *pose.lightIntensity << '\n';
        }
    }
}  // namespace SequenceReplay
