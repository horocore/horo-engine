#include "../commands/EditorInspectionCommandEndpoint.h"
#include "../commands/EditorInspectionMath.h"
#include "EditorInspectionPhysics.h"
#include "EditorPlayState.h"
#include "EditorSceneCameraImpact.h"
#include "Horo/Editor/PhysicsInspector.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"
#include "editor/core/document/SceneDocumentValidation.h"
#include "editor/core/prefab/hierarchy/PrefabHierarchyProjection.h"
#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/document/EditorViewportSceneExtractor.h"
#include "editor/document/RuntimeSceneConversion.h"
#include "editor/gameplay/EditorPlaySessionController.h"
#include "editor/project_model/EditorTransformTool.h"
#include "editor/project_model/EditorViewportModel.h"
#include "editor/renderer/EditorViewportProjection.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/assets/AssetSceneDropFence.h"
#include "editor/screens/workspace/prefab/workspace/EditorWorkspacePrefabHierarchyState.h"
#include "editor/screens/workspace/scene/EditorWorkspaceSceneDocumentState.h"
#include "editor/screens/workspace/viewport/EditorWorkspaceCameraPreviewState.h"
#include "editor/screens/workspace/viewport/EditorWorkspaceViewportPublication.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

namespace Horo::Editor {

    namespace {
        const ErrorCodeDescriptor InspectionUnavailable{.domain = ErrorDomainId{"editor.inspection"},
                                                        .code = ErrorCode{"scene_unavailable"},
                                                        .defaultSeverity = ErrorSeverity::Warning,
                                                        .summary = "The authored Scene is unavailable for inspection."};
        const ErrorCodeDescriptor InspectionStale{.domain = ErrorDomainId{"editor.inspection"},
                                                  .code = ErrorCode{"scene_stale"},
                                                  .defaultSeverity = ErrorSeverity::Warning,
                                                  .summary = "The Scene changed since the previous page."};
        const ErrorCodeDescriptor InspectionObjectUnavailable{.domain = ErrorDomainId{"editor.inspection"},
                                                              .code = ErrorCode{"object_unavailable"},
                                                              .defaultSeverity = ErrorSeverity::Warning,
                                                              .summary = "A requested object is missing or hidden."};
        const ErrorCodeDescriptor InspectionInvalidPage{.domain = ErrorDomainId{"editor.inspection"},
                                                        .code = ErrorCode{"invalid_page"},
                                                        .defaultSeverity = ErrorSeverity::Warning,
                                                        .summary = "Provide unique object IDs and a bounded range."};
        const ErrorCodeDescriptor
            InspectionBoundsUnavailable{.domain = ErrorDomainId{"editor.inspection"},
                                        .code = ErrorCode{"bounds_unavailable"},
                                        .defaultSeverity = ErrorSeverity::Warning,
                                        .summary = "Matching authored viewport geometry is unavailable for the requested object."};

        const ErrorCodeDescriptor
            InspectionGeometryUnavailable{.domain = ErrorDomainId{"editor.inspection"},
                                          .code = ErrorCode{"geometry_unavailable"},
                                          .defaultSeverity = ErrorSeverity::Warning,
                                          .summary =
                                              "Matching committed viewport geometry counts are unavailable for the requested object."};

        const ErrorCodeDescriptor SurfaceBudgetExceeded{.domain = ErrorDomainId{"editor.inspection"},
                                                        .code = ErrorCode{"surface_budget_exceeded"},
                                                        .defaultSeverity = ErrorSeverity::Warning,
                                                        .summary = "The requested surface page exceeds its triangle budget."};
        const ErrorCodeDescriptor ColliderBodyUnavailable{.domain = ErrorDomainId{"editor.inspection"},
                                                          .code = ErrorCode{"collider_body_unavailable"},
                                                          .defaultSeverity = ErrorSeverity::Warning,
                                                          .summary = "A collider's exact authored body is unavailable."};

        /** @brief Converts the existing typed Physics geometry into the private wire projection. */
        struct ProjectColliderShape {
            InspectedColliderShape operator()(const Runtime::PhysicsBoxCollider &shape) const {
                const auto &size = shape.halfExtentsMeters;
                return InspectedColliderBox{{size.x, size.y, size.z}};
            }

            InspectedColliderShape operator()(const Runtime::PhysicsSphereCollider &shape) const {
                return InspectedColliderSphere{shape.radiusMeters};
            }

            InspectedColliderShape operator()(const Runtime::PhysicsCapsuleCollider &shape) const {
                return InspectedColliderCapsule{shape.radiusMeters, shape.cylindricalHalfHeightMeters};
            }

            InspectedColliderShape operator()(const Runtime::PhysicsStaticPlaneCollider &shape) const {
                const auto &normal = shape.normal;
                return InspectedColliderPlane{{normal.x, normal.y, normal.z}, shape.signedDistanceMeters};
            }

            InspectedColliderShape operator()(const Runtime::PhysicsShapeAssetReference &) const {
                return InspectedColliderAsset{};
            }

            InspectedColliderShape operator()(const Runtime::PhysicsAnalyticCollider &shape) const {
                return std::visit(*this, shape);
            }
        };

        /** @brief Copies an authored collider once its exact visible body and slot have been validated. */
        Result<InspectedCollider> ProjectCollider(const SceneObjectId object, const Runtime::ColliderComponent &collider,
                                                  const std::span<const SceneObject> objects) {
            using Output = Result<InspectedCollider>;
            const auto body = std::ranges::find(objects, SceneObjectId{collider.body.object.value}, &SceneObject::id);
            if (body == objects.end() || !body->effectivelyVisible || !body->components.rigidBody ||
                body->components.rigidBody->body != collider.body.body)
                return Output::Failure(MakeError(ColliderBodyUnavailable));
            const auto &pose = collider.localPose;
            return Output::Success({.object = object.value,
                                    .slot = collider.collider.value,
                                    .bodyObject = body->id.value,
                                    .bodySlot = collider.body.body.value,
                                    .translationMeters = {pose.translation.x, pose.translation.y, pose.translation.z},
                                    .rotationXYZW = {pose.rotation.x, pose.rotation.y, pose.rotation.z, pose.rotation.w},
                                    .scale = {collider.scale.x, collider.scale.y, collider.scale.z},
                                    .shape = std::visit(ProjectColliderShape{}, collider.source),
                                    .enabled = collider.enabled,
                                    .sensor = collider.sensor});
        }

        /** @brief Normalizes a finite bounded world segment once for the entire page. */
        std::optional<InspectionSurfaceRay> NormalizeSurfaceRay(const std::optional<InspectionSurfaceRay> &ray) {
            const auto validCoordinate = [](const double value) {
                return std::abs(value) <= std::numeric_limits<float>::max();
            };
            if (!ray || ray->maximumDistance <= 0.0 || !validCoordinate(ray->maximumDistance) ||
                !std::ranges::all_of(ray->origin, validCoordinate) || !std::ranges::all_of(ray->direction, validCoordinate))
                return std::nullopt;
            const double largest = std::max({std::abs(ray->direction[0]), std::abs(ray->direction[1]), std::abs(ray->direction[2])});
            if (largest == 0.0)
                return std::nullopt;
            auto normalized = *ray;
            for (double &coordinate : normalized.direction)
                coordinate /= largest;
            const double length = std::hypot(normalized.direction[0], normalized.direction[1], normalized.direction[2]);
            for (double &coordinate : normalized.direction)
                coordinate /= length;
            return normalized;
        }

        /** @brief Projects authored numeric data without names or runtime handles. */
        AgentViewportTransform LocalTransform(const SceneObject &object) {
            const auto &value = object.localTransform;
            return {object.id.value,
                    {value.translation.x, value.translation.y, value.translation.z},
                    {value.rotation.x, value.rotation.y, value.rotation.z, value.rotation.w},
                    {value.scale.x, value.scale.y, value.scale.z}};
        }

        /** @brief Copies a matrix in wire order independent of its storage convention. */
        std::array<float, 16> RowMajorMatrix(const Math::Mat4 &matrix) {
            std::array<float, 16> values{};
            for (std::size_t row = 0; row < 4; ++row)
                for (std::size_t column = 0; column < 4; ++column)
                    values[row * 4 + column] = matrix.At(row, column);
            return values;
        }

        /** @brief Returns only a committed pose from the matching authored definition. */
        Result<Math::Mat4> ReadInspectionPose(const std::optional<Runtime::RuntimeSceneView> &scene, const bool current,
                                              const SceneObjectId object) {
            using Output = Result<Math::Mat4>;
            if (!current)
                return Output::Failure(MakeError(InspectionUnavailable));
            const auto pose = ResolveSceneObjectWorldTransforms(*scene, object);
            if (pose.HasError() || !Math::IsFinite(pose.Value().localToWorld))
                return Output::Failure(MakeError(InspectionObjectUnavailable));
            return Output::Success(pose.Value().localToWorld);
        }

        /** @brief Projects numeric presence and collection sizes from the authored component set. */
        InspectedComponents ComponentCounts(const SceneObject &object) {
            const auto &c = object.components;
            return {object.id.value,
                    {c.camera.has_value(),
                     c.hasAnimation,
                     c.light.has_value(),
                     c.triggerVolume.has_value(),
                     c.audioSource.has_value(),
                     c.audioListener.has_value(),
                     c.hasUiCanvas,
                     c.navigationSurface.has_value(),
                     c.navigationRegion.has_value(),
                     c.navigationModifier.has_value(),
                     c.navigationLink.has_value(),
                     c.navigationAgent.has_value(),
                     c.hasAiAgent,
                     c.hasAiController,
                     c.characterController.has_value(),
                     c.rigidBody.has_value(),
                     c.colliders.size(),
                     c.physicsConstraints.size(),
                     c.behaviors.size(),
                     c.gameplayComponentCount,
                     c.navigationSourceCount}};
        }

