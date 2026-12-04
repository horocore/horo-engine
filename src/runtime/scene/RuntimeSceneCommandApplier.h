#pragma once

/** @file RuntimeSceneCommandApplier.h @brief Target-private structural command application against detached Scene storage. */
#include "Horo/Runtime/Scene/BuiltinSceneComponents.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"
#include "Horo/Assets/AssetRegistry.h"
#include "RuntimeSceneErrors.h"

#include <algorithm>
#include <array>
#include <format>
#include <map>
#include <ranges>
#include <utility>

namespace Horo::Runtime {
    struct RuntimeScene::CommandApplier {
        const RuntimeScene &scene;
        RuntimeSceneStorage &candidate;
        StructuralCommitResult &result;
        CommitPurpose purpose;

        Result<void> operator()(const SceneCommandBuffer::CreateCommand &create) const {
            const Result<EntityRef> created = scene.CreateEntity(candidate, create.info);
            if (created.HasError())
                return Result<void>::Failure(created.ErrorValue());
            result.created.emplace_back(create.deferred, created.Value());
            return Result<void>::Success();
        }

        Result<void> operator()(const SceneCommandBuffer::DestroyCommand &destroy) const {
            if (scene.IsValid(candidate, destroy.entity) && candidate.slots[destroy.entity.entity.index].baselineOwner)
                return Result<void>::Failure(
                    MakeError(SceneErrors::BaselineInvalid, "Baseline entities retire only through exact baseline ownership."));
            if (const Result<void> destroyedResult = scene.DestroyEntity(candidate, destroy.entity); destroyedResult.HasError())
                return Result<void>::Failure(destroyedResult.ErrorValue());
            ++result.destroyed;
            return Result<void>::Success();
        }

        Result<void> operator()(const SceneCommandBuffer::AttachBaselineCommand &command) const {
            auto attached = scene.ApplyBaseline(candidate, command);
            if (attached.HasValue())
                ++result.baselinesAttached;
            return attached;
        }

        Result<void> operator()(const SceneCommandBuffer::DetachBaselineCommand &command) const {
            auto detached = scene.RemoveBaseline(candidate, command.id, command.revision, *command.ownership);
            if (detached.HasValue())
                ++result.baselinesDetached;
            return detached;
        }

        /** @brief Complete live membership is checked against the actual Scene-issued ownership pin, independent of shared bytes. */
        Result<void> ValidateDestroyMembership(const SceneCommandBuffer::DestroyGroupCommand &group,
                                               const std::shared_ptr<const void> &identity) const {
            if (const auto count = std::ranges::count_if(candidate.slots,
                                                         [&identity](const auto &slot) {
                return slot.active && slot.groupIdentity == identity;
            });
                static_cast<std::size_t>(count) != group.entities.size())
                return Result<void>::Failure(MakeError(SceneErrors::InvalidEntity));
            for (const auto entity : group.entities) {
                if (!scene.IsValid(candidate, entity) || candidate.slots[entity.entity.index].groupIdentity != identity)
                    return Result<void>::Failure(MakeError(SceneErrors::StaleEntity));
                if (candidate.slots[entity.entity.index].baselineOwner)
                    return Result<void>::Failure(
                        MakeError(SceneErrors::BaselineInvalid, "Baseline entities retire only through exact baseline ownership."));
            }
            return Result<void>::Success();
        }

        Result<void> operator()(const SceneCommandBuffer::DestroyGroupCommand &group) const {
            const auto root = group.entities.front();
            if (!scene.IsValid(candidate, root))
                return Result<void>::Failure(MakeError(SceneErrors::StaleEntity));
            if (candidate.slots[root.entity.index].baselineOwner)
                return Result<void>::Failure(
                    MakeError(SceneErrors::BaselineInvalid, "Baseline entities retire only through exact baseline ownership."));
            const auto identity = candidate.slots[root.entity.index].groupIdentity;
            if (!identity)
                return Result<void>::Failure(MakeError(SceneErrors::InvalidEntity));
            if (auto valid = ValidateDestroyMembership(group, identity); valid.HasError())
                return valid;
            for (const auto entity : group.entities | std::views::reverse) {
                if (auto destroyed = scene.DestroyEntity(candidate, entity); destroyed.HasError())
                    return destroyed;
                ++result.destroyed;
            }
            return Result<void>::Success();
        }

        using SharedLineage = std::shared_ptr<const std::vector<Assets::AssetId>>;
        using PreparedLineages = std::map<std::vector<Assets::AssetId>, SharedLineage>;

        /** @brief Shares each exact restore lineage canonically while preserving ordinary single-lineage allocation behavior. */
        static SharedLineage GroupLineage(const SceneCommandBuffer::CreateGroupCommand &group, std::size_t index,
                                          const SharedLineage &ordinary, PreparedLineages &prepared) {
            if (group.uniformLineage)
                return ordinary;
            const auto &value = group.entries[index].spawnLineage;
            if (const auto found = prepared.find(value); found != prepared.end())
                return found->second;
            auto owned =
                value == group.entries.front().spawnLineage ? ordinary : std::make_shared<const std::vector<Assets::AssetId>>(value);
            prepared.try_emplace(value, owned);
            return owned;
        }

