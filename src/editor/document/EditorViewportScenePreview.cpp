#include "EditorRenderExtractionErrors.h"
#include "Horo/Runtime/Render/LightSceneExtraction.h"
#include "Horo/Runtime/Render/RenderMaterialRasterTypes.h"
#include "Horo/Runtime/Scene/RuntimeSceneDefinition.h"
#include "Horo/Runtime/Scene/RuntimeSceneView.h"
#include "editor/core/project_model/SceneLightValidation.h"
#include "editor/document/EditorViewportSceneExtractor.h"

#include <algorithm>
#include <array>
#include <utility>

namespace Horo::Editor {
    namespace {
        constexpr Render::RenderInstancePresentation SceneReviewTint{{1.0F, 0.64F, 0.18F}, 0.8F};

        Result<void> InvalidPreview() {
            return Result<void>::Failure(MakeError(ViewportSceneErrors::InvalidResult));
        }

        std::uint64_t LightIdentity(const Runtime::EntityRef entity) noexcept {
            return (std::uint64_t{entity.entity.generation} << 32U) | entity.entity.index;
        }

        struct WorldPose {
            Math::Mat4 matrix{Math::Mat4::Identity()};
            Math::Quaternion rotation;
            bool overridden{};
        };

        Result<void> AccumulatePose(const Math::Transform &local, WorldPose &pose) {
            const auto matrix = local.TryToMatrix();
            if (matrix.HasError())
                return Result<void>::Failure(matrix.ErrorValue());
            const auto rotation = local.rotation.TryNormalized();
            if (rotation.HasError())
                return Result<void>::Failure(rotation.ErrorValue());
            pose.matrix = Math::Multiply(matrix.Value(), pose.matrix);
            pose.rotation = rotation.Value() * pose.rotation;
            return Result<void>::Success();
        }

        Result<WorldPose> ResolvePose(const Runtime::RuntimeSceneView &scene, Runtime::EntityRef entity,
                                      const std::span<const EditorViewportTransformOverride> overrides) {
            WorldPose pose;
            for (std::size_t depth = 0; depth < 64; ++depth) {
                const auto view = scene.Get(entity);
                if (view.HasError())
                    return Result<WorldPose>::Failure(view.ErrorValue());
                const Math::Transform *local = view.Value().PresentationLocalTransform();
                if (entity.entity.index < overrides.size()) {
                    const auto &transformOverride = overrides[entity.entity.index];
                    if (transformOverride.present && transformOverride.entity == entity) {
                        local = &transformOverride.localTransform;
                        pose.overridden = true;
                    }
                }
                if (const auto accumulated = AccumulatePose(*local, pose); accumulated.HasError())
                    return Result<WorldPose>::Failure(accumulated.ErrorValue());
                if (!view.Value().parent)
                    return Result<WorldPose>::Success(pose);
                entity = *view.Value().parent;
            }
            return Result<WorldPose>::Failure(MakeError(ViewportSceneErrors::HierarchyCycle));
        }

        bool ValidSnapshot(const Runtime::RuntimeSceneView &scene, const EditorViewportSceneSnapshot &snapshot) noexcept {
            return scene.IsCurrent() && snapshot.runtimeSceneId == scene.RuntimeId() &&
                   snapshot.instances.size() == snapshot.instanceEntities.size() &&
                   snapshot.instances.size() == snapshot.instanceObjects.size() &&
                   snapshot.stagedInstanceWorlds.size() == snapshot.instances.size() &&
                   snapshot.transformOverrides.size() == scene.SlotCount() &&
                   snapshot.stagedTransformOverrides.size() == scene.SlotCount() && snapshot.lights.size() == snapshot.lightObjects.size();
        }

        Result<void> StageTransforms(const Runtime::RuntimeSceneView &scene, const std::span<const SceneObjectTransformPreview> previews,
                                     EditorViewportSceneSnapshot &snapshot) {
            if (previews.size() > scene.SlotCount())
                return InvalidPreview();
            std::ranges::fill(snapshot.stagedTransformOverrides, EditorViewportTransformOverride{});
            for (const auto &preview : previews) {
                const auto found =
                    std::ranges::lower_bound(snapshot.authoredEntities, preview.object, {}, &EditorViewportEntitySource::object);
                if (found == snapshot.authoredEntities.end() || found->object != preview.object)
                    return Result<void>::Failure(MakeError(ViewportSceneErrors::ObjectNotFound));
                const auto entity = found->entity;
                if (const auto current = scene.Get(entity); current.HasError())
                    return Result<void>::Failure(current.ErrorValue());
                if (entity.entity.index >= snapshot.stagedTransformOverrides.size())
                    return InvalidPreview();
                auto &slot = snapshot.stagedTransformOverrides[entity.entity.index];
                if (slot.present)
                    return Result<void>::Failure(MakeError(ViewportSceneErrors::InvalidObjectId));
                if (const auto validated = preview.localTransform.TryToMatrix(); validated.HasError())
                    return Result<void>::Failure(validated.ErrorValue());
                slot = {entity, preview.localTransform, true};
            }
            return Result<void>::Success();
        }