        /** @brief Counts per-instance submissions using retained CPU spans without reading their contents. */
        Result<InspectedGeometry> GeometryCounts(const EditorViewportSceneSnapshot &geometry, const SceneObjectId id) {
            using Output = Result<InspectedGeometry>;
            InspectedGeometry result{.object = id.value};
            for (std::size_t i = 0; i < geometry.instanceObjects.size(); ++i) {
                if (geometry.instanceObjects[i] != id)
                    continue;
                const auto mesh =
                    std::ranges::find(geometry.meshResources, geometry.instances[i].mesh, &EditorViewportMeshResourceView::handle);
                if (mesh == geometry.meshResources.end() || mesh->vertices.empty() || mesh->indices.empty() || mesh->indices.size() % 3)
                    return Output::Failure(MakeError(InspectionGeometryUnavailable));
                ++result.instances;
                result.vertices += mesh->vertices.size();
                result.triangles += mesh->indices.size() / 3;
            }
            if (!result.instances)
                return Output::Failure(MakeError(InspectionGeometryUnavailable));
            return Output::Success(result);
        }

        /** @brief Tests a retained mesh using the committed world pose and preserves the closest sample so far. */
        Result<void> SampleInspectionMesh(const EditorViewportMeshResourceView &mesh, const Math::Mat4 &world,
                                          const InspectionSurfaceRay &ray, std::optional<InspectionSurfaceSample> &nearest,
                                          std::size_t &remainingTriangles) {
            const auto project = [&mesh, &world](const std::uint32_t vertex) -> std::optional<std::array<double, 3>> {
                if (vertex >= mesh.vertices.size())
                    return std::nullopt;
                const auto point = Math::TransformPoint(world, mesh.vertices[vertex].position);
                if (!Math::IsFinite(point))
                    return std::nullopt;
                return std::array<double, 3>{point.x, point.y, point.z};
            };
            const auto status = SampleInspectionTriangles(mesh.indices, ray, project, nearest, remainingTriangles);
            if (status == InspectionSurfaceScan::Complete)
                return Result<void>::Success();
            const auto &failure = status == InspectionSurfaceScan::BudgetExceeded ? SurfaceBudgetExceeded : InspectionGeometryUnavailable;
            return Result<void>::Failure(MakeError(failure));
        }

        /** @brief Samples all matching retained mesh instances for one exact authored target. */
        Result<InspectedSurface> SampleSurface(const EditorViewportSceneSnapshot &geometry, const SceneObjectId id, const Math::Mat4 &world,
                                               const InspectionSurfaceRay &ray, std::size_t &remainingTriangles) {
            using Output = Result<InspectedSurface>;
            InspectedSurface result{.object = id.value};
            bool foundMesh = false;
            for (std::size_t i = 0; i < geometry.instanceObjects.size(); ++i) {
                if (geometry.instanceObjects[i] != id)
                    continue;
                const auto mesh =
                    std::ranges::find(geometry.meshResources, geometry.instances[i].mesh, &EditorViewportMeshResourceView::handle);
                if (mesh == geometry.meshResources.end())
                    return Output::Failure(MakeError(InspectionGeometryUnavailable));
                const auto sampled = SampleInspectionMesh(*mesh, world, ray, result.sample, remainingTriangles);
                if (sampled.HasError())
                    return Output::Failure(sampled.ErrorValue());
                foundMesh = true;
            }
            if (!foundMesh)
                return Output::Failure(MakeError(InspectionGeometryUnavailable));
            return Output::Success(result);
        }

        /** @brief Validates typed page boundaries independently of transport schema admission. */
        bool ValidInspectionPage(const ObjectInspectionRequest &request) {
            const auto count = request.objects.size();
            const auto maximum = ObjectInspectionRequest::MaximumObjects;
            return count <= maximum && request.offset < count && request.limit > 0 && request.limit <= maximum &&
                   (request.offset == 0 || request.expected.has_value());
        }

        /** @brief Admits only one exact source object and a bounded collider window. */
        bool ValidCollisionPage(const ObjectInspectionRequest &request) {
            return request.objects.size() == 1 && request.limit > 0 && request.limit <= CollisionInspectionPage::MaximumColliders &&
                   request.offset <= CollisionInspectionPage::MaximumOffset && (request.offset == 0 || request.expected.has_value());
        }

        using InspectionObjects = std::array<const SceneObject *, ObjectInspectionRequest::MaximumObjects>;

        struct InspectionLookup final {
            std::uint64_t id;
            std::size_t requestIndex;
        };

        /** @brief Maps an ID to a bit used to skip definite misses before exact lookup. */
        constexpr std::uint64_t InspectionIdBit(const std::uint64_t id) noexcept {
            return std::uint64_t{1} << (id % std::numeric_limits<std::uint64_t>::digits);
        }

        /** @brief Finds the valid prefix so earlier missing or hidden objects retain precedence over later malformed IDs. */
        std::size_t ValidInspectionPrefix(const std::span<const std::uint64_t> ids) {
            for (std::size_t index = 0; index < ids.size(); ++index) {
                const auto earlier = ids.first(index);
                if (!ids[index] || std::ranges::find(earlier, ids[index]) != earlier.end())
                    return index;
            }
            return ids.size();
        }

        /** @brief Scans the authored objects once with a bounded, request-local lookup table. */
        InspectionObjects FindInspectionBatch(const std::span<const SceneObject> objects, const std::span<const std::uint64_t> ids) {
            InspectionObjects resolved{};
            std::array<InspectionLookup, ObjectInspectionRequest::MaximumObjects> storage{};
            const auto lookup = std::span{storage}.first(ids.size());
            std::uint64_t possibleIds{};
            for (std::size_t index = 0; index < ids.size(); ++index) {
                lookup[index] = {ids[index], index};
                possibleIds |= InspectionIdBit(ids[index]);
            }
            std::ranges::sort(lookup, {}, &InspectionLookup::id);
            const auto minimumId = lookup.front().id;
            const auto maximumId = lookup.back().id;
            const auto *begin = lookup.data();
            const auto *end = begin + lookup.size();
            const auto compareId = [](const InspectionLookup &entry, const std::uint64_t id) {
                return entry.id < id;
            };
            auto remaining = lookup.size();
            for (const auto &object : objects) {
                const auto id = object.id.value;
                if (id < minimumId || id > maximumId || (possibleIds & InspectionIdBit(id)) == 0)
                    continue;
                const auto *entry = std::lower_bound(begin, end, id, compareId);
                if (entry == end || entry->id != id || resolved[entry->requestIndex])
                    continue;
                resolved[entry->requestIndex] = &object;
                if (--remaining == 0)
                    break;
            }
            return resolved;
        }

        /** @brief Avoids sorting or filling a lookup table for empty and single-object requests. */
        InspectionObjects FindInspectionObjects(const std::span<const SceneObject> objects, const std::span<const std::uint64_t> ids) {
            if (ids.size() > 1)
                return FindInspectionBatch(objects, ids);
            InspectionObjects resolved{};
            if (!ids.empty()) {
                if (const auto object = std::ranges::find(objects, SceneObjectId{ids.front()}, &SceneObject::id); object != objects.end())
                    resolved.front() = std::to_address(object);
            }
            return resolved;
        }

        /** @brief Projects the bounded, unique selection in owner order from one pass over the authored objects. */
        bool FillViewportTransforms(AgentSceneSelectionSnapshot &snapshot, const std::span<const SceneObject> objects,
                                    const AgentViewportComponents components) {
            if (components != AgentViewportComponents::LocalTransforms)
                return true;
            static_assert(AgentSceneSelectionSnapshot::MaximumObjects <= ObjectInspectionRequest::MaximumObjects);
            const auto ids = std::span{snapshot.objects}.first(snapshot.objectCount);
            const auto resolved = FindInspectionObjects(objects, ids);
            for (const auto *object : std::span{resolved}.first(ids.size())) {
                if (!object)
                    return false;
                snapshot.transforms[snapshot.transformCount++] = LocalTransform(*object);
            }
            return true;
        }

        /** @brief Resolves each requested visible ID once, including IDs outside the page. */
        Result<InspectionObjects> ResolveInspectionObjects(const std::span<const SceneObject> objects,
                                                           const std::span<const std::uint64_t> ids) {
            using Output = Result<InspectionObjects>;
            if (ids.size() > ObjectInspectionRequest::MaximumObjects)
                return Output::Failure(MakeError(InspectionInvalidPage));
            const auto prefix = ValidInspectionPrefix(ids);
            const auto resolved = FindInspectionObjects(objects, ids.first(prefix));
            for (const auto *object : std::span{resolved}.first(prefix)) {
                if (!object || !object->effectivelyVisible)
                    return Output::Failure(MakeError(InspectionObjectUnavailable));
            }
            if (prefix != ids.size())
                return Output::Failure(MakeError(InspectionInvalidPage));
            return Output::Success(resolved);
        }

        /** @brief Resolves a pair to exact authored body slots without exposing invisible objects. */
        Result<std::array<Runtime::PhysicsBodyReference, 2>> ResolvePenetrationBodies(const std::span<const SceneObject> objects,
                                                                                      const ObjectInspectionRequest &request) {
            using Output = Result<std::array<Runtime::PhysicsBodyReference, 2>>;
            if (request.objects.size() != 2 || request.offset != 0 || !request.physicsChannel)
                return Output::Failure(MakeError(InspectionInvalidPage));
            const auto resolved = ResolveInspectionObjects(objects, request.objects);
            if (resolved.HasError())
                return Output::Failure(resolved.ErrorValue());
            const auto *source = resolved.Value()[0];
            const auto *target = resolved.Value()[1];
            if (!source->components.rigidBody || !target->components.rigidBody)
                return Output::Failure(MakeError(ColliderBodyUnavailable));
            return Output::Success({Runtime::PhysicsBodyReference{{source->id.value}, source->components.rigidBody->body},
                                    Runtime::PhysicsBodyReference{{target->id.value}, target->components.rigidBody->body}});
        }

        /** @brief Propagates authoring admission failures and rejects stale continuation revisions. */
        Result<void> CheckInspectionScene(const Result<InspectionSceneRevision> &scene, const ObjectInspectionRequest &request) {
            if (scene.HasError())
                return Result<void>::Failure(scene.ErrorValue());
            if (request.expected && *request.expected != scene.Value())
                return Result<void>::Failure(MakeError(InspectionStale));
            return Result<void>::Success();
        }

