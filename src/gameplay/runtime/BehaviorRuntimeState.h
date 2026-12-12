#pragma once

/** @file BehaviorRuntimeState.h @brief Target-private behavior instances, event queues and structural publication state. */
#include "GameplayVfxHostAccess.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "Horo/Gameplay/BehaviorRuntime.h"
#include "Horo/Gameplay/GameplayAnimationContext.h"
#include "Horo/Gameplay/GameplayCharacterContext.h"
#include "Horo/Gameplay/GameplayErrors.h"
#include "Horo/Gameplay/GameplayNavigationContext.h"
#include "Horo/Gameplay/GameplayPhysicsContext.h"
#include "Horo/Physics/CharacterErrors.h"
#include "Horo/Prefab/PrefabErrors.h"
#include "Horo/Prefab/PrefabSpawnService.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"
#include "Horo/Runtime/Ui/RuntimeUiClient.h"

#include <algorithm>
#include <unordered_map>
#include <utility>

namespace Horo::Gameplay {
    namespace BehaviorRuntimeDetail {
        [[nodiscard]] inline GameplayEntityRef ToGameplay(const Runtime::EntityRef entity) noexcept {
            return {entity.runtime.value, entity.entity.index, entity.entity.generation};
        }

        [[nodiscard]] inline Runtime::EntityRef ToRuntime(const GameplayEntityRef entity) noexcept {
            return {Runtime::SceneRuntimeId{entity.scene}, Runtime::EntityId{entity.index, entity.generation}};
        }

        /** @brief Validates supplied runtime fields against the frozen provider schema before group publication. */
        [[nodiscard]] inline Result<void> ValidateSpawnSchema(const BehaviorComponent &component, const BehaviorDescriptor &descriptor) {
            if (component.schemaVersion != descriptor.schemaVersion)
                return Result<void>::Failure(
                    MakeError(GameplayErrors::InvalidBehaviorComponent, "Spawned behavior schema version mismatch."));
            for (const auto &field : component.fields) {
                const auto expected = std::ranges::find(descriptor.fields, field.name, &BehaviorFieldDescriptor::name);
                if (expected == descriptor.fields.end() || expected->defaultValue.index() != field.value.index())
                    return Result<void>::Failure(
                        MakeError(GameplayErrors::InvalidBehaviorComponent, "Spawned behavior field schema mismatch."));
            }
            return Result<void>::Success();
        }

    }  // namespace BehaviorRuntimeDetail

    struct BehaviorRuntime::Impl {
        struct EventQueue {
            explicit EventQueue(const std::size_t maximum) : maximum(maximum) {}

            [[nodiscard]] Result<void> Publish(GameplayEvent event) {
                if (!event.type.IsValid() || event.schemaVersion == 0 || event.fields.size() > MaximumBehaviorFields)
                    return Result<void>::Failure(MakeError(GameplayErrors::InvalidEvent));
                if (next.size() >= maximum)
                    return Result<void>::Failure(MakeError(GameplayErrors::EventQueueFull));
                next.push_back(std::move(event));
                return Result<void>::Success();
            }

            void BeginTick() {
                current = std::move(next);
                next.clear();
            }

            std::size_t maximum;
            std::vector<GameplayEvent> current;
            std::vector<GameplayEvent> next;
        };

        struct Instance {
            Runtime::EntityRef entity;
            BehaviorComponent component;
            BehaviorFactoryBinding factory;
            IBehaviorInstance *implementation{};
            bool created{};
            bool enabledCallbackActive{};
            bool started{};
            bool destroyed{};
            std::shared_ptr<const GameplayNavigationContext> navigation;
            std::shared_ptr<const GameplayPrefabContext> prefabs;
            std::shared_ptr<const GameplayVfxContext> vfx;
        };

        struct ContextBackend final : Detail::IBehaviorContextBackend {
            ContextBackend(Impl &runtime, Instance &instance, const std::span<const GameplayInputAction> input,
                           Runtime::SceneCommandBuffer &commands, const bool allowSimulationMutation = true) noexcept
                : runtime(runtime), instance(instance), input(input), commands(commands), allowSimulationMutation(allowSimulationMutation) {
                if (allowSimulationMutation)
                    vfxEntered = Detail::GameplayVfxHostAccess::EnterCallback(instance.vfx);
            }

