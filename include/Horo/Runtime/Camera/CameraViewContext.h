#pragma once

/** @file CameraViewContext.h @brief Exact camera view identity and host-admitted transition capabilities. */

#include "Horo/Foundation/StableIdentity.h"
#include "Horo/Runtime/Scene/SceneIdentity.h"

#include <compare>
#include <cstdint>

namespace Horo::Runtime {
    struct CameraViewContextTag;
    using CameraViewContextId = Foundation::StableIdentity<CameraViewContextTag>;

    /** @brief Distinct authority domains; editor preview never acquires a game context. */
    enum class CameraViewDomain : std::uint8_t {
        Runtime,
        PlayInEditor,
        EditorPreview,
        Count
    };

    /** @brief Host-admitted one-view transition policy for this camera owner. */
    enum class CameraTransitionSupport : std::uint8_t {
        HardCutOnly,
        SingleViewBlend,
        Count
    };

    /** @brief Host-issued complete context fence, immutable for the owner's lifetime. */
    struct CameraViewContext final {
        CameraViewContextId view;
        SceneRuntimeId scene;
        CameraViewDomain domain{CameraViewDomain::Runtime};
        constexpr auto operator<=>(const CameraViewContext &) const noexcept = default;
    };

    /** @brief Frontend-owned render-view capacity granted for one exact camera context. */
    struct CameraCrossFadeAdmission final {
        CameraViewContext context;     /**< Context whose frontend retains the composition capacity. */
        std::uint64_t generation{};    /**< Non-zero frontend reservation generation. */
        std::uint8_t availableViews{}; /**< Concurrent views admitted by that reservation. */
        constexpr bool operator==(const CameraCrossFadeAdmission &) const noexcept = default;
    };
}  // namespace Horo::Runtime