        /** @brief Shares revision, ordering, visibility and pagination rules across numeric projections. */
        template <typename Page, typename Project>
        Result<Page> ReadInspectionPage(const Result<InspectionSceneRevision> &scene, const ObjectInspectionRequest &request,
                                        const std::span<const SceneObject> objects, Project project) {
            using Output = Result<Page>;
            if (const auto admitted = CheckInspectionScene(scene, request); admitted.HasError())
                return Output::Failure(admitted.ErrorValue());
            if (!ValidInspectionPage(request))
                return Output::Failure(MakeError(InspectionInvalidPage));
            const auto resolved = ResolveInspectionObjects(objects, request.objects);
            if (resolved.HasError())
                return Output::Failure(resolved.ErrorValue());
            Page page{.scene = scene.Value()};
            const auto end = std::min(request.offset + request.limit, request.objects.size());
            page.records.reserve(end - request.offset);
            for (std::size_t index = request.offset; index < end; ++index) {
                auto record = project(*resolved.Value()[index]);
                if (record.HasError())
                    return Output::Failure(record.ErrorValue());
                page.records.push_back(std::move(record).Value());
            }
            if (end < request.objects.size())
                page.nextOffset = end;
            return Output::Success(std::move(page));
        }

        /** @brief Extends a bounding union, with the first valid part supplying its origin. */
        void MergeInspectionBounds(std::optional<Math::Aabb> &bounds, const Math::Aabb &part) {
            if (!bounds) {
                bounds = part;
                return;
            }
            bounds->minimum = {std::min(bounds->minimum.x, part.minimum.x), std::min(bounds->minimum.y, part.minimum.y),
                               std::min(bounds->minimum.z, part.minimum.z)};
            bounds->maximum = {std::max(bounds->maximum.x, part.maximum.x), std::max(bounds->maximum.y, part.maximum.y),
                               std::max(bounds->maximum.z, part.maximum.z)};
        }

        /** @brief Converts the committed affine frame and mesh bounds into the numeric oriented enclosure. */
        std::optional<InspectedOrientedBounds> OrientInspectionBounds(const Math::Aabb &local, const Math::Mat4 &world) {
            const auto column = [&world](const int index) -> InspectionVector {
                return {world.At(0, index), world.At(1, index), world.At(2, index)};
            };
            return MeasureInspectionOrientedBounds({local.minimum.x, local.minimum.y, local.minimum.z},
                                                   {local.maximum.x, local.maximum.y, local.maximum.z}, {column(0), column(1), column(2)},
                                                   column(3));
        }

        /** @brief Unions mesh bounds transformed by the committed authored pose, ignoring gizmo preview transforms. */
        Result<InspectedBounds> BoundsAtPose(const EditorViewportSceneSnapshot &geometry, const SceneObjectId object,
                                             const Math::Mat4 &world, const bool includeOriented) {
            using Output = Result<InspectedBounds>;
            std::optional<Math::Aabb> merged;
            std::optional<Math::Aabb> localMerged;
            for (std::size_t i = 0; i < geometry.instanceObjects.size(); ++i) {
                if (geometry.instanceObjects[i] != object)
                    continue;
                const auto &local = geometry.instances[i].localBounds;
                const auto bounds = Math::TransformAabb(local, world);
                if (bounds.HasError())
                    return Output::Failure(MakeError(InspectionBoundsUnavailable));
                MergeInspectionBounds(merged, bounds.Value());
                if (includeOriented)
                    MergeInspectionBounds(localMerged, local);
            }
            if (!merged)
                return Output::Failure(MakeError(InspectionBoundsUnavailable));
            const auto oriented = localMerged ? OrientInspectionBounds(*localMerged, world) : std::nullopt;
            if (includeOriented && !oriented)
                return Output::Failure(MakeError(InspectionBoundsUnavailable));
            return Output::Success({object.value,
                                    {merged->minimum.x, merged->minimum.y, merged->minimum.z},
                                    {merged->maximum.x, merged->maximum.y, merged->maximum.z},
                                    oriented});
        }

        /** @brief Computes bounds from committed object transforms. */
        Result<InspectedBounds> WorldBounds(const EditorViewportSceneSnapshot &geometry, const Runtime::RuntimeSceneView &active,
                                            const SceneObject &object) {
            const auto world = ResolveSceneObjectWorldTransforms(active, object.id);
            if (world.HasError())
                return Result<InspectedBounds>::Failure(MakeError(InspectionBoundsUnavailable));
            return BoundsAtPose(geometry, object.id, world.Value().localToWorld, true);
        }

        /** @brief Validates the exact normalized region independently of the MCP input schema. */
        bool ValidViewportRegion(const std::optional<InspectionViewportRegion> &region) {
            if (!region || !std::isfinite(region->aspect) || region->aspect <= 0.0F)
                return false;
            const auto &rect = region->rect;
            for (std::size_t axis = 0; axis < rect.minimum.size(); ++axis) {
                if (!(0.0 <= rect.minimum[axis] && rect.minimum[axis] < rect.maximum[axis] && rect.maximum[axis] <= 1.0))
                    return false;
            }
            return true;
        }

        /** @brief Projects the exact committed world bounds with one snapshot of the editor camera. */
        Result<InspectedVisualIssues> ProjectInspectionVisualIssues(const InspectedBounds &bounds, const Math::Mat4 &viewProjection,
                                                                    const InspectionViewportRect &region) {
            using Output = Result<InspectedVisualIssues>;
            std::array<InspectionClipPoint, 8> corners{};
            for (std::size_t index = 0; index < corners.size(); ++index) {
                const Math::Vec4 point{(index & 1U) ? bounds.maximum[0] : bounds.minimum[0],
                                       (index & 2U) ? bounds.maximum[1] : bounds.minimum[1],
                                       (index & 4U) ? bounds.maximum[2] : bounds.minimum[2], 1.0F};
                const auto clip = Math::TransformHomogeneous(viewProjection, point);
                if (!Math::IsFinite(clip))
                    return Output::Failure(MakeError(InspectionBoundsUnavailable));
                corners[index] = {clip.x, clip.y, clip.z, clip.w};
            }
            return Output::Success(MeasureInspectionViewport(bounds.object, corners, region));
        }

        struct DistanceSample {
            InspectedBounds bounds;
            Math::Vec3 forward;
        };

        /** @brief Uses the exact committed pose for both the target bounds and its authored forward direction. */
        Result<DistanceSample> SampleDistance(const EditorViewportSceneSnapshot &geometry, const Runtime::RuntimeSceneView &active,
                                              const SceneObject &object) {
            using Output = Result<DistanceSample>;
            const auto world = ResolveSceneObjectWorldTransforms(active, object.id);
            if (world.HasError())
                return Output::Failure(MakeError(InspectionBoundsUnavailable));
            const auto &pose = world.Value().localToWorld;
            auto bounds = BoundsAtPose(geometry, object.id, pose, false);
            if (bounds.HasError())
                return Output::Failure(bounds.ErrorValue());
            const auto forward = Math::TryNormalize(Math::TransformDirection(pose, {0.0F, 0.0F, -1.0F}));
            if (forward.HasError())
                return Output::Failure(MakeError(InspectionGeometryUnavailable));
            return Output::Success({std::move(bounds).Value(), forward.Value()});
        }

        /** @brief Keeps the public numeric context independent of internal editor interaction enums. */
        AgentViewportTool CapturedViewportTool(const EditorTransformTool tool) noexcept {
            switch (tool) {
                case EditorTransformTool::Move:
                    return AgentViewportTool::Move;
                case EditorTransformTool::Rotate:
                    return AgentViewportTool::Rotate;
                case EditorTransformTool::Scale:
                    return AgentViewportTool::Scale;
                case EditorTransformTool::Select:
                    return AgentViewportTool::Select;
            }
            return AgentViewportTool::Select;
        }

        /** @brief Copies numeric camera and tool values into detached viewport evidence. */
        AgentViewportOverview DescribeViewport(const EditorViewportCamera &camera, const std::uint64_t revision,
                                               const EditorTransformTool tool) noexcept {
            const bool orthographic = camera.projection == Runtime::CameraProjection::Orthographic;
            return {.revision = revision,
                    .position = {camera.position.x, camera.position.y, camera.position.z},
                    .target = {camera.target.x, camera.target.y, camera.target.z},
                    .up = {camera.up.x, camera.up.y, camera.up.z},
                    .verticalExtent = orthographic ? camera.orthographicHeight : camera.verticalFovRadians,
                    .nearPlane = camera.nearPlane,
                    .farPlane = camera.farPlane,
                    .orthographic = orthographic,
                    .tool = CapturedViewportTool(tool)};
        }

        /** @brief Classifies the complete typed authored component set for hierarchy presentation. */
        SceneObjectKind PresentedKind(const SceneObjectSnapshot &object) {
            int componentCount = 0;
            using enum SceneObjectKind;
            SceneObjectKind singleComponentKind = GameObject;

            if (object.primitiveMesh.has_value() || object.meshAsset.has_value()) {
                componentCount++;
                singleComponentKind = Mesh;
            }
            if (object.components.camera.has_value()) {
                componentCount++;
                singleComponentKind = Camera;
            }
            if (object.components.light.has_value()) {
                componentCount++;
                singleComponentKind = Light;
            }
            if (object.components.triggerVolume.has_value()) {
                componentCount++;
                singleComponentKind = TriggerVolume;
            }
            if (object.components.audioSource.has_value()) {
                componentCount++;
                singleComponentKind = AudioSource;
            }

            if (object.components.characterController) {
                ++componentCount;
                singleComponentKind = GameObject;
            }

            return componentCount == 1 ? singleComponentKind : GameObject;
        }

        /** @brief Keeps only fields consumed by workspace editing and numerical inspection. */
        SceneObjectComponentProjection PresentComponents(const SceneSource::SceneObjectComponentSet &components) {
            return {.camera = components.camera,
                    .light = components.light,
                    .triggerVolume = components.triggerVolume,
                    .audioSource = components.audioSource,
                    .audioListener = components.audioListener,
                    .navigationSurface = components.navigationSurface,
                    .navigationRegion = components.navigationRegion,
                    .navigationModifier = components.navigationModifier,
                    .navigationLink = components.navigationLink,
                    .navigationAgent = components.navigationAgent,
                    .characterController = components.characterController,
                    .rigidBody = components.rigidBody,
                    .colliders = components.colliders,
                    .physicsConstraints = components.physicsConstraints,
                    .behaviors = components.behaviors,
                    .gameplayComponentCount = components.gameplayComponents.size(),
                    .navigationSourceCount = components.navigationSources.size(),
                    .hasAnimation = components.animation.has_value(),
                    .hasUiCanvas = components.uiCanvas.has_value(),
                    .hasAiAgent = components.aiAgent.has_value(),
                    .hasAiController = components.aiController.has_value()};
        }
    }  // namespace

