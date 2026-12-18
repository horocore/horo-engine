#include "EditorPlaySaveHostCapture.h"

#include "EditorPlaySavePhysicsServices.h"
#include "EditorPlaySavePrefabServices.h"
#include "Horo/Gameplay/SaveGameplayPersistence.h"

#include <algorithm>
#include <set>
#include <tuple>

namespace Horo::Application::Internal {
    namespace {
        using namespace Runtime;
        constexpr std::size_t MaximumEntities = 16'384;
        constexpr std::size_t MaximumPayloadBytes = 8U << 20U;

        /** @brief Rejects state belonging to physical owners which have not supplied a canonical save adapter. */
        bool PhysicalState(const RuntimeComponentSet &c) noexcept {
            return c.rigidBody || !c.colliders.empty() || !c.physicsConstraints.empty();
        }

        /** @brief Recognizes fields requiring the Navigation owner. */
        bool NavigationState(const RuntimeComponentSet &c) noexcept {
            return c.navigationSurface || c.navigationRegion || c.navigationModifier || c.navigationLink || c.navigationAgent;
        }

        /** @brief Exact declaration of separately covered peer state for a core Scene operation. */
        struct PeerCoverage final {
            bool physics{};
            bool ai{};
            bool character{};
        };

        std::optional<PeerCoverage> ReadCoverage(PlaySavePhysicsReadPolicy physics, bool ai) noexcept {
            using enum PlaySavePhysicsReadPolicy;
            switch (physics) {
                case Unavailable:
                    return PeerCoverage{.ai = ai};
                case CanonicalRecordRequired:
                    return PeerCoverage{.physics = true, .ai = ai};
                case PairedCharacterRequired:
                    return PeerCoverage{.physics = true, .ai = ai, .character = true};
            }
            return std::nullopt;
        }

        /** @brief Compares every immutable durable descriptor field without substituting a digest for identity. */
        bool SameDescriptor(const GameplayPersistenceDescriptor &a, const GameplayPersistenceDescriptor &b) noexcept {
            return std::tie(a.participant, a.record, a.owner, a.moduleId, a.moduleVersion) ==
                   std::tie(b.participant, b.record, b.owner, b.moduleId, b.moduleVersion);
        }

        /** @brief Requires a real admitted native installation and its exact source/schema before allowing behavior state. */
        bool CoversBehavior(const Editor::PlaySaveGameplayBinding &binding, const Gameplay::BehaviorTypeId &type) noexcept {
            if (!binding.installation.CanUse() || !binding.adapter)
                return false;
            const auto *owner = std::get_if<Gameplay::BehaviorTypeId>(&binding.declaration.ownerIdentity);
            return owner && *owner == type && SameDescriptor(binding.declaration.descriptor, binding.installation.Descriptor()) &&
                   SameDescriptor(binding.declaration.descriptor, binding.adapter->Descriptor());
        }

        /** @brief Every active behavior needs an actual registered source; Lua and undeclared state gain no implicit support. */
        bool BehaviorsCovered(const RuntimeComponentSet &components, std::span<const Editor::PlaySaveGameplayBinding> gameplay) {
            return std::ranges::all_of(components.behaviors, [&](const auto &behavior) {
                return std::ranges::any_of(gameplay, [&](const auto &binding) {
                    return CoversBehavior(binding, behavior.typeId);
                });
            });
        }

        /** @brief Rejects native peer fields for which this host profile has no canonical adapter; no metadata grants coverage. */
        bool UnsupportedPeerState(const RuntimeComponentSet &c, PeerCoverage coverage) {
            return (c.characterController && (!coverage.character || !c.characterController->enabled)) ||
                   (!coverage.physics && PhysicalState(c)) || NavigationState(c) || (!coverage.ai && (c.aiAgent || c.aiController)) ||
                   c.animation || c.audioSource || c.audioListener || c.uiCanvas || !c.gameplayComponents.empty();
        }

        /** @brief Required peer state cannot disappear behind a successful core Scene record. */
        bool UnregisteredState(const RuntimeComponentSet &c, std::span<const Editor::PlaySaveGameplayBinding> gameplay,
                               PeerCoverage coverage) {
            return UnsupportedPeerState(c, coverage) || !BehaviorsCovered(c, gameplay);
        }

        /** @brief Identifies unsupported content without claiming that a source descriptor is live subsystem state. */
        Error Unsupported() {
            return MakeError(SaveErrors::RestoreParticipantInvalid, "This Play world requires a registered save/restore adapter "
                                                                    "for runtime-spawned or subsystem-owned state.");
        }