        /** @brief Mints actual Scene-owned occurrence pins only during the one canonical private reservation. */
        static std::vector<std::shared_ptr<const void>> ReserveGroupIdentities(const SceneCommandBuffer::CreateGroupCommand &group) {
            std::vector<std::shared_ptr<const void>> identities;
            identities.reserve(group.partitions.size());
            std::ranges::for_each(group.partitions, [&](const auto &) {
                identities.push_back(std::make_shared<const std::uint8_t>(0));
            });
            return identities;
        }

        /** @brief Ordinary groups alias their existing resource pin; private groups use only Scene-issued partition pins. */
        static std::shared_ptr<const void> GroupIdentity(const SceneCommandBuffer::CreateGroupCommand &group, std::size_t index,
                                                         const std::shared_ptr<const std::vector<RuntimeGroupAssetLease>> &resources,
                                                         std::span<const std::shared_ptr<const void>> identities) {
            return group.uniformLineage ? std::shared_ptr<const void>{resources} : identities[*group.entries[index].restorePartition];
        }

        Result<void> operator()(const SceneCommandBuffer::CreateGroupCommand &group) const {
            if (group.admission.scene != scene.runtimeId_ || group.admission.cancellation.IsCancellationRequested() ||
                group.admission.ownerCancellation.IsCancellationRequested())
                return Result<void>::Failure(MakeError(SceneErrors::StaleEntity));
            auto resources = std::make_shared<const std::vector<RuntimeGroupAssetLease>>(group.resources);
            auto lineage = std::make_shared<const std::vector<Assets::AssetId>>(group.entries.front().spawnLineage);
            PreparedLineages preparedLineages;
            const auto groupIdentities = ReserveGroupIdentities(group);
            std::vector<EntityRef> entities;
            entities.reserve(group.entries.size());
            for (std::size_t index = 0; index < group.entries.size(); ++index) {
                auto info = group.entries[index].info;
                if (group.entries[index].parentInGroup.has_value())
                    info.parent = entities[*group.entries[index].parentInGroup];
                auto created = scene.CreateEntity(candidate, info);
                if (created.HasError())
                    return Result<void>::Failure(created.ErrorValue());
                entities.push_back(created.Value());
                candidate.slots[created.Value().entity.index].groupResources = resources;
                candidate.slots[created.Value().entity.index].groupIdentity = GroupIdentity(group, index, resources, groupIdentities);
                candidate.slots[created.Value().entity.index].groupSpawnLineage = GroupLineage(group, index, lineage, preparedLineages);
                result.created.emplace_back(group.deferred[index], created.Value());
            }
            if (auto resolved = ResolveInterfaces(group, entities); resolved.HasError())
                return resolved;
            return ResolveGroupReferences(group, entities);
        }

        /** @brief Validates typed external relationships against the candidate without keeping targets alive. */
        [[nodiscard]] bool HasExternal(const RuntimeGroupExternalReference &target) const {
            if (!scene.IsValid(candidate, target.entity))
                return false;
            if (!target.component)
                return true;
            return std::ranges::any_of(candidate.slots[target.entity.entity.index].components.gameplayComponents,
                                       [&target](const auto &component) {
                return component.typeId == *target.component;
            });
        }

        /** @brief Validates complete occurrence metadata before resolving its interfaces. */
        [[nodiscard]] static Result<void> ValidateInterfaceMembers(const RuntimeEntityGroupEntry &entry) {
            if (!entry.members.empty() &&
                entry.members.size() != entry.info.components.behaviors.size() + entry.info.components.gameplayComponents.size() +
                                            BuiltinSceneComponentCount(entry.info.components, entry.info.primitiveMesh.has_value()))
                return Result<void>::Failure(MakeError(SceneErrors::InvalidEntity));
            std::array<std::size_t, static_cast<std::size_t>(BuiltinSceneComponentKind::Count)> builtinOccurrences{};
            for (std::size_t member = 0; member < entry.members.size(); ++member) {
                const auto &identity = entry.members[member];
                if (identity.instance == 0)
                    return Result<void>::Failure(MakeError(SceneErrors::InvalidEntity));
                const bool exists = std::visit([&]<typename Type>(const Type &type) {
                    if constexpr (std::is_same_v<Type, Gameplay::BehaviorTypeId>)
                        return std::ranges::any_of(entry.info.components.behaviors, [&](const auto &component) {
                            return component.typeId == type && component.instanceId.value == identity.instance;
                        });
                    else {
                        if (const auto kind = FindBuiltinSceneComponent(type.Value())) {
                            auto &seen = builtinOccurrences[static_cast<std::size_t>(*kind)];
                            return ++seen <= BuiltinSceneComponentCount(entry.info.components, *kind, entry.info.primitiveMesh.has_value());
                        }
                        return std::ranges::any_of(entry.info.components.gameplayComponents, [&](const auto &component) {
                            return component.typeId == type;
                        });
                    }
                }, identity.type);
                if (!exists || std::find(entry.members.begin(), entry.members.begin() + static_cast<std::ptrdiff_t>(member), identity) !=
                                   entry.members.begin() + static_cast<std::ptrdiff_t>(member))
                    return Result<void>::Failure(MakeError(SceneErrors::InvalidEntity));
            }
            return Result<void>::Success();
        }

