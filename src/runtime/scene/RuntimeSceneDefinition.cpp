#include "Horo/Runtime/Scene/RuntimeSceneDefinition.h"

#include "Horo/Assets/NavMeshAssetType.h"
#include "Horo/Audio/AudioSpatialModel.h"
#include "RuntimeSceneErrors.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>

namespace Horo::Runtime {
    /** @brief Owns authored vectors behind one allocation-free transferable handle. */
    struct RuntimeSceneDefinition::Storage final {
        Storage() = default;
        Storage(const Storage &) = default;
        Storage &operator=(const Storage &) = delete;
        Storage(Storage &&) = delete;
        Storage &operator=(Storage &&) = delete;
        ~Storage() = default;

        std::vector<RuntimeEntityDefinition> entities = std::vector<RuntimeEntityDefinition>(std::size_t{0});
        std::vector<SceneAssetDependency> assetDependencies = std::vector<SceneAssetDependency>(std::size_t{0});
        std::vector<TriggerVolumeMigrationEvidence> triggerVolumeEvidence = std::vector<TriggerVolumeMigrationEvidence>(std::size_t{0});
        std::optional<std::vector<SceneChildDefinitionReference>> childScenes;
    };

    namespace {
        /** @brief Keeps child occurrences and ordinary dependencies consistent regardless of their admission order. */
        [[nodiscard]] bool ConflictsWithChild(const SceneAssetDependency &dependency, const SceneChildDefinitionReference &child) noexcept {
            return dependency.id == child.asset && dependency.expectedType.Value() != "core.scene";
        }

        /** @brief Copies cold authored values before swapping a completed growth allocation.
         * Checked-library element moves can allocate inside noexcept; growth copies instead of relocating them. */
        template <class T> void AppendDetached(std::vector<T> &values, const T &value) {
            if (values.size() < values.capacity()) {
                values.emplace_back(value);
                return;
            }
            const auto maximum = values.max_size();
            if (values.size() == maximum)
                throw std::length_error("Scene authored storage exceeds its maximum size.");
            const auto capacity = values.capacity();
            const auto growth = capacity > maximum - capacity ? maximum : capacity * 2;
            std::vector<T> prepared(std::size_t{0});
            prepared.reserve(std::max(values.size() + 1, growth));
            for (const auto &existing : values)
                prepared.emplace_back(existing);
            prepared.emplace_back(value);
            values.swap(prepared);
        }

        [[nodiscard]] Result<void> Failure(const ErrorCodeDescriptor &code, std::string message) {
            return Result<void>::Failure(MakeError(code, std::move(message)));
        }

        /** @brief Uses the same typed conflict for ordinary and implicit child Scene dependencies. */
        [[nodiscard]] Result<void> DependencyConflict() {
            return Failure(SceneErrors::ConflictingAssetDependency, "Runtime scene requires one asset identity with conflicting types.");
        }

        [[nodiscard]] bool ValidPrimitive(const PrimitiveMeshDescriptor &primitive) noexcept {
            if (primitive.version.value != 1 || primitive.parameters.index() != static_cast<std::size_t>(primitive.type))
                return false;
            return std::visit([]<typename T>(const T &value) {
                if constexpr (std::is_same_v<T, BoxMeshParameters>)
                    return Math::IsFinite(value.size) && value.size.x > 0 && value.size.y > 0 && value.size.z > 0;
                else if constexpr (std::is_same_v<T, SphereMeshParameters>)
                    return std::isfinite(value.radius) && value.radius > 0 && value.slices >= 3 && value.stacks >= 2;
                else if constexpr (std::is_same_v<T, CapsuleMeshParameters>)
                    return std::isfinite(value.radius) && std::isfinite(value.totalHeight) && value.radius > 0 &&
                           value.totalHeight >= value.radius * 2 && value.radialSegments >= 3 && value.hemisphereRings >= 1;
                else if constexpr (std::is_same_v<T, CylinderMeshParameters> || std::is_same_v<T, ConeMeshParameters>)
                    return std::isfinite(value.radius) && std::isfinite(value.height) && value.radius > 0 && value.height > 0 &&
                           value.radialSegments >= 3;
                else
                    return Math::IsFinite(value.size) && value.size.x > 0 && value.size.y > 0;
            }, primitive.parameters);
        }

