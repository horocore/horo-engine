#pragma once

/** @file EditorWorkspaceCameraPreviewState.h @brief Lifecycle storage for one admitted editor camera preview. */

#include "Horo/Cinematic/CameraCutRuntime.h"
#include "editor/renderer/EditorViewportScene.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace Horo::Editor {
    /** @brief Detached camera outcome for an extracted viewport publication. */
    struct EditorWorkspaceController::CameraPreviewFrame final {
        EditorViewportCamera destination;
        std::optional<EditorViewportCameraCrossFade> crossFade;
    };

    /** @brief Keeps a playback binding and its owners alive for the lifetime of the preview.
     * @details Playback borrows the runtime and camera. Member order retires playback before either owner.
     */
    struct EditorWorkspaceController::CameraPreviewState final {
        Cinematic::CinematicRuntimeService runtime;
        Runtime::CameraService camera;
        std::optional<Cinematic::CinematicCameraPlayback> playback;
        std::vector<Cinematic::SequenceFrameCameraCutRequest> crossings;
        Math::Vec3 shakeOffset{};
        std::uint64_t frame{};
        std::optional<DocumentInstanceId> document;

        /** @brief Retains the exact owners and reserves crossing scratch once at preview admission.
         * @param runtimeValue Prepared cinematic runtime.
         * @param cameraValue Prepared view-scoped camera service.
         */
        CameraPreviewState(Cinematic::CinematicRuntimeService &&runtimeValue, Runtime::CameraService &&cameraValue);
    };
}  // namespace Horo::Editor