    /** @copydoc EditorWorkspaceController::CaptureAgentSceneSelection */
    std::optional<AgentSceneSelectionSnapshot> EditorWorkspaceController::CaptureAgentSceneSelection(
        const AgentSceneSelectionPurpose purpose) {
        const auto &selection = m_selection.Current();
        if (m_viewModel->projectRoot.empty() || !SceneState().document.State().IsValid())
            return std::nullopt;
        const auto play = ReadAgentReferenceScene();
        using enum AgentSceneSelectionPurpose;
        switch (purpose) {
            case ImmersivePlay:
                if ((m_viewModel->HasWorldDocument() && !m_mountedWorldPlaySelected) || !play)
                    return std::nullopt;
                break;
            case ImmersiveEdit:
                if (m_playSession->State() != EditorPlaySessionState::Idle || !InspectSceneRevision().HasValue() ||
                    selection.objects.size() > AgentSceneSelectionSnapshot::MaximumObjects)
                    return std::nullopt;
                break;
            case SelectedObjects:
                if (m_viewModel->HasWorldDocument() || !selection.revision.value || selection.objects.empty())
                    return std::nullopt;
                break;
            default:
                return std::nullopt;
        }
        auto captured = CaptureAgentSelectionValues(AgentSceneSelectionLifetime(play ? &*play : nullptr));
        if (purpose == ImmersivePlay && m_mountedWorldPlaySelected) {
            captured.objectCount = 0;
            captured.truncated = false;
        }
        return captured;
    }

    /** @copydoc EditorWorkspaceController::SelectMountedWorldPlay */
    void EditorWorkspaceController::SelectMountedWorldPlay(const bool selected) noexcept {
        if (m_mountedWorldPlaySelected == selected)
            return;
        m_mountedWorldPlaySelected = selected;
        InvalidateAgentSceneSelection();
    }

    /** @copydoc EditorWorkspaceController::ReadAgentReferenceScene */
    std::optional<Runtime::RuntimeSceneView> EditorWorkspaceController::ReadAgentReferenceScene() const {
        const auto play = m_playSession->SceneView();
        if (m_playSession->State() != EditorPlaySessionState::Playing || !play || !play->IsCurrent() ||
            play->DefinitionRevision().value != SceneState().document.State().value)
            return std::nullopt;
        return play;
    }

    /** @copydoc EditorWorkspaceController::ReadAuthoredRuntimeScene */
    std::optional<Runtime::RuntimeSceneView> EditorWorkspaceController::ReadAuthoredRuntimeScene() const noexcept {
        return m_runtimeScene.ActiveScene();
    }

    namespace {
        /** @brief Admits the receipt only for the source that produced the current Play geometry. */
        bool MatchesAgentReferenceSource(const AgentSceneReferenceRequest &request, const bool mountedWorld,
                                         const std::uint64_t structuralRevision) noexcept {
            using enum AgentSceneReferenceSource;
            switch (request.source) {
                case Selection:
                    return !request.mounted && request.structuralRevision == 0 && (!mountedWorld || request.objects.empty());
                case Pointing:
                case Location:
                    return request.mounted == mountedWorld && request.structuralRevision == structuralRevision;
            }
            return false;
        }

        /** @brief Owner-lane classification with an optional authored label borrowed for immediate copying. */
        struct ClassifiedAgentReference final {
            AgentSceneReferenceState state;
            std::string_view displayName{};
        };

        /** @brief Checks candidate eligibility against authored state and committed Play membership. */
        ClassifiedAgentReference ClassifyAgentReference(const std::span<const SceneObjectSnapshot> objects, const bool admitted,
                                                        const Runtime::RuntimeSceneView &play, const SceneObjectId object) {
            using enum AgentSceneReferenceState;
            const auto authored = std::ranges::find(objects, object, &SceneObjectSnapshot::id);
            if (authored == objects.end())
                return {Deleted};
            if (!admitted)
                return {OutOfScope};
            const auto editorState = ResolveSceneObjectEditorState(objects, object);
            if (!editorState)
                return {OutOfScope};
            if (!editorState->effectivelyVisible)
                return {Hidden};
            if (!play.Find({object.value}))
                return {OutOfScope};
            const auto name = IsValidSceneObjectName(authored->name) ? std::string_view{authored->name} : std::string_view{};
            return {editorState->effectivelyLocked ? Locked : Available, name};
        }

        /** @brief Mounted references come from committed runtime content under an exact structural revision. */
        ClassifiedAgentReference ClassifyMountedReference(const Runtime::RuntimeSceneView &play, const SceneObjectId object) {
            using enum AgentSceneReferenceState;
            return {play.Find({object.value}) ? Available : OutOfScope};
        }

        /** @brief Projects press-time coordinates only for objects still eligible in this Play scene. */
        std::optional<AgentSceneReferenceReview> ReviewAgentReferenceLocations(const AgentSceneReferenceRequest &request,
                                                                               const std::span<const SceneObjectSnapshot> objects,
                                                                               const Runtime::RuntimeSceneView &play) {
            if (!request.objects.empty() || request.locations.size() > AgentSceneSelectionSnapshot::MaximumObjects)
                return std::nullopt;
            AgentSceneReferenceReview review{.documentRevision = request.documentRevision, .mounted = request.mounted};
            for (const auto &location : request.locations) {
                if (!Math::IsFinite(location.worldPosition))
                    return std::nullopt;
                const SceneObjectId object{location.object};
                const auto reference =
                    review.mounted ? ClassifyMountedReference(play, object) : ClassifyAgentReference(objects, true, play, object);
                auto &candidate = review.candidates[review.count++];
                candidate = {.object = location.object, .state = reference.state, .displayName = std::string{reference.displayName}};
                if (reference.state == AgentSceneReferenceState::Available)
                    candidate.worldPosition = location.worldPosition;
            }
            return review;
        }

        /** @brief Projects object candidates through the appropriate authored or committed cell owner. */
        std::optional<AgentSceneReferenceReview> ReviewAgentReferenceObjects(const AgentSceneReferenceRequest &request,
                                                                             const std::span<const SceneObjectSnapshot> objects,
                                                                             const std::span<const SceneObjectId> selection,
                                                                             const Runtime::RuntimeSceneView &play) {
            if (!request.locations.empty() || request.objects.size() > AgentSceneSelectionSnapshot::MaximumObjects)
                return std::nullopt;
            AgentSceneReferenceReview review{.documentRevision = request.documentRevision, .mounted = request.mounted};
            // A caller can submit a prefix of a truncated snapshot. Only the owner knows the full selection size.
            if (request.source == AgentSceneReferenceSource::Selection && selection.size() > AgentSceneSelectionSnapshot::MaximumObjects) {
                review.outcome = AgentSceneReferenceReview::Outcome::SelectionLimitExceeded;
                return review;
            }
            for (const auto object : request.objects) {
                const SceneObjectId id{object};
                const bool admitted =
                    request.source == AgentSceneReferenceSource::Pointing || std::ranges::find(selection, id) != selection.end();
                const auto reference =
                    review.mounted ? ClassifyMountedReference(play, id) : ClassifyAgentReference(objects, admitted, play, id);
                review.candidates[review.count++] = {.object = object,
                                                     .state = reference.state,
                                                     .displayName = std::string{reference.displayName}};
            }
            return review;
        }

        /** @brief Translates the host transition into the editor-facing review kind. */
        std::optional<AgentSceneContactKind> AgentContactKind(const EditorPlayContactSnapshot::Kind kind) noexcept {
            using enum EditorPlayContactSnapshot::Kind;
            switch (kind) {
                case ContactBegin:
                    return AgentSceneContactKind::ContactBegin;
                case ContactEnd:
                    return AgentSceneContactKind::ContactEnd;
                case TriggerEnter:
                    return AgentSceneContactKind::TriggerEnter;
                case TriggerExit:
                    return AgentSceneContactKind::TriggerExit;
            }
            return std::nullopt;
        }

        /** @brief Translates a complete Physics publication after checking every peer's generation and editor eligibility. */
        std::optional<AgentSceneContactReview> ReviewAgentContactPeers(AgentSceneContactReview review,
                                                                       const EditorPlayContactSnapshot &contacts,
                                                                       const std::span<const SceneObjectSnapshot> objects,
                                                                       const Runtime::RuntimeSceneView &play) {
            if (contacts.structuralRevision != review.structuralRevision || contacts.completedTick == 0 ||
                contacts.count > std::min(contacts.contacts.size(), review.contacts.size()))
                return std::nullopt;
            review.completedTick = contacts.completedTick;
            for (const auto &contact : std::span{contacts.contacts}.first(contacts.count)) {
                const auto kind = AgentContactKind(contact.kind);
                if (!kind || contact.peer == contacts.anchor.entity)
                    return std::nullopt;
                const auto peer = play.Get({contacts.anchor.runtime, contact.peer});
                if (peer.HasError() || !peer.Value().authoredObject)
                    return std::nullopt;
                const auto object = peer.Value().authoredObject->value;
                if (ClassifyAgentReference(objects, true, play, {object}).state != AgentSceneReferenceState::Available)
                    return std::nullopt;
                review.contacts[review.count++] = {object, *kind};
            }
            return review;
        }
    }  // namespace

