#include "Horo/Physics/PhysicsSceneActivation.h"

#include "CharacterScenePlacement.h"
#include "Horo/Physics/CharacterWorld.h"
#include "Horo/Physics/PhysicsCollisionSchema.h"
#include "Horo/Physics/PhysicsErrors.h"
#include "Horo/Physics/PhysicsMaterialAsset.h"
#include "Horo/Runtime/Scene/RuntimeSceneDefinition.h"
#include "PhysicsSceneActivationInternal.h"

#include <algorithm>
#include <array>
#include <format>
#include <memory>
#include <ranges>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace Horo::Physics::Detail {
    /** @copydoc AddActivationContext */
    Error AddActivationContext(Error error, const std::string_view stage, const Runtime::SceneObjectId object,
                               const std::uint64_t component, const std::optional<Assets::AssetId> asset) {
        const std::string assetText = asset.has_value() ? asset->ToString() : std::string{"<none>"};
        error.message = std::format("Physics scene activation {} failed for object {} component {} asset {}: {}", stage, object.value,
                                    component, assetText, error.message);
        error.diagnostics.emplace_back(DiagnosticCode{"physics.scene_activation.context"}, DiagnosticSeverity::Note,
                                       std::format("{} object {} component {} asset {}.", stage, object.value, component, assetText),
                                       SourceLocation{assetText, 0, 0});
        return error;
    }

    namespace {
        /** @brief Converts one planned constraint into the backend-neutral runtime descriptor. */
        [[nodiscard]] PhysicsConstraintDescriptor ToRuntimeConstraint(const PlannedConstraint &planned,
                                                                      const std::vector<BodyHandle> &handles) {
            PhysicsConstraintDescriptor result;
            result.first = {handles[planned.firstBody],
                            {planned.authored.first.localFrame.translation, planned.authored.first.localFrame.rotation}};
            if (planned.secondBody.has_value()) {
                const auto &body = std::get<Runtime::PhysicsConstraintBodyEndpoint>(planned.authored.second);
                result.second = PhysicsBodyAnchor{handles[*planned.secondBody], {body.localFrame.translation, body.localFrame.rotation}};
            } else {
                const auto &world = std::get<Runtime::PhysicsConstraintWorldEndpoint>(planned.authored.second);
                result.second = PhysicsWorldAnchor{{world.frame.translation, world.frame.rotation}};
            }
            using RuntimeParameters = decltype(result.parameters);
            result.parameters = std::visit([]<typename Parameter>(const Parameter &parameter) {
                using ParameterType = std::decay_t<Parameter>;
                if constexpr (std::is_same_v<ParameterType, Runtime::PhysicsFixedConstraint>)
                    return RuntimeParameters{PhysicsFixedConstraint{}};
                else
                    return RuntimeParameters{PhysicsDistanceConstraint{parameter.minimumMeters, parameter.maximumMeters}};
            }, planned.authored.parameters);
            return result;
        }

        /** @brief Stages all planned bodies and their immutable shape bindings in one detached world. */
        [[nodiscard]] Result<void> StageSceneBodies(const PhysicsWorld &physics, const PhysicsScenePlan &plan,
                                                    std::vector<PhysicsSceneBodyBinding> &bodyBindings,
                                                    std::vector<PhysicsSceneShapeBinding> &shapeBindings,
                                                    std::vector<BodyHandle> &bodyHandles) {
            bodyBindings.reserve(plan.bodies.size());
            std::size_t shapeCount{};
            for (const PlannedBody &body : plan.bodies)
                shapeCount += body.colliders.size();
            shapeBindings.reserve(shapeCount);
            bodyHandles.reserve(plan.bodies.size());
            for (const PlannedBody &body : plan.bodies) {
                const std::size_t firstShapeBinding = shapeBindings.size();
                std::vector<PhysicsSceneShapeInstance> instances;
                instances.reserve(body.colliders.size());
                for (const PlannedCollider &collider : body.colliders) {
                    const Result<ShapeHandle> shape = physics.CreateSceneShape(collider.geometry);
                    if (shape.HasError())
                        return Result<void>::Failure(
                            AddActivationContext(shape.ErrorValue(), "shape", collider.object, collider.component.value, std::nullopt));
                    instances.emplace_back(shape.Value(), collider.localPose);
                    shapeBindings.emplace_back(collider.object, collider.collider, shape.Value());
                }
                ShapeHandle bodyShape = instances.front().shape;
                if (instances.size() > 1) {
                    const Result<ShapeHandle> compound = physics.CreateSceneCompoundShape(instances);
                    if (compound.HasError())
                        return Result<void>::Failure(
                            AddActivationContext(compound.ErrorValue(), "compound", body.object, body.component.value, std::nullopt));
                    bodyShape = compound.Value();
                }
                const PhysicsBodyDescriptor descriptor{.shape = bodyShape,
                                                       .pose = body.pose,
                                                       .motion = body.authored.motion,
                                                       .mass = body.authored.mass,
                                                       .linearVelocity = body.authored.initialLinearVelocity,
                                                       .angularVelocity = body.authored.initialAngularVelocity,
                                                       .motionSafety = body.authored.motionSafety,
                                                       .continuousCollision = body.authored.continuousCollision};
                PhysicsSceneCollisionBinding collision{.profile = body.colliders.front().profile};
                collision.colliders.reserve(body.colliders.size());
                for (const PlannedCollider &collider : body.colliders)
                    collision.colliders.push_back({.localPose = collider.localPose,
                                                   .materials = collider.materials,
                                                   .surface = collider.surface,
                                                   .collider = collider.collider.value});
                const Result<BodyHandle> nativeBody = physics.CreateSceneBody(
                    {.body = descriptor, .sensor = body.sensor, .sceneEntity = body.object.value, .collision = std::move(collision)});
                if (nativeBody.HasError())
                    return Result<void>::Failure(
                        AddActivationContext(nativeBody.ErrorValue(), "body", body.object, body.component.value, std::nullopt));
                bodyHandles.emplace_back(nativeBody.Value());
                bodyBindings.emplace_back(body.object, body.slot, nativeBody.Value());
                for (std::size_t index = firstShapeBinding; index < shapeBindings.size(); ++index)
                    shapeBindings[index].body = nativeBody.Value();
            }
            return Result<void>::Success();
        }

        /** @brief Stages all planned constraints after their body handles have been assigned. */
        [[nodiscard]] Result<void> StageSceneConstraints(const PhysicsWorld &physics, const PhysicsScenePlan &plan,
                                                         const std::vector<BodyHandle> &bodyHandles,
                                                         std::vector<PhysicsSceneConstraintBinding> &constraintBindings) {
            constraintBindings.reserve(plan.constraints.size());
            for (const PlannedConstraint &constraint : plan.constraints) {
                const PhysicsConstraintDescriptor descriptor = ToRuntimeConstraint(constraint, bodyHandles);
                const Result<ConstraintHandle> nativeConstraint = physics.CreateSceneConstraint(descriptor);
                if (nativeConstraint.HasError())
                    return Result<void>::Failure(AddActivationContext(nativeConstraint.ErrorValue(), "constraint", constraint.object,
                                                                      constraint.component.value, std::nullopt));
                constraintBindings.emplace_back(constraint.object, constraint.slot, nativeConstraint.Value());
            }
            return Result<void>::Success();
        }
    }  // namespace

    namespace {
        /** @brief Creates and spawns exact prepared controllers through the real Physics overlap adapter before any simulation tick. */
        [[nodiscard]] Result<void> StageSceneCharacters(StagedPhysicsScene &staged, const PhysicsScenePlan &plan) {
            if (plan.characters.empty())
                return Result<void>::Success();
            auto &physics = *staged.physics;
            auto &character = *staged.character;
            const auto &owner = character.Descriptor();
            if (auto bound = Character::Detail::CharacterScenePlacement::BindInitialQueries(physics, character,
                                                                                            plan.characters.front().owner.runtime);
                bound.HasError())
                return bound;
            Character::CharacterPhysicsQueryAdapter adapter{physics};
            const auto query = adapter.Context({owner.sceneGeneration, owner.identity, owner.physicsWorld, owner.collisionFilterGeneration,
                                                owner.originGeneration, 0, owner.physicsSnapshotRevision});
            staged.characterBindings.reserve(plan.characters.size());
            staged.placements.reserve(plan.characters.size());
            for (const auto &planned : plan.characters) {
                auto descriptor = planned.descriptor;
                descriptor.characterWorld = owner.identity;
                descriptor.physicsWorld = owner.physicsWorld;
                if (planned.excludedBody) {
                    const auto found = std::ranges::find_if(staged.bodyBindings, [&](const auto &body) {
                        return body.object == planned.excludedBody->object && body.body == planned.excludedBody->body;
                    });
                    if (found == staged.bodyBindings.end())
                        return Result<void>::Failure(
                            AddActivationContext(MakeError(PhysicsErrors::DescriptorInvalid,
                                                           "Character excluded body is not an enabled staged body."),
                                                 "character selector", planned.object, planned.component.value, std::nullopt));
                    descriptor.selectors.excludedBody = found->handle;
                }
                auto handle = character.CreateController(descriptor);
                if (handle.HasError())
                    return Result<void>::Failure(AddActivationContext(handle.ErrorValue(), "character create", planned.object,
                                                                      planned.component.value, descriptor.defaultMaterial.asset));
                if (auto spawned = Character::Detail::CharacterScenePlacement::Spawn(character, handle.Value(), query, planned.heading);
                    spawned.HasError())
                    return Result<void>::Failure(AddActivationContext(spawned.ErrorValue(), "character spawn", planned.object,
                                                                      planned.component.value, descriptor.defaultMaterial.asset));
                auto transform = character.ControllerTransform(handle.Value());
                if (transform.HasError())
                    return Result<void>::Failure(transform.ErrorValue());
                staged.characterBindings.emplace_back(planned.object, planned.component, handle.Value(), planned.owner);
                staged.placements.emplace_back(planned.owner, transform.Value().position, transform.Value().heading);
            }
            return Result<void>::Success();
        }
    }  // namespace

    /** @copydoc StagePhysicsScene */
    Result<StagedPhysicsScene> StagePhysicsScene(std::unique_ptr<PhysicsWorld> physics,
                                                 std::unique_ptr<Character::CharacterWorld> character, const PhysicsWorldId identity,
                                                 const PhysicsScenePlan &plan) {
        StagedPhysicsScene staged{.physics = std::move(physics), .character = std::move(character)};
        const auto abort = [&](Error error) {
            if (staged.character)
                staged.character->Shutdown();
            if (staged.physics)
                staged.physics->Shutdown();
            return Result<StagedPhysicsScene>::Failure(std::move(error));
        };
        if (const Result<void> activated = staged.physics->Activate(identity); activated.HasError())
            return abort(activated.ErrorValue());

        std::vector<BodyHandle> bodyHandles;
        if (const Result<void> bodies = StageSceneBodies(*staged.physics, plan, staged.bodyBindings, staged.shapeBindings, bodyHandles);
            bodies.HasError())
            return abort(bodies.ErrorValue());
        if (const Result<void> constraints = StageSceneConstraints(*staged.physics, plan, bodyHandles, staged.constraintBindings);
            constraints.HasError())
            return abort(constraints.ErrorValue());
        if (auto characters = StageSceneCharacters(staged, plan); characters.HasError())
            return abort(characters.ErrorValue());
        if (const Result<void> activated = staged.character->Activate(); activated.HasError())
            return abort(activated.ErrorValue());
        return Result<StagedPhysicsScene>::Success(std::move(staged));
    }

    namespace {
        /** @brief Prepares the paired native and character worlds under one captured generation. */
        Result<StagedPhysicsScene> PrepareWorldResources(PhysicsRuntime &runtime, const PhysicsSceneActivationSettings &settings,
                                                         const Runtime::RuntimeSceneView &scene,
                                                         const PhysicsSceneActivationEvidence evidence, const PhysicsWorldId identity,
                                                         const PhysicsScenePlan &plan) {
            auto physics = runtime.PrepareWorld(settings.physics, settings.simulation);
            if (physics.HasError())
                return Result<StagedPhysicsScene>::Failure(physics.ErrorValue());
            auto character = Character::CharacterWorld::Prepare({scene.RuntimeId().value, identity, evidence.collisionFilterGeneration,
                                                                 evidence.originGeneration},
                                                                settings.character, settings.simulation.surfaces);
            if (character.HasError())
                return Result<StagedPhysicsScene>::Failure(character.ErrorValue());
            return StagePhysicsScene(std::move(physics).Value(), std::move(character).Value(), identity, plan);
        }

        /** @brief Captures exact authored-to-runtime bindings while both worlds remain detached. */
        Result<std::shared_ptr<PhysicsStructuralState>> PrepareStructuralState(StagedPhysicsScene &resources,
                                                                               const Runtime::RuntimeSceneView &scene,
                                                                               const PhysicsSceneActivationAuthority &authority,
                                                                               const PhysicsSceneActivationEvidence evidence,
                                                                               const PhysicsWorldSimulationBinding &simulation) {
            auto structural = std::make_shared<PhysicsStructuralState>();
            structural->world = resources.physics.get();
            structural->simulation = simulation;
            structural->scene = scene.RuntimeId();
            structural->authority = &authority;
            structural->evidence = evidence;
            structural->bodies.reserve(resources.bodyBindings.size());
            for (const auto &binding : resources.bodyBindings) {
                const auto entity = scene.Find(binding.object);
                if (!entity)
                    return Result<std::shared_ptr<PhysicsStructuralState>>::Failure(MakeError(PhysicsErrors::HandleStale));
                structural->bodies.emplace_back(*entity, binding.body, binding.handle);
            }
            structural->shapes.reserve(resources.shapeBindings.size());
            for (const auto &binding : resources.shapeBindings) {
                const auto entity = scene.Find(binding.object);
                if (!entity)
                    return Result<std::shared_ptr<PhysicsStructuralState>>::Failure(MakeError(PhysicsErrors::HandleStale));
                structural->shapes.emplace_back(*entity, binding.collider, binding.handle, binding.body);
            }
            structural->constraints.reserve(resources.constraintBindings.size());
            for (const auto &binding : resources.constraintBindings) {
                const auto entity = scene.Find(binding.object);
                if (!entity)
                    return Result<std::shared_ptr<PhysicsStructuralState>>::Failure(MakeError(PhysicsErrors::HandleStale));
                structural->constraints.emplace_back(*entity, binding.constraint, binding.handle);
            }
            structural->authoredBodies = std::move(resources.bodyBindings);
            structural->authoredShapes = std::move(resources.shapeBindings);
            structural->authoredConstraints = std::move(resources.constraintBindings);
            if (const auto groups = MaterializePendingPhysicsGroups(structural, scene); groups.HasError())
                return Result<std::shared_ptr<PhysicsStructuralState>>::Failure(groups.ErrorValue());
            return Result<std::shared_ptr<PhysicsStructuralState>>::Success(std::move(structural));
        }
    }  // namespace

}  // namespace Horo::Physics::Detail