            ContextBackend(const ContextBackend &) = delete;
            ContextBackend &operator=(const ContextBackend &) = delete;

            ~ContextBackend() override {
                if (vfxEntered)
                    Detail::GameplayVfxHostAccess::LeaveCallback(instance.vfx);
            }

            Impl &runtime;
            Instance &instance;
            BehaviorFixedEvidence *fixedEvidence{}; /**< Caller-owned opt-in diagnostic, valid only during fixed dispatch. */
            const Accessibility::IColorAccessibilityQuery *colorAccessibility{};
            std::span<const GameplayInputAction> input;
            Runtime::SceneCommandBuffer &commands;
            bool allowSimulationMutation{true};
            bool vfxEntered{};

            [[nodiscard]] const Accessibility::IColorAccessibilityQuery *ColorAccessibility() const noexcept override {
                return colorAccessibility;
            }

            [[nodiscard]] std::shared_ptr<const GameplayVfxContext> VfxContext() const noexcept override {
                return instance.vfx;
            }

            [[nodiscard]] std::shared_ptr<const GameplayAnimationContext> AnimationContext() const noexcept override {
                if (!allowSimulationMutation)
                    return {};
                const auto &typeId = instance.component.typeId;
                const auto exact = std::ranges::lower_bound(runtime.animationBehaviors, typeId, {}, &BehaviorAnimationGrant::type);
                if (exact != runtime.animationBehaviors.end() && exact->type == typeId)
                    return exact->context;
                if (!runtime.animation)
                    return {};
                const auto module = runtime.animation->ModuleId();
                const auto type = std::string_view{instance.component.typeId.Value()};
                if (type.size() <= module.size() || !type.starts_with(module) || type[module.size()] != '.')
                    return {};
                return runtime.animation;
            }

            [[nodiscard]] GameplayEntityRef Entity() const noexcept override {
                return BehaviorRuntimeDetail::ToGameplay(instance.entity);
            }

            [[nodiscard]] BehaviorInstanceId InstanceId() const noexcept override {
                return instance.component.instanceId;
            }

            [[nodiscard]] std::span<const BehaviorField> Fields() const noexcept override {
                return instance.component.fields;
            }

            [[nodiscard]] std::span<const GameplayInputAction> InputActions() const noexcept override {
                return input;
            }

            [[nodiscard]] Result<Math::Transform> LocalTransform() const override {
                const Result<Runtime::RuntimeEntityView> view = runtime.SceneView().Get(instance.entity);
                if (view.HasError())
                    return Result<Math::Transform>::Failure(view.ErrorValue());
                return Result<Math::Transform>::Success(*view.Value().localTransform);
            }

            [[nodiscard]] Result<void> SetLocalTransform(const Math::Transform &transform) override {
                if (!allowSimulationMutation || transform.TryToMatrix().HasError())
                    return Result<void>::Failure(
                        MakeError(GameplayErrors::InvalidBehaviorComponent, "This lifecycle phase cannot mutate simulation transforms."));
                commands.SetLocalTransform(instance.entity, transform);
                if (fixedEvidence) {
                    if (fixedEvidence->transformCount < fixedEvidence->transforms.size())
                        fixedEvidence->transforms[fixedEvidence->transformCount++] = {instance.entity, transform};
                    else
                        fixedEvidence->truncated = true;
                }
                return Result<void>::Success();
            }

            [[nodiscard]] Result<void> Publish(GameplayEvent event) override {
                if (event.target && (!event.target->IsValid() || event.target->scene != instance.entity.runtime.value))
                    return Result<void>::Failure(MakeError(GameplayErrors::InvalidEvent));
                return runtime.events.Publish(std::move(event));
            }

