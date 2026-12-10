#include "editor/renderer/xr/EditorXrSceneGeometry.h"

#include "Horo/Runtime/Scene/PrimitiveCatalog.h"
#include "Horo/Runtime/Scene/RuntimeSceneView.h"
#include "editor/core/document/SceneDocument.h"
#include "editor/document/EditorAssetMeshCache.h"
#include "editor/document/EditorRenderExtractionErrors.h"
#include "editor/document/EditorViewportSceneExtractor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <thread>
#include <utility>
#include <vector>

namespace Horo::Editor {
    namespace XrSceneDetail {
        struct SourceState final {
            const SceneDocument *document{};
            Runtime::PrimitiveMeshCache *primitives{};
            const EditorAssetMeshCache *assets{};
            std::thread::id lane;
            bool alive{true};
        };
    }  // namespace XrSceneDetail

    namespace {
        constexpr std::size_t NoParent = std::numeric_limits<std::size_t>::max();

        /** @brief Preserves a typed extraction failure without granting camera or Scene authority. */
        Error GeometryError(const char *message) {
            return MakeError(ViewportSceneErrors::InvalidResult, message);
        }

        /** @brief Checks the weak lifetime and lane BEFORE accessing any borrowed workspace parent. */
        Result<std::shared_ptr<XrSceneDetail::SourceState>> BorrowSource(const std::weak_ptr<XrSceneDetail::SourceState> &weak) {
            auto state = weak.lock();
            if (!state || state->lane != std::this_thread::get_id() || !state->alive)
                return Result<std::shared_ptr<XrSceneDetail::SourceState>>::Failure(
                    GeometryError("XR geometry workspace owner is retired or on another lane."));
            return Result<std::shared_ptr<XrSceneDetail::SourceState>>::Success(std::move(state));
        }

        /** @brief Appends the complete optional creation resource set, leaving the authored resource and instance prefixes intact. */
        void PinReviewPrimitives(Runtime::PrimitiveMeshCache &primitives, EditorViewportSceneSnapshot &snapshot) {
            constexpr auto maximum = PreparedEditorXrGeometry::MaximumInstances;
            if (snapshot.instances.size() >= maximum || snapshot.meshResources.size() >= maximum)
                return;
            const auto available = maximum - snapshot.meshResources.size();
            const auto catalog = Runtime::PrimitiveCatalog::All();
            std::vector<Runtime::PrimitiveMeshLease> additions;
            additions.reserve(std::min(available, catalog.size()));
            for (const auto &primitive : catalog) {
                if (!primitive.meshType || !primitive.isRenderable ||
                    primitive.creationGroup == Runtime::PrimitiveCreationGroup::NotCreatable)
                    continue;
                auto acquired = primitives.Acquire(Runtime::PrimitiveMeshDescriptor::Defaults(*primitive.meshType));
                if (acquired.HasError())
                    return;
                auto &lease = acquired.Value();
                const Render::RenderMeshSourceHandle handle{lease.Id(), 1};
                if (std::ranges::find(snapshot.meshResources, handle, &EditorViewportMeshResourceView::handle) !=
                        snapshot.meshResources.end() ||
                    std::ranges::find(additions, lease.Id(), &Runtime::PrimitiveMeshLease::Id) != additions.end())
                    continue;
                if (additions.size() == available)
                    return;
                additions.push_back(std::move(lease));
            }
            snapshot.meshResources.reserve(snapshot.meshResources.size() + additions.size());
            snapshot.meshLeases.reserve(snapshot.meshLeases.size() + additions.size());
            for (auto &lease : additions) {
                const auto &mesh = lease.Data();
                snapshot.meshResources.emplace_back(Render::RenderMeshSourceHandle{lease.Id(), 1}, mesh.vertices, mesh.indices,
                                                    mesh.localBounds);
                snapshot.meshLeases.push_back(std::move(lease));
            }
        }