        /** @brief Resolves one local entity slot only against the fully reserved group. */
        static bool ResolveInterfaceEntity(const RuntimeGroupEntitySlot target, const std::span<const EntityRef> entities,
                                           RuntimeResolvedGroupReference &output) {
            if (target.index >= entities.size())
                return false;
            output.target = entities[target.index];
            return true;
        }

        /** @brief Resolves one local member against both entity and occurrence bounds. */
        static bool ResolveInterfaceMember(const RuntimeGroupMemberSlot target, const SceneCommandBuffer::CreateGroupCommand &group,
                                           const std::span<const EntityRef> entities, RuntimeResolvedGroupReference &output) {
            if (target.entity.index >= entities.size() || target.member >= group.entries[target.entity.index].members.size())
                return false;
            output.target =
                RuntimeGroupMemberReference{entities[target.entity.index], group.entries[target.entity.index].members[target.member]};
            return true;
        }

        /** @brief Resolves an aggregate-local external binding only after full reservation, preserving its published category. */
        bool ResolveInterfaceExternalSlot(const RuntimeGroupExternalEntitySlot &target, const SceneCommandBuffer::CreateGroupCommand &group,
                                          std::span<const EntityRef> entities, RuntimeResolvedGroupReference &output) const {
            if (target.entity.index >= entities.size() || target.entity.index >= group.entries.size())
                return false;
            if (const auto &entry = group.entries[target.entity.index];
                target.component && !std::ranges::any_of(entry.info.components.gameplayComponents, [&](const auto &component) {
                return component.typeId == *target.component;
            }))
                return false;
            RuntimeGroupExternalReference resolved{entities[target.entity.index], target.component};
            if (!HasExternal(resolved))
                return false;
            output.target = std::move(resolved);
            return true;
        }

        /** @brief Requires exact metadata in the actual retained resource closure. */
        static bool ResolveInterfaceAsset(const Assets::AssetDependency &target, const SceneCommandBuffer::CreateGroupCommand &group,
                                          RuntimeResolvedGroupReference &output) {
            if (!std::ranges::any_of(group.resources, [&target](const auto &resource) {
                return resource.metadata.id == target.id && resource.metadata.expectedType == target.expectedType;
            }))
                return false;
            output.target = target;
            return true;
        }

        /** @brief Validates one portable interface target against queued resources and live external authority. */
        bool ResolveInterfaceTarget(const RuntimeGroupReference &reference, const SceneCommandBuffer::CreateGroupCommand &group,
                                    const std::span<const EntityRef> entities, RuntimeResolvedGroupReference &output) const {
            return std::visit([this, &group, entities, &output]<typename Target>(const Target &target) {
                if constexpr (std::is_same_v<Target, RuntimeGroupEntitySlot>)
                    return ResolveInterfaceEntity(target, entities, output);
                else if constexpr (std::is_same_v<Target, RuntimeGroupMemberSlot>)
                    return ResolveInterfaceMember(target, group, entities, output);
                else if constexpr (std::is_same_v<Target, RuntimeGroupExternalEntitySlot>)
                    return ResolveInterfaceExternalSlot(target, group, entities, output);
                else if constexpr (std::is_same_v<Target, Assets::AssetDependency>)
                    return ResolveInterfaceAsset(target, group, output);
                else if constexpr (std::is_same_v<Target, RuntimeGroupExternalReference>) {
                    if (!scene.IsValid(scene.storage_, target.entity) || !HasExternal(target))
                        return false;
                    output.target = target;
                }
                return true;
            }, reference.target);
        }

        /** @brief Resolves portable template interfaces only after complete reservation, before any owner preparation. */
        Result<void> ResolveInterfaces(const SceneCommandBuffer::CreateGroupCommand &group,
                                       const std::span<const EntityRef> entities) const {
            for (std::size_t index = 0; index < group.entries.size(); ++index) {
                const auto &entry = group.entries[index];
                if (auto valid = ValidateInterfaceMembers(entry); valid.HasError())
                    return valid;
                std::vector<RuntimeResolvedGroupReference> resolved;
                resolved.reserve(entry.references.size());
                for (const auto &reference : entry.references) {
                    if (reference.ownerMember >= entry.members.size() || reference.property == 0 ||
                        std::ranges::any_of(resolved, [&](const auto &prior) {
                        return prior.owner == entry.members[reference.ownerMember] && prior.property == reference.property;
                    }))
                        return Result<void>::Failure(MakeError(SceneErrors::InvalidEntity));
                    RuntimeResolvedGroupReference output{entry.members[reference.ownerMember], reference.property, {}};
                    if (!ResolveInterfaceTarget(reference, group, entities, output))
                        return Result<void>::Failure(MakeError(SceneErrors::StaleEntity));
                    resolved.push_back(std::move(output));
                }
                if (!resolved.empty())
                    candidate.slots[entities[index].entity.index].groupReferences =
                        std::make_shared<const std::vector<RuntimeResolvedGroupReference>>(std::move(resolved));
            }
            return Result<void>::Success();
        }