            [[nodiscard]] std::shared_ptr<const GameplayNavigationContext> NavigationContext() const noexcept override {
                if (runtime.navigation && !instance.component.typeId.Value().starts_with(runtime.navigation->Binding().moduleId + "."))
                    return {};
                return instance.navigation ? instance.navigation : runtime.navigation;
            }

            [[nodiscard]] std::shared_ptr<const GameplayPhysicsContext> PhysicsContext() const noexcept override {
                if (runtime.physics && !runtime.physics->Binding().moduleId.empty() &&
                    !instance.component.typeId.Value().starts_with(runtime.physics->Binding().moduleId + "."))
                    return {};
                return runtime.physics;
            }

            [[nodiscard]] std::shared_ptr<const Runtime::Ui::RuntimeUiClient> RuntimeUiContext() const noexcept override {
                if (!runtime.runtimeUi)
                    return {};
                const auto &moduleId = runtime.runtimeUi->Grant().moduleId;
                const auto &type = instance.component.typeId.Value();
                return type.size() > moduleId.size() && type.starts_with(moduleId) && type[moduleId.size()] == '.' ? runtime.runtimeUi
                                                                                                                   : nullptr;
            }

            [[nodiscard]] std::shared_ptr<const GameplayCharacterContext> CharacterContext() const noexcept override {
                if (runtime.character && !runtime.character->Binding().moduleId.empty()) {
                    const auto &principal = runtime.character->Binding().moduleId;
                    const auto &type = instance.component.typeId.Value();
                    if (!type.starts_with(principal) || type.size() <= principal.size() || type[principal.size()] != '.')
                        return {};
                }
                return runtime.character;
            }

            [[nodiscard]] std::shared_ptr<const GameplayPrefabContext> PrefabContext() const noexcept override {
                if (!allowSimulationMutation)
                    return {};
                return instance.prefabs;
            }
        };

        Impl(Runtime::RuntimeScene &ownedScene, const BehaviorRegistry &registry, const BehaviorRuntimeLimits limits,
             std::shared_ptr<void> generationLease)
            : scene(&ownedScene), registry(registry), limits(limits), events(limits.maximumQueuedEvents),
              generationLease(std::move(generationLease)), sceneIdentity(ownedScene.View().RuntimeId()) {}

        Impl(Runtime::RuntimeSceneService &sceneService, const BehaviorRegistry &registry, const BehaviorRuntimeLimits limits,
             std::shared_ptr<void> generationLease)
            : scenes(&sceneService), registry(registry), limits(limits), events(limits.maximumQueuedEvents),
              generationLease(std::move(generationLease)), sceneIdentity(sceneService.ActiveScene()->RuntimeId()) {}

        /** @brief Borrows the exact current service incarnation; retirement never dereferences an old Scene. */
        [[nodiscard]] Runtime::RuntimeSceneView SceneView() const noexcept {
            return scene ? scene->View() : scenes->ActiveScene().value_or(Runtime::RuntimeSceneView{});
        }

        /** @brief Routes simulation changes through the selected Scene owner. */
        [[nodiscard]] Result<void> CommitCommands(Runtime::SceneCommandBuffer commands) const {
            if (commands.Empty())
                return Result<void>::Success();
            if (scenes)
                return QueueServiceCommands(std::move(commands));
            auto committed = scene->Commit(commands);
            return committed.HasError() ? Result<void>::Failure(committed.ErrorValue()) : Result<void>::Success();
        }

        [[nodiscard]] Result<void> QueueServiceCommands(Runtime::SceneCommandBuffer commands) const {
            if (!vfx)
                return scenes->QueueStructuralCommands(std::move(commands));
            auto tracked = scenes->QueueTrackedStructuralCommands(std::move(commands));
            if (tracked.HasError())
                return Result<void>::Failure(tracked.ErrorValue());
            vfxStructuralReceipt = std::move(tracked).Value();
            return Result<void>::Success();
        }