        Result<void> StageInstances(const Runtime::RuntimeSceneView &scene, EditorViewportSceneSnapshot &snapshot) {
            for (std::size_t index = 0; index < snapshot.instanceEntities.size(); ++index) {
                const auto pose = ResolvePose(scene, snapshot.instanceEntities[index], snapshot.stagedTransformOverrides);
                if (pose.HasError())
                    return Result<void>::Failure(pose.ErrorValue());
                if (!Math::IsFinite(pose.Value().matrix))
                    return InvalidPreview();
                snapshot.stagedInstanceWorlds[index] = pose.Value().matrix;
            }
            return Result<void>::Success();
        }

        /** @brief Converts a posed preview light using the source policy retained by its actual extracted snapshot. */
        Result<Render::RenderLight> ResolveLight(const Runtime::RuntimeSceneView &scene, const EditorViewportLightSource &source,
                                                 const Runtime::LightComponent &component,
                                                 const std::span<const EditorViewportTransformOverride> overrides,
                                                 Render::SceneColorSourcePolicy sourceColorPolicy) {
            const auto pose = ResolvePose(scene, source.entity, overrides);
            if (pose.HasError())
                return Result<Render::RenderLight>::Failure(pose.ErrorValue());
            const auto position = Math::TryTransformPoint(pose.Value().matrix, {});
            if (position.HasError())
                return Result<Render::RenderLight>::Failure(position.ErrorValue());
            const auto direction = pose.Value().rotation.TryRotate({0, 0, -1});
            if (direction.HasError())
                return Result<Render::RenderLight>::Failure(direction.ErrorValue());
            auto light = Render::BuildRenderLightValue(component, position.Value(), direction.Value(), sourceColorPolicy);
            if (light.HasError())
                return light;
            auto value = std::move(light).Value();
            value.stableIdentity = LightIdentity(source.entity);
            return Result<Render::RenderLight>::Success(std::move(value));
        }

        Result<Runtime::LightComponent> SourceComponent(const Runtime::RuntimeSceneView &scene, const Runtime::RuntimeEntityView &view,
                                                        const EditorViewportLightSource &source, const DocumentRevision documentRevision) {
            if (view.components->light)
                return Result<Runtime::LightComponent>::Success(*view.components->light);
            if (!source.disabledAuthoredLight || source.disabledAuthoredLight->enabled || source.authoredRevision != documentRevision ||
                source.definitionRevision != scene.DefinitionRevision())
                return Result<Runtime::LightComponent>::Failure(MakeError(ViewportSceneErrors::InvalidResult));
            return Result<Runtime::LightComponent>::Success(*source.disabledAuthoredLight);
        }

        /** @brief Stages one preview under the same explicit interpretation as the published light bank. */
        Result<void> StageLight(const Runtime::RuntimeSceneView &scene, const EditorViewportLightSource &source,
                                const SceneObjectLightPreview *preview, const std::span<const EditorViewportTransformOverride> overrides,
                                EditorViewportLightStaging &bank, std::size_t &count, const DocumentRevision documentRevision,
                                Render::SceneColorSourcePolicy sourceColorPolicy) {
            const auto view = scene.Get(source.entity);
            if (view.HasError())
                return Result<void>::Failure(view.ErrorValue());
            if (!view.Value().authoredObject || view.Value().authoredObject->value != source.object.value)
                return InvalidPreview();
            const auto authored = SourceComponent(scene, view.Value(), source, documentRevision);
            if (authored.HasError())
                return Result<void>::Failure(authored.ErrorValue());
            const auto &component = preview != nullptr && preview->object == source.object ? preview->light : authored.Value();
            if (!component.enabled)
                return Result<void>::Success();
            if (count == Render::MaximumSceneLights)
                return Result<void>::Failure(MakeError(Render::LightCullingErrors::Capacity));
            const auto light = ResolveLight(scene, source, component, overrides, sourceColorPolicy);
            if (light.HasError())
                return Result<void>::Failure(light.ErrorValue());
            bank.lights[count] = light.Value();
            bank.objects[count++] = source.object;
            return Result<void>::Success();
        }