        /** @brief Validates one producer/target pair against candidate and resident Scene lifetimes. */
        Result<ResolvedGroupPhysicsBodyReference> ResolveGroupReference(
            const RuntimeComponentSet &components, const GroupPhysicsBodyReference &reference, const std::span<const EntityRef> entities,
            const std::span<const ResolvedGroupPhysicsBodyReference> resolved) const {
            if (const auto *source = SourceBodyReference(components, reference);
                !source || source->body != reference.body || !reference.body.IsValid() ||
                std::ranges::any_of(resolved, [&reference](const auto &other) {
                return other.kind == reference.kind && other.component == reference.component;
            }))
                return Result<ResolvedGroupPhysicsBodyReference>::Failure(
                    MakeError(SceneErrors::InvalidEntity, "Invalid or duplicated typed group body fixup."));
            EntityRef target;
            if (const auto *local = std::get_if<RuntimeGroupEntitySlot>(&reference.target)) {
                if (local->index >= entities.size())
                    return Result<ResolvedGroupPhysicsBodyReference>::Failure(MakeError(SceneErrors::InvalidEntity));
                target = entities[local->index];
            } else {
                target = std::get<EntityRef>(reference.target);
                if (!scene.IsValid(scene.storage_, target))
                    return Result<ResolvedGroupPhysicsBodyReference>::Failure(
                        MakeError(SceneErrors::StaleEntity, "External group targets must already belong to the committed Scene."));
            }
            if (!scene.IsValid(candidate, target))
                return Result<ResolvedGroupPhysicsBodyReference>::Failure(MakeError(SceneErrors::StaleEntity));
            if (const auto &body = candidate.slots[target.entity.index].components.rigidBody;
                !body || !body->enabled || body->body != reference.body)
                return Result<ResolvedGroupPhysicsBodyReference>::Failure(
                    MakeError(SceneErrors::InvalidEntity, "Group body target has no matching enabled slot."));
            return Result<ResolvedGroupPhysicsBodyReference>::Success({reference.kind, reference.component, target, reference.body});
        }

        /** @brief Resolves typed references only after every group entity has a candidate slot. */
        Result<void> ResolveGroupReferences(const SceneCommandBuffer::CreateGroupCommand &group,
                                            const std::span<const EntityRef> entities) const {
            for (std::size_t index = 0; index < group.entries.size(); ++index) {
                const auto &entry = group.entries[index];
                if (entry.physicsReferences.empty())
                    continue;
                auto resolved = std::make_shared<std::vector<ResolvedGroupPhysicsBodyReference>>();
                resolved->reserve(entry.physicsReferences.size());
                for (const auto &reference : entry.physicsReferences) {
                    auto fixup = ResolveGroupReference(entry.info.components, reference, entities, *resolved);
                    if (fixup.HasError())
                        return Result<void>::Failure(fixup.ErrorValue());
                    resolved->push_back(std::move(fixup).Value());
                }
                candidate.slots[entities[index].entity.index].groupPhysicsReferences = std::move(resolved);
            }
            return Result<void>::Success();
        }

        /** @brief Resolves the exact typed producer field without changing durable authoring metadata. */
        static const PhysicsBodyReference *SourceBodyReference(const RuntimeComponentSet &components,
                                                               const GroupPhysicsBodyReference &reference) noexcept {
            using enum GroupPhysicsReferenceKind;
            switch (reference.kind) {
                case ColliderBody:
                    return reference.component < components.colliders.size() ? &components.colliders[reference.component].body : nullptr;
                case ConstraintFirst:
                    return reference.component < components.physicsConstraints.size()
                               ? &components.physicsConstraints[reference.component].first.body
                               : nullptr;
                case ConstraintSecond:
                    if (reference.component < components.physicsConstraints.size()) {
                        if (const auto *body =
                                std::get_if<PhysicsConstraintBodyEndpoint>(&components.physicsConstraints[reference.component].second))
                            return &body->body;
                    }
                    return nullptr;
            }
            return nullptr;
        }

        /** @brief Validates final group body references before any native owner is prepared. */
        Result<void> ValidateGroupReferences() const {
            for (const auto &created : result.created) {
                const auto &slot = candidate.slots[created.entity.entity.index];
                if (!slot.active || !slot.groupReferences)
                    continue;
                for (const auto &reference : *slot.groupReferences) {
                    if (const auto *external = std::get_if<RuntimeGroupExternalReference>(&reference.target);
                        external && !HasExternal(*external))
                        return Result<void>::Failure(MakeError(SceneErrors::StaleEntity));
                }
            }
            // A later command may retire a body after a group's fixups were resolved. Validate the
            // final candidate before preparing any native owner; inactive source entities need no bindings.
            for (const auto &slot : candidate.slots) {
                if (!slot.active || !slot.groupPhysicsReferences)
                    continue;
                for (const auto &reference : *slot.groupPhysicsReferences) {
                    if (!scene.IsValid(candidate, reference.target))
                        return Result<void>::Failure(
                            MakeError(SceneErrors::StaleEntity, "Group body target does not survive the complete command buffer."));
                    const auto &body = candidate.slots[reference.target.entity.index].components.rigidBody;
                    if (!body || !body->enabled || body->body != reference.body)
                        return Result<void>::Failure(
                            MakeError(SceneErrors::InvalidEntity, "Final group body target has no matching enabled slot."));
                }
            }
            return Result<void>::Success();
        }

