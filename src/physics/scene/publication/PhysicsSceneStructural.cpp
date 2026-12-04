#include "../../PhysicsSceneActivationInternal.h"
#include "Horo/Assets/AssetCook.h"
#include "Horo/Physics/PhysicsErrors.h"
#include "Horo/Physics/PhysicsMaterialAsset.h"
#include "Horo/Runtime/Scene/RuntimeSceneDefinition.h"

#include <algorithm>
#include <limits>
#include <new>
#include <ranges>
#include <type_traits>

namespace Horo::Physics::Detail {
    namespace {
        template <typename T> Result<T> Failure(const char *message) {
            return Result<T>::Failure(MakeError(PhysicsErrors::DescriptorInvalid, message));
        }

        /** @brief Resolves only Scene-issued runtime fixups, or genuine authored
         * references in the active Scene. */
        Result<Runtime::EntityRef> ResolveTarget(const Runtime::RuntimeEntityView &entity, const Runtime::GroupPhysicsReferenceKind kind,
                                                 const std::size_t occurrence, const Runtime::PhysicsBodyReference authored,
                                                 const Runtime::RuntimeSceneView &active) {
            for (const auto &reference : entity.physicsReferences)
                if (reference.kind == kind && reference.component == occurrence && reference.body == authored.body)
                    return Result<Runtime::EntityRef>::Success(reference.target);
            if (const auto target = active.Find(authored.object))
                return Result<Runtime::EntityRef>::Success(*target);
            return Failure<Runtime::EntityRef>("A structural Physics reference has no "
                                               "exact Scene-issued runtime binding.");
        }

        /** @brief Composes candidate and resident parents without consulting authored
         * IDs or creating a temporary Scene. */
        Result<Math::Transform> WorldTransform(Runtime::RuntimeEntityView entity, const Runtime::RuntimeSceneView &active,
                                               const std::span<const Runtime::RuntimeEntityView> created) {
            if (!entity.localTransform)
                return Failure<Math::Transform>("A structural body has no local transform.");
            auto matrix = entity.localTransform->TryToMatrix();
            if (matrix.HasError())
                return Result<Math::Transform>::Failure(matrix.ErrorValue());
            std::size_t remaining = active.SlotCount() + created.size();
            while (entity.parent) {
                if (remaining-- == 0)
                    return Failure<Math::Transform>("A structural Physics hierarchy contains a cycle.");
                if (const auto found = std::ranges::find(created, *entity.parent, &Runtime::RuntimeEntityView::entity);
                    found != created.end()) {
                    entity = *found;
                } else {
                    auto parent = active.Get(*entity.parent);
                    if (parent.HasError())
                        return Result<Math::Transform>::Failure(parent.ErrorValue());
                    entity = parent.Value();
                }
                if (!entity.localTransform)
                    return Failure<Math::Transform>("A structural body parent has no transform.");
                auto parentMatrix = entity.localTransform->TryToMatrix();
                if (parentMatrix.HasError())
                    return Result<Math::Transform>::Failure(parentMatrix.ErrorValue());
                matrix = Result<Math::Mat4>::Success(Math::Multiply(parentMatrix.Value(), matrix.Value()));
            }
            return Math::TryDecomposeAffineTRS(matrix.Value());
        }

        /** @brief Preserves the closed analytic geometry vocabulary; native types never
         * enter Scene projections. */
        PhysicsShapeDescriptor AnalyticGeometry(const Runtime::PhysicsAnalyticCollider &geometry) {
            return std::visit([]<typename T>(const T &shape) -> PhysicsShapeDescriptor {
                if constexpr (std::is_same_v<T, Runtime::PhysicsBoxCollider>)
                    return PhysicsBoxShape{shape.halfExtentsMeters};
                else if constexpr (std::is_same_v<T, Runtime::PhysicsSphereCollider>)
                    return PhysicsSphereShape{shape.radiusMeters};
                else if constexpr (std::is_same_v<T, Runtime::PhysicsCapsuleCollider>)
                    return PhysicsCapsuleShape{shape.radiusMeters, shape.cylindricalHalfHeightMeters};
                else
                    return PhysicsStaticPlaneShape{shape.normal, shape.signedDistanceMeters};
            }, geometry);
        }

        enum class StructuralAssetKind {
            Shape,
            Material
        };

