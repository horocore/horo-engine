#pragma once

/** @file EditorViewportNavigationTypes.h @brief Backend-neutral editor viewport navigation and picking inputs. */

#include "Horo/Math/SceneMath.h"

namespace Horo::Editor {
    /** @brief One frame of camera-relative editor navigation intent. */
    struct EditorViewportNavigationDelta {
        float yawRadians{0.0F};   /**< Rotation around scene up. */
        float pitchRadians{0.0F}; /**< Rotation around current camera right. */
        float moveRight{0.0F};    /**< Camera-local right translation in scene units. */
        float moveUp{0.0F};       /**< Camera-local up translation in scene units. */
        float moveForward{0.0F};  /**< Camera-local forward translation in scene units. */
        float dollyScale{1.0F};   /**< Multiplicative target distance or orthographic-height scale. */
        bool orbit{false};        /**< Keep the target fixed and rotate the camera position around it. */
    };

    /** @brief Normalized viewport click and renderer clip-depth convention forwarded for scene picking. */
    struct ViewportPickRequest {
        float normalizedX{0.0F};
        float normalizedY{0.0F};
        float aspect{1.0F};
        Math::ClipDepthRange depthRange{Math::ClipDepthRange::NegativeOneToOne};
        bool toggleSelection{false}; /**< Toggle the hit object instead of replacing the selection. */
    };
}  // namespace Horo::Editor