        /** @brief Retains all exact asset requirements and only still-present legacy migration evidence. */
        Result<void> BaselineRequirements(SceneDefinitionBuilder &builder, const RuntimeSceneDefinition &baseline,
                                          const RuntimeSceneView &scene) {
            for (const auto &asset : baseline.AssetDependencies())
                if (auto result = builder.RequireAsset(asset); result.HasError())
                    return result;
            for (const auto &evidence : baseline.TriggerVolumeEvidence())
                if (scene.Find(evidence.object))
                    if (auto result = builder.RequireTriggerVolume(evidence); result.HasError())
                        return result;
            return Result<void>::Success();
        }

        /** @brief Requires complete current core views before copying any entity value. */
        bool HasCoreValues(const RuntimeEntityView &entity) noexcept {
            return entity.authoredObject && entity.localTransform && entity.components && entity.primitiveMesh;
        }

        /** @brief Copies one real entity and translates its parent through current authored provenance. */
        Result<RuntimeEntityDefinition> CaptureEntity(const RuntimeSceneView &scene, const RuntimeEntityView &entity,
                                                      std::span<const Editor::PlaySaveGameplayBinding> gameplay, PeerCoverage coverage) {
            using Outcome = Result<RuntimeEntityDefinition>;
            if (!HasCoreValues(entity))
                return Outcome::Failure(Unsupported());
            if (UnregisteredState(*entity.components, gameplay, coverage) || !entity.groupReferences.empty() ||
                !entity.groupSpawnLineage.empty())
                return Outcome::Failure(Unsupported());
            std::optional<SceneObjectId> parent;
            if (entity.parent) {
                const auto current = scene.Get(*entity.parent);
                if (current.HasError())
                    return Outcome::Failure(current.ErrorValue());
                if (!current.Value().authoredObject)
                    return Outcome::Failure(Unsupported());
                parent = current.Value().authoredObject;
            }
            return Outcome::Success({*entity.authoredObject, parent, *entity.localTransform, *entity.primitiveMesh, *entity.components});
        }

        /** @brief Dynamic existence is owned by the same canonical inventory and all subsystem state still requires actual adapters. */
        Result<void> CaptureDynamic(const RuntimeEntityView &entity, const PersistentEntityIdentityMap &inventory,
                                    std::span<const Editor::PlaySaveGameplayBinding> gameplay, PeerCoverage coverage) {
            auto identity = inventory.Find(entity.entity);
            if (identity.HasError())
                return Result<void>::Failure(identity.ErrorValue());
            const auto records = inventory.Records();
            if (const auto record = std::ranges::find(records, identity.Value(), &PersistentEntityRecord::identity);
                record == records.end() || !std::holds_alternative<SpawnedPersistentEntityProvenance>(record->provenance) ||
                !entity.components || UnregisteredState(*entity.components, gameplay, coverage))
                return Result<void>::Failure(Unsupported());
            return Result<void>::Success();
        }

        /** @brief Freezes current typed values only after bounds and actual Scene identity have been admitted. */
        Result<RuntimeSceneDefinition> CaptureDefinition(const RuntimeSceneView &scene, const RuntimeSceneDefinition &baseline,
                                                         std::span<const Editor::PlaySaveGameplayBinding> gameplay,
                                                         const PersistentEntityIdentityMap *inventory, PeerCoverage coverage) {
            SceneDefinitionBuilder builder(baseline.Id(), baseline.Revision());
            for (std::size_t index = 0; index < scene.SlotCount(); ++index) {
                const auto entity = scene.EntityAt(index);
                if (!entity)
                    continue;
                if (!entity->authoredObject && inventory) {
                    if (auto admitted = CaptureDynamic(*entity, *inventory, gameplay, coverage); admitted.HasError())
                        return Result<RuntimeSceneDefinition>::Failure(admitted.ErrorValue());
                    continue;
                }
                auto captured = CaptureEntity(scene, *entity, gameplay, coverage);
                if (captured.HasError())
                    return Result<RuntimeSceneDefinition>::Failure(captured.ErrorValue());
                builder.Add(std::move(captured).Value());
            }
            if (auto required = BaselineRequirements(builder, baseline, scene); required.HasError())
                return Result<RuntimeSceneDefinition>::Failure(required.ErrorValue());
            return std::move(builder).Build();
        }