namespace Horo::Physics::Detail {
    /** @copydoc ValidateTriggerVolumeProjectMaterial */
    Result<void> ValidateTriggerVolumeProjectMaterial(const Runtime::TriggerVolumeProjectBinding &binding,
                                                      const PhysicsWorldSimulationBinding &simulation,
                                                      const std::span<const std::uint8_t> material) {
        if (!simulation.schema || simulation.generation == 0 ||
            simulation.schema->SemanticFingerprint() != binding.collisionSchemaFingerprint)
            return Result<void>::Failure(MakeError(PhysicsErrors::QuerySnapshotStale,
                                                   "Trigger migration requires the exact captured project collision "
                                                   "schema; recook or recapture the scene."));
        if (const auto profile = simulation.schema->ResolveStaticSensorProfile(binding.profile); profile.HasError())
            return Result<void>::Failure(profile.ErrorValue());
        if (material.empty() || ComputeSha256(std::as_bytes(material)) != binding.materialPayloadDigest)
            return Result<void>::Failure(MakeError(PhysicsErrors::MaterialDescriptorInvalid,
                                                   "Trigger material payload differs from its captured project snapshot."));
        const auto decoded = DecodePhysicsMaterialAsset(std::as_bytes(material));
        if (decoded.HasError())
            return Result<void>::Failure(decoded.ErrorValue());
        if (decoded.Value().Id().Asset() != binding.material.id || decoded.Value().SourceRevision() != binding.materialSourceRevision)
            return Result<void>::Failure(
                MakeError(PhysicsErrors::MaterialDescriptorInvalid,
                          "Trigger material snapshot identity or authored revision differs from its captured proof."));
        return Result<void>::Success();
    }
}  // namespace Horo::Physics::Detail