        /** @brief Validates payload content while its decoded envelope or active Scene
         * storage remains alive. */
        Result<void> ValidateAssetPayload(const Assets::AssetId asset, const Assets::AssetTypeId &type,
                                          const std::span<const std::uint8_t> payload, const StructuralAssetKind kind) {
            const auto &code =
                kind == StructuralAssetKind::Material ? PhysicsErrors::MaterialDescriptorInvalid : PhysicsErrors::ShapeArtifactInvalid;
            if (payload.empty())
                return Result<void>::Failure(MakeError(code, "Required structural resource has an empty payload."));
            if (kind == StructuralAssetKind::Shape)
                return Result<void>::Success();
            if (type.Value() != PhysicsMaterialAssetTypeName)
                return Result<void>::Failure(MakeError(code, "A structural collider requires a canonical Physics material asset."));
            const auto material = DecodePhysicsMaterialAsset(std::as_bytes(payload));
            if (material.HasError())
                return Result<void>::Failure(material.ErrorValue());
            if (material.Value().Id().Asset() != asset)
                return Result<void>::Failure(MakeError(code, "Structural material content differs from its admitted "
                                                             "asset identity."));
            return Result<void>::Success();
        }

        /** @brief Uses only the admitted named closure; decoded payload views never
         * escape their owning envelope. */
        Result<void> ValidateAsset(const Runtime::RuntimeEntityView &entity, const Runtime::RuntimeSceneView &active,
                                   const Assets::AssetId asset, const StructuralAssetKind kind) {
            const auto &code =
                kind == StructuralAssetKind::Material ? PhysicsErrors::MaterialDescriptorInvalid : PhysicsErrors::ShapeArtifactInvalid;
            for (const auto &resource : entity.groupAssets) {
                if (resource.metadata.id != asset)
                    continue;
                const auto decoded = Assets::DecodeCookedArtifactBytes(resource.artifact.Bytes());
                if (decoded.HasError())
                    return Result<void>::Failure(decoded.ErrorValue());
                if (decoded.Value().id != asset || decoded.Value().type != resource.metadata.expectedType)
                    return Result<void>::Failure(MakeError(code, "Structural resource does not match its admitted identity/type."));
                return ValidateAssetPayload(asset, decoded.Value().type, decoded.Value().payload, kind);
            }
            const auto resolved = active.FindAsset(asset);
            if (!resolved || !resolved->type)
                return Result<void>::Failure(MakeError(code, "Required structural resource is absent from the admitted closure."));
            return ValidateAssetPayload(asset, *resolved->type, resolved->bytes, kind);
        }

        /** @brief Keep the decoded immutable artifact alive only until its canonical
         * physical revision has been copied. */
        Result<PhysicsQueryMaterial> ResolveMaterial(const Runtime::RuntimeEntityView &entity, const Runtime::RuntimeSceneView &active,
                                                     const Runtime::PhysicsColliderMaterialBinding &binding) {
            for (const auto &resource : entity.groupAssets) {
                if (resource.metadata.id != binding.material)
                    continue;
                auto decoded = Assets::DecodeCookedArtifactBytes(resource.artifact.Bytes());
                if (decoded.HasError())
                    return Result<PhysicsQueryMaterial>::Failure(std::move(decoded).ErrorValue());
                if (decoded.Value().id != binding.material || decoded.Value().type != resource.metadata.expectedType)
                    return Result<PhysicsQueryMaterial>::Failure(MakeError(PhysicsErrors::MaterialDescriptorInvalid));
                return DecodeScenePhysicalMaterial(binding, decoded.Value().type, decoded.Value().payload);
            }
            const auto resolved = active.FindAsset(binding.material);
            if (!resolved || !resolved->type)
                return Result<PhysicsQueryMaterial>::Failure(MakeError(PhysicsErrors::MaterialDescriptorInvalid));
            return DecodeScenePhysicalMaterial(binding, *resolved->type, resolved->bytes);
        }

        /** @brief Resolve named physical resources independently from shape
         * preparation. */
        Result<std::vector<PhysicsQueryMaterial>> ResolveColliderMaterials(const Runtime::RuntimeEntityView &entity,
                                                                           const Runtime::RuntimeSceneView &active,
                                                                           const Runtime::ColliderComponent &collider) {
            std::vector<PhysicsQueryMaterial> materials;
            for (const auto &binding : collider.materials) {
                auto material = ResolveMaterial(entity, active, binding);
                if (material.HasError())
                    return Result<std::vector<PhysicsQueryMaterial>>::Failure(std::move(material).ErrorValue());
                materials.push_back(material.Value());
            }
            return Result<std::vector<PhysicsQueryMaterial>>::Success(std::move(materials));
        }