        /** @brief Includes exact ordinary AI agents only when the Scene has a corresponding typed owner. */
        static bool NeedsOwnerPreparation(const Slot &slot, const bool hasAiOwner) noexcept {
            return slot.groupResources || slot.components.animation.has_value() || (hasAiOwner && slot.components.aiAgent.has_value());
        }

        /** @brief Selects only genuinely new active entity incarnations from the detached candidate. */
        bool IsCreatedSlot(std::size_t index) const noexcept {
            const auto &slot = candidate.slots[index];
            return slot.active && (index >= scene.storage_.slots.size() || !scene.storage_.slots[index].active ||
                                   scene.storage_.slots[index].generation != slot.generation);
        }

        /** @brief Borrows exact candidate fields; ordinary owner-bearing entities have no fabricated group resources. */
        RuntimeEntityView OwnerEntity(std::size_t index) const {
            const auto &slot = candidate.slots[index];
            const EntityRef entity{scene.runtimeId_, {static_cast<std::uint32_t>(index), slot.generation}};
            const auto parent = slot.parent ? std::optional<EntityRef>{{scene.runtimeId_, *slot.parent}} : std::nullopt;
            return {entity,
                    slot.authoredObject,
                    parent,
                    &slot.localTransform,
                    &slot.primitiveMesh,
                    &slot.components,
                    slot.groupPhysicsReferences ? std::span<const ResolvedGroupPhysicsBodyReference>{*slot.groupPhysicsReferences}
                                                : std::span<const ResolvedGroupPhysicsBodyReference>{},
                    slot.groupResources ? std::span<const RuntimeGroupAssetLease>{*slot.groupResources}
                                        : std::span<const RuntimeGroupAssetLease>{},
                    slot.groupReferences ? std::span<const RuntimeResolvedGroupReference>{*slot.groupReferences}
                                         : std::span<const RuntimeResolvedGroupReference>{},
                    slot.groupSpawnLineage ? std::span<const Assets::AssetId>{*slot.groupSpawnLineage}
                                           : std::span<const Assets::AssetId>{}};
        }

        /** @brief Detects exact retired owner-bearing entities without treating a recycled slot as the old entity. */
        bool IsRetiredOwnerSlot(std::size_t index, const bool hasAiOwner) const noexcept {
            const auto &old = scene.storage_.slots[index];
            return old.active && NeedsOwnerPreparation(old, hasAiOwner) &&
                   (!candidate.slots[index].active || candidate.slots[index].generation != old.generation);
        }

        /** @brief Projects additions and retirements through the existing sole owner transaction. */
        bool ProjectResourceGroup(std::vector<RuntimeEntityView> &created, std::vector<EntityRef> &destroyed, const bool hasAiOwner) const {
            created.reserve(candidate.slots.size());
            for (std::size_t index = 0; index < candidate.slots.size(); ++index)
                if (IsCreatedSlot(index) && NeedsOwnerPreparation(candidate.slots[index], hasAiOwner))
                    created.push_back(OwnerEntity(index));
            for (std::size_t index = 0; index < scene.storage_.slots.size(); ++index)
                if (IsRetiredOwnerSlot(index, hasAiOwner))
                    destroyed.emplace_back(scene.runtimeId_,
                                           EntityId{static_cast<std::uint32_t>(index), scene.storage_.slots[index].generation});
            return !created.empty() || !destroyed.empty();
        }

        /** @brief Navigation topology still belongs to whole-Scene preparation. */
        static bool HasEnabledNavigationTopology(const RuntimeComponentSet &components) {
            const auto enabled = [](const auto &value) {
                return value && value->enabled;
            };
            return enabled(components.navigationSurface) || enabled(components.navigationRegion) ||
                   enabled(components.navigationModifier) || enabled(components.navigationLink);
        }

        /** @brief One closed component-to-owner predicate shared by created and destroyed entity evidence. */
        static bool ComponentNeedsOwner(const RuntimeComponentSet &components, SceneStructuralOwner owner) {
            using enum SceneStructuralOwner;
            switch (owner) {
                case Physics:
                    return components.rigidBody.has_value() || !components.colliders.empty() || !components.physicsConstraints.empty();
                case Gameplay:
                    return !components.behaviors.empty() || !components.gameplayComponents.empty();
                case AI:
                    return components.aiAgent.has_value() || components.aiController.has_value();
                case Animation:
                    return components.animation.has_value();
                case Navigation:
                    return components.navigationAgent && components.navigationAgent->enabled;
            }
            return false;
        }