        /** @brief Validates camera values without adding camera-specific branching to component-set validation. */
        [[nodiscard]] bool ValidCamera(const CameraComponent &camera) noexcept {
            return std::isfinite(camera.verticalFieldOfViewRadians) && std::isfinite(camera.orthographicHeight) &&
                   std::isfinite(camera.nearPlane) && std::isfinite(camera.farPlane) && camera.nearPlane > 0 &&
                   camera.farPlane > camera.nearPlane &&
                   (camera.projection != CameraProjection::Perspective ||
                    (camera.verticalFieldOfViewRadians > 0 && camera.verticalFieldOfViewRadians < Math::Pi)) &&
                   (camera.projection != CameraProjection::Orthographic || camera.orthographicHeight > 0);
        }

        /** @brief Validates light values without adding light-specific branching to component-set validation. */
        [[nodiscard]] bool ValidLight(const LightComponent &light) noexcept {
            return Math::IsFinite(light.color) && std::isfinite(light.intensity) && std::isfinite(light.range) &&
                   std::isfinite(light.innerConeRadians) && std::isfinite(light.outerConeRadians) && light.intensity >= 0 &&
                   light.color.x >= 0 && light.color.y >= 0 && light.color.z >= 0 && light.range >= 0 && light.innerConeRadians >= 0 &&
                   light.outerConeRadians >= light.innerConeRadians && light.outerConeRadians <= Math::Pi;
        }

        /** @brief Validates behavior payloads and enforces unique instance identities. */
        [[nodiscard]] bool ValidBehaviors(const std::span<const Gameplay::BehaviorComponent> behaviors) {
            std::vector<Gameplay::BehaviorInstanceId> behaviorIds(std::size_t{0});
            behaviorIds.reserve(behaviors.size());
            for (const Gameplay::BehaviorComponent &behavior : behaviors) {
                if (Gameplay::ValidateBehaviorComponent(behavior).HasError() ||
                    std::ranges::find(behaviorIds, behavior.instanceId) != behaviorIds.end())
                    return false;
                behaviorIds.push_back(behavior.instanceId);
            }
            return true;
        }

        [[nodiscard]] bool ValidGameplayComponents(const std::span<const Gameplay::SerializedComponent> components) {
            return Gameplay::ValidateSerializedComponents(components).HasValue();
        }

        /** @brief Validates source playback and listener selection values as one audio component contract. */
        [[nodiscard]] bool ValidAudioComponents(const RuntimeComponentSet &components) {
            if (components.audioSource && (Audio::ValidateAudioSoundReference(components.audioSource->sound).HasError() ||
                                           Audio::ValidateAudioSoundPlaybackDefaults(components.audioSource->playback).HasError() ||
                                           Audio::ValidateAudioSceneLifecyclePolicy(components.audioSource->sceneLifecycle).HasError()))
                return false;
            if (components.audioListener && (components.audioListener->view > Audio::MaximumSpatialAudioViews ||
                                             !std::isfinite(components.audioListener->weight) || components.audioListener->weight <= 0))
                return false;
            return true;
        }

        /** @brief Preserves presentation validation order while allowing allocation failures to reach the Scene transaction. */
        [[nodiscard]] bool ValidPresentationPayloads(const RuntimeComponentSet &components) {
            if (components.camera && !ValidCamera(*components.camera))
                return false;
            if (components.light && !ValidLight(*components.light))
                return false;
            if (!ValidAudioComponents(components))
                return false;
            return !components.uiCanvas || Ui::ValidateUiCanvasAssetReference(components.uiCanvas->canvas).HasValue();
        }

        /** @brief Validates the same optional navigation payloads without claiming their Result construction cannot allocate. */
        [[nodiscard]] bool ValidNavigationPayloads(const RuntimeComponentSet &components) {
            return (!components.navigationSurface || ValidateNavigationSurfaceComponent(*components.navigationSurface).HasValue()) &&
                   (!components.navigationRegion || ValidateNavigationRegionComponent(*components.navigationRegion).HasValue()) &&
                   (!components.navigationModifier || ValidateNavigationModifierComponent(*components.navigationModifier).HasValue()) &&
                   (!components.navigationLink || ValidateNavigationLinkComponent(*components.navigationLink).HasValue()) &&
                   (!components.navigationAgent || ValidateNavigationAgentComponent(*components.navigationAgent).HasValue());
        }