        Result<PhysicsSceneColliderBinding> ProjectCollider(const Runtime::ColliderComponent &collider,
                                                            const PhysicsSurfaceWorldBinding &surfaces, PhysicsPose pose,
                                                            std::vector<PhysicsQueryMaterial> materials) {
            PhysicsSceneColliderBinding projected{.localPose = pose};
            projected.collider = collider.collider.value;
            projected.materials = std::move(materials);
            auto semantic = BindColliderSurface(collider, surfaces);
            if (semantic.HasError())
                return Result<PhysicsSceneColliderBinding>::Failure(std::move(semantic).ErrorValue());
            projected.surface = std::move(semantic).Value();
            return Result<PhysicsSceneColliderBinding>::Success(std::move(projected));
        }

        /** @brief Complete native additions and generation-qualified tables, published
         * together without allocation. */
        class StructuralCandidate final : public Runtime::SceneStructuralCandidate {
        public:
            std::shared_ptr<PhysicsStructuralState> state;
            Runtime::RuntimeSceneView scene;
            std::uint64_t revision{};
            std::unique_ptr<PhysicsSceneBodyPreparation> native;
            std::vector<StructuralBodyBinding> bindings;
            std::vector<StructuralShapeBinding> shapes;
            std::vector<StructuralConstraintBinding> constraints;
            std::vector<PhysicsSceneBodyBinding> authoredBodies;
            std::vector<PhysicsSceneShapeBinding> authoredShapes;
            std::vector<PhysicsSceneConstraintBinding> authoredConstraints;

            Result<void> ValidatePublication() const override {
                if (!state || state->closed || state->revision != revision || !scene.IsCurrent() || state->scene != scene.RuntimeId() ||
                    !state->authority->IsCurrent(state->evidence))
                    return Result<void>::Failure(MakeError(PhysicsErrors::QuerySnapshotStale));
                return native ? native->ValidatePublication() : Result<void>::Success();
            }

            void Publish() noexcept override {
                if (native)
                    native->Publish();
                state->bodies.swap(bindings);
                state->shapes.swap(shapes);
                state->constraints.swap(constraints);
                state->authoredBodies.swap(authoredBodies);
                state->authoredShapes.swap(authoredShapes);
                state->authoredConstraints.swap(authoredConstraints);
                ++state->revision;
            }

            Result<void> AfterPublication() override {
                return Result<void>::Success();
            }
        };

        /** @brief Application-composed selected world; this adapter never selects or
         * reloads a backend. */
        class StructuralParticipant final : public Runtime::SceneStructuralParticipant {
        public:
            explicit StructuralParticipant(std::shared_ptr<PhysicsStructuralRegistration> registration)
                : registration_(std::move(registration)) {}

            Runtime::SceneStructuralOwner Owner() const noexcept override {
                return Runtime::SceneStructuralOwner::Physics;
            }

            Result<void> ValidateBaselines(const Runtime::RuntimeSceneView &active,
                                           const std::span<const Runtime::SceneBaselinePreparationView> baselines) const override {
                if (!registration_->active || registration_->active->closed || !active.IsCurrent() ||
                    registration_->active->scene != active.RuntimeId() ||
                    !registration_->active->authority->IsCurrent(registration_->active->evidence))
                    return Result<void>::Failure(MakeError(PhysicsErrors::InvalidState));
                try {
                    for (const auto &baseline : baselines)
                        if (const auto valid = ValidateBaselineProof(baseline, registration_->active->simulation); valid.HasError())
                            return valid;
                    return Result<void>::Success();
                } catch (const std::bad_alloc &) {
                    return Result<void>::Failure(MakeError(PhysicsErrors::CapacityExceeded));
                }
            }

            Result<std::unique_ptr<Runtime::SceneStructuralCandidate>> Prepare(
                const Runtime::RuntimeSceneView &active, const std::span<const Runtime::RuntimeEntityView> created,
                const std::span<const Runtime::EntityRef> destroyed) override {
                if (!registration_->active || registration_->active->closed || !active.IsCurrent() ||
                    registration_->active->scene != active.RuntimeId())
                    return Result<std::unique_ptr<Runtime::SceneStructuralCandidate>>::Failure(MakeError(PhysicsErrors::InvalidState));
                try {
                    return PrepareOwned(registration_->active, active, created, destroyed);
                } catch (const std::bad_alloc &) {
                    return Result<std::unique_ptr<Runtime::SceneStructuralCandidate>>::Failure(MakeError(PhysicsErrors::CapacityExceeded));
                }
            }

