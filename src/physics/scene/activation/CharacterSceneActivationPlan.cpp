#include "../../PhysicsSceneActivationInternal.h"
#include "../../character/query/CharacterSurfaceInternal.h"
#include "Horo/Physics/PhysicsCollisionSchema.h"
#include "Horo/Physics/PhysicsErrors.h"
#include "Horo/Physics/PhysicsMaterialAsset.h"
#include "Horo/Runtime/Scene/RuntimeSceneDefinition.h"

#include <algorithm>
#include <array>
#include <optional>
#include <ranges>
#include <vector>

namespace Horo::Physics::Detail {
    namespace {
        /** @brief Requires an exact declared material lease before decoding its immutable canonical payload. */
        [[nodiscard]] Result<Runtime::RuntimeSceneAssetView> ResolveCharacterAsset(const Runtime::RuntimeSceneDefinition &definition,
                                                                                   const Runtime::RuntimeSceneView &scene,
                                                                                   Assets::AssetId material) {
            const auto dependency = std::ranges::find(definition.AssetDependencies(), material, &Runtime::SceneAssetDependency::id);
            const auto resolved = scene.FindAsset(material);
            if (dependency == definition.AssetDependencies().end() || !resolved || !resolved->type ||
                *resolved->type != dependency->expectedType)
                return Result<Runtime::RuntimeSceneAssetView>::Failure(
                    MakeError(PhysicsErrors::MaterialDescriptorInvalid,
                              "Character material is not retained by the exact candidate Scene dependency closure."));
            return Result<Runtime::RuntimeSceneAssetView>::Success(*resolved);
        }

        /** @brief Counts enabled Scene controllers and rejects native descendants that would retain pre-recovery poses. */
        [[nodiscard]] Result<std::size_t> CountCharacterRoots(const Runtime::RuntimeSceneView &scene) {
            std::size_t roots{};
            for (std::size_t index = 0; index < scene.SlotCount(); ++index) {
                const auto entity = scene.EntityAt(index);
                if (!entity)
                    continue;
                const auto &components = *entity->components;
                const bool character = components.characterController && components.characterController->enabled;
                if (character)
                    ++roots;
                const bool native = (components.rigidBody && components.rigidBody->enabled) ||
                                    std::ranges::any_of(components.colliders, [](const auto &collider) {
                    return collider.enabled;
                });
                if (!character && !native)
                    continue;
                auto ancestor = entity;
                std::size_t depth{};
                while (ancestor) {
                    if (const auto &controller = ancestor->components->characterController;
                        controller && controller->enabled && (native || ancestor->entity != entity->entity))
                        return Result<std::size_t>::Failure(
                            AddActivationContext(MakeError(PhysicsErrors::OperationUnsupported,
                                                           "Enabled native contributors and nested controllers below a Character root "
                                                           "require unsupported dependent restaging."),
                                                 "character topology", ancestor->authoredObject.value_or(Runtime::SceneObjectId{}),
                                                 controller->id.value, std::nullopt));
                    if (!ancestor->parent)
                        break;
                    auto parent = scene.Get(*ancestor->parent);
                    if (parent.HasError())
                        return Result<std::size_t>::Failure(
                            MakeError(PhysicsErrors::DescriptorInvalid, "Character parent hierarchy is invalid."));
                    ++depth;
                    if (depth > scene.SlotCount())
                        return Result<std::size_t>::Failure(
                            MakeError(PhysicsErrors::DescriptorInvalid, "Character parent hierarchy is invalid."));
                    ancestor = parent.Value();
                }
            }
            return Result<std::size_t>::Success(roots);
        }

        /** @brief Resolves canonical immutable material bytes and uses their actual source revision as captured evidence. */
        [[nodiscard]] Result<PhysicsQueryMaterial> CharacterMaterial(const Runtime::RuntimeSceneDefinition &definition,
                                                                     const Runtime::RuntimeSceneView &scene, Runtime::SceneObjectId object,
                                                                     const Runtime::CharacterControllerComponent &component) {
            const auto &binding = *component.collision.defaultMaterial;
            auto resolved = ResolveCharacterAsset(definition, scene, binding.material);
            if (resolved.HasError())
                return Result<PhysicsQueryMaterial>::Failure(resolved.ErrorValue());
            if (!resolved.Value().type || resolved.Value().type->Value() != PhysicsMaterialAssetTypeName ||
                resolved.Value().bytes.size() != PhysicsMaterialPayloadSize)
                return Result<PhysicsQueryMaterial>::Failure(
                    AddActivationContext(MakeError(PhysicsErrors::MaterialDescriptorInvalid,
                                                   "Character material requires the canonical physical-material asset payload."),
                                         "character material", object, component.id.value, binding.material));
            std::array<std::byte, PhysicsMaterialPayloadSize> bytes{};
            for (std::size_t index = 0; index < bytes.size(); ++index)
                bytes[index] = static_cast<std::byte>(resolved.Value().bytes[index]);
            auto material = DecodePhysicsMaterialAsset(bytes);
            if (material.HasError())
                return Result<PhysicsQueryMaterial>::Failure(material.ErrorValue());
            if (material.Value().Id().Asset() != binding.material)
                return Result<PhysicsQueryMaterial>::Failure(
                    MakeError(PhysicsErrors::MaterialDescriptorInvalid, "Character material identity mismatch."));
            return Result<PhysicsQueryMaterial>::Success({binding.material, material.Value().SourceRevision(), binding.slot});
        }