        /** @brief Preserves AI and Character payload validation ahead of behavior and serialized component validation. */
        [[nodiscard]] bool ValidAgentPayloads(const RuntimeComponentSet &components) {
            return (!components.aiAgent || AI::ValidateAiAgentComponent(*components.aiAgent).HasValue()) &&
                   (!components.aiController || AI::ValidateAiControllerComponent(*components.aiController).HasValue()) &&
                   (!components.characterController || ValidateCharacterControllerComponent(*components.characterController).HasValue());
        }

        /** @brief Runs the complete canonical component validators; allocation exceptions belong to the owning Scene transaction. */
        [[nodiscard]] bool ValidComponents(const RuntimeComponentSet &components) {
            return ValidPresentationPayloads(components) && ValidNavigationPayloads(components) && ValidAgentPayloads(components) &&
                   ValidBehaviors(components.behaviors) && ValidGameplayComponents(components.gameplayComponents);
        }

        /** @brief Validates navigation identities and cross-component references across the complete scene. */
        [[nodiscard]] Result<void> ValidateNavigationComponents(const std::span<const RuntimeEntityDefinition> entities) {
            std::vector<NavigationSceneComponentView> navigationComponents(std::size_t{0});
            navigationComponents.reserve(entities.size());
            for (const RuntimeEntityDefinition &entity : entities) {
                navigationComponents.push_back(
                    {.surface = entity.components.navigationSurface ? &*entity.components.navigationSurface : nullptr,
                     .region = entity.components.navigationRegion ? &*entity.components.navigationRegion : nullptr,
                     .modifier = entity.components.navigationModifier ? &*entity.components.navigationModifier : nullptr,
                     .link = entity.components.navigationLink ? &*entity.components.navigationLink : nullptr,
                     .agent = entity.components.navigationAgent ? &*entity.components.navigationAgent : nullptr});
            }
            return ValidateNavigationSceneComponentViews(navigationComponents);
        }

        /** @brief Validates one Character's identity and excluded-body reference against the complete immutable definition. */
        [[nodiscard]] Result<void> ValidateCharacterPhysicsReferences(const RuntimeEntityDefinition &entity,
                                                                      const std::span<const RuntimeEntityDefinition> entities) {
            const auto &character = entity.components.characterController;
            if (!character)
                return Result<void>::Success();
            if ((entity.components.rigidBody && entity.components.rigidBody->id == character->id) ||
                std::ranges::any_of(entity.components.colliders,
                                    [&](const auto &value) {
                return value.id == character->id;
            }) ||
                std::ranges::any_of(entity.components.physicsConstraints, [&](const auto &value) {
                return value.id == character->id;
            }))
                return Failure(SceneErrors::InvalidDefinition, "Character and Physics component identities collide on one object.");
            if (character->enabled && character->collision.excludedBody) {
                const auto &reference = *character->collision.excludedBody;
                const auto target = std::ranges::find(entities, reference.object, &RuntimeEntityDefinition::object);
                if (target == entities.end() || !target->components.rigidBody || !target->components.rigidBody->enabled ||
                    target->components.rigidBody->body != reference.body)
                    return Failure(SceneErrors::InvalidDefinition, "Character excluded body reference is absent or disabled.");
            }
            return Result<void>::Success();
        }

        /** @brief Validates Physics identities and explicit body references across the complete scene. */
        [[nodiscard]] Result<void> ValidatePhysicsComponents(const std::span<const RuntimeEntityDefinition> entities) {
            std::vector<PhysicsSceneComponentView> physicsComponents(std::size_t{0});
            physicsComponents.reserve(entities.size());
            for (const RuntimeEntityDefinition &entity : entities) {
                if (auto character = ValidateCharacterPhysicsReferences(entity, entities); character.HasError())
                    return character;
                physicsComponents.push_back({.owner = entity.object,
                                             .rigidBody = entity.components.rigidBody ? &*entity.components.rigidBody : nullptr,
                                             .colliders = entity.components.colliders,
                                             .constraints = entity.components.physicsConstraints});
            }
            return ValidatePhysicsSceneComponentViews(physicsComponents);
        }