        /** @brief Reports fixed-step publication evidence only after nonempty commands are accepted. */
        [[nodiscard]] Result<void> CommitFixedCommands(Runtime::SceneCommandBuffer &&commands, BehaviorFixedEvidence *evidence) const {
            if (commands.Empty())
                return Result<void>::Success();
            if (auto committed = CommitCommands(std::move(commands)); committed.HasError())
                return committed;
            if (evidence != nullptr)
                evidence->sceneCommandsQueued = true;
            return Result<void>::Success();
        }

        [[nodiscard]] Result<void> InstantiateEntityBehaviors(const Runtime::RuntimeEntityView &entity,
                                                              std::unordered_map<std::string_view, std::size_t> &multiplicity) {
            for (const BehaviorComponent &component : entity.components->behaviors) {
                if (instances.size() >= limits.maximumInstances)
                    return Result<void>::Failure(
                        MakeError(GameplayErrors::InvalidBehaviorComponent, "Scene behavior instance budget was exceeded."));
                const BehaviorRegistration *registration = registry.Find(component.typeId);
                if (registration == nullptr)
                    return Result<void>::Failure(MakeError(GameplayErrors::BehaviorNotRegistered,
                                                           "Scene references unavailable behavior '" + component.typeId.Value() + "'."));
                if (const std::size_t count = ++multiplicity[component.typeId.Value()];
                    count > 1 && !registration->descriptor.allowMultiple)
                    return Result<void>::Failure(MakeError(GameplayErrors::BehaviorMultiplicityViolation));
                IBehaviorInstance *implementation = registration->factory.create(registration->factory.userData);
                if (implementation == nullptr)
                    return Result<void>::Failure(
                        MakeError(GameplayErrors::InvalidBehaviorComponent, "Behavior factory returned no instance."));
                instances.emplace_back(entity.entity, component, registration->factory, implementation);
                if (auto admitted = InitializePrefabContext(instances.back()); admitted.HasError())
                    return admitted;
            }
            return Result<void>::Success();
        }

        /** @brief Derives a callback capability once per attachment, preserving inherited immutable lineage. */
        [[nodiscard]] Result<void> InitializeVfxContext(Instance &instance) const {
            if (!vfx)
                return Result<void>::Success();
            auto child = Detail::GameplayVfxHostAccess::ForEntity(vfx, BehaviorRuntimeDetail::ToGameplay(instance.entity));
            if (child.HasError())
                return Result<void>::Failure(child.ErrorValue());
            Detail::GameplayVfxHostAccess::RevokeClient(instance.vfx);
            instance.vfx = std::move(child).Value();
            return Result<void>::Success();
        }

        /** @brief Binds path-only ownership after the exact entity and Navigation registry have been published. */
        [[nodiscard]] Result<void> InitializeAgentNavigation(Instance &instance) const {
            if (instance.navigation) {
                instance.navigation->Revoke();
                instance.navigation.reset();
            }
            if (!navigation || !navigation->HasBehaviorAgentPaths() ||
                !instance.component.typeId.Value().starts_with(navigation->Binding().moduleId + "."))
                return Result<void>::Success();
            const auto entity = SceneView().Get(instance.entity);
            if (entity.HasError())
                return Result<void>::Failure(entity.ErrorValue());
            const auto &agent = entity.Value().components->navigationAgent;
            if (!agent || !agent->enabled)
                return Result<void>::Success();
            const auto grant = navigation->ForBehaviorEntity(
                {navigation->Binding().scene.scene, instance.entity.entity.index, instance.entity.entity.generation});
            if (grant.HasError())
                return Result<void>::Failure(grant.ErrorValue());
            instance.navigation = grant.Value();
            return Result<void>::Success();
        }

        [[nodiscard]] Result<void> InitializePrefabContext(Instance &instance) const {
            if (auto bound = InitializeAgentNavigation(instance); bound.HasError())
                return bound;
            if (auto bound = InitializeVfxContext(instance); bound.HasError())
                return bound;
            if (!prefabs || !prefabs->Binding().AdmitsBehavior(instance.component.typeId))
                return Result<void>::Success();
            auto context = prefabs->ForEntity(instance.entity);
            if (context.HasError())
                return Result<void>::Failure(context.ErrorValue());
            instance.prefabs = std::move(context).Value();
            return Result<void>::Success();
        }