        /** @brief Finite two-sided triangle test, with edge hits inclusive for adjacent faces. */
        std::optional<float> IntersectTriangle(const Math::Ray &ray, Math::Vec3 a, Math::Vec3 b, Math::Vec3 c) noexcept {
            const auto ab = b - a;
            const auto ac = c - a;
            const auto p = Math::Cross(ray.direction, ac);
            const float determinant = Math::Dot(ab, p);
            if (!std::isfinite(determinant) || determinant == 0.0F)
                return std::nullopt;
            const auto offset = ray.origin - a;
            const float u = Math::Dot(offset, p) / determinant;
            if (!(u >= 0.0F && u <= 1.0F))
                return std::nullopt;
            const auto q = Math::Cross(offset, ab);
            const float v = Math::Dot(ray.direction, q) / determinant;
            if (!(v >= 0.0F && u + v <= 1.0F))
                return std::nullopt;
            const float distance = Math::Dot(ac, q) / determinant;
            if (distance < ray.minimumDistance || distance > ray.maximumDistance || !std::isfinite(distance))
                return std::nullopt;
            return distance;
        }

        /** @brief Tests an admitted mesh with a local-space ray, then converts its hit back to world meters. */
        Result<std::optional<float>> IntersectPointingMesh(const Math::Ray &ray, const Render::RenderStaticMeshInstance &instance,
                                                           const Render::RenderMeshResourceView &mesh) {
            using Distance = Result<std::optional<float>>;
            const auto inverse = Math::TryInverseAffine(instance.localToWorld);
            if (inverse.HasError())
                return Distance::Failure(inverse.ErrorValue());
            const auto direction = Math::TransformDirection(inverse.Value(), ray.direction);
            const auto scale = Math::Length(direction);
            auto local = Math::TryMakeRay(Math::TransformPoint(inverse.Value(), ray.origin), direction, scale * ray.minimumDistance,
                                          scale * ray.maximumDistance);
            if (local.HasError())
                return Distance::Failure(local.ErrorValue());
            auto segment = local.Value();
            std::optional<float> nearest;
            for (std::size_t index = 0; index < mesh.indices.size(); index += 3) {
                const auto triangle = mesh.indices.subspan(index, 3);
                if (!std::ranges::all_of(triangle, [&mesh](std::uint32_t vertex) {
                        return vertex < mesh.vertices.size() && Math::IsFinite(mesh.vertices[vertex].position);
                    }))
                    return Distance::Failure(GeometryError("XR pointing triangle has an invalid vertex."));
                const auto hit = IntersectTriangle(segment, mesh.vertices[triangle[0]].position, mesh.vertices[triangle[1]].position,
                                                   mesh.vertices[triangle[2]].position);
                if (hit) {
                    nearest = *hit / scale;
                    segment.maximumDistance = *hit;
                }
            }
            return Distance::Success(nearest);
        }

        /** @brief Broad-phase test and bounded narrow-phase query of one prepared draw. */
        Result<std::optional<float>> QueryPointingDraw(const Math::Ray &ray, const Render::RenderStaticMeshInstance &instance,
                                                       const std::span<const Render::RenderMeshResourceView> meshes,
                                                       std::size_t &triangleBudget) {
            using Distance = Result<std::optional<float>>;
            const auto bounds = Math::TransformAabb(instance.localBounds, instance.localToWorld);
            if (bounds.HasError())
                return Distance::Failure(bounds.ErrorValue());
            const auto overlaps = Math::IntersectRayAabb(ray, bounds.Value());
            if (overlaps.HasError())
                return Distance::Failure(overlaps.ErrorValue());
            if (!overlaps.Value())
                return Distance::Success(std::nullopt);
            const auto mesh = std::ranges::find(meshes, instance.mesh, &Render::RenderMeshResourceView::handle);
            if (mesh == meshes.end())
                return Distance::Failure(GeometryError("XR pointing draw no longer has a mesh."));
            if (mesh->indices.empty() || mesh->indices.size() % 3 != 0)
                return Distance::Failure(GeometryError("XR pointing mesh has an incomplete triangle list."));
            const auto triangles = mesh->indices.size() / 3;
            if (triangles > triangleBudget)
                return Distance::Failure(GeometryError("XR pointing exceeded its triangle budget."));
            triangleBudget -= triangles;
            return IntersectPointingMesh(ray, instance, *mesh);
        }