        /** @brief Validates AI payloads and stable agent identities across the complete scene. */
        [[nodiscard]] Result<void> ValidateAiComponents(const std::span<const RuntimeEntityDefinition> entities) {
            std::vector<AI::AiSceneComponentView> aiComponents(std::size_t{0});
            aiComponents.reserve(entities.size());
            for (const RuntimeEntityDefinition &entity : entities)
                aiComponents.push_back({.agent = entity.components.aiAgent ? &*entity.components.aiAgent : nullptr,
                                        .controller = entity.components.aiController ? &*entity.components.aiController : nullptr});
            return AI::ValidateAiSceneComponents(aiComponents);
        }

        /** @brief Validates all authored subsystem projections before publishing a definition. */
        [[nodiscard]] Result<void> ValidateAuthoredComponents(const std::span<const RuntimeEntityDefinition> entities) {
            if (Result<void> navigation = ValidateNavigationComponents(entities); navigation.HasError())
                return navigation;
            if (Result<void> ai = ValidateAiComponents(entities); ai.HasError())
                return ai;
            return ValidatePhysicsComponents(entities);
        }

        [[nodiscard]] Result<void> ValidateEntityHierarchy(const std::vector<RuntimeEntityDefinition> &entities) {
#if defined(_MSVC_STL_VERSION) && _ITERATOR_DEBUG_LEVEL != 0
            // Checked hash storage allocates a proxy inside a noexcept constructor.
            std::map<std::uint64_t, std::size_t> indices;
#else
            std::unordered_map<std::uint64_t, std::size_t> indices;
            indices.reserve(entities.size());
#endif
            for (std::size_t index = 0; index < entities.size(); ++index) {
                if (const Result<void> valid = ValidateRuntimeEntityDefinition(entities[index]); valid.HasError())
                    return valid;
                if (!indices.emplace(entities[index].object.value, index).second)
                    return Failure(SceneErrors::DuplicateObject, "Runtime scene contains a duplicate authored object identity.");
            }

            std::vector<std::optional<std::size_t>> parents(entities.size());
            for (std::size_t index = 0; index < entities.size(); ++index) {
                if (!entities[index].parent)
                    continue;
                const auto parent = indices.find(entities[index].parent->value);
                if (parent == indices.end())
                    return Failure(SceneErrors::ParentNotFound, "Runtime scene entity references a missing parent.");
                parents[index] = parent->second;
            }

            enum class Visit : std::uint8_t {
                Unvisited,
                Visiting,
                Complete
            };
            std::vector visits(entities.size(), Visit::Unvisited);
            std::function<bool(std::size_t)> visit = [&](const std::size_t index) {
                using enum Visit;
                if (visits[index] == Complete)
                    return true;
                if (visits[index] == Visiting)
                    return false;
                visits[index] = Visiting;
                if (parents[index].has_value() && !visit(*parents[index]))
                    return false;
                visits[index] = Complete;
                return true;
            };

            for (std::size_t index = 0; index < entities.size(); ++index)
                if (!visit(index))
                    return Failure(SceneErrors::HierarchyCycle, "Runtime scene hierarchy contains a cycle.");
            return Result<void>::Success();
        }

        /** @brief Projects navigation requirements through the one canonical Scene dependency builder. */
        Result<void> RequireNavigationAssets(SceneDefinitionBuilder &builder, std::span<const RuntimeEntityDefinition> entities) {
            const auto navMeshType = Assets::AssetTypeId::Parse(Assets::NavMeshAssetTypeName);
            for (const auto &entity : entities) {
                if (!entity.components.navigationSurface || !entity.components.navigationSurface->enabled)
                    continue;
                const auto required = builder.RequireAsset({entity.components.navigationSurface->definition, navMeshType.Value()});
                if (required.HasError())
                    return required;
            }

            return Result<void>::Success();
        }

        /** @brief Projects the existing explicit Character material requirements without changing disabled semantics. */
        Result<void> RequireCharacterAssets(SceneDefinitionBuilder &builder, std::span<const RuntimeEntityDefinition> entities) {
            const auto materialType = Assets::AssetTypeId::Parse("core.physics_material");
            for (const auto &entity : entities) {
                const auto &character = entity.components.characterController;
                if (!character || !character->enabled || !character->collision.defaultMaterial)
                    continue;
                if (auto required = builder.RequireAsset({character->collision.defaultMaterial->material, materialType.Value()});
                    required.HasError())
                    return required;
            }

            return Result<void>::Success();
        }

