#include "editor/document/EditorViewportPicking.h"
#include "editor/renderer/EditorViewportProjection.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Horo::Editor {
    namespace {
        const ErrorDomainId ViewportPickingDomain{"horo.editor.viewport_picking"};
        const ErrorCodeDescriptor InvalidIdentity{.domain = ViewportPickingDomain,
                                                  .code = ErrorCode{"viewport_picking.invalid_identity"},
                                                  .defaultSeverity = ErrorSeverity::Error,
                                                  .summary = "Viewport picking identity data is invalid.",
                                                  .remediationHint = "Rebuild the picking snapshot from valid scene identities.",
                                                  .retryable = false,
                                                  .userActionable = false};

        const ErrorCodeDescriptor InvalidQuery{.domain = ViewportPickingDomain,
                                               .code = ErrorCode{"viewport_picking.invalid_query"},
                                               .defaultSeverity = ErrorSeverity::Error,
                                               .summary = "Viewport picking query is invalid.",
                                               .remediationHint = "Use normalized coordinates and a positive finite aspect ratio.",
                                               .retryable = false,
                                               .userActionable = true};

        const ErrorCodeDescriptor InvalidScene{.domain = ViewportPickingDomain,
                                               .code = ErrorCode{"viewport_picking.invalid_scene"},
                                               .defaultSeverity = ErrorSeverity::Error,
                                               .summary = "Viewport picking scene is invalid.",
                                               .remediationHint = "Rebuild the viewport scene snapshot before picking.",
                                               .retryable = false,
                                               .userActionable = false};
    }  // namespace

    /** @copydoc PickEditorViewportScene */
    Result<EditorViewportPickResult> PickEditorViewportScene(const EditorViewportPickingView &view,
                                                            const EditorViewportPickQuery &query) {
        if (!std::isfinite(query.normalizedX) || !std::isfinite(query.normalizedY) || !std::isfinite(query.aspect) ||
            query.normalizedX < 0.0F || query.normalizedX > 1.0F || query.normalizedY < 0.0F || query.normalizedY > 1.0F ||
            query.aspect <= 0.0F) {
            return Result<EditorViewportPickResult>::Failure(
                MakeError(InvalidQuery, "Viewport pick query is outside valid bounds."));
        }
        const auto &scene = view.scene;
        if (!scene.IsValid() || scene.instances.size() != view.objects.size() ||
            (!view.pickable.empty() && view.pickable.size() != scene.instances.size())) {
            return Result<EditorViewportPickResult>::Failure(
                MakeError(InvalidScene, "Viewport pick snapshot is invalid or has inconsistent identity data."));
        }
        if (std::ranges::any_of(view.objects, [](const SceneSource::SceneObjectId object) {
            return !object.IsValid();
        })) {
            return Result<EditorViewportPickResult>::Failure(
                MakeError(InvalidIdentity, "Viewport pick snapshot contains an invalid scene object identity."));
        }

        const Result<Math::Ray> ray =
            BuildEditorViewportRay(scene.camera, query.normalizedX, query.normalizedY, query.aspect, query.depthRange);
        if (ray.HasError())
            return Result<EditorViewportPickResult>::Failure(ray.ErrorValue());

        float nearestDistance = std::numeric_limits<float>::max();
        std::optional<SceneSource::SceneObjectId> nearestObject;
        for (std::size_t index = 0; index < scene.instances.size(); ++index) {
            if (!view.pickable.empty() && view.pickable[index] == 0U)
                continue;
            const Result<Math::Aabb> worldBounds =
                Math::TransformAabb(scene.instances[index].localBounds, scene.instances[index].localToWorld);
            if (worldBounds.HasError())
                return Result<EditorViewportPickResult>::Failure(worldBounds.ErrorValue());
            const Result<std::optional<Math::RayHit>> hit = Math::IntersectRayAabb(ray.Value(), worldBounds.Value());
            if (hit.HasError())
                return Result<EditorViewportPickResult>::Failure(hit.ErrorValue());
            if (hit.Value().has_value() && hit.Value()->distance < nearestDistance) {
                nearestDistance = hit.Value()->distance;
                nearestObject = view.objects[index];
            }
        }
        return Result<EditorViewportPickResult>::Success({view.runtimeScene, nearestObject});
    }
}  // namespace Horo::Editor