        /** @brief Clips a normalized ray to the nearest opaque draw with a fixed triangle budget. */
        Result<Math::Ray> ClipOpaqueDraws(Math::Ray visible, const std::span<const Render::RenderStaticMeshInstance> instances,
                                          const std::span<const Render::RenderMeshResourceView> meshes) {
            using Segment = Result<Math::Ray>;
            std::size_t triangleBudget = 16'384;
            for (const auto &instance : instances) {
                if (instance.material != Render::CoreDefaultMaterial)
                    return Segment::Failure(GeometryError("XR canvas occlusion requires an admitted opaque projection draw."));
                const auto distance = QueryPointingDraw(visible, instance, meshes, triangleBudget);
                if (distance.HasError())
                    return Segment::Failure(distance.ErrorValue());
                if (distance.Value())
                    visible.maximumDistance = *distance.Value();
            }
            return Segment::Success(visible);
        }

        /** @brief Preserves the point when at least one of the exact presented eyes can display it. */
        Result<bool> VisibleInEitherEye(const XrSceneDetail::CanvasVisibility &visibility, const Math::Vec3 point) {
            using Visible = Result<bool>;
            bool visible = false;
            for (std::size_t eye = 0; eye < visibility.eyeClips.size(); ++eye) {
                const auto clip = Math::TransformHomogeneous(visibility.eyeClips[eye], {point.x, point.y, 0, 1});
                const auto depth = visibility.depthRanges[eye];
                if (!Math::IsFinite(clip) || (depth != Math::ClipDepthRange::ZeroToOne && depth != Math::ClipDepthRange::NegativeOneToOne))
                    return Visible::Failure(GeometryError("XR canvas presentation has invalid eye clip evidence."));
                const auto nearDepth = depth == Math::ClipDepthRange::ZeroToOne ? 0.0F : -clip.w;
                visible |=
                    clip.w > 0.0F && std::abs(clip.x) <= clip.w && std::abs(clip.y) <= clip.w && clip.z >= nearDepth && clip.z <= clip.w;
            }
            return Visible::Success(visible);
        }

        /** @brief Removes an unrendered canvas intersection while keeping a finite pointer sample for capture release. */
        Result<Math::Ray> ClipCanvasProjection(Math::Ray ray, const XrSceneDetail::CanvasVisibility &visibility) {
            using Segment = Result<Math::Ray>;
            const auto origin = Math::TransformPoint(visibility.canvasFromWorld, ray.origin);
            const auto direction = Math::TransformDirection(visibility.canvasFromWorld, ray.direction);
            if (!Math::IsFinite(origin) || !Math::IsFinite(direction))
                return Segment::Failure(GeometryError("XR canvas presentation has an invalid pointing transform."));
            if (direction.z == 0.0F)
                return Segment::Success(ray);
            const auto distance = -origin.z / direction.z;
            if (!std::isfinite(distance) || distance < ray.minimumDistance || distance > ray.maximumDistance)
                return Segment::Success(ray);
            const auto point = origin + direction * distance;
            if (!Math::IsFinite(point))
                return Segment::Failure(GeometryError("XR canvas pointing produced an invalid intersection."));
            if (std::abs(point.x) > 0.5F || std::abs(point.y) > 0.5F)
                return Segment::Success(ray);  // Captured movement outside the authored quad still uses the shared World UI plane.
            const auto visible = VisibleInEitherEye(visibility, point);
            if (visible.HasError())
                return Segment::Failure(visible.ErrorValue());
            if (visible.Value())
                return Segment::Success(ray);
            if (distance > ray.minimumDistance)
                ray.maximumDistance = ray.minimumDistance;
            else if (ray.maximumDistance > distance)
                ray.minimumDistance = ray.maximumDistance;
            else
                return Segment::Failure(GeometryError("XR canvas pointing has no endpoint outside the clipped plane."));
            return Segment::Success(ray);
        }
    }  // namespace

    struct PreparedEditorXrGeometry::Impl final {
        struct Node {
            Runtime::EntityRef entity;
            std::optional<Runtime::EntityRef> parent;
            std::optional<Runtime::SceneObjectId> authored;
            std::optional<Runtime::PrimitiveMeshDescriptor> primitive;
            std::size_t parentIndex{NoParent};
        };