            /** @brief Uses the same checked native builder against an explicitly owned unpublished recipient. */
            static Result<std::unique_ptr<Runtime::SceneStructuralCandidate>> PreparePending(
                const std::shared_ptr<PhysicsStructuralState> &state, const Runtime::RuntimeSceneView &scene,
                std::span<const Runtime::RuntimeEntityView> created) {
                if (!state || state->closed || !scene.IsCurrent() || state->scene != scene.RuntimeId() ||
                    !state->authority->IsCurrent(state->evidence))
                    return Result<std::unique_ptr<Runtime::SceneStructuralCandidate>>::Failure(MakeError(PhysicsErrors::InvalidState));
                return PrepareOwned(state, scene, created, {});
            }

        private:
            /** @brief Checks every portable producer constraint against its exact
             * immutable baseline resource closure. */
            static Result<void> ValidateBaselineProof(const Runtime::SceneBaselinePreparationView &baseline,
                                                      const PhysicsWorldSimulationBinding &simulation) {
                for (const auto &evidence : baseline.definition.TriggerVolumeEvidence()) {
                    const auto &binding = evidence.binding;
                    const auto found = std::ranges::find(baseline.resources, binding.material.id, [](const auto &resource) {
                        return resource.metadata.id;
                    });
                    if (found == baseline.resources.end() || found->metadata.expectedType != binding.material.expectedType)
                        return Result<void>::Failure(MakeError(PhysicsErrors::MaterialDescriptorInvalid));
                    const auto artifact = Assets::DecodeCookedArtifactBytes(found->artifact.Bytes());
                    if (artifact.HasError())
                        return Result<void>::Failure(artifact.ErrorValue());
                    if (artifact.Value().id != binding.material.id || artifact.Value().type != binding.material.expectedType)
                        return Result<void>::Failure(MakeError(PhysicsErrors::MaterialDescriptorInvalid));
                    if (const auto valid = ValidateTriggerVolumeProjectMaterial(binding, simulation, artifact.Value().payload);
                        valid.HasError())
                        return valid;
                }
                return Result<void>::Success();
            }

            /** @brief Detached descriptor and binding projections shared by the
             * preparation phases. */
            struct GroupPlan {
                struct ColliderBindingInput {
                    Runtime::EntityRef entity;
                    Runtime::PhysicsColliderSlotId slot;
                    std::size_t shape{};
                    std::size_t body{};
                };

                std::vector<BodyHandle> retiredBodies;
                std::vector<ShapeHandle> retiredShapes;
                std::vector<ConstraintHandle> retiredConstraints;
                std::vector<Runtime::EntityRef> owners;
                std::vector<PhysicsSceneGroupBody> bodies;
                std::vector<PhysicsSceneGroupShape> shapes;
                std::vector<ColliderBindingInput> colliderBindings;
                std::vector<PhysicsConstraintDescriptor> constraints;
                std::vector<std::pair<Runtime::EntityRef, Runtime::PhysicsConstraintSlotId>> constraintBindings;
            };

            /** @brief Removes retired bindings from detached copies only; native
             * retirement is prepared later. */
            static void ProjectRetirement(StructuralCandidate &candidate, GroupPlan &plan,
                                          const std::span<const Runtime::EntityRef> destroyed) {
                const auto retiring = [destroyed](const Runtime::EntityRef entity) {
                    return std::ranges::find(destroyed, entity) != destroyed.end();
                };
                for (const auto &binding : candidate.bindings)
                    if (retiring(binding.entity))
                        plan.retiredBodies.push_back(binding.handle);
                for (const auto &binding : candidate.shapes)
                    if (retiring(binding.entity) || std::ranges::find(plan.retiredBodies, binding.body) != plan.retiredBodies.end())
                        plan.retiredShapes.push_back(binding.handle);
                for (const auto &binding : candidate.constraints)
                    if (retiring(binding.entity))
                        plan.retiredConstraints.push_back(binding.handle);
                std::erase_if(candidate.bindings, [&retiring](const auto &binding) {
                    return retiring(binding.entity);
                });
                std::erase_if(candidate.shapes, [&retiring, &plan](const auto &binding) {
                    return retiring(binding.entity) || std::ranges::find(plan.retiredBodies, binding.body) != plan.retiredBodies.end();
                });
                std::erase_if(candidate.authoredBodies, [&plan](const auto &binding) {
                    return std::ranges::find(plan.retiredBodies, binding.handle) != plan.retiredBodies.end();
                });
                std::erase_if(candidate.authoredShapes, [&plan](const auto &binding) {
                    return std::ranges::find(plan.retiredShapes, binding.handle) != plan.retiredShapes.end();
                });
            }