        [[nodiscard]] Result<void> BuildInstances(bool activate = true) {
            if (!registry.IsFrozen())
                return Result<void>::Failure(
                    MakeError(GameplayErrors::RegistryFrozen, "Behavior registry must be frozen before scene activation."));

            const Runtime::RuntimeSceneView sceneView = SceneView();
            for (std::size_t slot = 0; slot < sceneView.SlotCount(); ++slot) {
                const std::optional<Runtime::RuntimeEntityView> entity = sceneView.EntityAt(slot);
                if (!entity)
                    continue;
                std::unordered_map<std::string_view, std::size_t> multiplicity;
                if (auto res = InstantiateEntityBehaviors(*entity, multiplicity); res.HasError())
                    return res;
            }

            std::ranges::sort(instances, [](const Instance &left, const Instance &right) {
                if (left.component.typeId != right.component.typeId)
                    return left.component.typeId < right.component.typeId;
                if (left.entity.entity.index != right.entity.entity.index)
                    return left.entity.entity.index < right.entity.entity.index;
                return left.component.instanceId < right.component.instanceId;
            });

            return activate ? ActivateInstances(0) : Result<void>::Success();
        }

        /** @brief Activates only newly constructed attachments after their entire entity group is visible. */
        [[nodiscard]] Result<void> ActivateInstances(const std::size_t first) {
            Runtime::SceneCommandBuffer commands;
            for (std::size_t index = first; index < instances.size(); ++index) {
                if (shutdownRequested)
                    return Result<void>::Failure(MakeError(GameplayErrors::InvalidBehaviorComponent));
                Instance &instance = instances[index];
                ContextBackend backend{*this, instance, {}, commands, false};
                BehaviorContext context{backend};
                instance.created = true;
                try {
                    instance.implementation->OnCreate(context);
                } catch (...) {  // NOSONAR(cpp:S2738) Native project callbacks may throw arbitrary exception types.
                    return Result<void>::Failure(MakeError(GameplayErrors::GameplayFactoryFailed, "Behavior OnCreate threw an exception."));
                }
                if (instance.component.enabled) {
                    if (shutdownRequested)
                        return Result<void>::Failure(MakeError(GameplayErrors::InvalidBehaviorComponent));
                    instance.enabledCallbackActive = true;
                    try {
                        instance.implementation->OnEnable(context);
                    } catch (...) {  // NOSONAR(cpp:S2738) Native project callbacks may throw arbitrary exception types.
                        return Result<void>::Failure(
                            MakeError(GameplayErrors::GameplayFactoryFailed, "Behavior OnEnable threw an exception."));
                    }
                }
            }
            if (shutdownRequested)
                return Result<void>::Failure(MakeError(GameplayErrors::InvalidBehaviorComponent));
            if (!commands.Empty()) {
                Result<void> committed = CommitCommands(std::move(commands));
                if (committed.HasError())
                    return Result<void>::Failure(committed.ErrorValue());
            }
            return Result<void>::Success();
        }

        /** @brief Detached metadata; its lifetime excludes concurrent owner-lane runner mutation. */
        struct StructuralCandidate final : Runtime::SceneStructuralCandidate {
            explicit StructuralCandidate(std::shared_ptr<Impl> lifetime)
                : lifetime(std::move(lifetime)), owner(*this->lifetime), scene(owner.SceneView()) {}

            StructuralCandidate(const StructuralCandidate &) = delete;
            StructuralCandidate &operator=(const StructuralCandidate &) = delete;

            ~StructuralCandidate() override {
                owner.structuralPending = false;
                if (owner.shutdownRequested)
                    owner.ShutdownNow();
            }

            [[nodiscard]] Result<void> ValidatePublication() const override {
                if (owner.shutdown || owner.shutdownRequested || !scene.IsCurrent() || !owner.structuralPending)
                    return Result<void>::Failure(
                        MakeError(GameplayErrors::InvalidBehaviorComponent, "Gameplay structural candidate lost its active scene."));
                return Result<void>::Success();
            }