        /** @brief Requires each referenced Runtime UI document before the Scene activation transaction starts. */
        Result<void> RequireCanvasAssets(SceneDefinitionBuilder &builder, std::span<const RuntimeEntityDefinition> entities) {
            const auto type = Assets::AssetTypeId::Parse(Ui::UiDocumentAssetTypeName);
            for (const auto &entity : entities) {
                if (const auto &canvas = entity.components.uiCanvas; canvas) {
                    if (auto required = builder.RequireAsset({canvas->canvas.asset, type.Value()}); required.HasError())
                        return required;
                }
            }
            return Result<void>::Success();
        }

        /** @brief Requires exact immutable source and optional retarget identities, never a live instance or pose. */
        Result<void> RequireAnimationAssets(SceneDefinitionBuilder &builder, const Animation::AnimationAuthoringComponent &component) {
            const auto require = [&builder](Assets::AssetId asset, std::string_view type) {
                return builder.RequireAsset({asset, Assets::AssetTypeId::Parse(type).Value()});
            };
            if (auto skeleton = require(component.skeleton.Asset(), "core.animation.skeleton"); skeleton.HasError())
                return skeleton;
            const bool clip = component.source.kind == Animation::AnimationSourceKind::Clip;
            if (auto source = require(clip ? component.source.clip.Asset() : component.source.graph.Asset(),
                                      clip ? "core.animation.clip" : "core.animation.graph");
                source.HasError())
                return source;
            if (component.retarget.IsValid())
                return require(component.retarget.Asset(), "core.animation.retarget_profile");
            return Result<void>::Success();
        }

        /** @brief Visits complete inert animation bindings at load time; setup-only assets are required even when initially paused. */
        Result<void> RequireAnimationAssets(SceneDefinitionBuilder &builder, std::span<const RuntimeEntityDefinition> entities) {
            for (const auto &entity : entities) {
                if (!entity.components.animation)
                    continue;
                if (auto required = RequireAnimationAssets(builder, *entity.components.animation); required.HasError())
                    return required;
            }
            return Result<void>::Success();
        }

        /** @brief Validates unchanged trigger body evidence independently from collider correspondence. */
        bool MatchingTriggerBody(const RuntimeEntityDefinition &entity, const TriggerVolumeMigrationEvidence &evidence) {
            const auto &body = entity.components.rigidBody;
            return body && body->body == evidence.body && body->enabled && body->motion == AuthoredPhysicsMotionType::Static;
        }

        /** @brief Checks the exact canonical sensor and its sole material binding without changing legacy migration policy. */
        bool MatchingTriggerCollider(const ColliderComponent &collider, const TriggerVolumeMigrationEvidence &evidence) {
            return collider.enabled && collider.sensor && collider.body.object == evidence.object && collider.body.body == evidence.body &&
                   collider.collisionProfile == evidence.binding.profile && collider.materials.size() == 1 &&
                   collider.materials.front().material == evidence.binding.material.id;
        }

        /** @brief Validates every retained proof before sorting or publishing the complete immutable Scene definition. */
        Result<void> ValidateTriggerEvidence(std::span<const RuntimeEntityDefinition> entities,
                                             std::span<const TriggerVolumeMigrationEvidence> evidenceList) {
            for (const auto &evidence : evidenceList) {
                const auto entity = std::ranges::find(entities, evidence.object, &RuntimeEntityDefinition::object);
                if (entity == entities.end() || !MatchingTriggerBody(*entity, evidence))
                    return Result<void>::Failure(
                        MakeError(SceneErrors::InvalidDefinition, "Trigger migration evidence has no corresponding enabled static body."));
                const auto collider = std::ranges::find(entity->components.colliders, evidence.collider, &ColliderComponent::collider);
                if (collider == entity->components.colliders.end() || !MatchingTriggerCollider(*collider, evidence))
                    return Result<void>::Failure(MakeError(SceneErrors::InvalidDefinition,
                                                           "Trigger migration evidence conflicts with its canonical sensor collider."));
            }
            return Result<void>::Success();
        }

    }  // namespace