            /** @brief Converts the typed authored body policy and candidate hierarchy
             * into a native-neutral descriptor. */
            static Result<void> PrepareBodyPolicy(PhysicsSceneGroupBody &body, const Runtime::RuntimeEntityView &entity,
                                                  const Runtime::RuntimeSceneView &active,
                                                  const std::span<const Runtime::RuntimeEntityView> created) {
                const auto &component = *entity.components->rigidBody;
                auto transform = WorldTransform(entity, active, created);
                if (transform.HasError())
                    return Result<void>::Failure(transform.ErrorValue());
                auto pose = ToBodyPhysicsPose(transform.Value());
                if (pose.HasError())
                    return Result<void>::Failure(pose.ErrorValue());
                body.descriptor.body.pose = pose.Value();
                body.descriptor.body.motion = static_cast<PhysicsMotionType>(component.motion);
                body.descriptor.body.mass = std::visit([]<typename T>(const T &mass) -> PhysicsMassPolicy {
                    if constexpr (std::is_same_v<T, Runtime::AuthoredPhysicsNoMass>)
                        return PhysicsNoMass{};
                    else if constexpr (std::is_same_v<T, Runtime::AuthoredPhysicsMass>)
                        return PhysicsMass{mass.kilograms};
                    else
                        return PhysicsDensity{mass.kilogramsPerCubicMeter};
                }, component.mass);
                body.descriptor.body.linearVelocity = component.initialLinearVelocity;
                body.descriptor.body.angularVelocity = component.initialAngularVelocity;
                body.descriptor.body.motionSafety.linearDampingPerSecond = component.linearDampingPerSecond;
                body.descriptor.body.motionSafety.angularDampingPerSecond = component.angularDampingPerSecond;
                body.descriptor.body.motionSafety.maximumLinearSpeed = component.maximumLinearSpeed;
                body.descriptor.body.motionSafety.maximumAngularSpeed = component.maximumAngularSpeed;
                return Result<void>::Success();
            }

            /** @brief One native body retains a uniform admitted sensor and
             * collision-profile policy. */
            static Result<void> ValidateColliderBodyPolicy(const PhysicsSceneGroupBody &body, const Runtime::ColliderComponent &collider,
                                                           bool hasChildren) {
                if (hasChildren && body.descriptor.sensor != collider.sensor)
                    return Result<void>::Failure(MakeError(PhysicsErrors::OperationUnsupported));
                if (body.descriptor.collision && body.descriptor.collision->profile != collider.collisionProfile)
                    return Result<void>::Failure(MakeError(PhysicsErrors::OperationUnsupported,
                                                           "The current native group body realization requires one "
                                                           "exact profile for all contributors."));
                return Result<void>::Success();
            }

            /** @brief Validates one collider's immutable resource closure before
             * admitting its shape. */
            static Result<void> PrepareCollider(GroupPlan &plan, PhysicsSceneGroupBody &body,
                                                std::vector<PhysicsSceneGroupShape::Child> &children,
                                                const Runtime::RuntimeEntityView &contributor, const Runtime::ColliderComponent &collider,
                                                const Runtime::RuntimeSceneView &active, const PhysicsSurfaceWorldBinding &surfaces) {
                const bool hasChildren = !children.empty();
                const auto *analytic = std::get_if<Runtime::PhysicsAnalyticCollider>(&collider.source);
                auto physical = ResolveColliderMaterials(contributor, active, collider);
                if (physical.HasError())
                    return Result<void>::Failure(std::move(physical).ErrorValue());
                if (!analytic) {
                    const auto asset = std::get<Runtime::PhysicsShapeAssetReference>(collider.source).asset;
                    if (const auto valid = ValidateAsset(contributor, active, asset, StructuralAssetKind::Shape); valid.HasError())
                        return Result<void>::Failure(valid.ErrorValue());
                    return Result<void>::Failure(MakeError(PhysicsErrors::OperationUnsupported,
                                                           "The exact cooked shape has no qualified CanonicalV1 "
                                                           "realization path; runtime cooking and "
                                                           "fallback are forbidden."));
                }
                auto resolved = ResolvePhysicsPrimitiveShape({.geometry = AnalyticGeometry(*analytic),
                                                              .localPose = {collider.localPose.translation, collider.localPose.rotation},
                                                              .scale = {collider.scale}});
                if (resolved.HasError())
                    return Result<void>::Failure(resolved.ErrorValue());
                if (auto policy = ValidateColliderBodyPolicy(body, collider, hasChildren); policy.HasError())
                    return policy;
                if (!body.descriptor.collision)
                    body.descriptor.collision = PhysicsSceneCollisionBinding{.profile = collider.collisionProfile};
                auto projected = ProjectCollider(collider, surfaces, resolved.Value().localPose, std::move(physical).Value());
                if (projected.HasError())
                    return Result<void>::Failure(std::move(projected).ErrorValue());
                body.descriptor.collision->colliders.push_back(std::move(projected).Value());
                body.descriptor.sensor = collider.sensor;
                plan.colliderBindings.emplace_back(contributor.entity, collider.collider, plan.shapes.size(), plan.bodies.size());
                children.emplace_back(static_cast<std::uint32_t>(plan.shapes.size()), resolved.Value().localPose);
                plan.shapes.emplace_back(resolved.Value().geometry);
                return Result<void>::Success();
            }