        // At least one bank retains its full cold size even after a snapshot copy. Publication
        // swaps only after validation; the other bank makes the next update allocation-free.
        EditorViewportLightStaging *AvailableBank(EditorViewportSceneSnapshot &snapshot) {
            for (auto &bank : snapshot.stagedLights) {
                if (bank.lights.capacity() >= Render::MaximumSceneLights && bank.objects.capacity() >= Render::MaximumSceneLights) {
                    bank.lights.resize(Render::MaximumSceneLights);
                    bank.objects.resize(Render::MaximumSceneLights);
                    return &bank;
                }
            }
            return nullptr;
        }

        Result<std::size_t> StageLights(const Runtime::RuntimeSceneView &scene, const SceneLightPreviewSet *previews,
                                        const std::span<const EditorViewportTransformOverride> overrides,
                                        const EditorViewportSceneSnapshot &snapshot, EditorViewportLightStaging &bank) {
            std::size_t count = 0;
            std::size_t matched{};
            const auto values = previews ? previews->Values() : std::span<const SceneObjectLightPreview>{};
            for (const auto &source : snapshot.eligibleLights) {
                const auto it = std::ranges::lower_bound(values, source.object, {}, &SceneObjectLightPreview::object);
                const auto *preview = it != values.end() && it->object == source.object ? &*it : nullptr;
                if (preview)
                    ++matched;
                const auto result =
                    StageLight(scene, source, preview, overrides, bank, count, snapshot.documentRevision, snapshot.lightColorSourcePolicy);
                if (result.HasError())
                    return Result<std::size_t>::Failure(result.ErrorValue());
            }
            if (matched != values.size())
                return Result<std::size_t>::Failure(MakeError(ViewportSceneErrors::ObjectNotFound));
            return Result<std::size_t>::Success(count);
        }

        void PublishLights(EditorViewportSceneSnapshot &snapshot, EditorViewportLightStaging &bank, const std::size_t count) {
            bank.lights.resize(count);
            bank.objects.resize(count);
            snapshot.lights.swap(bank.lights);
            snapshot.lightObjects.swap(bank.objects);
            if (bank.lights.capacity() >= Render::MaximumSceneLights && bank.objects.capacity() >= Render::MaximumSceneLights) {
                bank.lights.resize(Render::MaximumSceneLights);
                bank.objects.resize(Render::MaximumSceneLights);
            }
        }

        /** @brief Checks the three parallel draw columns before appending or removing transient geometry. */
        bool ValidDrawColumns(const EditorViewportSceneSnapshot &snapshot) noexcept {
            return snapshot.instances.size() == snapshot.instanceObjects.size() &&
                   snapshot.instances.size() == snapshot.instancePickable.size();
        }

        /** @brief Distinguishes an empty projection from a full draw budget. */
        enum class ReviewGhosts {
            Empty,
            Published,
            CapacityExceeded
        };
    }  // namespace

    Result<void> ApplyEditorViewportTransformPreview(const Runtime::RuntimeSceneView &scene,
                                                     const std::span<const SceneObjectTransformPreview> previews,
                                                     EditorViewportSceneSnapshot &snapshot) {
        if (!ValidSnapshot(scene, snapshot))
            return InvalidPreview();
        if (const auto transforms = StageTransforms(scene, previews, snapshot); transforms.HasError())
            return transforms;
        if (const auto instances = StageInstances(scene, snapshot); instances.HasError())
            return instances;
        auto *bank = AvailableBank(snapshot);
        if (bank == nullptr)
            return InvalidPreview();
        const auto lights = StageLights(scene, snapshot.lightOverride ? &*snapshot.lightOverride : nullptr,
                                        snapshot.stagedTransformOverrides, snapshot, *bank);
        if (lights.HasError())
            return Result<void>::Failure(lights.ErrorValue());
        for (std::size_t index = 0; index < snapshot.instances.size(); ++index)
            snapshot.instances[index].localToWorld = snapshot.stagedInstanceWorlds[index];
        snapshot.transformOverrides.swap(snapshot.stagedTransformOverrides);
        PublishLights(snapshot, *bank, lights.Value());
        return Result<void>::Success();
    }