            void Publish() noexcept override {
                published = true;
            }

            [[nodiscard]] Result<void> AfterPublication() override {
                if (!published || notified)
                    return Result<void>::Failure(MakeError(GameplayErrors::InvalidBehaviorComponent));
                notified = true;
                const bool teardownComplete = RetireCommittedAttachments();
                const std::size_t first = owner.instances.size();
                if (auto attached = AttachCommittedInstances(first); attached.HasError())
                    return attached;
                std::ranges::sort(owner.instances, [](const Instance &left, const Instance &right) {
                    if (left.component.typeId != right.component.typeId)
                        return left.component.typeId < right.component.typeId;
                    if (left.entity.entity.index != right.entity.entity.index)
                        return left.entity.entity.index < right.entity.entity.index;
                    return left.component.instanceId < right.component.instanceId;
                });
                return teardownComplete ? Result<void>::Success()
                                        : Result<void>::Failure(MakeError(GameplayErrors::GameplayFactoryFailed,
                                                                          "Retired behavior callbacks failed after structural commit."));
            }

            /** @brief Retires only attachments in the genuinely published aggregate before constructing replacements. */
            [[nodiscard]] bool RetireCommittedAttachments() noexcept {
                bool complete = true;
                for (Instance &instance : owner.instances) {
                    if (std::ranges::find(destroyed, instance.entity) != destroyed.end())
                        complete = owner.RollbackInstance(instance, true) && complete;
                }
                std::erase_if(owner.instances, [](const Instance &instance) {
                    return instance.destroyed;
                });
                return complete;
            }

            /** @brief Constructs and activates the prepared new suffix, retaining the existing exact rollback boundary. */
            [[nodiscard]] Result<void> AttachCommittedInstances(const std::size_t first) {
                struct AttachmentRollback final {
                    StructuralCandidate &candidate;
                    std::size_t firstInstance;
                    std::size_t firstEvent;
                    bool committed{};

                    ~AttachmentRollback() noexcept {
                        if (committed)
                            return;
                        candidate.RollbackAdditions(firstInstance);
                        // FixedUpdate cannot drain pending events during structural notifications.
                        candidate.owner.events.next.resize(firstEvent);
                    }
                } rollback{*this, first, owner.events.next.size()};

                for (Instance &instance : additions) {
                    if (owner.shutdownRequested)
                        return Result<void>::Failure(MakeError(GameplayErrors::GameplayFactoryFailed,
                                                               "Gameplay shutdown requested during structural notifications."));
                    if (auto admitted = owner.InitializePrefabContext(instance); admitted.HasError())
                        return admitted;
                    if (!TryCreateInstance(instance))
                        return Result<void>::Failure(
                            MakeError(GameplayErrors::GameplayFactoryFailed, "Spawned behavior factory threw an exception."));
                    if (instance.implementation == nullptr)
                        return Result<void>::Failure(
                            MakeError(GameplayErrors::GameplayFactoryFailed, "Spawned behavior factory returned no instance."));
                    // Capacity and all component copies were prepared before the aggregate commit fence.
                    owner.instances.push_back(std::move(instance));
                }
                if (auto activated = owner.ActivateInstances(first); activated.HasError())
                    return activated;
                rollback.committed = true;
                return Result<void>::Success();
            }

            /** @brief Contains arbitrary native project factory exceptions without allocating error/rollback state. */
            static bool TryCreateInstance(Instance &instance) noexcept {
                try {
                    instance.implementation = instance.factory.create(instance.factory.userData);
                    return true;
                } catch (...) {
                    return false;
                }
            }

            /** @brief Releases only this group's constructed instances, never revoking the existing runner's capability. */
            void RollbackAdditions(const std::size_t first) noexcept {
                for (std::size_t index = owner.instances.size(); index > first; --index)
                    (void)owner.RollbackInstance(owner.instances[index - 1]);
                owner.instances.resize(first);
            }

            std::shared_ptr<Impl> lifetime;
            Impl &owner;
            Runtime::RuntimeSceneView scene;
            std::vector<Instance> additions;
            std::vector<Runtime::EntityRef> destroyed;
            bool published{};
            bool notified{};
        };