namespace Horo::Physics {
    /** @copydoc PhysicsSceneActivationParticipant::PhysicsSceneActivationParticipant */
    PhysicsSceneActivationParticipant::PhysicsSceneActivationParticipant(PhysicsRuntime &runtime,
                                                                         PhysicsSceneActivationAuthority &authority,
                                                                         PhysicsSceneActivationSettings settings) noexcept
        : runtime_(&runtime), authority_(&authority), settings_(std::move(settings)) {}

    /** @copydoc PhysicsSceneActivationParticipant::MakeStructuralParticipant */
    std::unique_ptr<Runtime::SceneStructuralParticipant> PhysicsSceneActivationParticipant::MakeStructuralParticipant() {
        if (!structuralRegistration_)
            structuralRegistration_ = std::make_shared<Detail::PhysicsStructuralRegistration>();
        return Detail::MakePhysicsStructuralParticipant(structuralRegistration_);
    }

    namespace {
        /** @brief Checks portable migration constraints against installed project semantics and real pinned asset bytes. */
        Result<void> ValidateTriggerVolumeEvidence(const Runtime::RuntimeSceneDefinition &definition,
                                                   const Runtime::RuntimeSceneView &scene, const PhysicsSceneActivationSettings &settings) {
            for (const auto &evidence : definition.TriggerVolumeEvidence()) {
                const auto &binding = evidence.binding;
                const auto material = scene.FindAsset(binding.material.id);
                if (!material || material->type == nullptr || *material->type != binding.material.expectedType)
                    return Result<void>::Failure(MakeError(PhysicsErrors::MaterialDescriptorInvalid,
                                                           "Trigger migration requires its declared real project material payload."));
                if (const auto valid = Detail::ValidateTriggerVolumeProjectMaterial(binding, settings.simulation, material->bytes);
                    valid.HasError())
                    return valid;
            }
            return Result<void>::Success();
        }