    /** @copydoc RuntimeSceneDefinition::RuntimeSceneDefinition */
    RuntimeSceneDefinition::RuntimeSceneDefinition(SceneDefinitionId id, SceneDefinitionRevision revision,
                                                   std::unique_ptr<Storage> storage) noexcept
        : id_(id), revision_(revision), storage_(std::move(storage)) {}

    /** @copydoc RuntimeSceneDefinition::RuntimeSceneDefinition */
    RuntimeSceneDefinition::RuntimeSceneDefinition(const RuntimeSceneDefinition &other)
        : id_(other.id_), revision_(other.revision_), storage_(other.storage_ ? std::make_unique<Storage>(*other.storage_) : nullptr) {}

    /** @copydoc RuntimeSceneDefinition::operator= */
    RuntimeSceneDefinition &RuntimeSceneDefinition::operator=(const RuntimeSceneDefinition &other) {
        if (this != &other) {
            RuntimeSceneDefinition prepared(other);
            *this = std::move(prepared);
        }
        return *this;
    }

    /** @copydoc RuntimeSceneDefinition::RuntimeSceneDefinition */
    RuntimeSceneDefinition::RuntimeSceneDefinition(RuntimeSceneDefinition &&other) noexcept = default;

    /** @copydoc RuntimeSceneDefinition::operator= */
    RuntimeSceneDefinition &RuntimeSceneDefinition::operator=(RuntimeSceneDefinition &&other) noexcept = default;

    /** @copydoc RuntimeSceneDefinition::~RuntimeSceneDefinition */
    RuntimeSceneDefinition::~RuntimeSceneDefinition() = default;

    /** @copydoc RuntimeSceneDefinition::Id */
    SceneDefinitionId RuntimeSceneDefinition::Id() const noexcept {
        return id_;
    }

    /** @copydoc RuntimeSceneDefinition::Revision */
    SceneDefinitionRevision RuntimeSceneDefinition::Revision() const noexcept {
        return revision_;
    }

    /** @copydoc RuntimeSceneDefinition::Entities */
    std::span<const RuntimeEntityDefinition> RuntimeSceneDefinition::Entities() const noexcept {
        return storage_ ? std::span<const RuntimeEntityDefinition>{storage_->entities} : std::span<const RuntimeEntityDefinition>{};
    }

    /** @copydoc RuntimeSceneDefinition::AssetDependencies */
    std::span<const SceneAssetDependency> RuntimeSceneDefinition::AssetDependencies() const noexcept {
        return storage_ ? std::span<const SceneAssetDependency>{storage_->assetDependencies} : std::span<const SceneAssetDependency>{};
    }

    /** @copydoc RuntimeSceneDefinition::TriggerVolumeEvidence */
    std::span<const TriggerVolumeMigrationEvidence> RuntimeSceneDefinition::TriggerVolumeEvidence() const noexcept {
        return storage_ ? std::span<const TriggerVolumeMigrationEvidence>{storage_->triggerVolumeEvidence}
                        : std::span<const TriggerVolumeMigrationEvidence>{};
    }

    /** @copydoc RuntimeSceneDefinition::ChildScenes */
    std::span<const SceneChildDefinitionReference> RuntimeSceneDefinition::ChildScenes() const noexcept {
        return storage_ && storage_->childScenes ? std::span<const SceneChildDefinitionReference>{*storage_->childScenes}
                                                 : std::span<const SceneChildDefinitionReference>{};
    }

    /** @copydoc SceneDefinitionBuilder::SceneDefinitionBuilder */
    SceneDefinitionBuilder::SceneDefinitionBuilder(SceneDefinitionId id, SceneDefinitionRevision revision) noexcept
        : id_(id), revision_(revision) {}

    /** @copydoc SceneDefinitionBuilder::SceneDefinitionBuilder */
    SceneDefinitionBuilder::SceneDefinitionBuilder(const SceneDefinitionBuilder &other)
        : id_(other.id_), revision_(other.revision_), storage_(other.storage_ ? std::make_unique<Storage>(*other.storage_) : nullptr) {}

    /** @copydoc SceneDefinitionBuilder::operator= */
    SceneDefinitionBuilder &SceneDefinitionBuilder::operator=(const SceneDefinitionBuilder &other) {
        if (this != &other) {
            SceneDefinitionBuilder prepared(other);
            *this = std::move(prepared);
        }
        return *this;
    }