        std::weak_ptr<XrSceneDetail::SourceState> source;
        DocumentRevision revision;
        DocumentStateId state;
        std::uint32_t assetGeneration{};
        EditorViewportSceneSnapshot snapshot;
        std::vector<Node> nodes;
        std::vector<std::optional<Runtime::EntityRef>> slots;
        std::vector<std::size_t> order;
        std::vector<std::size_t> instances;
        std::vector<Render::RenderMotionObjectId> motionObjects;
        std::vector<Math::Mat4> worlds;
        bool active{true};

        /** @brief Captures and orders bounded candidate topology cold, rejecting parents and cycles before publication. */
        Result<void> CaptureHierarchy(const Runtime::RuntimeSceneView &candidate) {
            slots.resize(candidate.SlotCount());
            nodes.reserve(candidate.SlotCount());
            for (std::size_t slot = 0; slot < candidate.SlotCount(); ++slot) {
                auto entity = candidate.EntityAt(slot);
                if (!entity)
                    continue;
                slots[slot] = entity->entity;
                nodes.emplace_back(entity->entity, entity->parent, entity->authoredObject, *entity->primitiveMesh);
            }
            for (auto &node : nodes) {
                if (!node.parent)
                    continue;
                const auto parent = std::ranges::find(nodes, *node.parent, &Node::entity);
                if (parent == nodes.end())
                    return Result<void>::Failure(GeometryError("XR geometry parent is outside the candidate Scene."));
                node.parentIndex = static_cast<std::size_t>(parent - nodes.begin());
            }
            std::vector<bool> ordered(nodes.size());
            order.reserve(nodes.size());
            while (order.size() != nodes.size()) {
                const auto previous = order.size();
                for (std::size_t index = 0; index < nodes.size(); ++index) {
                    if (!ordered[index] && (nodes[index].parentIndex == NoParent || ordered[nodes[index].parentIndex])) {
                        ordered[index] = true;
                        order.push_back(index);
                    }
                }
                if (order.size() == previous)
                    return Result<void>::Failure(GeometryError("XR geometry candidate hierarchy contains a cycle."));
            }
            return Result<void>::Success();
        }

        /** @brief Maps exact authored draw IDs to retained candidate generations without retaining component borrows. */
        Result<void> MapInstances(const Runtime::RuntimeSceneView &candidate) {
            worlds.resize(nodes.size());
            instances.reserve(snapshot.instanceObjects.size());
            motionObjects.reserve(snapshot.instanceObjects.size());
            for (std::size_t index = 0; index < snapshot.instanceObjects.size(); ++index) {
                const auto object = snapshot.instanceObjects[index];
                if (std::ranges::find(std::span(snapshot.instanceObjects).first(index), object) !=
                    std::span(snapshot.instanceObjects).first(index).end())
                    return Result<void>::Failure(GeometryError("XR geometry has duplicate authored draw identities."));
                const auto entity = candidate.Find(Runtime::SceneObjectId{object.value});
                if (!entity)
                    return Result<void>::Failure(GeometryError("XR geometry authored object is absent from the candidate Scene."));
                const auto node = std::ranges::find(nodes, *entity, &Node::entity);
                if (node == nodes.end())
                    return Result<void>::Failure(GeometryError("XR geometry candidate mapping is stale."));
                instances.push_back(static_cast<std::size_t>(node - nodes.begin()));
                motionObjects.push_back({object.value});
            }
            return Result<void>::Success();
        }
    };

    PreparedEditorXrGeometry::PreparedEditorXrGeometry(const ConstructionKey &, std::unique_ptr<Impl> impl) noexcept
        : impl_(std::move(impl)) {}

    PreparedEditorXrGeometry::~PreparedEditorXrGeometry() = default;

    /** @copydoc PreparedEditorXrGeometry::ValidateSource */
    Result<void> PreparedEditorXrGeometry::ValidateSource() const {
        auto source = BorrowSource(impl_->source);
        if (source.HasError())
            return Result<void>::Failure(source.ErrorValue());
        if (!impl_->active)
            return Result<void>::Failure(GeometryError("XR geometry preparation was revoked."));
        if (source.Value()->document->Revision() != impl_->revision || source.Value()->document->State() != impl_->state ||
            source.Value()->assets->Generation() != impl_->assetGeneration)
            return Result<void>::Failure(GeometryError("XR geometry authored source changed after preparation."));
        return Result<void>::Success();
    }