        /** @brief Requires explicit composition of each owner needed by the projected typed components. */
        Result<void> ValidateOwners(const std::span<const RuntimeEntityView> created, const std::span<const EntityRef> destroyed,
                                    const std::span<const std::unique_ptr<SceneStructuralParticipant>> participants) const {
            if (std::ranges::any_of(created,
                                    [](const auto &entity) {
                return HasEnabledNavigationTopology(*entity.components);
            }) ||
                std::ranges::any_of(destroyed, [&](const auto &entity) {
                return HasEnabledNavigationTopology(scene.storage_.slots[entity.entity.index].components);
            }))
                return Result<void>::Failure(MakeError(SceneErrors::NavigationStructuralUnsupported));
            const auto needs = [&](SceneStructuralOwner owner) {
                return std::ranges::any_of(created, [&](const auto &entity) {
                    return ComponentNeedsOwner(*entity.components, owner);
                }) || std::ranges::any_of(destroyed, [&](const auto &entity) {
                    return ComponentNeedsOwner(scene.storage_.slots[entity.entity.index].components, owner);
                });
            };
            for (const auto owner : {SceneStructuralOwner::Physics, SceneStructuralOwner::Gameplay, SceneStructuralOwner::AI,
                                     SceneStructuralOwner::Animation, SceneStructuralOwner::Navigation}) {
                if (needs(owner) && !std::ranges::any_of(participants, [owner](const auto &participant) {
                    return participant->Owner() == owner;
                })) {
                    if (owner == SceneStructuralOwner::Navigation)
                        return Result<void>::Failure(MakeError(SceneErrors::NavigationStructuralUnsupported));
                    const bool hasBaseline = std::ranges::any_of(candidate.slots, [](const auto &slot) {
                        return slot.active && slot.baselineOwner.has_value();
                    });
                    return Result<void>::Failure(
                        MakeError(hasBaseline ? SceneErrors::BaselineUnsupported : SceneErrors::AssetServicesUnavailable,
                                  "Required structural subsystem owner is not composed."));
                }
            }
            return Result<void>::Success();
        }

        /** @brief Rejects unsupported active Character lifecycle or ancestor-pose changes before any owner or topology publishes. */
        [[nodiscard]] Result<void> ValidateCharacterStructuralChanges() const {
            const auto enabled = [](const auto &slot) {
                return slot.active && slot.components.characterController && slot.components.characterController->enabled;
            };
            for (std::size_t index = 0; index < candidate.slots.size(); ++index) {
                const auto &slot = candidate.slots[index];
                if (enabled(slot) && (index >= scene.storage_.slots.size() || !enabled(scene.storage_.slots[index]) ||
                                      slot.generation != scene.storage_.slots[index].generation))
                    return Result<void>::Failure(MakeError(SceneErrors::CharacterStructuralUnsupported));
            }
            for (std::size_t index = 0; index < scene.storage_.slots.size(); ++index) {
                if (!enabled(scene.storage_.slots[index]))
                    continue;
                if (index >= candidate.slots.size() || !enabled(candidate.slots[index]) ||
                    candidate.slots[index].generation != scene.storage_.slots[index].generation)
                    return Result<void>::Failure(MakeError(SceneErrors::CharacterStructuralUnsupported));
                std::optional<std::size_t> ancestor = index;
                while (ancestor.has_value()) {
                    const auto &before = scene.storage_.slots[*ancestor];
                    if (const auto &after = candidate.slots[*ancestor];
                        before.parent != after.parent || before.localTransform != after.localTransform)
                        return Result<void>::Failure(MakeError(SceneErrors::CharacterStructuralUnsupported));
                    ancestor = before.parent ? std::optional<std::size_t>{before.parent->index} : std::nullopt;
                }
            }
            return Result<void>::Success();
        }

        /** @brief Requires exact retained prefab provenance, never a name or an authored numeric-ID heuristic. */
        static bool RequiresPrefabIdentity(const RuntimeEntityView &entity) {
            return entity.components && entity.components->aiAgent && !entity.groupSpawnLineage.empty() &&
                   std::ranges::any_of(entity.groupAssets, [&](const auto &asset) {
                return asset.metadata.id == entity.groupSpawnLineage.back() && asset.metadata.expectedType.Value() == "core.prefab" &&
                       !asset.artifact.Bytes().empty();
            });
        }

        /** @brief Rejects duplicate ownership and foreign identity authorities before any owner prepares. */
        static Result<void> ValidatePreparationAuthorities(
            const std::span<const std::unique_ptr<SceneStructuralParticipant>> participants) {
            for (std::size_t index = 0; index < participants.size(); ++index) {
                const auto &participant = participants[index];
                if (!participant || (participant->PreparationPhase() == SceneStructuralPreparationPhase::Identity &&
                                     participant->Owner() != SceneStructuralOwner::AI))
                    return Result<void>::Failure(MakeError(SceneErrors::InvalidCandidate));
                for (std::size_t previous = 0; previous < index; ++previous)
                    if (participants[previous]->Owner() == participant->Owner())
                        return Result<void>::Failure(MakeError(SceneErrors::InvalidCandidate, "Duplicate structural owner authority."));
            }
            return Result<void>::Success();
        }