        /** @brief Checks complete authored-origin coverage without deriving persistent IDs from transient entities. */
        bool InventoryMatches(const RuntimeSceneDefinition &baseline, std::span<const PersistentEntityRecord> records) {
            std::set<SceneObjectId> objects;
            for (const auto &entity : baseline.Entities())
                objects.insert(entity.object);
            for (const auto &record : records) {
                const auto *authored = std::get_if<AuthoredPersistentEntityProvenance>(&record.provenance);
                if (!authored || authored->scene != baseline.Id() || objects.erase(authored->object) != 1)
                    return false;
            }
            return objects.empty();
        }

        /** @brief Verifies durable bindings cover every current entity and retain absent authored records as explicit tombstones. */
        Result<PersistentEntityIdentityMap> CaptureIdentities(const RuntimeSceneView &scene, const RuntimeSceneDefinition &baseline,
                                                              std::span<const PersistentEntityRecord> source, std::size_t liveCount) {
            using Outcome = Result<PersistentEntityIdentityMap>;
            if (source.size() != baseline.Entities().size() || source.size() > MaximumEntities || !InventoryMatches(baseline, source))
                return Outcome::Failure(Unsupported());
            std::vector<PersistentEntityRecord> records(source.begin(), source.end());
            std::vector<PersistentEntityRuntimeBinding> bindings;
            bindings.reserve(liveCount);
            for (auto &record : records) {
                const auto *authored = std::get_if<AuthoredPersistentEntityProvenance>(&record.provenance);
                if (!authored || authored->scene != baseline.Id())
                    return Outcome::Failure(Unsupported());
                const auto entity = scene.Find(authored->object);
                record.disposition = entity ? PersistentEntityDisposition::Live : PersistentEntityDisposition::Tombstone;
                if (entity)
                    bindings.emplace_back(record.identity, record.generation, *entity);
            }
            if (bindings.size() != liveCount)
                return Outcome::Failure(Unsupported());
            return PersistentEntityIdentityMap::Create(scene.RuntimeId(), records, bindings, MaximumEntities);
        }
    }  // namespace

    /** @copydoc PlaySaveSceneParticipant */
    Runtime::SaveParticipantId PlaySaveSceneParticipant() {
        return Runtime::SaveParticipantId::Parse("horo.editor.play.scene.v1").Value();
    }

    /** @copydoc PlaySaveSceneRecord */
    Runtime::SaveRecordId PlaySaveSceneRecord() {
        return Runtime::SaveRecordId::Parse("eed9901c-f8ad-4db9-97c0-abde392deba4").Value();
    }

    /** @copydoc PlaySaveSceneDescriptor */
    Runtime::CanonicalStateParticipantDescriptor PlaySaveSceneDescriptor() {
        return {.participant = PlaySaveSceneParticipant(),
                .schemaVersion = Runtime::ParticipantSchemaVersion::Create(1).Value(),
                .scope = Runtime::SaveParticipantScope::RuntimeScene,
                .roles = Runtime::SaveParticipantRole::Capture,
                .required = true,
                .limits = {MaximumPayloadBytes, 1, 8},
                .dependencies = {},
                .ownedRecords = {PlaySaveSceneRecord()}};
    }

    /** @copydoc ValidatePlaySaveCoreState */
    Result<void> ValidatePlaySaveCoreState(const Runtime::RuntimeSceneDefinition &definition,
                                           std::span<const Editor::PlaySaveGameplayBinding> gameplay,
                                           const PlaySavePhysicsCaptureCoverage *physics, RuntimeSceneView scene) {
        if (definition.Entities().size() > MaximumEntities)
            return Result<void>::Failure(MakeError(Runtime::SaveErrors::CaptureBudgetExceeded));
        for (const auto &entity : definition.Entities())
            if (UnregisteredState(entity.components, gameplay,
                                  {.physics = physics && physics->Matches(scene),
                                   .character = physics && physics->CoversCharacters(scene)}))
                return Result<void>::Failure(Unsupported());
        return Result<void>::Success();
    }

    /** @copydoc ValidatePlaySaveCurrentScope */
    Result<void> ValidatePlaySaveCurrentScope(Runtime::RuntimeSceneView scene, std::span<const Editor::PlaySaveGameplayBinding> gameplay,
                                              PlaySavePhysicsReadPolicy physics, bool aiRecord) {
        const auto coverage = ReadCoverage(physics, aiRecord);
        if (!coverage)
            return Result<void>::Failure(Unsupported());
        if (!scene.IsCurrent() || scene.SlotCount() > MaximumEntities || scene.BaselineCount() != 0)
            return Result<void>::Failure(MakeError(Runtime::SaveErrors::CaptureContextInvalid));
        for (std::size_t slot = 0; slot < scene.SlotCount(); ++slot) {
            const auto entity = scene.EntityAt(slot);
            if (!entity)
                continue;
            if (!entity->components)
                return Result<void>::Failure(Unsupported());
            if (UnregisteredState(*entity->components, gameplay, *coverage))
                return Result<void>::Failure(Unsupported());
        }
        return Result<void>::Success();
    }