    /** @copydoc SceneDefinitionBuilder::SceneDefinitionBuilder */
    SceneDefinitionBuilder::SceneDefinitionBuilder(SceneDefinitionBuilder &&other) noexcept = default;

    /** @copydoc SceneDefinitionBuilder::operator= */
    SceneDefinitionBuilder &SceneDefinitionBuilder::operator=(SceneDefinitionBuilder &&other) noexcept = default;

    /** @copydoc SceneDefinitionBuilder::~SceneDefinitionBuilder */
    SceneDefinitionBuilder::~SceneDefinitionBuilder() = default;

    /** @copydoc SceneDefinitionBuilder::MutableStorage */
    SceneDefinitionBuilder::Storage &SceneDefinitionBuilder::MutableStorage() {
        if (!storage_)
            storage_ = std::make_unique<Storage>();
        return *storage_;
    }

    /** @copydoc SceneDefinitionBuilder::Add */
    void SceneDefinitionBuilder::Add(const RuntimeEntityDefinition &entity) {
        AppendDetached(MutableStorage().entities, entity);
    }

    /** @copydoc SceneDefinitionBuilder::RequireAsset */
    Result<void> SceneDefinitionBuilder::RequireAsset(const SceneAssetDependency &dependency) {
        if (!dependency.id.IsValid() || dependency.expectedType.Value().empty())
            return Failure(SceneErrors::InvalidAssetDependency,
                           "Runtime scene asset dependency must have a non-zero identity and valid type.");
        auto &data = MutableStorage();
        if (data.childScenes && std::ranges::any_of(*data.childScenes, [&dependency](const auto &child) {
            return ConflictsWithChild(dependency, child);
        }))
            return DependencyConflict();
        auto &dependencies = data.assetDependencies;
        const auto found = std::ranges::find(dependencies, dependency.id, [](const SceneAssetDependency &value) {
            return value.id;
        });
        if (found == dependencies.end()) {
            AppendDetached(dependencies, dependency);
            return Result<void>::Success();
        }
        if (found->expectedType != dependency.expectedType)
            return DependencyConflict();
        return Result<void>::Success();
    }

    /** @copydoc SceneDefinitionBuilder::RequireTriggerVolume */
    Result<void> SceneDefinitionBuilder::RequireTriggerVolume(const TriggerVolumeMigrationEvidence &evidence) {
        const auto &binding = evidence.binding;
        if (!evidence.object.IsValid() || evidence.body.value == 0 || evidence.collider.value == 0 ||
            binding.collisionSchemaFingerprint == 0 || !binding.profile.IsValid() || binding.materialSourceRevision == 0 ||
            binding.materialPayloadDigest == Sha256Digest{} || !binding.material.id.IsValid() ||
            binding.material.expectedType.Value() != "core.physics_material")
            return Failure(SceneErrors::InvalidDefinition, "Trigger migration requires exact project schema and material evidence.");
        auto &constraints = MutableStorage().triggerVolumeEvidence;
        for (const auto &existing : constraints) {
            if (existing.object == evidence.object)
                return Failure(SceneErrors::InvalidDefinition, "Duplicate trigger migration evidence names the same object.");
            if (existing.binding.collisionSchemaFingerprint != binding.collisionSchemaFingerprint ||
                (existing.binding.material.id == binding.material.id &&
                 (existing.binding.material != binding.material ||
                  existing.binding.materialSourceRevision != binding.materialSourceRevision ||
                  existing.binding.materialPayloadDigest != binding.materialPayloadDigest)))
                return Failure(SceneErrors::InvalidDefinition, "Trigger migration evidence contains conflicting project authorities.");
        }
        if (auto required = RequireAsset(binding.material); required.HasError())
            return required;
        AppendDetached(constraints, evidence);
        return Result<void>::Success();
    }

