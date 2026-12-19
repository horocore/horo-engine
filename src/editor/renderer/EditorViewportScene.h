#pragma once

/**
 * @file EditorViewportScene.h
 * @brief Editor-private generic mesh resource views and instances consumed by viewport adapters.
 */

#include "EditorViewportCrossFadeCapacity.h"
#include "Horo/Math/SceneMath.h"
#include "Horo/Runtime/Render/DirectionalShadow.h"
#include "Horo/Runtime/Render/Mesh.h"
#include "Horo/Runtime/Render/MotionHistory.h"
#include "Horo/Runtime/Render/RenderScene.h"
#include "editor/core/project_model/EditorViewportCamera.h"

#include <optional>
#include <span>

namespace Horo::Editor {
    /** @brief Non-owning immutable CPU mesh resource pinned by the owning extracted snapshot. */
    using EditorViewportMeshResourceView = Render::RenderMeshResourceView;

    /** @brief One backend-neutral renderable instance in the editor viewport scene. */
    using EditorViewportInstance = Render::RenderStaticMeshInstance;

    /** @brief Diffuse reflectance for lit previews and the display tint for adapters that only support overlays. */
    struct EditorViewportSurfacePaint {
        Render::RenderInstancePresentation display;
        Math::Vec3 linear;
        bool tiledFloor{};
    };

    /** @brief Additional source of an admitted viewport camera transition. */
    struct EditorViewportCameraCrossFade final {
        Render::RenderCameraView source;
        float destinationWeight{};
        std::uint64_t admissionGeneration{};
    };

    /** @brief Runtime-scene identity and generational identities for the tracked prefix of the draw list. */
    struct EditorViewportMotionSource final {
        std::uint64_t sceneDomain{};
        std::span<const Render::RenderMotionObjectId> objects{};
    };

    /** @brief Non-owning immutable editor scene view consumed synchronously by Render. */
    struct EditorViewportSceneView {
        EditorViewportCamera camera{};
        std::span<const EditorViewportMeshResourceView> meshResources{};
        std::span<const EditorViewportInstance> instances{};
        std::span<const Render::RenderLight> lights{};
        std::uint64_t lightSceneDomain{};
        std::uint64_t lightSnapshotRevision{};
        std::optional<EditorViewportCameraCrossFade> cameraCrossFade;
        EditorViewportMotionSource motion;

        /** @brief Reports whether the camera and every instance contain supported finite values. */
        [[nodiscard]] bool IsValid() const noexcept;
    };

    /** @brief Collects the exact current transforms for the editor view's tracked draws.
     * @param scene Immutable snapshot also used to prepare the viewport mesh pass.
     * @param scratch Caller-owned space for at least as many entries as the tracked draw prefix.
     * @return Sorted, unique samples borrowing the scratch, or a typed failure for inconsistent identity or transform data.
     * @details Multiple draws of the same entity share history only when their local-to-world transforms agree.
     * Transient draws appended after the tracked prefix have no temporal predecessor. */
    [[nodiscard]] Result<std::span<const Render::RenderMotionObjectSample>> BuildEditorViewportMotionSamples(
        const EditorViewportSceneView &scene, std::span<Render::RenderMotionObjectSample> scratch);

    /** @brief Computes a bounded semantic revision from exact immutable light values and producer identities.
     * @param lights Complete scene table, not a per-draw selected subset.
     * @return Nonzero content signature, or zero if the complete-table bound is exceeded. No allocation or retained input. */
    [[nodiscard]] std::uint64_t ComputeEditorViewportLightRevision(std::span<const Render::RenderLight> lights) noexcept;

    /** @brief Shared canonical fixed-capacity shadow frame consumed by concrete viewport adapters. */
    using EditorViewportDirectionalShadowView = Render::DirectionalShadowFrame;

    /** @brief Builds one generic render-camera MVP using Horo scene conventions. */
    [[nodiscard]] Result<Math::Mat4> BuildRenderMvp(const Render::RenderCameraView &camera, const Math::Mat4 &localToWorld, float aspect,
                                                    Math::ClipDepthRange depthRange) noexcept;

    /**
     * @brief Builds the canonical single-cascade compatibility profile with a square viewport aspect.
     * @param scene Valid immutable render scene.
     * @param depthRange Clip-depth convention required by the consuming backend.
     * @return Empty when no directional light or mesh is present; otherwise a validated shadow view.
     */
    [[nodiscard]] Result<std::optional<EditorViewportDirectionalShadowView>> BuildEditorViewportDirectionalShadowView(
        const Render::RenderSceneView &scene, Math::ClipDepthRange depthRange) noexcept;

    /** @brief Converts editor camera state to the public backend-neutral render camera contract. */
    [[nodiscard]] Render::RenderCameraView ToRenderCamera(const EditorViewportCamera &camera) noexcept;
}  // namespace Horo::Editor