        /** @brief Validates capabilities and complete durable project bindings before issuing native world identity. */
        Result<Detail::PhysicsScenePlan> BuildAdmittedPlan(const PhysicsRuntime &runtime, const Runtime::RuntimeSceneDefinition &definition,
                                                           const Runtime::RuntimeSceneView &scene,
                                                           const PhysicsSceneActivationSettings &settings) {
            if (const Result<void> capabilities = Detail::RequirePhysicsSceneCapabilities(runtime, definition); capabilities.HasError())
                return Result<Detail::PhysicsScenePlan>::Failure(capabilities.ErrorValue());
            if (const auto evidence = ValidateTriggerVolumeEvidence(definition, scene, settings); evidence.HasError())
                return Result<Detail::PhysicsScenePlan>::Failure(evidence.ErrorValue());
            Result<Detail::PhysicsScenePlan> builtPlan = Detail::BuildPhysicsScenePlan(definition, scene, settings.simulation.surfaces);
            if (builtPlan.HasError())
                return Result<Detail::PhysicsScenePlan>::Failure(builtPlan.ErrorValue());
            Detail::PhysicsScenePlan plan = std::move(builtPlan).Value();
            if (auto bindings = Detail::ValidateCharacterProjectBindings(plan.characters, settings.simulation); bindings.HasError())
                return Result<Detail::PhysicsScenePlan>::Failure(bindings.ErrorValue());
            return Result<Detail::PhysicsScenePlan>::Success(std::move(plan));
        }

    }  // namespace