    /** @brief Appends the complete transform ghost set within the budget reserved for it. */
    static Result<ReviewGhosts> AppendTransformGhosts(const Runtime::RuntimeSceneView &scene,
                                                      const std::span<const SceneObjectTransformPreview> previews,
                                                      const std::size_t capacity, EditorViewportSceneSnapshot &snapshot) {
        using Output = Result<ReviewGhosts>;
        if (previews.empty())
            return Output::Success(ReviewGhosts::Empty);
        if (const auto staged = StageTransforms(scene, previews, snapshot); staged.HasError())
            return Output::Failure(staged.ErrorValue());

        constexpr auto MaximumDraws = Render::MaximumMaterialRasterDraws;
        std::array<std::size_t, MaximumDraws> affected{};
        std::size_t size{};
        const auto committedCount = snapshot.instances.size();
        for (std::size_t index = 0; index < committedCount; ++index) {
            const auto pose = ResolvePose(scene, snapshot.instanceEntities[index], snapshot.stagedTransformOverrides);
            if (pose.HasError())
                return Output::Failure(pose.ErrorValue());
            const auto &world = pose.Value().matrix;
            if (!pose.Value().overridden || snapshot.instances[index].localToWorld == world)
                continue;
            if (!Math::IsFinite(world))
                return Output::Failure(MakeError(ViewportSceneErrors::InvalidResult));
            if (size == capacity)
                return Output::Success(ReviewGhosts::CapacityExceeded);
            snapshot.stagedInstanceWorlds[index] = world;
            affected[size++] = index;
        }
        if (size == 0)
            return Output::Success(ReviewGhosts::Empty);

        snapshot.instances.reserve(committedCount + size);
        snapshot.instanceObjects.reserve(committedCount + size);
        snapshot.instancePickable.reserve(committedCount + size);
        for (const auto index : std::span{affected}.first(size)) {
            auto ghost = snapshot.instances[index];
            ghost.localToWorld = snapshot.stagedInstanceWorlds[index];
            ghost.presentation = SceneReviewTint;
            snapshot.instances.push_back(ghost);
            snapshot.instanceObjects.emplace_back();
            snapshot.instancePickable.push_back(0);
        }
        return Output::Success(ReviewGhosts::Published);
    }

    /** @brief Appends creation ghosts after the combined review's draw budget has been checked. */
    static Result<bool> AppendCreationGhosts(const std::span<const SceneReviewPrimitiveGhost> ghosts,
                                             Runtime::PrimitiveMeshCache &meshCache, EditorViewportSceneSnapshot &snapshot) {
        using Output = Result<bool>;
        if (ghosts.empty())
            return Output::Success(false);
        const auto existing = snapshot.instances.size();

        std::vector<Runtime::PrimitiveMeshLease> leases;
        std::vector<EditorViewportInstance> draws;
        leases.reserve(ghosts.size());
        draws.reserve(ghosts.size());
        for (const auto &ghost : ghosts) {
            const auto world = ghost.transform.TryToMatrix();
            if (world.HasError())
                return Output::Failure(world.ErrorValue());
            auto mesh = meshCache.Acquire(ghost.mesh);
            if (mesh.HasError())
                return Output::Failure(mesh.ErrorValue());
            auto &lease = leases.emplace_back(std::move(mesh).Value());
            const Render::RenderMeshSourceHandle handle{lease.Id(), 1};
            draws.push_back({handle, world.Value(), lease.Data().localBounds, Render::CoreDefaultMaterial, SceneReviewTint});
        }
        const auto count = draws.size();
        snapshot.meshResources.reserve(snapshot.meshResources.size() + count);
        snapshot.meshLeases.reserve(snapshot.meshLeases.size() + count);
        snapshot.creationGhostMeshes.reserve(snapshot.creationGhostMeshes.size() + count);
        snapshot.instances.reserve(existing + count);
        snapshot.instanceObjects.reserve(existing + count);
        snapshot.instancePickable.reserve(existing + count);
        for (auto &lease : leases) {
            const Render::RenderMeshSourceHandle handle{lease.Id(), 1};
            if (std::ranges::find(snapshot.meshResources, handle, &EditorViewportMeshResourceView::handle) != snapshot.meshResources.end())
                continue;
            const auto &mesh = lease.Data();
            snapshot.meshResources.emplace_back(handle, mesh.vertices, mesh.indices, mesh.localBounds);
            snapshot.meshLeases.push_back(std::move(lease));
            snapshot.creationGhostMeshes.push_back(handle);
        }
        snapshot.instances.insert(snapshot.instances.end(), draws.begin(), draws.end());
        snapshot.instanceObjects.resize(existing + count);
        snapshot.instancePickable.resize(existing + count, 0);
        return Output::Success(true);
    }