    /** @copydoc SceneDefinitionBuilder::RequireChildScene */
    Result<void> SceneDefinitionBuilder::RequireChildScene(const SceneChildDefinitionReference &child) {
        if (child.mode != SceneInstanceMode::Activated)
            return Failure(SceneErrors::BaselineUnsupported, "Only direct Activated child references are supported.");
        if (!child.occurrence.IsValid() || !child.asset.IsValid() || !child.definition.IsValid() || child.definition == id_ ||
            child.revision.value == 0 || child.payloadDigest == Sha256Digest{})
            return Failure(SceneErrors::InvalidDefinition, "Scene child requires exact nonzero identity, revision and digest.");
        auto &data = MutableStorage();
        if (std::ranges::any_of(data.assetDependencies, [&child](const auto &dependency) {
            return ConflictsWithChild(dependency, child);
        }))
            return DependencyConflict();
        auto &storage = data.childScenes;
        if (!storage)
            storage.emplace(std::size_t{0});
        auto &children = *storage;
        if (children.size() >= MaximumActivatedSceneInstances)
            return Failure(SceneErrors::BaselineCapacityExceeded, "Scene child inventory exceeds capacity.");
        for (const auto &existing : children) {
            if (existing.occurrence == child.occurrence || (existing.definition == child.definition && existing.asset != child.asset) ||
                (existing.asset == child.asset && (existing.definition != child.definition || existing.revision != child.revision ||
                                                   existing.payloadDigest != child.payloadDigest)))
                return Failure(SceneErrors::InvalidDefinition, "Scene child occurrence or target evidence conflicts.");
        }
        AppendDetached(children, child);
        return Result<void>::Success();
    }

    /** @copydoc ValidateRuntimeEntityDefinition */
    Result<void> ValidateRuntimeEntityDefinition(const RuntimeEntityDefinition &entity) {
        if (!entity.object.IsValid())
            return Failure(SceneErrors::InvalidEntity, "Runtime entity has an invalid authored object identity.");
        if (entity.localTransform.TryToMatrix().HasError())
            return Failure(SceneErrors::InvalidEntity, "Runtime entity transform is not finite.");
        if (entity.primitiveMesh && !ValidPrimitive(*entity.primitiveMesh))
            return Failure(SceneErrors::InvalidEntity, "Runtime entity primitive descriptor is invalid.");
        if (entity.components.animation) {
            if (auto animation = Animation::ValidateAnimationAuthoringComponent(*entity.components.animation); animation.HasError())
                return animation;
        }
        if (!ValidComponents(entity.components))
            return Failure(SceneErrors::InvalidEntity, "Runtime entity component payload is invalid.");
        return Result<void>::Success();
    }

    /** @copydoc SceneDefinitionBuilder::Build */
    Result<RuntimeSceneDefinition> SceneDefinitionBuilder::Build() && {
        if (!id_.IsValid())
            return Result<RuntimeSceneDefinition>::Failure(
                MakeError(SceneErrors::InvalidDefinition, "Runtime scene identity must be non-zero."));

        auto &data = MutableStorage();
        if (const Result<void> valid = ValidateEntityHierarchy(data.entities); valid.HasError())
            return Result<RuntimeSceneDefinition>::Failure(valid.ErrorValue());

        if (auto assets = RequireNavigationAssets(*this, data.entities); assets.HasError())
            return Result<RuntimeSceneDefinition>::Failure(assets.ErrorValue());
        if (auto assets = RequireCharacterAssets(*this, data.entities); assets.HasError())
            return Result<RuntimeSceneDefinition>::Failure(assets.ErrorValue());
        if (auto assets = RequireCanvasAssets(*this, data.entities); assets.HasError())
            return Result<RuntimeSceneDefinition>::Failure(assets.ErrorValue());
        if (auto assets = RequireAnimationAssets(*this, data.entities); assets.HasError())
            return Result<RuntimeSceneDefinition>::Failure(assets.ErrorValue());
        if (auto evidence = ValidateTriggerEvidence(data.entities, data.triggerVolumeEvidence); evidence.HasError())
            return Result<RuntimeSceneDefinition>::Failure(evidence.ErrorValue());

        std::ranges::sort(data.triggerVolumeEvidence, {}, &TriggerVolumeMigrationEvidence::object);
        if (data.childScenes)
            std::ranges::sort(*data.childScenes, {}, &SceneChildDefinitionReference::occurrence);

        std::ranges::sort(data.assetDependencies, {}, [](const SceneAssetDependency &dependency) {
            return dependency.id;
        });
        if (Result<void> components = ValidateAuthoredComponents(data.entities); components.HasError())
            return Result<RuntimeSceneDefinition>::Failure(components.ErrorValue());

        return Result<RuntimeSceneDefinition>::Success(RuntimeSceneDefinition{id_, revision_, std::move(storage_)});
    }
}  // namespace Horo::Runtime
