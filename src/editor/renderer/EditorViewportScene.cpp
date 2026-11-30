/** @copydoc EditorViewportScene.h */

#include "editor/renderer/EditorViewportScene.h"

#include "editor/renderer/EditorRendererErrors.h"

#include <algorithm>
#include <cmath>
#include <span>

namespace Horo::Editor {
    namespace {
        [[nodiscard]] bool ValidateMeshResource(const EditorViewportMeshResourceView &resource,
                                                const std::span<const EditorViewportMeshResourceView> allResources,
                                                const std::size_t index) noexcept {
            if (!resource.IsValid())
                return false;
            for (std::size_t other = index + 1; other < allResources.size(); ++other)
                if (allResources[other].handle == resource.handle)
                    return false;
            if (!std::ranges::all_of(resource.vertices, [](const Render::MeshVertex &vertex) {
                return Math::IsFinite(vertex.position) && Math::IsFinite(vertex.normal) && Math::IsFinite(vertex.uv);
            })) {
                return false;
            }
            return std::ranges::all_of(resource.indices, [&](const std::uint32_t vertexIndex) {
                return vertexIndex < resource.vertices.size();
            });
        }
    }  // namespace

    /** @copydoc EditorViewportSceneView::IsValid */
    bool EditorViewportSceneView::IsValid() const noexcept {
        if (!camera.IsValid()) {
            return false;
        }
        for (std::size_t index = 0; index < meshResources.size(); ++index) {
            if (!ValidateMeshResource(meshResources[index], meshResources, index))
                return false;
        }
        for (const EditorViewportInstance &instance : instances) {
            if (!instance.IsValid())
                return false;
            if (std::ranges::find(meshResources, instance.mesh, &EditorViewportMeshResourceView::handle) == meshResources.end())
                return false;
        }
        if (lights.size() > Render::MaximumSceneLights)
            return false;
        return std::ranges::all_of(lights, &Render::RenderLight::IsValid);
    }

    /** @copydoc BuildEditorViewportMotionSamples */
    Result<std::span<const Render::RenderMotionObjectSample>> BuildEditorViewportMotionSamples(
        const EditorViewportSceneView &scene, std::span<Render::RenderMotionObjectSample> scratch) {
        using Outcome = Result<std::span<const Render::RenderMotionObjectSample>>;
        using Sample = Render::RenderMotionObjectSample;
        const auto &source = scene.motion;
        if (source.objects.empty())
            return Outcome::Success({});
        if (!source.sceneDomain || source.objects.size() > std::min(scene.instances.size(), scratch.size()))
            return Outcome::Failure(
                MakeError(RendererErrors::ViewportInvalidScene, "Viewport motion identity or draw capacity is invalid."));

        const auto samples = scratch.first(source.objects.size());
        for (std::size_t index = 0; index < samples.size(); ++index) {
            samples[index] = {source.objects[index], scene.instances[index].localToWorld};
            if (!samples[index].IsValid())
                return Outcome::Failure(
                    MakeError(RendererErrors::ViewportInvalidScene, "A tracked viewport draw has invalid motion data."));
        }
        std::ranges::sort(samples, {}, &Sample::object);
        if (const auto incompatible = std::ranges::adjacent_find(samples,
                                                                 [](const Sample &left, const Sample &right) {
            return left.object == right.object && left.localToWorld != right.localToWorld;
        });
            incompatible != samples.end())
            return Outcome::Failure(
                MakeError(RendererErrors::ViewportInvalidScene, "One viewport motion identity has conflicting transforms."));
        const auto duplicates = std::ranges::unique(samples, {}, &Sample::object);
        return Outcome::Success({samples.begin(), duplicates.begin()});
    }

    /** @copydoc BuildRenderMvp */
    Result<Math::Mat4> BuildRenderMvp(const Render::RenderCameraView &camera, const Math::Mat4 &localToWorld, const float aspect,
                                      const Math::ClipDepthRange depthRange) noexcept {
        if (!camera.IsValid() || !Math::IsFinite(localToWorld) || !std::isfinite(aspect) || aspect <= 0.0F) {
            return Result<Math::Mat4>::Failure(
                MakeError(RendererErrors::InvalidRenderCamera, "Render camera, transform, or aspect ratio is invalid."));
        }
        const Result<Math::Mat4> view = Math::TryLookAt(camera.position, camera.target, camera.up);
        if (view.HasError())
            return Result<Math::Mat4>::Failure(view.ErrorValue());
        const Result<Math::Mat4> projection =
            camera.projection.kind == Render::RenderProjectionKind::Perspective
                ? Math::TryPerspective(camera.projection.verticalFovRadians, aspect, camera.projection.nearPlane,
                                       camera.projection.farPlane, depthRange)
                : Math::TryOrthographic(camera.projection.orthographicHeight, aspect, camera.projection.nearPlane,
                                        camera.projection.farPlane, depthRange);
        if (projection.HasError())
            return Result<Math::Mat4>::Failure(projection.ErrorValue());
        return Result<Math::Mat4>::Success(Math::Multiply(Math::Multiply(projection.Value(), view.Value()), localToWorld));
    }

    /** @copydoc BuildEditorViewportDirectionalShadowView */
    Result<std::optional<EditorViewportDirectionalShadowView>> BuildEditorViewportDirectionalShadowView(
        const Render::RenderSceneView &scene, const Math::ClipDepthRange depthRange) noexcept {
        return Render::BuildDirectionalShadowFrame(scene, 1.0F, depthRange,
                                                   Render::MakeDirectionalShadowProfile(Render::DirectionalShadowQuality::Low));
    }

    Render::RenderCameraView ToRenderCamera(const EditorViewportCamera &camera) noexcept {
        return Render::RenderCameraView{
            .position = camera.position,
            .target = camera.target,
            .up = camera.up,
            .projection =
                Render::RenderProjectionDescriptor{
                    .kind = camera.projection == Runtime::CameraProjection::Perspective ? Render::RenderProjectionKind::Perspective
                                                                                        : Render::RenderProjectionKind::Orthographic,
                    .verticalFovRadians = camera.verticalFovRadians,
                    .orthographicHeight = camera.orthographicHeight,
                    .nearPlane = camera.nearPlane,
                    .farPlane = camera.farPlane,
                },
        };
    }
}  // namespace Horo::Editor