    /** @copydoc EditorWorkspaceController::ReviewAgentSceneReferences */
    std::optional<AgentSceneReferenceReview> EditorWorkspaceController::ReviewAgentSceneReferences(
        const AgentSceneReferenceRequest &request) const {
        const auto play = ReadAgentReferenceScene();
        if (!play || play->RuntimeId().value != request.worldGeneration || !AgentSceneSelectionLifetimeCurrent(request.lifetime))
            return std::nullopt;
        if (request.documentEpoch != SceneState().document.ReplacementEpoch() ||
            request.documentRevision != SceneState().document.Revision().value)
            return std::nullopt;

        // Selection has no press-time revision. Its lifetime must still name the captured Play topology.
        if (request.source == AgentSceneReferenceSource::Selection &&
            (m_agentSelectionWorld != request.worldGeneration || m_agentSelectionTopology != play->StructuralRevision()))
            return std::nullopt;
        if (!MatchesAgentReferenceSource(request, m_mountedWorldPlaySelected, play->StructuralRevision()))
            return std::nullopt;
        const auto objects = SceneState().document.Objects();
        const auto &selection = m_selection.Current();
        const auto authoredSelection =
            m_mountedWorldPlaySelected ? std::span<const SceneObjectId>{} : std::span<const SceneObjectId>{selection.objects};
        auto review = request.source == AgentSceneReferenceSource::Location
                          ? ReviewAgentReferenceLocations(request, objects, *play)
                          : ReviewAgentReferenceObjects(request, objects, authoredSelection, *play);
        if (review) {
            review->documentEpoch = request.documentEpoch;
            review->worldGeneration = request.worldGeneration;
            review->structuralRevision = play->StructuralRevision();
            review->selectionRevision = selection.revision.value;
            review->mounted = m_mountedWorldPlaySelected;
            review->lifetime = request.lifetime;
        }
        return review;
    }

    /** @copydoc EditorWorkspaceController::AgentSceneReferencesCurrent */
    bool EditorWorkspaceController::AgentSceneReferencesCurrent(const AgentSceneReferenceReview &review) const {
        const auto play = ReadAgentReferenceScene();
        return play && AgentSceneSelectionLifetimeCurrent(review.lifetime) && review.worldGeneration == play->RuntimeId().value &&
               review.structuralRevision == play->StructuralRevision() &&
               review.documentEpoch == SceneState().document.ReplacementEpoch() &&
               review.documentRevision == SceneState().document.Revision().value &&
               review.selectionRevision == m_selection.Current().revision.value && review.mounted == m_mountedWorldPlaySelected;
    }

    /** @copydoc EditorWorkspaceController::ReadSelectedPlayReferences */
    std::optional<AgentSceneReferenceReview> EditorWorkspaceController::ReadSelectedPlayReferences() {
        const auto play = ReadAgentReferenceScene();
        if (!play || !CanReviewSelectedPlayReferences())
            return std::nullopt;
        const auto selection = CaptureAgentSceneSelection(AgentSceneSelectionPurpose::ImmersivePlay);
        if (!selection)
            return std::nullopt;
        return ReviewAgentSceneReferences({.documentEpoch = selection->documentEpoch,
                                           .documentRevision = selection->documentRevision,
                                           .worldGeneration = play->RuntimeId().value,
                                           .objects = std::span{selection->objects}.first(selection->objectCount),
                                           .lifetime = selection->lifetime});
    }

    /** @copydoc EditorWorkspaceController::CanReviewSelectedPlayReferences */
    bool EditorWorkspaceController::CanReviewSelectedPlayReferences() const noexcept {
        return m_playSession->State() == EditorPlaySessionState::Playing && !m_viewModel->HasWorldDocument() && !m_mountedWorldPlaySelected;
    }

    /** @copydoc EditorWorkspaceController::AgentSceneContactsCurrent */
    bool EditorWorkspaceController::AgentSceneContactsCurrent(const AgentSceneContactReview &review) const {
        const auto play = ReadAgentReferenceScene();
        if (!play || !CanReviewAgentSceneContacts() || !AgentSceneSelectionLifetimeCurrent(review.lifetime))
            return false;
        const auto &selection = m_selection.Current();
        return review.object == selection.primary->value && review.worldGeneration == play->RuntimeId().value &&
               review.structuralRevision == play->StructuralRevision() &&
               review.documentEpoch == SceneState().document.ReplacementEpoch() &&
               review.documentRevision == SceneState().document.Revision().value && review.selectionRevision == selection.revision.value;
    }

    /** @copydoc EditorWorkspaceController::CanReviewAgentSceneContacts */
    bool EditorWorkspaceController::CanReviewAgentSceneContacts() const {
        return CanReviewSelectedPlayReferences() && m_selection.Current().primary.has_value();
    }

    /** @copydoc EditorWorkspaceController::ReadAgentSceneContacts */
    std::optional<AgentSceneContactReview> EditorWorkspaceController::ReadAgentSceneContacts() {
        const auto play = ReadAgentReferenceScene();
        if (!play || !CanReviewAgentSceneContacts())
            return std::nullopt;
        const auto &selection = m_selection.Current();
        const auto primary = selection.primary;
        const auto objects = SceneState().document.Objects();
        if (ClassifyAgentReference(objects, true, *play, *primary).state != AgentSceneReferenceState::Available)
            return std::nullopt;
        const auto entity = play->Find({primary->value});
        if (!entity)
            return std::nullopt;
        const AgentSceneContactReview review{.object = primary->value,
                                             .worldGeneration = play->RuntimeId().value,
                                             .structuralRevision = play->StructuralRevision(),
                                             .documentEpoch = SceneState().document.ReplacementEpoch(),
                                             .documentRevision = SceneState().document.Revision().value,
                                             .selectionRevision = selection.revision.value,
                                             .lifetime = AgentSceneSelectionLifetime(&*play).Token()};
        const auto contacts = m_playSession->ReadAgentSceneContacts(*entity);
        if (!contacts || contacts->anchor != *entity || !AgentSceneContactsCurrent(review))
            return std::nullopt;
        return ReviewAgentContactPeers(review, *contacts, objects, *play);
    }

    /** @copydoc EditorWorkspaceController::CaptureAgentViewport */
    std::optional<AgentSceneSelectionSnapshot> EditorWorkspaceController::CaptureAgentViewport(const AgentViewportComponents components) {
        const auto &camera = m_viewport.Current().camera;
        if (m_viewportPublication->retiringAgentViewport || !InspectSceneRevision().HasValue() || m_cameraPreview ||
            m_activePrefabDocument || m_activeTerrainDocument || !camera.IsValid())
            return std::nullopt;
        if (!m_agentViewportLifetime) {
            m_agentViewportLifetime.emplace();
            ++m_agentViewportRevision;
        }
        auto snapshot = CaptureAgentSelectionValues(*m_agentViewportLifetime);
        snapshot.viewport = DescribeViewport(camera, m_agentViewportRevision, m_viewModel->activeTransformTool);
        if (!FillViewportTransforms(snapshot, m_viewModel->objects, components))
            return std::nullopt;
        return snapshot;
    }

    namespace {
        /** @brief Follows the exact ancestry used to resolve one committed Scene camera pose. */
        Result<bool> CameraPlacementMayChange(const Runtime::RuntimeSceneView &scene, Runtime::RuntimeEntityView entity,
                                              const std::span<const std::uint64_t> transforms) {
            constexpr std::size_t MaximumCameraAncestors = 64;  // Matches SceneCamera's bounded pose resolution.
            for (std::size_t depth = 0; depth < MaximumCameraAncestors; ++depth) {
                if (entity.authoredObject && std::ranges::find(transforms, entity.authoredObject->value) != transforms.end())
                    return Result<bool>::Success(true);
                if (!entity.parent)
                    break;
                const auto parent = scene.Get(*entity.parent);
                if (parent.HasError())
                    return Result<bool>::Failure(parent.ErrorValue());
                entity = parent.Value();
            }
            return Result<bool>::Success(false);
        }
    }  // namespace

    /** @copydoc ReadAgentSceneCameraImpact */
    Result<bool> ReadAgentSceneCameraImpact(const Runtime::RuntimeSceneView &scene, const std::span<const std::uint64_t> transforms,
                                            const std::span<const std::uint64_t> removals) {
        const auto slots = scene.SlotCount();
        for (std::size_t slot = 0; slot < slots; ++slot) {
            const auto entity = scene.EntityAt(slot);
            if (!entity || !entity->components || !entity->components->camera)
                continue;
            if (entity->authoredObject && std::ranges::find(removals, entity->authoredObject->value) != removals.end())
                return Result<bool>::Success(true);
            if (!transforms.empty()) {
                const auto moved = CameraPlacementMayChange(scene, *entity, transforms);
                if (moved.HasError() || moved.Value())
                    return moved;
            }
        }
        return Result<bool>::Success(false);
    }

    namespace {
        /** @brief Checks the owner lane and captured lifetime before invoking a borrowed workspace callback. */
        template <typename Call> auto BindInspectionCall(const std::thread::id owner, const CancellationToken &lifetime, Call call) {
            return [owner, lifetime, call = std::move(call)](auto &&...args) {
                using Reply = decltype(call(std::forward<decltype(args)>(args)...));
                if (owner != std::this_thread::get_id())
                    return Reply::Failure(MakeError(SceneTransactionError(SceneTransactionFailure::WrongThread)));
                if (lifetime.IsCancellationRequested())
                    return Reply::Failure(MakeError(SceneTransactionError(SceneTransactionFailure::Stale)));
                return call(std::forward<decltype(args)>(args)...);
            };
        }
    }  // namespace

    /** @copydoc EditorWorkspaceController::RetireSceneInspectionBinding */
    void EditorWorkspaceController::RetireSceneInspectionBinding() noexcept {
        if (m_inspectionCommandEndpoint && m_inspectionCommandEndpoint->retire)
            m_inspectionCommandEndpoint->retire();
        m_inspectionCommandEndpoint.reset();
    }