            /** @brief Collects only exact body-slot contributors and preserves their
             * authored local poses. */
            static Result<void> PrepareBodyColliders(GroupPlan &plan, PhysicsSceneGroupBody &body, const Runtime::RuntimeEntityView &entity,
                                                     const Runtime::RuntimeSceneView &active,
                                                     const std::span<const Runtime::RuntimeEntityView> created,
                                                     const PhysicsSurfaceWorldBinding &surfaces) {
                std::vector<PhysicsSceneGroupShape::Child> children;
                for (const auto &contributor : created) {
                    for (std::size_t index = 0; index < contributor.components->colliders.size(); ++index) {
                        const auto &collider = contributor.components->colliders[index];
                        if (!collider.enabled)
                            continue;
                        auto target =
                            ResolveTarget(contributor, Runtime::GroupPhysicsReferenceKind::ColliderBody, index, collider.body, active);
                        if (target.HasError())
                            return Result<void>::Failure(target.ErrorValue());
                        if (target.Value() != entity.entity || collider.body.body != entity.components->rigidBody->body)
                            continue;
                        if (const auto ready = PrepareCollider(plan, body, children, contributor, collider, active, surfaces);
                            ready.HasError())
                            return ready;
                    }
                }
                if (children.empty())
                    return Failure<void>("An enabled group body has no collider contributors.");
                // A compound also preserves the local pose of a single collider.
                body.shape = static_cast<std::uint32_t>(plan.shapes.size());
                plan.shapes.emplace_back(std::move(children));
                return Result<void>::Success();
            }

            /** @brief Projects enabled bodies before any detached native allocation. */
            static Result<void> PrepareBodies(GroupPlan &plan, const Runtime::RuntimeSceneView &active,
                                              const std::span<const Runtime::RuntimeEntityView> created,
                                              const PhysicsSurfaceWorldBinding &surfaces) {
                for (const auto &entity : created) {
                    if (!entity.components)
                        return Failure<void>("Missing structural component projection.");
                }
                for (const auto &entity : created) {
                    if (!entity.components->rigidBody || !entity.components->rigidBody->enabled)
                        continue;
                    PhysicsSceneGroupBody body;
                    if (const auto ready = PrepareBodyPolicy(body, entity, active, created); ready.HasError())
                        return ready;
                    if (const auto ready = PrepareBodyColliders(plan, body, entity, active, created, surfaces); ready.HasError())
                        return ready;
                    plan.bodies.push_back(std::move(body));
                    plan.owners.push_back(entity.entity);
                }
                return Result<void>::Success();
            }

            /** @brief Resolves the exact runtime entity/body slot from candidate
             * bindings. */
            static std::optional<BodyHandle> ResolveBody(const StructuralCandidate &candidate, const Runtime::EntityRef entity,
                                                         const Runtime::PhysicsBodySlotId slot) {
                for (const auto &binding : candidate.bindings)
                    if (binding.entity == entity && binding.slot == slot)
                        return binding.handle;
                return std::nullopt;
            }

            /** @brief Resolves a constraint's second endpoint without synthesizing a
             * resident body. */
            static Result<void> ResolveSecondEndpoint(PhysicsConstraintDescriptor &constraint, const Runtime::RuntimeEntityView &entity,
                                                      const Runtime::PhysicsConstraintComponent &component, const std::size_t index,
                                                      const Runtime::RuntimeSceneView &active, const StructuralCandidate &candidate) {
                if (const auto *second = std::get_if<Runtime::PhysicsConstraintBodyEndpoint>(&component.second)) {
                    auto target = ResolveTarget(entity, Runtime::GroupPhysicsReferenceKind::ConstraintSecond, index, second->body, active);
                    if (target.HasError())
                        return Result<void>::Failure(target.ErrorValue());
                    const auto secondHandle = ResolveBody(candidate, target.Value(), second->body.body);
                    if (!secondHandle)
                        return Failure<void>("A group constraint has no exact second body binding.");
                    constraint.second = PhysicsBodyAnchor{*secondHandle, {second->localFrame.translation, second->localFrame.rotation}};
                } else {
                    const auto &frame = std::get<Runtime::PhysicsConstraintWorldEndpoint>(component.second).frame;
                    constraint.second = PhysicsWorldAnchor{{frame.translation, frame.rotation}};
                }
                return Result<void>::Success();
            }