    /** @copydoc PreparedEditorXrGeometry::Resources */
    std::span<const Render::RenderMeshResourceView> PreparedEditorXrGeometry::Resources() const noexcept {
        return impl_->snapshot.meshResources;
    }

    /** @copydoc PreparedEditorXrGeometry::Instances */
    std::span<const Render::RenderStaticMeshInstance> PreparedEditorXrGeometry::Instances() const noexcept {
        return impl_->snapshot.instances;
    }

    /** @copydoc PreparedEditorXrGeometry::MotionObjects */
    std::span<const Render::RenderMotionObjectId> PreparedEditorXrGeometry::MotionObjects() const noexcept {
        return impl_->motionObjects;
    }

    /** @copydoc PreparedEditorXrGeometry::QueryPointing */
    Result<std::size_t> PreparedEditorXrGeometry::QueryPointing(const Math::Ray &ray, const std::span<EditorXrGeometryHit> output) const {
        if (const auto valid = ValidateSource(); valid.HasError())
            return Result<std::size_t>::Failure(valid.ErrorValue());
        return XrSceneDetail::QueryPointingDraws(ray, Instances(), MotionObjects(), Resources(), output);
    }

    /** @copydoc XrSceneDetail::QueryPointingDraws */
    Result<std::size_t> XrSceneDetail::QueryPointingDraws(const Math::Ray &ray,
                                                          const std::span<const Render::RenderStaticMeshInstance> instances,
                                                          const std::span<const Render::RenderMotionObjectId> objects,
                                                          const std::span<const Render::RenderMeshResourceView> meshes,
                                                          const std::span<EditorXrGeometryHit> output) {
        using Hits = Result<std::size_t>;
        constexpr auto MaximumInstances = PreparedEditorXrGeometry::MaximumInstances;
        if (instances.size() > MaximumInstances || instances.size() != objects.size() ||
            !std::ranges::all_of(objects, &Render::RenderMotionObjectId::IsValid))
            return Hits::Failure(GeometryError("XR pointing draw identities are incomplete."));
        const auto segment = Math::TryMakeRay(ray.origin, ray.direction, ray.minimumDistance, ray.maximumDistance);
        if (segment.HasError())
            return Hits::Failure(segment.ErrorValue());
        std::array<EditorXrGeometryHit, MaximumInstances> hits;
        std::size_t count{};
        // One explicit press may inspect at most this many triangles after the per-draw bounds check.
        std::size_t triangleBudget = 16'384;
        for (std::size_t index = 0; index < instances.size(); ++index) {
            const auto distance = QueryPointingDraw(segment.Value(), instances[index], meshes, triangleBudget);
            if (distance.HasError())
                return Hits::Failure(distance.ErrorValue());
            if (!distance.Value())
                continue;
            if (count == output.size())
                return Hits::Failure(GeometryError("XR pointing exceeded its hit capacity."));
            const auto &world = segment.Value();
            hits[count++] = {{objects[index].value}, *distance.Value(), world.origin + world.direction * *distance.Value()};
        }
        const auto complete = std::span{hits}.first(count);
        std::ranges::sort(complete, {}, [](const EditorXrGeometryHit &hit) {
            return std::pair{hit.distanceMeters, hit.object.value};
        });
        std::ranges::copy(complete, output.begin());
        return Hits::Success(count);
    }

    /** @copydoc XrSceneDetail::ClipOpaqueCanvasRay */
    Result<Math::Ray> XrSceneDetail::ClipOpaqueCanvasRay(const Math::Ray &ray,
                                                         const std::span<const Render::RenderStaticMeshInstance> instances,
                                                         const std::span<const Render::RenderMeshResourceView> meshes) {
        using Segment = Result<Math::Ray>;
        if (instances.size() > PreparedEditorXrGeometry::MaximumInstances)
            return Segment::Failure(GeometryError("XR canvas occlusion exceeded its draw capacity."));
        const auto normalized = Math::TryMakeRay(ray.origin, ray.direction, ray.minimumDistance, ray.maximumDistance);
        return normalized.HasError() ? normalized : ClipOpaqueDraws(normalized.Value(), instances, meshes);
    }