        /** @brief Explicit Gameplay participant borrowing this scene's existing runner, not a replacement population. */
        struct StructuralParticipant final : Runtime::SceneStructuralParticipant {
            explicit StructuralParticipant(std::shared_ptr<Impl> lifetime) : lifetime(std::move(lifetime)), owner(*this->lifetime) {}

            [[nodiscard]] Runtime::SceneStructuralOwner Owner() const noexcept override {
                return Runtime::SceneStructuralOwner::Gameplay;
            }

            [[nodiscard]] Result<std::unique_ptr<Runtime::SceneStructuralCandidate>> Prepare(
                const Runtime::RuntimeSceneView &active, const std::span<const Runtime::RuntimeEntityView> created,
                const std::span<const Runtime::EntityRef> destroyed) override {
                if (owner.shutdown || owner.shutdownRequested || owner.structuralPending || !active.IsCurrent() ||
                    active.RuntimeId() != owner.sceneIdentity || active.RuntimeId() != owner.SceneView().RuntimeId())
                    return Result<std::unique_ptr<Runtime::SceneStructuralCandidate>>::Failure(
                        MakeError(GameplayErrors::InvalidBehaviorComponent, "Gameplay runner cannot admit this Scene transaction."));
                auto candidate = std::make_unique<StructuralCandidate>(lifetime);
                candidate->destroyed.assign(destroyed.begin(), destroyed.end());
                const std::size_t retiring = std::ranges::count_if(owner.instances, [&](const Instance &instance) {
                    return std::ranges::find(destroyed, instance.entity) != destroyed.end();
                });
                for (const Runtime::RuntimeEntityView &entity : created) {
                    if (entity.components == nullptr || entity.entity.runtime != active.RuntimeId())
                        return Result<std::unique_ptr<Runtime::SceneStructuralCandidate>>::Failure(
                            MakeError(GameplayErrors::InvalidBehaviorComponent));
                    if (auto prepared = PrepareEntity(entity, *candidate, destroyed, retiring); prepared.HasError())
                        return Result<std::unique_ptr<Runtime::SceneStructuralCandidate>>::Failure(prepared.ErrorValue());
                }
                owner.instances.reserve(owner.instances.size() + candidate->additions.size());
                owner.structuralPending = true;
                return Result<std::unique_ptr<Runtime::SceneStructuralCandidate>>::Success(std::move(candidate));
            }

            /** @brief Validates one entity's attachment identities, multiplicity and live budget before any callback. */
            Result<void> PrepareEntity(const Runtime::RuntimeEntityView &entity, StructuralCandidate &candidate,
                                       const std::span<const Runtime::EntityRef> destroyed, const std::size_t retiring) const {
                std::unordered_map<std::string_view, std::size_t> multiplicity;
                for (const BehaviorComponent &component : entity.components->behaviors) {
                    if (auto valid = ValidateBehaviorComponent(component); valid.HasError())
                        return Result<void>::Failure(valid.ErrorValue());
                    const BehaviorRegistration *registration = owner.registry.Find(component.typeId);
                    if (registration == nullptr)
                        return Result<void>::Failure(MakeError(GameplayErrors::BehaviorNotRegistered));
                    if (auto schema = BehaviorRuntimeDetail::ValidateSpawnSchema(component, registration->descriptor); schema.HasError())
                        return schema;
                    if (const auto sameIdentity = [&component, destroyed](const Instance &existing) {
                        return existing.component.instanceId == component.instanceId &&
                               std::ranges::find(destroyed, existing.entity) == destroyed.end();
                    }; std::ranges::any_of(owner.instances, sameIdentity) || std::ranges::any_of(candidate.additions, sameIdentity))
                        return Result<void>::Failure(MakeError(GameplayErrors::InvalidBehaviorInstanceId));
                    if (++multiplicity[component.typeId.Value()] > 1 && !registration->descriptor.allowMultiple)
                        return Result<void>::Failure(MakeError(GameplayErrors::BehaviorMultiplicityViolation));
                    if (owner.instances.size() - retiring + candidate.additions.size() >= owner.limits.maximumInstances)
                        return Result<void>::Failure(
                            MakeError(GameplayErrors::InvalidBehaviorComponent, "Scene behavior instance budget was exceeded."));
                    candidate.additions.emplace_back(entity.entity, component, registration->factory);
                }
                return Result<void>::Success();
            }