            /** @brief Projects one enabled typed constraint against the prepared body
             * bindings. */
            static Result<PhysicsConstraintDescriptor> PrepareConstraint(const Runtime::RuntimeEntityView &entity, const std::size_t index,
                                                                         const Runtime::RuntimeSceneView &active,
                                                                         const StructuralCandidate &candidate) {
                const auto &component = entity.components->physicsConstraints[index];
                auto first =
                    ResolveTarget(entity, Runtime::GroupPhysicsReferenceKind::ConstraintFirst, index, component.first.body, active);
                if (first.HasError())
                    return Result<PhysicsConstraintDescriptor>::Failure(first.ErrorValue());
                const auto firstHandle = ResolveBody(candidate, first.Value(), component.first.body.body);
                if (!firstHandle)
                    return Failure<PhysicsConstraintDescriptor>("A group constraint has no exact first body binding.");
                PhysicsConstraintDescriptor constraint;
                constraint.first = {*firstHandle, {component.first.localFrame.translation, component.first.localFrame.rotation}};
                if (const auto ready = ResolveSecondEndpoint(constraint, entity, component, index, active, candidate); ready.HasError())
                    return Result<PhysicsConstraintDescriptor>::Failure(ready.ErrorValue());
                constraint.parameters = std::visit([]<typename T>(const T &parameters) -> decltype(constraint.parameters) {
                    if constexpr (std::is_same_v<T, Runtime::PhysicsFixedConstraint>)
                        return PhysicsFixedConstraint{};
                    else
                        return PhysicsDistanceConstraint{parameters.minimumMeters, parameters.maximumMeters};
                }, component.parameters);
                return Result<PhysicsConstraintDescriptor>::Success(std::move(constraint));
            }

            /** @brief Stages constraint descriptors and their publication bindings in
             * occurrence order. */
            static Result<void> PrepareConstraints(StructuralCandidate &candidate, GroupPlan &plan, const Runtime::RuntimeSceneView &active,
                                                   const std::span<const Runtime::RuntimeEntityView> created) {
                for (const auto &entity : created) {
                    for (std::size_t index = 0; index < entity.components->physicsConstraints.size(); ++index) {
                        const auto &component = entity.components->physicsConstraints[index];
                        if (!component.enabled)
                            continue;
                        auto descriptor = PrepareConstraint(entity, index, active, candidate);
                        if (descriptor.HasError())
                            return Result<void>::Failure(descriptor.ErrorValue());
                        plan.constraints.push_back(std::move(descriptor).Value());
                        plan.constraintBindings.emplace_back(entity.entity, component.constraint);
                    }
                }
                if (const auto admitted = candidate.native->PrepareConstraints(plan.constraints); admitted.HasError())
                    return admitted;
                for (std::size_t index = 0; index < plan.constraintBindings.size(); ++index)
                    candidate.constraints.emplace_back(plan.constraintBindings[index].first, plan.constraintBindings[index].second,
                                                       candidate.native->Constraints()[index]);
                return Result<void>::Success();
            }

            /** @brief Incorporates native retirement closure and additions in detached
             * binding tables. */
            static void ProjectNativeBindings(StructuralCandidate &candidate, const GroupPlan &plan,
                                              const std::span<const Runtime::RuntimeEntityView> created) {
                std::erase_if(candidate.constraints, [&candidate](const auto &binding) {
                    const auto handles = candidate.native->RetiredConstraints();
                    return std::ranges::find(handles, binding.handle) != handles.end();
                });
                std::erase_if(candidate.authoredConstraints, [&candidate](const auto &binding) {
                    const auto handles = candidate.native->RetiredConstraints();
                    return std::ranges::find(handles, binding.handle) != handles.end();
                });
                for (const auto &binding : plan.colliderBindings)
                    candidate.shapes.emplace_back(binding.entity, binding.slot, candidate.native->Shapes()[binding.shape],
                                                  candidate.native->Handles()[binding.body]);
                for (std::size_t index = 0; index < plan.owners.size(); ++index) {
                    const auto entity = std::ranges::find(created, plan.owners[index], &Runtime::RuntimeEntityView::entity);
                    candidate.bindings.emplace_back(plan.owners[index], entity->components->rigidBody->body,
                                                    candidate.native->Handles()[index]);
                }
            }