    /** @copydoc EditorWorkspaceController::BindSceneInspection */
    std::weak_ptr<const EditorInspectionCommandEndpoint> EditorWorkspaceController::BindSceneInspection(
        std::string project, const std::uint64_t authorizationRevision) {
        const CancellationSource source;
        const auto lifetime = source.Token();
        const auto owner = std::this_thread::get_id();
        const auto read = [this, owner, &lifetime](auto method) {
            return BindInspectionCall(owner, lifetime, [this, method](const ObjectInspectionRequest &request) {
                return (this->*method)(request);
            });
        };
        const auto propose = [this, lifetime](InspectionSceneRevision scene, std::span<const AgentViewportTransform> proposed,
                                              std::span<const AgentSceneObjectRename> renames,
                                              std::span<const AgentSceneLightUpdate> lights,
                                              std::span<const AgentSceneObjectRemoval> removals,
                                              std::span<const AgentSceneObjectCreation> creations, std::function<bool()> authorized) {
            std::vector<SceneObjectTransformUpdate> updates;
            updates.reserve(proposed.size());
            for (const auto &local : proposed) {
                updates.push_back({{local.object},
                                   {{local.translation[0], local.translation[1], local.translation[2]},
                                    {local.rotation[0], local.rotation[1], local.rotation[2], local.rotation[3]},
                                    {local.scale[0], local.scale[1], local.scale[2]}}});
            }
            return PreviewAgentSceneEdits(scene, updates, renames, lifetime, std::move(authorized), lights, removals, creations);
        };
        const auto inspectCameraImpact = [this](const InspectionSceneRevision scene,
                                                const std::span<const AgentViewportTransform> transforms,
                                                const std::span<const AgentSceneObjectRemoval> removals) {
            std::array<std::uint64_t, ObjectInspectionRequest::MaximumObjects> targets{};
            if (transforms.size() > targets.size() || removals.size() > targets.size() - transforms.size())
                return Result<bool>::Failure(MakeError(SceneTransactionError(SceneTransactionFailure::Invalid)));
            std::ranges::transform(transforms, targets.begin(), &AgentViewportTransform::object);
            std::ranges::transform(removals, targets.begin() + transforms.size(), &AgentSceneObjectRemoval::object);
            const auto admitted = InspectAgentSceneEditTargets(scene, std::span{targets}.first(transforms.size() + removals.size()));
            if (admitted.HasError())
                return Result<bool>::Failure(admitted.ErrorValue());
            const auto active = ReadAuthoredRuntimeScene();
            if (!active || !active->IsCurrent() || active->DefinitionRevision().value != SceneState().document.State().value)
                return Result<bool>::Failure(MakeError(SceneTransactionError(SceneTransactionFailure::Stale)));
            const auto editTargets = std::span{targets};
            return ReadAgentSceneCameraImpact(*active, editTargets.first(transforms.size()),
                                              editTargets.subspan(transforms.size(), removals.size()));
        };
        auto endpoint = std::make_shared<const EditorInspectionCommandEndpoint>(EditorInspectionCommandEndpoint{
            .project = std::move(project),
            .authorizationRevision = authorizationRevision,
            .owner = owner,
            .readScene = read(&EditorWorkspaceController::InspectAuthoredScene),
            .readTransforms = read(&EditorWorkspaceController::InspectLocalTransforms),
            .readBounds = read(&EditorWorkspaceController::InspectWorldBounds),
            .readComponents = read(&EditorWorkspaceController::InspectComponents),
            .readGeometry = read(&EditorWorkspaceController::InspectGeometry),
            .readDistances = read(&EditorWorkspaceController::InspectDistances),
            .readGridOffsets = read(&EditorWorkspaceController::InspectGridOffsets),
            .readSurfaces = read(&EditorWorkspaceController::InspectSurfaces),
            .readCollisions = read(&EditorWorkspaceController::InspectCollisions),
            .readPenetrations = read(&EditorWorkspaceController::InspectPenetrations),
            .readVisualIssues = read(&EditorWorkspaceController::InspectVisualIssues),
            .proposeEdits = BindInspectionCall(owner, lifetime, propose),
            .inspectEditTargets = BindInspectionCall(owner, lifetime,
                                                     [this](InspectionSceneRevision scene, std::span<const std::uint64_t> objects) {
            return InspectAgentSceneEditTargets(scene, objects);
        }),
            .inspectCameraImpact = BindInspectionCall(owner, lifetime, inspectCameraImpact),
            .isSceneReviewPending = BindInspectionCall(owner, lifetime,
                                                       [this](const std::uint64_t review) {
            const auto &active = SceneState().agentReview;
            return Result<bool>::Success(active && active->id == review && !active->context.cancellation.IsCancellationRequested());
        }),
            .retire =
                [source]() noexcept {
            source.RequestCancellation();
        },
            .lifetime = lifetime,
        });
        RetireSceneInspectionBinding();
        m_inspectionCommandEndpoint = std::move(endpoint);
        return m_inspectionCommandEndpoint;
    }

    /** @copydoc EditorWorkspaceController::InspectAuthoredScene */
    Result<SceneSnapshotPage> EditorWorkspaceController::InspectAuthoredScene(const ObjectInspectionRequest &request) const {
        using Output = Result<SceneSnapshotPage>;
        const auto scene = InspectSceneRevision();
        if (const auto admitted = CheckInspectionScene(scene, request); admitted.HasError())
            return Output::Failure(admitted.ErrorValue());
        const auto &objects = m_viewModel->objects;
        if (request.limit == 0 || request.limit > ObjectInspectionRequest::MaximumObjects || request.offset > objects.size() ||
            request.offset > SceneSnapshotPage::MaximumOffset || (request.offset != 0 && !request.expected))
            return Output::Failure(MakeError(InspectionInvalidPage));
        SceneSnapshotPage page{.scene = scene.Value(), .dirty = SceneState().document.IsDirty()};
        const auto end = std::min({objects.size(), request.offset + request.limit, SceneSnapshotPage::MaximumOffset + 1});
        for (const auto &object : std::span{objects}.subspan(request.offset, end - request.offset))
            if (object.effectivelyVisible)
                page.records.push_back(LocalTransform(object));
        if (end < objects.size() && end <= SceneSnapshotPage::MaximumOffset)
            page.nextOffset = end;
        return Output::Success(std::move(page));
    }

    /** @copydoc EditorWorkspaceController::InspectLocalTransforms */
    Result<TransformInspectionPage> EditorWorkspaceController::InspectLocalTransforms(const ObjectInspectionRequest &request) const {
        const auto active = ReadAuthoredRuntimeScene();
        const bool current = active && active->DefinitionRevision().value == SceneState().document.State().value;
        return ReadInspectionPage<TransformInspectionPage>(InspectSceneRevision(), request, m_viewModel->objects,
                                                           [&active, current](const SceneObject &object) {
            using Output = Result<InspectedTransform>;
            const auto world = ReadInspectionPose(active, current, object.id);
            if (world.HasError())
                return Output::Failure(world.ErrorValue());
            const auto local = object.localTransform.TryToMatrix();
            if (local.HasError())
                return Output::Failure(MakeError(InspectionObjectUnavailable));
            const auto pivot = Math::TransformPoint(world.Value(), {});
            if (!Math::IsFinite(pivot))
                return Output::Failure(MakeError(InspectionObjectUnavailable));
            return Output::Success(
                {LocalTransform(object), RowMajorMatrix(local.Value()), RowMajorMatrix(world.Value()), {pivot.x, pivot.y, pivot.z}});
        });
    }

    /** @copydoc EditorWorkspaceController::InspectWorldBounds */
    Result<BoundsInspectionPage> EditorWorkspaceController::InspectWorldBounds(const ObjectInspectionRequest &request) const {
        const auto active = ReadAuthoredRuntimeScene();
        const bool current = active && HasCurrentInspectionGeometry(*active);
        return ReadInspectionPage<BoundsInspectionPage>(InspectSceneRevision(), request, m_viewModel->objects,
                                                        [this, &active, current](const SceneObject &object) {
            if (!current)
                return Result<InspectedBounds>::Failure(MakeError(InspectionBoundsUnavailable));
            return WorldBounds(m_viewportPublication->scene, *active, object);
        });
    }

    /** @copydoc EditorWorkspaceController::InspectComponents */
    Result<ComponentInspectionPage> EditorWorkspaceController::InspectComponents(const ObjectInspectionRequest &request) const {
        return ReadInspectionPage<ComponentInspectionPage>(InspectSceneRevision(), request, m_viewModel->objects,
                                                           [](const SceneObject &object) {
            return Result<InspectedComponents>::Success(ComponentCounts(object));
        });
    }

    /** @copydoc EditorWorkspaceController::InspectGeometry */
    Result<GeometryInspectionPage> EditorWorkspaceController::InspectGeometry(const ObjectInspectionRequest &request) const {
        const auto active = ReadAuthoredRuntimeScene();
        const bool current = active && HasCurrentInspectionGeometry(*active);
        return ReadInspectionPage<GeometryInspectionPage>(InspectSceneRevision(), request, m_viewModel->objects,
                                                          [this, current](const SceneObject &object) {
            return current ? GeometryCounts(m_viewportPublication->scene, object.id)
                           : Result<InspectedGeometry>::Failure(MakeError(InspectionGeometryUnavailable));
        });
    }

    /** @copydoc EditorWorkspaceController::InspectDistances */
    Result<DistanceInspectionPage> EditorWorkspaceController::InspectDistances(const ObjectInspectionRequest &request) const {
        const auto active = ReadAuthoredRuntimeScene();
        const bool current = active && HasCurrentInspectionGeometry(*active);
        std::optional<DistanceSample> reference;
        return ReadInspectionPage<DistanceInspectionPage>(InspectSceneRevision(), request, m_viewModel->objects,
                                                          [this, &active, &request, &reference, current](const SceneObject &object) {
            using Output = Result<InspectedDistance>;
            if (!current)
                return Output::Failure(MakeError(InspectionBoundsUnavailable));
            if (!request.referenceObject)
                return Output::Failure(MakeError(InspectionInvalidPage));
            if (!reference) {
                const auto owner = ResolveInspectionObjects(m_viewModel->objects, std::span{&*request.referenceObject, 1});
                if (owner.HasError())
                    return Output::Failure(owner.ErrorValue());
                auto sample = SampleDistance(m_viewportPublication->scene, *active, *owner.Value().front());
                if (sample.HasError())
                    return Output::Failure(sample.ErrorValue());
                reference = std::move(sample).Value();
            }
            const auto target = SampleDistance(m_viewportPublication->scene, *active, object);
            if (target.HasError())
                return Output::Failure(target.ErrorValue());
            const double dot = Math::Dot(reference->forward, target.Value().forward);
            return Output::Success(
                MeasureInspectionDistance(reference->bounds, target.Value().bounds, std::acos(std::clamp(dot, -1.0, 1.0))));
        });
    }