    /** @copydoc ValidatePlaySaveCoreReadState */
    Result<void> ValidatePlaySaveCoreReadState(const Runtime::RuntimeSceneDefinition &definition,
                                               std::span<const Editor::PlaySaveGameplayBinding> gameplay, PlaySavePhysicsReadPolicy physics,
                                               bool aiRecord) {
        const auto coverage = ReadCoverage(physics, aiRecord);
        if (!coverage)
            return Result<void>::Failure(Unsupported());
        if (definition.Entities().size() > MaximumEntities)
            return Result<void>::Failure(Unsupported());
        for (const auto &entity : definition.Entities())
            if (UnregisteredState(entity.components, gameplay, *coverage))
                return Result<void>::Failure(Unsupported());
        return Result<void>::Success();
    }

    /** @copydoc ValidatePlaySaveCoreStructure */
    Result<void> ValidatePlaySaveCoreStructure(const Runtime::RuntimeSceneDefinition &definition, PlaySavePhysicsReadPolicy physics,
                                               bool aiRecord) {
        const auto coverage = ReadCoverage(physics, aiRecord);
        if (!coverage)
            return Result<void>::Failure(Unsupported());
        if (definition.Entities().size() > MaximumEntities)
            return Result<void>::Failure(MakeError(Runtime::SaveErrors::CaptureBudgetExceeded));
        for (const auto &entity : definition.Entities())
            if (UnsupportedPeerState(entity.components, *coverage))
                return Result<void>::Failure(Unsupported());
        return Result<void>::Success();
    }

    /** @copydoc CapturePlaySaveIdentities */
    Result<Runtime::PersistentEntityIdentityMap> CapturePlaySaveIdentities(Runtime::RuntimeSceneView scene,
                                                                           const Runtime::RuntimeSceneDefinition &baseline,
                                                                           std::span<const Runtime::PersistentEntityRecord> identities) {
        using Outcome = Result<Runtime::PersistentEntityIdentityMap>;
        if (!scene.IsCurrent() || scene.DefinitionId() != baseline.Id() || scene.DefinitionRevision() != baseline.Revision())
            return Outcome::Failure(MakeError(Runtime::SaveErrors::CaptureContextInvalid));
        if (scene.SlotCount() > MaximumEntities || scene.BaselineCount() != 0)
            return Outcome::Failure(Unsupported());
        std::size_t live = 0;
        for (std::size_t slot = 0; slot < scene.SlotCount(); ++slot)
            live += scene.EntityAt(slot).has_value() ? 1U : 0U;
        return CaptureIdentities(scene, baseline, identities, live);
    }

    /** @copydoc CapturePlaySaveScene */
    Result<PlaySaveSceneState> CapturePlaySaveScene(Runtime::RuntimeSceneView scene, const Runtime::RuntimeSceneDefinition &baseline,
                                                    std::span<const Runtime::PersistentEntityRecord> identities,
                                                    std::span<const Editor::PlaySaveGameplayBinding> gameplay,
                                                    const Runtime::PersistentEntityIdentityMap *inventory,
                                                    const PlaySavePhysicsCaptureCoverage *physics, bool aiRecord) {
        using Outcome = Result<PlaySaveSceneState>;
        if (!scene.IsCurrent() || scene.DefinitionId() != baseline.Id() || scene.DefinitionRevision() != baseline.Revision())
            return Outcome::Failure(MakeError(Runtime::SaveErrors::CaptureContextInvalid));
        if (scene.SlotCount() > MaximumEntities || scene.BaselineCount() != 0)
            return Outcome::Failure(Unsupported());
        const bool character = physics && physics->CoversCharacters(scene);
        auto definition =
            CaptureDefinition(scene, baseline, gameplay, inventory, {physics && physics->Matches(scene), aiRecord, character});
        if (definition.HasError())
            return Outcome::Failure(definition.ErrorValue());
        const auto map = CaptureIdentities(scene, baseline, identities, definition.Value().Entities().size());
        if (map.HasError())
            return Outcome::Failure(map.ErrorValue());
        return Outcome::Success({.definition = std::move(definition).Value(),
                                 .identities = {map.Value().Records().begin(), map.Value().Records().end()},
                                 .characterSceneRevision = character ? scene.StructuralRevision() : 0});
    }