            /** @brief Distinguishes a binding-only candidate from an actual native topology change. */
            static bool NeedsNativeGroup(const GroupPlan &plan, std::span<const Runtime::RuntimeEntityView> created) {
                if (!plan.bodies.empty() || !plan.retiredBodies.empty() || !plan.retiredShapes.empty() || !plan.retiredConstraints.empty())
                    return true;
                return std::ranges::any_of(created, [](const auto &entity) {
                    return std::ranges::any_of(entity.components->physicsConstraints, [](const auto &constraint) {
                        return constraint.enabled;
                    });
                });
            }

            /** @brief Prepares the complete detached owner candidate; publication remains
             * a separate no-fail phase. */
            static Result<std::unique_ptr<Runtime::SceneStructuralCandidate>> PrepareOwned(
                const std::shared_ptr<PhysicsStructuralState> &state, const Runtime::RuntimeSceneView &active,
                const std::span<const Runtime::RuntimeEntityView> created, const std::span<const Runtime::EntityRef> destroyed) {
                auto candidate = std::make_unique<StructuralCandidate>();
                candidate->state = state;
                candidate->scene = active;
                candidate->revision = candidate->state->revision;
                candidate->bindings = candidate->state->bodies;
                candidate->shapes = candidate->state->shapes;
                candidate->constraints = candidate->state->constraints;
                candidate->authoredBodies = candidate->state->authoredBodies;
                candidate->authoredShapes = candidate->state->authoredShapes;
                candidate->authoredConstraints = candidate->state->authoredConstraints;
                if (candidate->revision == std::numeric_limits<std::uint64_t>::max())
                    return Result<std::unique_ptr<Runtime::SceneStructuralCandidate>>::Failure(
                        MakeError(PhysicsErrors::GenerationExhausted));
                GroupPlan plan;
                ProjectRetirement(*candidate, plan, destroyed);
                if (const auto ready = PrepareBodies(plan, active, created, candidate->state->simulation.surfaces); ready.HasError())
                    return Result<std::unique_ptr<Runtime::SceneStructuralCandidate>>::Failure(ready.ErrorValue());
                if (!NeedsNativeGroup(plan, created))
                    return Result<std::unique_ptr<Runtime::SceneStructuralCandidate>>::Success(std::move(candidate));
                auto prepared = candidate->state->world->PrepareSceneGroup(plan.shapes, plan.bodies);
                if (prepared.HasError())
                    return Result<std::unique_ptr<Runtime::SceneStructuralCandidate>>::Failure(prepared.ErrorValue());
                candidate->native = std::move(prepared).Value();
                if (const auto ready =
                        candidate->native->PrepareRetirement(plan.retiredBodies, plan.retiredShapes, plan.retiredConstraints);
                    ready.HasError())
                    return Result<std::unique_ptr<Runtime::SceneStructuralCandidate>>::Failure(ready.ErrorValue());
                ProjectNativeBindings(*candidate, plan, created);
                if (const auto ready = PrepareConstraints(*candidate, plan, active, created); ready.HasError())
                    return Result<std::unique_ptr<Runtime::SceneStructuralCandidate>>::Failure(ready.ErrorValue());
                return Result<std::unique_ptr<Runtime::SceneStructuralCandidate>>::Success(std::move(candidate));
            }

            std::shared_ptr<PhysicsStructuralRegistration> registration_;
        };
    }  // namespace

    /** @copydoc MaterializePendingPhysicsGroups */
    Result<void> MaterializePendingPhysicsGroups(const std::shared_ptr<PhysicsStructuralState> &state,
                                                 const Runtime::RuntimeSceneView scene) {
        std::vector<Runtime::RuntimeEntityView> groups;
        for (std::size_t slot = 0; slot < scene.SlotCount(); ++slot)
            if (const auto entity = scene.EntityAt(slot); entity && !entity->authoredObject)
                groups.push_back(*entity);
        if (groups.empty())
            return Result<void>::Success();
        auto prepared = StructuralParticipant::PreparePending(state, scene, groups);
        if (prepared.HasError())
            return Result<void>::Failure(prepared.ErrorValue());
        if (const auto valid = prepared.Value()->ValidatePublication(); valid.HasError())
            return valid;
        prepared.Value()->Publish();
        return Result<void>::Success();
    }

    /** @copydoc MakePhysicsStructuralParticipant */
    std::unique_ptr<Runtime::SceneStructuralParticipant> MakePhysicsStructuralParticipant(
        std::shared_ptr<PhysicsStructuralRegistration> registration) {
        return std::make_unique<StructuralParticipant>(std::move(registration));
    }
}  // namespace Horo::Physics::Detail