    /** @copydoc EditorWorkspaceController::InspectGridOffsets */
    Result<GridInspectionPage> EditorWorkspaceController::InspectGridOffsets(const ObjectInspectionRequest &request) const {
        const auto active = ReadAuthoredRuntimeScene();
        const bool current = active && active->DefinitionRevision().value == SceneState().document.State().value;
        return ReadInspectionPage<GridInspectionPage>(InspectSceneRevision(), request, m_viewModel->objects,
                                                      [&active, step = request.gridStep, current](const SceneObject &object) {
            using Output = Result<InspectedGridOffset>;
            if (!step || !std::isfinite(*step) || *step <= 0)
                return Output::Failure(MakeError(InspectionInvalidPage));
            const auto pose = ReadInspectionPose(active, current, object.id);
            if (pose.HasError())
                return Output::Failure(pose.ErrorValue());
            const auto origin = Math::TransformPoint(pose.Value(), {});
            if (!Math::IsFinite(origin))
                return Output::Failure(MakeError(InspectionObjectUnavailable));
            return Output::Success(MeasureInspectionGridOffset(object.id.value, {origin.x, origin.y, origin.z}, *step));
        });
    }

    /** @copydoc EditorWorkspaceController::InspectSurfaces */
    Result<SurfaceInspectionPage> EditorWorkspaceController::InspectSurfaces(const ObjectInspectionRequest &request) const {
        constexpr std::size_t MaximumPageTriangles = 65'536;
        const auto ray = NormalizeSurfaceRay(request.surfaceRay);
        if (!ray)
            return Result<SurfaceInspectionPage>::Failure(MakeError(InspectionInvalidPage));
        const auto active = ReadAuthoredRuntimeScene();
        const bool current = active && HasCurrentInspectionGeometry(*active);
        std::size_t remainingTriangles = MaximumPageTriangles;
        return ReadInspectionPage<SurfaceInspectionPage>(InspectSceneRevision(), request, m_viewModel->objects,
                                                         [this, &active, &ray, &remainingTriangles, current](const SceneObject &object) {
            using Output = Result<InspectedSurface>;
            const auto pose = ReadInspectionPose(active, current, object.id);
            if (pose.HasError())
                return Output::Failure(pose.ErrorValue());
            return SampleSurface(m_viewportPublication->scene, object.id, pose.Value(), *ray, remainingTriangles);
        });
    }

    /** @copydoc EditorWorkspaceController::InspectCollisions */
    Result<CollisionInspectionPage> EditorWorkspaceController::InspectCollisions(const ObjectInspectionRequest &request) const {
        using Output = Result<CollisionInspectionPage>;
        const auto scene = InspectSceneRevision();
        if (const auto admitted = CheckInspectionScene(scene, request); admitted.HasError())
            return Output::Failure(admitted.ErrorValue());
        if (!ValidCollisionPage(request))
            return Output::Failure(MakeError(InspectionInvalidPage));
        const auto resolved = ResolveInspectionObjects(m_viewModel->objects, request.objects);
        if (resolved.HasError())
            return Output::Failure(resolved.ErrorValue());
        const auto &object = *resolved.Value().front();
        const auto &colliders = object.components.colliders;
        if (request.offset != 0 && request.offset >= colliders.size())
            return Output::Failure(MakeError(InspectionInvalidPage));
        CollisionInspectionPage page{.scene = scene.Value()};
        const auto count = std::min(request.limit, colliders.size() - request.offset);
        page.records.reserve(count);
        for (const auto &collider : std::span{colliders}.subspan(request.offset, count)) {
            auto projected = ProjectCollider(object.id, collider, m_viewModel->objects);
            if (projected.HasError())
                return Output::Failure(projected.ErrorValue());
            page.records.push_back(std::move(projected).Value());
        }
        if (request.offset + count < colliders.size())
            page.nextOffset = request.offset + count;
        return Output::Success(std::move(page));
    }

    /** @copydoc EditorWorkspaceController::InspectPenetrations */
    Result<PenetrationInspectionPage> EditorWorkspaceController::InspectPenetrations(const ObjectInspectionRequest &request) const {
        using Output = Result<PenetrationInspectionPage>;
        const auto scene = InspectSceneRevision();
        if (const auto admitted = CheckInspectionScene(scene, request); admitted.HasError())
            return Output::Failure(admitted.ErrorValue());
        const auto bodies = ResolvePenetrationBodies(m_viewModel->objects, request);
        if (bodies.HasError())
            return Output::Failure(bodies.ErrorValue());
        const auto active = ReadAuthoredRuntimeScene();
        if (!m_inspectionPhysics || !m_inspectionPhysics->capture || !active ||
            active->DefinitionRevision().value != SceneState().document.State().value)
            return Output::Failure(MakeError(InspectionUnavailable));
        const auto &[source, target] = bodies.Value();
        const auto sample = m_inspectionPhysics->capture(*active, source, target, *request.physicsChannel);
        if (sample.HasError())
            return Output::Failure(sample.ErrorValue());
        return Output::Success({.scene = scene.Value(), .records = {{source.object.value, target.object.value, sample.Value()}}});
    }

    /** @copydoc EditorWorkspaceController::InspectVisualIssues */
    Result<VisualInspectionPage> EditorWorkspaceController::InspectVisualIssues(const ObjectInspectionRequest &request) const {
        using Output = Result<VisualInspectionPage>;
        if (request.offset != 0 || request.limit != ObjectInspectionRequest::MaximumObjects || !ValidViewportRegion(request.viewportRegion))
            return Output::Failure(MakeError(InspectionInvalidPage));
        const auto active = ReadAuthoredRuntimeScene();
        if (!active || !HasCurrentInspectionGeometry(*active))
            return Output::Failure(MakeError(InspectionGeometryUnavailable));
        const auto &region = *request.viewportRegion;
        const auto projection =
            BuildEditorViewportViewProjection(m_viewportPublication->scene.camera, region.aspect, Math::ClipDepthRange::ZeroToOne);
        if (projection.HasError())
            return Output::Failure(projection.ErrorValue());
        auto page = ReadInspectionPage<VisualInspectionPage>(InspectSceneRevision(), request, m_viewModel->objects,
                                                             [this, &active, &projection, &region](const SceneObject &object) {
            const auto pose = ResolveSceneObjectWorldTransforms(*active, object.id);
            if (pose.HasError())
                return Result<InspectedVisualIssues>::Failure(MakeError(InspectionBoundsUnavailable));
            const auto bounds = BoundsAtPose(m_viewportPublication->scene, object.id, pose.Value().localToWorld, false);
            if (bounds.HasError())
                return Result<InspectedVisualIssues>::Failure(bounds.ErrorValue());
            return ProjectInspectionVisualIssues(bounds.Value(), projection.Value(), region.rect);
        });
        if (page.HasError())
            return page;
        auto measured = std::move(page).Value();
        MeasureInspectionViewportOverlaps(measured.records);
        return Output::Success(std::move(measured));
    }

    /** @copydoc EditorWorkspaceController::HasCurrentInspectionGeometry */
    bool EditorWorkspaceController::HasCurrentInspectionGeometry(const Runtime::RuntimeSceneView &active) const noexcept {
        return active.RuntimeId() == m_viewportPublication->scene.runtimeSceneId &&
               active.DefinitionRevision().value == SceneState().document.State().value &&
               m_viewportPublication->scene.documentRevision == SceneState().document.Revision() &&
               m_viewportPublication->scene.instances.size() == m_viewportPublication->scene.instanceObjects.size();
    }

    /** @copydoc EditorWorkspaceController::InspectSceneRevision */
    Result<InspectionSceneRevision> EditorWorkspaceController::InspectSceneRevision() const {
        using Output = Result<InspectionSceneRevision>;
        if (m_viewModel->projectRoot.empty() || m_viewModel->HasWorldDocument() || !SceneState().document.State().IsValid() ||
            m_viewModel->playState != EditorPlayState::Idle)
            return Output::Failure(MakeError(InspectionUnavailable));
        const InspectionSceneRevision scene{SceneState().document.ReplacementEpoch(), SceneState().document.Revision().value};
        if (m_viewModel->AssetDropFence().replacementEpoch != scene.epoch || m_viewModel->documentRevision.value != scene.revision)
            return Output::Failure(MakeError(InspectionUnavailable));
        return Output::Success(scene);
    }

    /** @copydoc EditorWorkspaceController::CaptureAgentSelectionValues */
    AgentSceneSelectionSnapshot EditorWorkspaceController::CaptureAgentSelectionValues(const CancellationSource &lifetime) const {
        const auto &selection = m_selection.Current();
        AgentSceneSelectionSnapshot snapshot{.documentEpoch = SceneState().document.ReplacementEpoch(),
                                             .documentRevision = SceneState().document.Revision().value,
                                             .selectionRevision = selection.revision.value,
                                             .objectCount = std::min(selection.objects.size(), AgentSceneSelectionSnapshot::MaximumObjects),
                                             .truncated = selection.objects.size() > AgentSceneSelectionSnapshot::MaximumObjects,
                                             .lifetime = lifetime.Token()};
        for (std::size_t index = 0; index < snapshot.objectCount; ++index)
            snapshot.objects[index] = selection.objects[index].value;
        return snapshot;
    }

    /** @copydoc EditorWorkspaceController::AgentSceneSelectionLifetime */
    const CancellationSource &EditorWorkspaceController::AgentSceneSelectionLifetime(const Runtime::RuntimeSceneView *play) {
        const auto world = play ? play->RuntimeId().value : 0;
        const auto topology = play ? play->StructuralRevision() : 0;
        if (!m_agentSceneSelectionLifetime || m_agentSelectionWorld != world || m_agentSelectionTopology != topology) {
            if (m_agentSceneSelectionLifetime)
                m_agentSceneSelectionLifetime->RequestCancellation();
            m_agentSceneSelectionLifetime.emplace();
            m_agentSelectionWorld = world;
            m_agentSelectionTopology = topology;
        }
        return *m_agentSceneSelectionLifetime;
    }

    /** @copydoc EditorWorkspaceController::AgentSceneSelectionLifetimeCurrent */
    bool EditorWorkspaceController::AgentSceneSelectionLifetimeCurrent(const CancellationToken &token) const noexcept {
        return m_agentSceneSelectionLifetime && m_agentSceneSelectionLifetime->Token() == token && !token.IsCancellationRequested();
    }