        /** @brief Validates complete, entity-qualified AI facts without mutating the detached Scene candidate. */
        static Result<void> ValidateAgentIdentityFacts(const std::span<const RuntimeEntityView> created,
                                                       const std::span<const SceneAgentIdentityProjection> facts) {
            for (std::size_t index = 0; index < facts.size(); ++index) {
                const auto &fact = facts[index];
                if (const auto entity = std::ranges::find(created, fact.entity, &RuntimeEntityView::entity);
                    entity == created.end() || !RequiresPrefabIdentity(*entity) || !fact.original.IsValid() || !fact.resolved.IsValid() ||
                    entity->components->aiAgent->agent != fact.original)
                    return Result<void>::Failure(MakeError(SceneErrors::InvalidCandidate, "Foreign or malformed AI identity fact."));
                for (std::size_t previous = 0; previous < index; ++previous)
                    if (facts[previous].entity == fact.entity || facts[previous].resolved == fact.resolved)
                        return Result<void>::Failure(MakeError(SceneErrors::InvalidCandidate, "Duplicate AI identity fact."));
            }
            for (const auto &entity : created)
                if (RequiresPrefabIdentity(entity) &&
                    std::ranges::find(facts, entity.entity, &SceneAgentIdentityProjection::entity) == facts.end())
                    return Result<void>::Failure(MakeError(SceneErrors::InvalidCandidate, "Incomplete prefab AI identity reservation."));
            return Result<void>::Success();
        }

        /** @brief Validates all identity facts before mutating the private candidate or preparing dependent owners. */
        Result<void> ApplyAgentIdentities(const std::span<const RuntimeEntityView> created,
                                          const std::span<const SceneAgentIdentityProjection> facts) const {
            if (auto valid = ValidateAgentIdentityFacts(created, facts); valid.HasError())
                return valid;
            for (const auto &fact : facts) {
                for (std::size_t index = 0; index < candidate.slots.size(); ++index) {
                    const auto &slot = candidate.slots[index];
                    if (!slot.active || !slot.components.aiAgent)
                        continue;
                    const EntityRef entity{scene.runtimeId_, {static_cast<std::uint32_t>(index), slot.generation}};
                    if (entity == fact.entity)
                        continue;
                    const auto other = std::ranges::find(facts, entity, &SceneAgentIdentityProjection::entity);
                    const auto identity = other == facts.end() ? slot.components.aiAgent->agent : other->resolved;
                    if (identity == fact.resolved)
                        return Result<void>::Failure(
                            MakeError(SceneErrors::InvalidCandidate, "Reserved AI identity conflicts with Scene."));
                }
            }
            for (const auto &fact : facts)
                candidate.slots[fact.entity.entity.index].components.aiAgent->agent = fact.resolved;
            return Result<void>::Success();
        }

        /** @brief Prepares one explicit owner phase and rejects identity facts from derived-resource owners. */
        Result<void> PrepareOwnerPhase(const std::span<const std::unique_ptr<SceneStructuralParticipant>> participants,
                                       const SceneStructuralPreparationPhase phase, const std::span<const RuntimeEntityView> created,
                                       const std::span<const EntityRef> destroyed,
                                       std::vector<std::unique_ptr<SceneStructuralCandidate>> &owners,
                                       std::span<const SceneAgentIdentityProjection> &identities) const {
            for (const auto &participant : participants) {
                if (participant->PreparationPhase() != phase)
                    continue;
                const SceneStructuralHierarchyView hierarchy{this,
                                                             [](const void *context,
                                                                const EntityRef entity) -> std::optional<RuntimeEntityView> {
                    const auto &applier = *static_cast<const CommandApplier *>(context);
                    if (!applier.scene.IsValid(applier.candidate, entity))
                        return std::nullopt;
                    return applier.OwnerEntity(entity.entity.index);
                }};
                auto prepared = participant->PrepareWithHierarchy(scene.View(), created, destroyed, hierarchy);
                if (prepared.HasError())
                    return Result<void>::Failure(prepared.ErrorValue());
                if (!prepared.Value())
                    return Result<void>::Failure(MakeError(SceneErrors::InvalidCandidate));
                const auto facts = prepared.Value()->AgentIdentities();
                if (phase == SceneStructuralPreparationPhase::Identity)
                    identities = facts;
                else if (!facts.empty())
                    return Result<void>::Failure(MakeError(SceneErrors::InvalidCandidate, "Derived owner returned identity facts."));
                owners.push_back(std::move(prepared).Value());
            }
            return Result<void>::Success();
        }

        /** @brief Runs complete canonical Scene/member/reference/owner validation for both commit purposes. */
        Result<void> ValidateStructuralCandidate(std::span<const std::unique_ptr<SceneStructuralParticipant>> participants,
                                                 std::vector<RuntimeEntityView> &created, std::vector<EntityRef> &destroyed,
                                                 bool &resourceGroup) const {
            if (auto authorities = ValidatePreparationAuthorities(participants); authorities.HasError())
                return authorities;
            if (auto characters = ValidateCharacterStructuralChanges(); characters.HasError())
                return characters;
            if (const auto valid = ValidateGroupReferences(); valid.HasError())
                return valid;
            const bool hasAiOwner = std::ranges::any_of(participants, [](const auto &participant) {
                return participant->Owner() == SceneStructuralOwner::AI;
            });
            resourceGroup = ProjectResourceGroup(created, destroyed, hasAiOwner);
            return ValidateOwners(created, destroyed, participants);
        }