        /** @brief Copies durable values into the existing runtime descriptor, retaining no authoring storage. */
        [[nodiscard]] Character::CharacterControllerDescriptor CharacterDescriptor(const Runtime::CharacterControllerComponent &component,
                                                                                   const Math::Transform &world,
                                                                                   const PhysicsQueryMaterial &material,
                                                                                   std::uint64_t sceneGeneration) {
            const auto &geometry = component.geometry;
            const auto &movement = component.movement;
            Character::CharacterControllerDescriptor result{.sceneGeneration = sceneGeneration,
                                                            .capsule = {geometry.capsule.radiusMeters,
                                                                        geometry.capsule.cylindricalHalfHeightMeters},
                                                            .collisionRootPosition = world.translation,
                                                            .up = geometry.up,
                                                            .gravity = geometry.gravity,
                                                            .collisionProfile = *component.collision.profile,
                                                            .queryChannel = *component.collision.queryChannel,
                                                            .defaultMaterial = material,
                                                            .skinWidthMeters = movement.skinWidthMeters,
                                                            .minimumMoveDistanceMeters = movement.minimumMoveDistanceMeters,
                                                            .maximumStepHeightMeters = movement.maximumStepHeightMeters,
                                                            .maximumSlopeDegrees = movement.maximumSlopeDegrees,
                                                            .preserveHorizontalSpeedOnSlopes = movement.preserveHorizontalSpeed,
                                                            .steepSlopePolicy = movement.steepSlopePolicy,
                                                            .maximumContacts = movement.maximumContacts,
                                                            .selectors = {component.collision.requiredLayer,
                                                                          component.collision.requiredProfile,
                                                                          {}},
                                                            .jumpSpeedMetersPerSecond = movement.jumpSpeedMetersPerSecond,
                                                            .allowDynamicPlatformAttachment = movement.dynamicPlatformSupport,
                                                            .inheritPlatformHeading = movement.inheritPlatformHeading,
                                                            .platformLeaveVelocity = movement.platformLeaveVelocity,
                                                            .defaultSurface = component.collision.defaultSurface};
            if (geometry.crouchedCapsule)
                result.crouchedCapsule =
                    PhysicsCapsuleShape{geometry.crouchedCapsule->radiusMeters, geometry.crouchedCapsule->cylindricalHalfHeightMeters};
            return result;
        }
    }  // namespace

    namespace {
        /** @brief Reject invalid configured semantic defaults before any candidate native world is staged. */
        Result<void> ValidateCharacterSurfaceBindings(std::span<const PlannedCharacter> characters,
                                                      const PhysicsSurfaceWorldBinding &binding) {
            for (const auto &planned : characters) {
                const auto surface = planned.descriptor.defaultSurface ? planned.descriptor.defaultSurface : binding.defaultSurface;
                if (const auto valid = Character::Detail::ValidateCharacterSemanticDefault(binding, surface); valid.HasError())
                    return Result<void>::Failure(AddActivationContext(valid.ErrorValue(), "character semantic binding", planned.object,
                                                                      planned.component.value, std::nullopt));
            }
            return Result<void>::Success();
        }
    }  // namespace