    /** @copydoc EditorWorkspaceController::InvalidateAgentSceneSelection */
    void EditorWorkspaceController::InvalidateAgentSceneSelection() noexcept {
        if (m_agentSceneSelectionLifetime) {
            m_agentSceneSelectionLifetime->RequestCancellation();
            m_agentSceneSelectionLifetime.reset();
        }
        InvalidateAgentViewport();
    }

    /** @copydoc EditorWorkspaceController::InvalidateAgentViewport */
    void EditorWorkspaceController::InvalidateAgentViewport() noexcept {
        if (m_agentViewportLifetime) {
            m_agentViewportLifetime->RequestCancellation();
            m_agentViewportLifetime.reset();
        }
        const auto endpoint = m_debugCaptureEndpoint;
        if (endpoint && endpoint->retireImage) {
            // The new camera, tool or document may not be published until this callback returns.
            const auto retiring = std::exchange(m_viewportPublication->retiringAgentViewport, true);
            endpoint->retireImage();
            m_viewportPublication->retiringAgentViewport = retiring;
        }
    }

    /** @copydoc EditorWorkspaceController::AdvanceViewportSceneRevision */
    void EditorWorkspaceController::AdvanceViewportSceneRevision() noexcept {
        InvalidateAgentViewport();
        ++m_viewportSceneRevision;
    }

    void EditorWorkspaceController::RefreshSceneProjections() {
        RefreshInspectorDocumentPort();
        ReconcileAudioPreview();
        const SceneDocumentSnapshot documentSnapshot = SceneState().document.Snapshot();
        if (m_viewModel->documentRevision != documentSnapshot.revision ||
            m_viewModel->AssetDropFence().replacementEpoch != SceneState().document.ReplacementEpoch())
            InvalidateAgentSceneSelection();
        m_viewModel->documentRevision = documentSnapshot.revision;
        m_viewModel->AssetDropFence() = {m_workspaceSession, documentSnapshot.revision, SceneState().document.ReplacementEpoch()};
        m_viewModel->navigationScenePath =
            m_defaultScenePath ? m_defaultScenePath->lexically_relative(ProjectRoot()) : std::filesystem::path{};
        RefreshPhysicsInspectorPort();
        RefreshNavigationInspectorDefinitions();
        m_viewModel->objects.clear();
        m_viewModel->objects.reserve(documentSnapshot.objects.size());
        for (const SceneObjectSnapshot &object : documentSnapshot.objects) {
            const SceneObjectKind kind = PresentedKind(object);
            const ResolvedSceneObjectEditorState editorState = *ResolveSceneObjectEditorState(documentSnapshot.objects, object.id);
            m_viewModel->objects.push_back(SceneObject{.id = object.id,
                                                       .parent = object.parent,
                                                       .name = object.name,
                                                       .kind = kind,
                                                       .localTransform = object.localTransform,
                                                       .components = PresentComponents(object.components),
                                                       .editorState = object.editorState,
                                                       .effectivelyVisible = editorState.effectivelyVisible,
                                                       .effectivelyLocked = editorState.effectivelyLocked,
                                                       .hiddenByParent = editorState.hiddenByParent,
                                                       .lockedByParent = editorState.lockedByParent});
        }
        const auto colliders = ProjectPhysicsColliders(documentSnapshot.objects);
        m_viewModel->viewportColliders.clear();
        if (colliders.HasValue())
            m_viewModel->viewportColliders = colliders.Value();
        else
            m_viewModel->physicsEditError = colliders.ErrorValue().message;
        const auto oldColliderCount = m_viewModel->selectedColliders.size();
        std::erase_if(m_viewModel->selectedColliders, [this](const auto target) {
            return std::ranges::none_of(m_viewModel->viewportColliders, [target](const auto &value) {
                return value.target == target;
            });
        });
        if (oldColliderCount != m_viewModel->selectedColliders.size())
            ++m_viewModel->colliderSelectionRevision;
        RefreshPrefabHierarchy(documentSnapshot);
        m_viewModel->isDirty = SceneState().document.IsDirty();
        m_viewModel->canUndo = SceneState().history.CanUndo();
        m_viewModel->canRedo = SceneState().history.CanRedo();
        QueueRuntimeScene(documentSnapshot);
        RefreshSelectionProjection();
    }

    void EditorWorkspaceController::QueueRuntimeScene(SceneDocumentSnapshot snapshot) {
        auto &deferredSnapshot = SceneState().deferredRuntimeSnapshot;
        if (snapshot.state.value == m_activeRuntimeRevision.value || snapshot.state.value == m_queuedDefinitionRevision.value ||
            (deferredSnapshot && deferredSnapshot->state == snapshot.state))
            return;

        auto definition = BuildRuntimeSceneProjection(snapshot);
        if (definition.HasError()) {
            LOG_ERROR("editor.runtime_scene", "Scene conversion failed: %s", definition.ErrorValue().message.c_str());
            return;
        }
        if (const Result<void> queued = m_runtimeScene.QueuePreparation(definition.Value()); queued.HasError()) {
            deferredSnapshot = std::move(snapshot);
            return;
        }
        m_queuedRuntimeRevision = snapshot.revision;
        m_queuedDefinitionRevision = Runtime::SceneDefinitionRevision{snapshot.state.value};
    }

    Result<Runtime::RuntimeSceneDefinition> EditorWorkspaceController::BuildRuntimeSceneProjection(const SceneDocumentSnapshot &snapshot) {
        Result<Runtime::RuntimeSceneDefinition> definition = ConvertSceneDocumentToRuntime(snapshot, m_previewSceneId, m_triggerBinding);
        if (!snapshot.prefabInstances.empty() && m_prefabHierarchy->sources && m_viewModel->prefabHierarchy &&
            !m_viewModel->prefabHierarchyUnavailable && m_viewModel->prefabHierarchy->documentRevision == snapshot.revision.value) {
            auto limits = PrefabLimits();
            if (limits.HasValue())
                definition =
                    ConvertScenePrefabProjectionToRuntime(snapshot, m_previewSceneId, *m_viewModel->prefabHierarchy->sources,
                                                          m_prefabHierarchy->sources->resolver, limits.Value(), nullptr, m_triggerBinding);
        }
        return definition;
    }

    /** @copydoc EditorWorkspaceController::SynchronizeRuntimeScenePreview() */
    void EditorWorkspaceController::SynchronizeRuntimeScenePreview() {
        if (const auto synced = SynchronizeRuntimeScenePreview(std::nullopt); synced.HasError())
            LOG_ERROR("editor.viewport", "Camera authority commit failed: %s", synced.ErrorValue().message.c_str());
    }

    /** @copydoc EditorWorkspaceController::SynchronizeRuntimeScenePreview(std::optional<EditorViewportCrossFadeCapacity>) */
    Result<void> EditorWorkspaceController::SynchronizeRuntimeScenePreview(const std::optional<EditorViewportCrossFadeCapacity> capacity) {
        ReconcileAgentSceneReview();
        if (m_playSession->IsActive()) {
            ExtractPlayViewportScene();
            return Result<void>::Success();
        }
        if (std::optional<Error> operationError = m_runtimeScene.TakeOperationError())
            LOG_ERROR("editor.runtime_scene", "Runtime scene operation failed: %s", operationError->message.c_str());

        const std::optional<Runtime::RuntimeSceneView> active = ReadAuthoredRuntimeScene();
        if (!active || (!m_cameraPreview && active->DefinitionRevision() == m_activeRuntimeRevision))
            return Result<void>::Success();

        LoadDocumentAssetMeshes();
        const SceneDocumentSnapshot document = SceneState().document.Snapshot();
        auto camera = ResolveCameraCutPreview(*active, capacity);
        if (camera.HasError())
            return Result<void>::Failure(std::move(camera).ErrorValue());
        auto &publication = *m_viewportPublication;
        Result<EditorViewportSceneSnapshot> extracted =
            ExtractEditorViewportScene(*active, m_queuedRuntimeRevision, camera.Value().destination, publication.primitiveMeshes, &document,
                                       &publication.assetMeshes);
        if (extracted.HasError()) {
            LOG_ERROR("editor.viewport", "Runtime scene extraction failed: %s", extracted.ErrorValue().message.c_str());
            return Result<void>::Success();
        }
        if (SceneState().agentReview && CancelAgentSceneReview(SceneState().agentReview->id))
            NotifyAgentSceneReviewWithdrawn();
        publication.scene = std::move(extracted).Value();
        publication.scene.cameraCrossFade = camera.Value().crossFade;
        m_viewModel->viewportCamera = camera.Value().destination;
        AdvanceViewportSceneRevision();
        if (!m_viewport.Current().transformPreviews.empty()) {
            const Result<void> reapplied =
                ApplyEditorViewportTransformPreview(*active, m_viewport.Current().transformPreviews, publication.scene);
            if (reapplied.HasError())
                LOG_ERROR("editor.viewport", "Transform preview reapply failed: %s", reapplied.ErrorValue().message.c_str());
        }
        if (m_viewport.Current().lightPreview.has_value()) {
            const Result<void> reapplied =
                ApplyEditorViewportLightPreviews(*active, &*m_viewport.Current().lightPreview, publication.scene);
            if (reapplied.HasError())
                LOG_ERROR("editor.viewport", "Light preview reapply failed: %s", reapplied.ErrorValue().message.c_str());
        }
        RefreshViewportLightProjection();
        m_activeRuntimeRevision = active->DefinitionRevision();
        if (m_queuedDefinitionRevision == m_activeRuntimeRevision)
            m_queuedDefinitionRevision = {};
        m_selection.Reconcile();
        RefreshSelectionProjection();

        if (auto &deferredSnapshot = SceneState().deferredRuntimeSnapshot;
            deferredSnapshot && deferredSnapshot->state.value != m_activeRuntimeRevision.value) {
            SceneDocumentSnapshot deferred = std::move(*deferredSnapshot);
            deferredSnapshot.reset();
            QueueRuntimeScene(std::move(deferred));
        }
        return Result<void>::Success();
    }

}  // namespace Horo::Editor