    /** @copydoc PlaySaveSceneCapture::PlaySaveSceneCapture */
    PlaySaveSceneCapture::PlaySaveSceneCapture(Runtime::RuntimeSceneService &scenes, Runtime::RuntimeSceneDefinition baseline,
                                               std::vector<Runtime::PersistentEntityRecord> identities,
                                               std::weak_ptr<const std::vector<Editor::PlaySaveGameplayBinding>> gameplay,
                                               std::shared_ptr<PlaySavePrefabServices> prefabs,
                                               std::shared_ptr<PlaySavePhysicsServices> physics, bool aiRecord)
        : scenes_(scenes), baseline_(std::move(baseline)), identities_(std::move(identities)), gameplay_(std::move(gameplay)),
          prefabs_(std::move(prefabs)), physics_(std::move(physics)), aiRecord_(aiRecord) {}

    /** @copydoc PlaySaveSceneCapture::CompleteIdentities */
    Result<std::optional<Runtime::PersistentEntityIdentityMap>> PlaySaveSceneCapture::CompleteIdentities() const {
        using Outcome = Result<std::optional<Runtime::PersistentEntityIdentityMap>>;
        std::optional<Runtime::PersistentEntityIdentityMap> complete;
        if (prefabs_) {
            const auto inventory = prefabs_->Inventory();
            if (!inventory)
                return Outcome::Failure(MakeError(Runtime::SaveErrors::CaptureContextInvalid));
            auto mapped = inventory->Identities();
            if (mapped.HasError())
                return Outcome::Failure(mapped.ErrorValue());
            complete.emplace(std::move(mapped).Value());
        }
        return Outcome::Success(std::move(complete));
    }

    /** @copydoc PlaySaveSceneCapture::PhysicsCoverage */
    Result<void> PlaySaveSceneCapture::PhysicsCoverage(const Runtime::CanonicalCaptureContext &context,
                                                       std::optional<PlaySavePhysicsCaptureCoverage> &coverage) const {
        if (!physics_)
            return Result<void>::Success();
        auto actual = physics_->CaptureCoverage(context);
        if (actual.HasError())
            return Result<void>::Failure(actual.ErrorValue());
        coverage.emplace(std::move(actual).Value());
        return Result<void>::Success();
    }

    /** @copydoc PlaySaveSceneCapture::CaptureState */
    Result<PlaySaveSceneState> PlaySaveSceneCapture::CaptureState(const Runtime::CanonicalCaptureContext &context,
                                                                  Runtime::RuntimeSceneView scene) const {
        using Outcome = Result<PlaySaveSceneState>;
        const auto admitted = gameplay_.lock();
        const auto bindings =
            admitted ? std::span<const Editor::PlaySaveGameplayBinding>{*admitted} : std::span<const Editor::PlaySaveGameplayBinding>{};
        auto complete = CompleteIdentities();
        if (complete.HasError())
            return Outcome::Failure(complete.ErrorValue());
        std::optional<PlaySavePhysicsCaptureCoverage> physicsCoverage;
        if (auto coverage = PhysicsCoverage(context, physicsCoverage); coverage.HasError())
            return Outcome::Failure(coverage.ErrorValue());
        const auto state = CapturePlaySaveScene(scene, baseline_, identities_, bindings, complete.Value() ? &*complete.Value() : nullptr,
                                                physicsCoverage ? &*physicsCoverage : nullptr, aiRecord_);
        return state;
    }

    /** @copydoc PlaySaveSceneCapture::Capture */
    Result<Runtime::CanonicalCaptureDisposition> PlaySaveSceneCapture::Capture(const Runtime::CanonicalCaptureContext &context,
                                                                               Runtime::ICanonicalCaptureSink &sink) const {
        using Outcome = Result<Runtime::CanonicalCaptureDisposition>;
        const auto scene = scenes_.ActiveScene();
        if (!scene || context.provenance.sceneIncarnation != scene->RuntimeId().value ||
            context.provenance.sceneRevision != scene->StructuralRevision())
            return Outcome::Failure(MakeError(Runtime::SaveErrors::CaptureContextInvalid));
        const auto state = CaptureState(context, *scene);
        if (state.HasError())
            return Outcome::Failure(state.ErrorValue());
        const auto encoded = EncodePlaySaveScene(state.Value());
        if (encoded.HasError())
            return Outcome::Failure(encoded.ErrorValue());
        if (const auto copied = sink.WriteCopied(PlaySaveSceneRecord(), encoded.Value().Bytes()); copied.HasError())
            return Outcome::Failure(copied.ErrorValue());
        return Outcome::Success(Runtime::CanonicalCaptureDisposition::Captured);
    }
}  // namespace Horo::Application::Internal