    /** @copydoc StageEditorViewportSceneReviewGhosts */
    Result<bool> StageEditorViewportSceneReviewGhosts(const Runtime::RuntimeSceneView &scene,
                                                      const std::span<const SceneObjectTransformPreview> transforms,
                                                      const std::span<const SceneReviewPrimitiveGhost> creations,
                                                      Runtime::PrimitiveMeshCache &meshCache, EditorViewportSceneSnapshot &snapshot) {
        using Output = Result<bool>;
        constexpr auto MaximumDraws = Render::MaximumMaterialRasterDraws;
        const auto existing = snapshot.instances.size();
        if (!ValidSnapshot(scene, snapshot) || !ValidDrawColumns(snapshot) || existing > MaximumDraws)
            return Output::Failure(MakeError(ViewportSceneErrors::InvalidResult));
        const auto available = MaximumDraws - existing;
        if (creations.size() > available)
            return Output::Success(false);
        const auto transformed = AppendTransformGhosts(scene, transforms, available - creations.size(), snapshot);
        if (transformed.HasError())
            return Output::Failure(transformed.ErrorValue());
        if (transformed.Value() == ReviewGhosts::CapacityExceeded)
            return Output::Success(false);
        const auto created = AppendCreationGhosts(creations, meshCache, snapshot);
        if (created.HasError()) {
            ClearEditorViewportSceneReviewGhosts(snapshot);
            return created;
        }
        return Output::Success(created.Value() || transformed.Value() == ReviewGhosts::Published);
    }

    /** @copydoc ClearEditorViewportSceneReviewGhosts */
    bool ClearEditorViewportSceneReviewGhosts(EditorViewportSceneSnapshot &snapshot) noexcept {
        if (!ValidDrawColumns(snapshot) || snapshot.instanceEntities.size() > snapshot.instances.size())
            return false;
        auto next = snapshot.instanceEntities.size();
        for (auto index = next; index < snapshot.instances.size(); ++index) {
            if (!snapshot.instanceObjects[index].IsValid())
                continue;
            if (next != index) {
                snapshot.instances[next] = snapshot.instances[index];
                snapshot.instanceObjects[next] = snapshot.instanceObjects[index];
                snapshot.instancePickable[next] = snapshot.instancePickable[index];
            }
            ++next;
        }
        if (next == snapshot.instances.size())
            return false;
        snapshot.instances.resize(next);
        snapshot.instanceObjects.resize(next);
        snapshot.instancePickable.resize(next);
        for (const auto handle : snapshot.creationGhostMeshes) {
            // A later prefab placement can reuse a primitive first acquired for this review.
            if (std::ranges::find(snapshot.instances, handle, &EditorViewportInstance::mesh) != snapshot.instances.end())
                continue;
            std::erase_if(snapshot.meshResources, [handle](const auto &resource) {
                return resource.handle == handle;
            });
            std::erase_if(snapshot.meshLeases, [handle](const auto &lease) {
                return lease.Id() == handle.id;
            });
        }
        snapshot.creationGhostMeshes.clear();
        return true;
    }

    Result<void> ApplyEditorViewportLightPreview(const Runtime::RuntimeSceneView &scene, const SceneObjectLightPreview *preview,
                                                 EditorViewportSceneSnapshot &snapshot) {
        if (!preview)
            return ApplyEditorViewportLightPreviews(scene, nullptr, snapshot);
        const SceneLightPreviewSet single{*preview};
        return ApplyEditorViewportLightPreviews(scene, &single, snapshot);
    }

    /** @copydoc ApplyEditorViewportLightPreviews */
    Result<void> ApplyEditorViewportLightPreviews(const Runtime::RuntimeSceneView &scene, const SceneLightPreviewSet *preview,
                                                  EditorViewportSceneSnapshot &snapshot) {
        if (!ValidSnapshot(scene, snapshot))
            return InvalidPreview();
        if (preview) {
            const auto values = preview->Values();
            if (values.empty() || values.size() > Render::MaximumSceneLights ||
                std::ranges::adjacent_find(values, {}, &SceneObjectLightPreview::object) != values.end())
                return InvalidPreview();
            for (const auto &light : values)
                if (!light.object.IsValid() || !IsValidLightComponent(light.light))
                    return InvalidPreview();
        }
        auto *bank = AvailableBank(snapshot);
        if (bank == nullptr)
            return InvalidPreview();
        const auto lights = StageLights(scene, preview, snapshot.transformOverrides, snapshot, *bank);
        if (lights.HasError())
            return Result<void>::Failure(lights.ErrorValue());
        PublishLights(snapshot, *bank, lights.Value());
        snapshot.lightOverride = preview == nullptr ? std::nullopt : std::optional{*preview};
        return Result<void>::Success();
    }
}  // namespace Horo::Editor