    /** @copydoc XrSceneDetail::CanvasOcclusionFrames::Prepare */
    bool XrSceneDetail::CanvasOcclusionFrames::Prepare(const std::uint64_t frame,
                                                       const std::span<const Render::RenderStaticMeshInstance> instances,
                                                       const CanvasVisibility &visibility) noexcept {
        auto &pending = slots_[1 - presented_];
        if (frame <= slots_[presented_].frame || frame <= pending.frame || instances.size() > pending.draws.size())
            return false;
        std::ranges::copy(instances, pending.draws.begin());
        pending.visibility = visibility;
        pending.count = instances.size();
        pending.frame = frame;
        return true;
    }

    /** @copydoc XrSceneDetail::CanvasOcclusionFrames::Complete */
    void XrSceneDetail::CanvasOcclusionFrames::Complete(const std::uint64_t frame, const bool presented) noexcept {
        const auto pending = 1 - presented_;
        if (frame == 0 || slots_[pending].frame != frame)
            return;
        slots_[presented_].frame = 0;
        if (presented)
            presented_ = pending;
        else
            slots_[pending].frame = 0;
    }

    /** @copydoc XrSceneDetail::CanvasOcclusionFrames::Invalidate */
    void XrSceneDetail::CanvasOcclusionFrames::Invalidate() noexcept {
        slots_.front().frame = 0;
        slots_.back().frame = 0;
    }

    /** @copydoc XrSceneDetail::CanvasOcclusionFrames::Clip */
    Result<Math::Ray> XrSceneDetail::CanvasOcclusionFrames::Clip(const std::uint64_t frame, const Math::Ray &ray,
                                                                 const std::span<const Render::RenderMeshResourceView> meshes) const {
        const auto &current = slots_[presented_];
        if (frame == 0 || frame != current.frame)
            return Result<Math::Ray>::Failure(GeometryError("XR canvas occlusion receipt is stale."));
        const auto normalized = Math::TryMakeRay(ray.origin, ray.direction, ray.minimumDistance, ray.maximumDistance);
        if (normalized.HasError())
            return normalized;
        const auto projected = ClipCanvasProjection(normalized.Value(), current.visibility);
        if (projected.HasError())
            return projected;
        const auto &visible = projected.Value();
        if (visible.minimumDistance != normalized.Value().minimumDistance || visible.maximumDistance != normalized.Value().maximumDistance)
            return projected;
        return ClipOpaqueDraws(visible, std::span{current.draws}.first(current.count), meshes);
    }

    /** @copydoc PreparedEditorXrGeometry::Update */
    Result<std::span<const Render::RenderStaticMeshInstance>> PreparedEditorXrGeometry::Update(const Runtime::RuntimeSceneView &scene) {
        using Output = Result<std::span<const Render::RenderStaticMeshInstance>>;
        if (const auto valid = ValidateSource(); valid.HasError())
            return Output::Failure(valid.ErrorValue());
        if (scene.RuntimeId() != impl_->snapshot.runtimeSceneId || scene.SlotCount() != impl_->slots.size())
            return Output::Failure(GeometryError("XR geometry candidate Scene identity or topology changed."));
        // PERF: Cold slot/node/order arrays bound all normal-frame work; no lookup, hierarchy recursion or allocation.
        for (std::size_t index = 0; index < impl_->slots.size(); ++index) {
            const auto entity = scene.EntityAt(index);
            if (entity.has_value() != impl_->slots[index].has_value() || (entity && entity->entity != *impl_->slots[index]))
                return Output::Failure(GeometryError("XR geometry candidate entity generation changed."));
        }
        for (const std::size_t index : impl_->order) {
            const auto &node = impl_->nodes[index];
            auto borrowed = scene.Get(node.entity);
            if (borrowed.HasError())
                return Output::Failure(borrowed.ErrorValue());
            const auto &entity = borrowed.Value();
            if (entity.parent != node.parent || entity.authoredObject != node.authored || *entity.primitiveMesh != node.primitive)
                return Output::Failure(GeometryError("XR geometry mapping or mesh shape changed."));
            const auto local = entity.PresentationLocalTransform()->ToMatrix();
            impl_->worlds[index] = node.parentIndex == NoParent ? local : Math::Multiply(impl_->worlds[node.parentIndex], local);
            if (!Math::IsFinite(impl_->worlds[index]))
                return Output::Failure(GeometryError("XR geometry transform is not finite."));
        }
        // Commit only after every mapping and transform passed; an error cannot publish a partially updated instance span.
        for (std::size_t index = 0; index < impl_->instances.size(); ++index)
            impl_->snapshot.instances[index].localToWorld = impl_->worlds[impl_->instances[index]];
        return Output::Success(impl_->snapshot.instances);
    }