        /** @brief Ordinary structural callbacks stay on their existing live Scene route, after the same canonical validation. */
        Result<void> PrepareOrdinaryOwners(std::span<const std::unique_ptr<SceneStructuralParticipant>> participants,
                                           std::span<const RuntimeEntityView> created, std::span<const EntityRef> destroyed,
                                           std::vector<std::unique_ptr<SceneStructuralCandidate>> &owners) const {
            using enum SceneStructuralPreparationPhase;
            owners.reserve(participants.size());
            std::span<const SceneAgentIdentityProjection> identities;
            for (const auto phase : {Identity, DerivedResources}) {
                if (auto prepared = PrepareOwnerPhase(participants, phase, created, destroyed, owners, identities); prepared.HasError())
                    return prepared;
                if (phase == Identity) {
                    if (auto applied = ApplyAgentIdentities(created, identities); applied.HasError())
                        return applied;
                }
            }
            for (const auto &owner : owners) {
                if (auto valid = owner->ValidatePublication(); valid.HasError())
                    return Result<void>::Failure(valid.ErrorValue());
            }
            return Result<void>::Success();
        }

        /** @brief Private service-issued materialization defers ordinary native callbacks to full candidate restore/activation. */
        Result<void> PrepareOwners(std::span<const std::unique_ptr<SceneStructuralParticipant>> participants,
                                   std::vector<std::unique_ptr<SceneStructuralCandidate>> &owners, CommitPurpose purpose) const {
            std::vector<RuntimeEntityView> created;
            std::vector<EntityRef> destroyed;
            bool resourceGroup{};
            if (auto valid = ValidateStructuralCandidate(participants, created, destroyed, resourceGroup); valid.HasError())
                return valid;
            if (purpose == CommitPurpose::RestoreMaterialization || !resourceGroup)
                return Result<void>::Success();
            return PrepareOrdinaryOwners(participants, created, destroyed, owners);
        }

        /** @brief Reuses the existing command admission and exact resource validator without introducing another policy. */
        static Result<void> ValidateResourceAdmission(const SceneCommandBuffer &commands, SceneRuntimeId runtime,
                                                      const Assets::AssetRegistry *registry, CommitPurpose purpose) {
            if (purpose != CommitPurpose::RestoreMaterialization && commands.HasRestoreGroups())
                return Result<void>::Failure(
                    MakeError(SceneErrors::InvalidCandidate, "Private restore groups cannot enter ordinary commit."));
            const auto revision = registry ? registry->Snapshot().Revision() : Assets::AssetRegistryRevision{};
            if (auto valid = commands.ValidateAdmission(runtime, revision); valid.HasError())
                return valid;
            return commands.ValidateBaselineResources(registry);
        }

        /** @brief Preserves complete baseline-owner validation before allocating the detached candidate storage. */
        static Result<void> ValidateBaselineParticipants(const SceneCommandBuffer &commands, const RuntimeSceneView &scene,
                                                         std::span<const std::unique_ptr<SceneStructuralParticipant>> participants) {
            std::vector<SceneBaselinePreparationView> baselines;
            for (const auto &command : commands.commands_)
                if (const auto *baseline = std::get_if<SceneCommandBuffer::AttachBaselineCommand>(&command))
                    baselines.emplace_back(baseline->definition, baseline->resources);
            if (baselines.empty())
                return Result<void>::Success();
            for (const auto &participant : participants)
                if (const auto valid = participant->ValidateBaselines(scene, baselines); valid.HasError())
                    return valid;
            return Result<void>::Success();
        }

        /** @brief Applies the exact complete command batch through the same variant visitor. */
        Result<void> ApplyCommands(const SceneCommandBuffer &commands) const {
            for (const auto &command : commands.commands_)
                if (const auto status = std::visit(*this, command); status.HasError())
                    return status;
            return Result<void>::Success();
        }

        /** @brief Preserves the first postpublication notification error without changing the committed Scene outcome. */
        static void NotifyOwners(std::span<const std::unique_ptr<SceneStructuralCandidate>> owners,
                                 std::optional<Error> *notificationError) {
            for (const auto &owner : owners)
                if (auto notified = owner->AfterPublication(); notified.HasError() && notificationError && !*notificationError)
                    *notificationError = std::move(notified).ErrorValue();
        }

        Result<void> operator()(const SceneCommandBuffer::SetLocalTransformCommand &transform) const {
            if (!scene.IsValid(candidate, transform.entity) || transform.localTransform.TryToMatrix().HasError())
                return Result<void>::Failure(MakeError(SceneErrors::InvalidEntity, "Deferred transform target or value is invalid."));
            auto &slot = candidate.slots[transform.entity.entity.index];
            const auto &character = slot.components.characterController;
            if (purpose == CommitPurpose::ReplicaTransforms && character && character->enabled)
                slot.replicaPresentationTransform = transform.localTransform;
            else
                slot.localTransform = transform.localTransform;
            ++result.transformsUpdated;
            return Result<void>::Success();
        }
    };

}  // namespace Horo::Runtime