    namespace {
        /** @brief Validate one controller's query route and optional layer/profile selectors with exact source context. */
        Result<void> ValidateCharacterCollisionBinding(const PlannedCharacter &planned, const NormalizedCollisionSchema &schema) {
            const auto &descriptor = planned.descriptor;
            const auto contextual = [&](Error error) {
                return Result<void>::Failure(AddActivationContext(std::move(error), "character project binding", planned.object,
                                                                  planned.component.value, std::nullopt));
            };
            if (auto query = schema.ResolveQuery(descriptor.collisionProfile, descriptor.queryChannel); query.HasError())
                return contextual(query.ErrorValue());
            if (const auto channel =
                    std::ranges::find(schema.QueryChannels(), descriptor.queryChannel, &CollisionQueryChannelDefinition::id);
                channel == schema.QueryChannels().end() || !channel->enabled)
                return contextual(MakeError(PhysicsErrors::DescriptorInvalid, "Character query channel is absent or disabled."));
            if (descriptor.selectors.requiredLayer) {
                const auto layer = std::ranges::find(schema.Layers(), *descriptor.selectors.requiredLayer, &CollisionLayerDefinition::id);
                if (layer == schema.Layers().end() || !layer->enabled)
                    return contextual(MakeError(PhysicsErrors::DescriptorInvalid, "Character required layer is absent or disabled."));
            }
            if (descriptor.selectors.requiredProfile) {
                if (auto profile = schema.ResolveProfile(*descriptor.selectors.requiredProfile); profile.HasError())
                    return contextual(profile.ErrorValue());
            }
            return Result<void>::Success();
        }
    }  // namespace

    /** @copydoc ValidateCharacterProjectBindings */
    Result<void> ValidateCharacterProjectBindings(const std::span<const PlannedCharacter> characters,
                                                  const PhysicsWorldSimulationBinding &simulation) {
        if (characters.empty())
            return Result<void>::Success();
        if (!simulation.schema || simulation.generation == 0)
            return Result<void>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable,
                                                   "Enabled Character requires an explicit captured Project collision schema."));
        if (const auto surfaces = ValidateCharacterSurfaceBindings(characters, simulation.surfaces); surfaces.HasError())
            return surfaces;
        const auto &schema = *simulation.schema;
        for (const auto &planned : characters) {
            if (const auto valid = ValidateCharacterCollisionBinding(planned, schema); valid.HasError())
                return valid;
        }
        return Result<void>::Success();
    }

    /** @brief Plans exact controller occurrences using the same cached hierarchy resolver as rigid bodies. */
    [[nodiscard]] Result<std::vector<PlannedCharacter>> BuildPlannedCharacters(const Runtime::RuntimeSceneDefinition &definition,
                                                                               const Runtime::RuntimeSceneView scene) {
        const auto roots = CountCharacterRoots(scene);
        if (roots.HasError())
            return Result<std::vector<PlannedCharacter>>::Failure(roots.ErrorValue());
        std::vector<PlannedCharacter> result;
        std::vector<std::uint8_t> states(scene.SlotCount());
        std::vector<std::optional<Math::Transform>> cache(scene.SlotCount());
        for (const auto &entity : definition.Entities()) {
            if (!entity.components.characterController || !entity.components.characterController->enabled)
                continue;
            const auto &component = *entity.components.characterController;
            const auto owner = scene.Find(entity.object);
            if (!owner)
                return Result<std::vector<PlannedCharacter>>::Failure(MakeError(PhysicsErrors::HandleStale));
            const auto resolved = scene.Get(*owner);
            if (resolved.HasError() || resolved.Value().components->characterController != component)
                return Result<std::vector<PlannedCharacter>>::Failure(
                    AddActivationContext(MakeError(PhysicsErrors::QuerySnapshotStale,
                                                   "The resolved Character no longer matches the activation definition."),
                                         "character binding", entity.object, component.id.value, std::nullopt));
            auto world = ResolveSceneWorldTransform(scene, owner->entity.index, states, cache);
            if (world.HasError())
                return Result<std::vector<PlannedCharacter>>::Failure(world.ErrorValue());
            auto material = CharacterMaterial(definition, scene, entity.object, component);
            if (material.HasError())
                return Result<std::vector<PlannedCharacter>>::Failure(material.ErrorValue());
            result.emplace_back(entity.object, component.id, *owner,
                                CharacterDescriptor(component, world.Value(), material.Value(), scene.RuntimeId().value),
                                world.Value().rotation, component.collision.excludedBody);
        }
        // A disabled or missing definition entry must not hide a live controller from capability admission.
        if (result.size() != roots.Value())
            return Result<std::vector<PlannedCharacter>>::Failure(
                MakeError(PhysicsErrors::QuerySnapshotStale, "The resolved Scene contains unplanned enabled Character controllers."));
        std::ranges::sort(result, {}, [](const auto &value) {
            return value.object.value;
        });
        return Result<std::vector<PlannedCharacter>>::Success(std::move(result));
    }

}  // namespace Horo::Physics::Detail