    /** @copydoc PreparedEditorXrGeometry::Revoke */
    void PreparedEditorXrGeometry::Revoke() noexcept {
        impl_->active = false;
    }

    /** @copydoc EditorXrSceneSourcePort::Capture */
    Result<std::unique_ptr<PreparedEditorXrGeometry>> EditorXrSceneSourcePort::Capture(const Runtime::SceneDefinitionRevision revision,
                                                                                       const Runtime::RuntimeSceneView &candidate,
                                                                                       const EditorXrGeometryCapture capture) const {
        using Output = Result<std::unique_ptr<PreparedEditorXrGeometry>>;
        auto source = BorrowSource(state_);
        if (source.HasError())
            return Output::Failure(source.ErrorValue());
        const auto &owner = *source.Value();
        // RuntimeSceneConversion binds definition revisions to content-state IDs, not the editor's monotonic command revision.
        if (!candidate.RuntimeId().IsValid() || candidate.DefinitionRevision() != revision ||
            owner.document->State().value != revision.value || candidate.SlotCount() > PreparedEditorXrGeometry::MaximumSceneSlots)
            return Output::Failure(GeometryError("XR geometry revision, candidate or cold Scene capacity is invalid."));
        const auto document = owner.document->Snapshot();
        auto extracted = ExtractEditorViewportGeometry(candidate, document.revision, *owner.primitives, &document, owner.assets, false,
                                                       {PreparedEditorXrGeometry::MaximumInstances, true});
        if (extracted.HasError())
            return Output::Failure(extracted.ErrorValue());
        auto impl = std::make_unique<PreparedEditorXrGeometry::Impl>();
        impl->source = state_;
        impl->revision = document.revision;
        impl->state = document.state;
        impl->assetGeneration = owner.assets->Generation();
        impl->snapshot = std::move(extracted).Value();
        if (capture == EditorXrGeometryCapture::AuthoredAndReviewPrimitives)
            PinReviewPrimitives(*owner.primitives, impl->snapshot);
        if (auto hierarchy = impl->CaptureHierarchy(candidate); hierarchy.HasError())
            return Output::Failure(hierarchy.ErrorValue());
        if (auto mapped = impl->MapInstances(candidate); mapped.HasError())
            return Output::Failure(mapped.ErrorValue());
        auto prepared = std::make_unique<PreparedEditorXrGeometry>(PreparedEditorXrGeometry::ConstructionKey{}, std::move(impl));
        if (const auto valid = prepared->Update(candidate); valid.HasError())
            return Output::Failure(valid.ErrorValue());
        return Output::Success(std::move(prepared));
    }

    /** @copydoc EditorXrSceneSourceOwner::EditorXrSceneSourceOwner */
    EditorXrSceneSourceOwner::EditorXrSceneSourceOwner(const SceneDocument &document, Runtime::PrimitiveMeshCache &primitives,
                                                       const EditorAssetMeshCache &assets)
        : state_(std::make_shared<XrSceneDetail::SourceState>(&document, &primitives, &assets, std::this_thread::get_id())) {}

    EditorXrSceneSourceOwner::~EditorXrSceneSourceOwner() {
        if (state_->lane != std::this_thread::get_id())
            std::terminate();
        state_->alive = false;
        state_->document = nullptr;
        state_->primitives = nullptr;
        state_->assets = nullptr;
    }

    /** @copydoc EditorXrSceneSourceOwner::Port */
    EditorXrSceneSourcePort EditorXrSceneSourceOwner::Port() const noexcept {
        EditorXrSceneSourcePort port;
        port.state_ = state_;
        return port;
    }
}  // namespace Horo::Editor