            std::shared_ptr<Impl> lifetime;
            Impl &owner;
        };

        [[nodiscard]] bool RollbackInstance(Instance &instance, const bool committedRetirement = false) noexcept {
            if (instance.navigation)
                instance.navigation->Revoke();
            if (committedRetirement)
                Detail::GameplayVfxHostAccess::RetireEntityClient(instance.vfx);
            bool complete = true;
            if (instance.created) {
                Runtime::SceneCommandBuffer commands;
                ContextBackend backend{*this, instance, {}, commands, false};
                BehaviorContext context{backend};
                if (instance.enabledCallbackActive) {
                    try {
                        instance.implementation->OnDisable(context);
                    } catch (...) {  // NOSONAR(cpp:S1181) Project callback containment must complete destruction.
                        complete = false;
                        LOG_WARN("gameplay.runtime", "Behavior OnDisable threw during teardown; destruction will continue.");
                    }
                }
                try {
                    instance.implementation->OnDestroy(context);
                } catch (...) {  // NOSONAR(cpp:S1181) Project callback containment must release the factory instance.
                    complete = false;
                    LOG_WARN("gameplay.runtime", "Behavior OnDestroy threw during teardown; factory instance will still be released.");
                }
            }
            if (!committedRetirement)
                Detail::GameplayVfxHostAccess::RevokeClient(instance.vfx);
            instance.factory.destroy(instance.factory.userData, instance.implementation);
            instance.destroyed = true;
            return complete;
        }

        /** @brief Tears down after structural notification references have left their callback scope. */
        void ShutdownNow() noexcept {
            if (shutdown)
                return;
            shutdown = true;
            if (animationLifetime)
                animationLifetime->RequestCancellation();
            Detail::GameplayVfxHostAccess::RevokeClient(vfx);
            if (character)
                character->Revoke();
            if (navigation)
                navigation->Revoke();
            if (runtimeUi)
                runtimeUi->Revoke();
            if (physics)
                physics->Revoke();
            if (prefabs)
                prefabs->Revoke();
            for (auto iterator = instances.rbegin(); iterator != instances.rend(); ++iterator) {
                (void)RollbackInstance(*iterator);
            }
            instances.clear();
            events.current.clear();
            events.next.clear();
        }

        bool inactive{};
        Runtime::RuntimeScene *scene{};
        Runtime::RuntimeSceneService *scenes{};
        const BehaviorRegistry &registry;
        BehaviorRuntimeLimits limits;
        EventQueue events;
        std::shared_ptr<void> generationLease;
        Runtime::SceneRuntimeId sceneIdentity;
        std::shared_ptr<const Runtime::Ui::RuntimeUiClient> runtimeUi;
        std::shared_ptr<const GameplayPhysicsContext> physics;
        std::shared_ptr<const GameplayCharacterContext> character;
        std::shared_ptr<const GameplayNavigationContext> navigation;
        std::shared_ptr<const GameplayPrefabContext> prefabs;
        std::shared_ptr<const GameplayVfxContext> vfx;
        std::shared_ptr<const GameplayAnimationContext> animation;
        std::vector<BehaviorAnimationGrant> animationBehaviors;
        std::optional<CancellationSource> animationLifetime;
        mutable std::shared_ptr<const Runtime::SceneStructuralReceipt> vfxStructuralReceipt;
        std::vector<Instance> instances;
        bool shutdown{};
        bool structuralPending{};
        bool shutdownRequested{};
        bool fixedDispatchActive{}; /**< Fences the event queue and preference snapshot during fixed callbacks. */
    };

}  // namespace Horo::Gameplay
