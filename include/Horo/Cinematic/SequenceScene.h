#pragma once

/** @file SequenceScene.h @brief Random-access local transform and light channels. */

#include "Horo/Cinematic/SequenceAsset.h"
#include "Horo/Math/SceneMath.h"

#include <optional>

namespace Horo::Cinematic {
    /** @brief Transient channel selection for one evaluation. Zero disables each filter. */
    struct SequenceChannelFilter final {
        std::uint64_t solo{};
        std::uint64_t mute{};
    };

    /** @brief Only groups with active authored channels are populated. */
    struct SequenceObjectSample final {
        std::optional<Math::Transform> local;
        std::optional<float> lightIntensity;
    };

    /** @brief Sample the object's channels against its authored base, independently of prior seeks.
     * @param asset Immutable sequence. @param object Authored object ID. @param base Unmodified local transform.
     * @param frame Absolute source frame. @param filter Preview-only lane selection.
     * @return Active values or a typed frame, rotation or curve failure. */
    [[nodiscard]] Result<SequenceObjectSample> SampleSequenceObject(const SequenceAsset &asset, std::uint64_t object,
                                                                    const Math::Transform &base, std::uint64_t frame,
                                                                    SequenceChannelFilter filter = {});
}  // namespace Horo::Cinematic