    /** @copydoc PhysicsSceneActivationParticipant::Prepare */
    Result<std::unique_ptr<Runtime::SceneActivationCandidate>> PhysicsSceneActivationParticipant::Prepare(
        const Runtime::RuntimeSceneDefinition &definition, const Runtime::RuntimeSceneView &scene) {
        if (const std::array valid{runtime_->State() == PhysicsRuntimeState::Ready, scene.IsCurrent(), scene.RuntimeId().IsValid()};
            !std::ranges::all_of(valid, std::identity{}))
            return Result<std::unique_ptr<Runtime::SceneActivationCandidate>>::Failure(MakeError(PhysicsErrors::WorldInvalid));
        if (const std::array matches{definition.Id() == scene.DefinitionId(), definition.Revision() == scene.DefinitionRevision()};
            !std::ranges::all_of(matches, std::identity{}))
            return Result<std::unique_ptr<Runtime::SceneActivationCandidate>>::Failure(
                MakeError(PhysicsErrors::QuerySnapshotStale, "The Physics definition does not match the resolved scene generation."));

        try {
            auto builtPlan = BuildAdmittedPlan(*runtime_, definition, scene, settings_);
            if (builtPlan.HasError())
                return Result<std::unique_ptr<Runtime::SceneActivationCandidate>>::Failure(builtPlan.ErrorValue());
            Detail::PhysicsScenePlan plan = std::move(builtPlan).Value();
            const PhysicsSceneActivationEvidence evidence = authority_->Capture();
            // Even an initially empty solver installs the project schema for queries and later structural additions.
            if (runtime_->Mode() == PhysicsRuntimeMode::Canonical && settings_.simulation.schema &&
                settings_.simulation.generation != evidence.collisionFilterGeneration)
                return Result<std::unique_ptr<Runtime::SceneActivationCandidate>>::Failure(
                    MakeError(PhysicsErrors::QuerySnapshotStale,
                              "Captured collision schema generation does not match the activation authority."));
            const Result<PhysicsWorldId> identity = runtime_->IssueWorldIdentity();
            if (identity.HasError())
                return Result<std::unique_ptr<Runtime::SceneActivationCandidate>>::Failure(identity.ErrorValue());
            auto staged = Detail::PrepareWorldResources(*runtime_, settings_, scene, evidence, identity.Value(), plan);
            if (staged.HasError())
                return Result<std::unique_ptr<Runtime::SceneActivationCandidate>>::Failure(staged.ErrorValue());
            Detail::StagedPhysicsScene resources = std::move(staged).Value();
            std::shared_ptr<Detail::PhysicsStructuralState> structural;
            if (structuralRegistration_) {
                auto preparedState = Detail::PrepareStructuralState(resources, scene, *authority_, evidence, settings_.simulation);
                if (preparedState.HasError())
                    return Result<std::unique_ptr<Runtime::SceneActivationCandidate>>::Failure(preparedState.ErrorValue());
                structural = std::move(preparedState).Value();
            }
            auto candidate = PhysicsSceneActivationCandidate::Create({.physics = std::move(resources.physics),
                                                                      .character = std::move(resources.character),
                                                                      .runtime = runtime_,
                                                                      .authority = authority_,
                                                                      .evidence = evidence,
                                                                      .bodyBindings = std::move(resources.bodyBindings),
                                                                      .shapeBindings = std::move(resources.shapeBindings),
                                                                      .constraintBindings = std::move(resources.constraintBindings),
                                                                      .characterBindings = std::move(resources.characterBindings),
                                                                      .placements = std::move(resources.placements),
                                                                      .structuralRegistration = structuralRegistration_,
                                                                      .structuralState = std::move(structural)});
            return Result<std::unique_ptr<Runtime::SceneActivationCandidate>>::Success(std::move(candidate));
        } catch (const std::bad_alloc &) {
            return Result<std::unique_ptr<Runtime::SceneActivationCandidate>>::Failure(
                MakeError(PhysicsErrors::CapacityExceeded, "Unable to retain the complete Physics scene activation plan."));
        }
    }
}  // namespace Horo::Physics
