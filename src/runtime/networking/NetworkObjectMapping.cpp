#include "Horo/Network/NetworkObjectMapping.h"

#include <algorithm>
#include <limits>
#include <new>
#include <utility>

namespace Horo::Network {
    namespace {
        template <typename T> Result<T> Fail(const ErrorCodeDescriptor &code) {
            return Result<T>::Failure(MakeError(code));
        }

        /** @brief Allows intent bytes only on the exact, generation-qualified occurrence anchor. */
        bool ValidPrefabMapping(const NetworkObjectMappingEntry &entry) {
            const auto &prefab = entry.provenance.prefab;
            if (prefab && prefab->occurrence.Epoch() != entry.object.Epoch())
                return false;
            if (!entry.prefabIntent)
                return true;
            return prefab && prefab->occurrence == entry.object && !entry.prefabIntent->empty() &&
                   entry.prefabIntent->size() <= MaximumNetworkPrefabIntentBytes;
        }
    }  // namespace

    NetworkObjectMappingSnapshot::NetworkObjectMappingSnapshot(const ReplicationAuthorityEpoch epoch, const Runtime::SceneRuntimeId scene,
                                                               const NetworkObjectMappingState state,
                                                               std::vector<NetworkObjectMappingEntry> entries) noexcept
        : epoch_(epoch), scene_(scene), state_(state), entries_(std::move(entries)) {}

    NetworkObjectMapping::NetworkObjectMapping(const ReplicationAuthorityEpoch epoch, const Runtime::SceneRuntimeId scene,
                                               const std::size_t maximumSlots, std::vector<SlotRecord> slots,
                                               std::vector<EntityRecord> entityIndex) noexcept
        : epoch_(epoch), scene_(scene), maximumSlots_(maximumSlots), slots_(std::move(slots)), entityIndex_(std::move(entityIndex)),
          state_(NetworkObjectMappingState::Active) {}

    /** @copydoc NetworkObjectMapping::Create */
    Result<NetworkObjectMapping> NetworkObjectMapping::Create(const ReplicationAuthorityEpoch epoch, const Runtime::SceneRuntimeId scene,
                                                              const std::size_t maximumSlots) {
        if (!epoch.IsValid() || !scene.IsValid() || maximumSlots == 0)
            return Fail<NetworkObjectMapping>(NetworkErrors::NetworkObjectMappingInvalid);
        try {
            std::vector<SlotRecord> slots;
            slots.reserve(maximumSlots);
            std::vector<EntityRecord> entityIndex;
            entityIndex.reserve(maximumSlots);
            return Result<NetworkObjectMapping>::Success(
                NetworkObjectMapping{epoch, scene, maximumSlots, std::move(slots), std::move(entityIndex)});
        } catch (const std::bad_alloc &) {
            return Fail<NetworkObjectMapping>(NetworkErrors::NetworkObjectMappingCapacityExceeded);
        }
    }

    /** @copydoc NetworkObjectMapping::CloneForPublication */
    Result<NetworkObjectMapping> NetworkObjectMapping::CloneForPublication() const {
        auto allocated = Create(epoch_, scene_, maximumSlots_);
        if (allocated.HasError())
            return allocated;
        auto candidate = std::move(allocated).Value();
        candidate.slots_.assign(slots_.begin(), slots_.end());
        candidate.entityIndex_.assign(entityIndex_.begin(), entityIndex_.end());
        candidate.liveCount_ = liveCount_;
        return Result<NetworkObjectMapping>::Success(std::move(candidate));
    }

    std::vector<NetworkObjectMapping::SlotRecord>::iterator NetworkObjectMapping::LowerBound(const std::uint64_t slot) noexcept {
        return std::ranges::lower_bound(slots_, slot, {}, &SlotRecord::slot);
    }

    std::vector<NetworkObjectMapping::SlotRecord>::const_iterator NetworkObjectMapping::LowerBound(
        const std::uint64_t slot) const noexcept {
        return std::ranges::lower_bound(slots_, slot, {}, &SlotRecord::slot);
    }

    std::vector<NetworkObjectMapping::EntityRecord>::iterator NetworkObjectMapping::LowerBound(const Runtime::EntityRef entity) noexcept {
        return std::ranges::lower_bound(entityIndex_, entity, {}, &EntityRecord::entity);
    }

    std::vector<NetworkObjectMapping::EntityRecord>::const_iterator NetworkObjectMapping::LowerBound(
        const Runtime::EntityRef entity) const noexcept {
        return std::ranges::lower_bound(entityIndex_, entity, {}, &EntityRecord::entity);
    }

    Result<void> NetworkObjectMapping::RequireActive() const {
        if (state_ != NetworkObjectMappingState::Active)
            return Result<void>::Failure(MakeError(NetworkErrors::NetworkObjectMappingTerminal));
        return Result<void>::Success();
    }

    Result<void> NetworkObjectMapping::ValidateRegistration(const NetworkObjectMappingEntry &entry) const {
        if (const auto active = RequireActive(); active.HasError())
            return Result<void>::Failure(active.ErrorValue());
        if (!entry.object.IsValid() || entry.object.Epoch() != epoch_ || !entry.entity.IsValid() || entry.entity.runtime != scene_ ||
            !entry.provenance.IsValid() || !ValidPrefabMapping(entry))
            return Result<void>::Failure(MakeError(NetworkErrors::NetworkObjectMappingInvalid));
        // All rows share one Scene and sort by index before generation. A slot must retire before any generation can reuse it.
        const auto sceneSlot = [](const EntityRecord &record) {
            return record.entity.entity.index;
        };
        if (std::ranges::binary_search(entityIndex_, entry.entity.entity.index, {}, sceneSlot))
            return Result<void>::Failure(MakeError(NetworkErrors::NetworkObjectMappingConflict));
        return Result<void>::Success();
    }

    Result<void> NetworkObjectMapping::ReconcileSlot(const NetworkObjectMappingEntry &entry, RegistrationSequence sequence) {
        const auto found = LowerBound(entry.object.Slot());
        if (found == slots_.end() || found->slot != entry.object.Slot()) {
            if (slots_.size() == maximumSlots_)
                return Result<void>::Failure(MakeError(NetworkErrors::NetworkObjectMappingCapacityExceeded));
            slots_.emplace(found, entry.object.Slot(), entry.object.Generation(), entry);
            return Result<void>::Success();
        }
        if (found->live.has_value())
            return Result<void>::Failure(MakeError(NetworkErrors::NetworkObjectMappingConflict));
        if (found->generation == std::numeric_limits<std::uint32_t>::max())
            return Result<void>::Failure(MakeError(NetworkErrors::NetworkObjectGenerationExhausted));
        const auto generation = entry.object.Generation();
        const bool current =
            sequence == RegistrationSequence::ExactSuccessor ? generation == found->generation + 1 : generation > found->generation;
        if (!current)
            return Result<void>::Failure(MakeError(NetworkErrors::NetworkObjectMappingUnknown));
        found->generation = generation;
        found->live = entry;
        return Result<void>::Success();
    }

    /** @copydoc NetworkObjectMapping::Register */
    Result<void> NetworkObjectMapping::Register(const NetworkObjectMappingEntry &entry) {
        return RegisterWithSequence(entry, RegistrationSequence::ExactSuccessor);
    }

    /** @copydoc NetworkObjectMapping::RegisterReplica */
    Result<void> NetworkObjectMapping::RegisterReplica(const NetworkObjectMappingEntry &entry) {
        return RegisterWithSequence(entry, RegistrationSequence::NewerReplica);
    }

    /** @brief Validates and updates both indexes without allocating. */
    Result<void> NetworkObjectMapping::RegisterWithSequence(const NetworkObjectMappingEntry &entry, RegistrationSequence sequence) {
        if (const auto valid = ValidateRegistration(entry); valid.HasError())
            return valid;
        if (const auto reconciled = ReconcileSlot(entry, sequence); reconciled.HasError())
            return reconciled;
        const auto entity = LowerBound(entry.entity);
        entityIndex_.emplace(entity, entry.entity, entry.object);
        ++liveCount_;
        return Result<void>::Success();
    }

    /** @copydoc NetworkObjectMapping::NextDynamicObject */
    Result<NetworkObjectId> NetworkObjectMapping::NextDynamicObject() const {
        constexpr auto maximumGeneration = std::numeric_limits<std::uint32_t>::max();
        const auto reusable = std::ranges::find_if(slots_, [](const SlotRecord &slot) {
            return !slot.live && slot.generation < maximumGeneration;
        });
        if (reusable != slots_.end())
            return NetworkObjectId::Create(epoch_, reusable->slot, reusable->generation + 1);
        if (slots_.size() == maximumSlots_)
            return Fail<NetworkObjectId>(NetworkErrors::NetworkObjectMappingCapacityExceeded);

        std::uint64_t unused = 1;
        for (const auto &slot : slots_) {
            if (slot.slot != unused)
                break;
            if (unused == std::numeric_limits<std::uint64_t>::max())
                return Fail<NetworkObjectId>(NetworkErrors::NetworkObjectMappingCapacityExceeded);
            ++unused;
        }
        return NetworkObjectId::Create(epoch_, unused, 1);
    }

    /** @copydoc NetworkObjectMapping::RegisterDynamic */
    Result<void> NetworkObjectMapping::RegisterDynamic(Runtime::EntityRef entity, const NetworkObjectProvenance &provenance,
                                                       std::shared_ptr<const std::vector<std::byte>> prefabIntent) {
        auto object = NextDynamicObject();
        if (object.HasError())
            return Result<void>::Failure(object.ErrorValue());
        return Register({object.Value(), entity, provenance, std::move(prefabIntent)});
    }

    /** @copydoc NetworkObjectMapping::RetireDynamic */
    Result<void> NetworkObjectMapping::RetireDynamic(Runtime::EntityRef entity) {
        const auto object = Find(entity);
        if (object.HasError())
            return Result<void>::Failure(object.ErrorValue());
        const auto &entry = *LowerBound(object.Value().Slot())->live;
        if (entry.provenance.authoredObject)
            return Result<void>::Failure(MakeError(NetworkErrors::NetworkObjectMappingInvalid));
        return Retire(object.Value());
    }

    /** @copydoc NetworkObjectMapping::LiveEntry */
    const NetworkObjectMappingEntry *NetworkObjectMapping::LiveEntry(const NetworkObjectId object) const noexcept {
        const auto found = LowerBound(object.Slot());
        if (found == slots_.end() || !found->live || found->live->object != object)
            return nullptr;
        return &*found->live;
    }

    /** @copydoc NetworkObjectMapping::SplitsPrefab */
    bool NetworkObjectMapping::SplitsPrefab(const NetworkObjectId object) const noexcept {
        const auto *entry = LiveEntry(object);
        if (!entry || !entry->provenance.prefab)
            return false;
        if (entry->provenance.prefab->occurrence != object)
            return true;
        return std::ranges::any_of(slots_, [object](const SlotRecord &slot) {
            return slot.live && slot.live->object != object && slot.live->provenance.prefab &&
                   slot.live->provenance.prefab->occurrence == object;
        });
    }

    /** @copydoc NetworkObjectMapping::SplitsPrefab */
    bool NetworkObjectMapping::SplitsPrefab(const NetworkObjectMapping &replacement) const noexcept {
        // Sparse recipes include local-only entities. Compare each mapped member's survival with its exact anchor.
        for (const auto &slot : slots_) {
            if (!slot.live || !slot.live->provenance.prefab)
                continue;
            const auto anchor = slot.live->provenance.prefab->occurrence;
            if (anchor == slot.live->object)
                continue;
            const bool memberSurvives = replacement.LiveEntry(slot.live->object) != nullptr;
            const bool anchorSurvives = replacement.LiveEntry(anchor) != nullptr;
            if (memberSurvives != anchorSurvives)
                return true;
        }
        return false;
    }

    /** @copydoc NetworkObjectMapping::Resolve */
    Result<Runtime::EntityRef> NetworkObjectMapping::Resolve(const NetworkObjectId object) const {
        if (const auto active = RequireActive(); active.HasError())
            return Fail<Runtime::EntityRef>(NetworkErrors::NetworkObjectMappingTerminal);
        if (!object.IsValid())
            return Fail<Runtime::EntityRef>(NetworkErrors::NetworkObjectIdentityInvalid);
        const auto *entry = LiveEntry(object);
        if (!entry)
            return Fail<Runtime::EntityRef>(NetworkErrors::NetworkObjectMappingUnknown);
        return Result<Runtime::EntityRef>::Success(entry->entity);
    }

    /** @copydoc NetworkObjectMapping::ResolveEntry */
    Result<NetworkObjectMappingEntry> NetworkObjectMapping::ResolveEntry(const NetworkObjectId object) const {
        if (const auto entity = Resolve(object); entity.HasError())
            return Result<NetworkObjectMappingEntry>::Failure(entity.ErrorValue());
        return Result<NetworkObjectMappingEntry>::Success(*LowerBound(object.Slot())->live);
    }

    /** @copydoc NetworkObjectMapping::Find */
    Result<NetworkObjectId> NetworkObjectMapping::Find(const Runtime::EntityRef entity) const {
        if (const auto active = RequireActive(); active.HasError())
            return Fail<NetworkObjectId>(NetworkErrors::NetworkObjectMappingTerminal);
        if (!entity.IsValid() || entity.runtime != scene_)
            return Fail<NetworkObjectId>(NetworkErrors::NetworkObjectMappingInvalid);
        const auto found = LowerBound(entity);
        if (found == entityIndex_.end() || found->entity != entity)
            return Fail<NetworkObjectId>(NetworkErrors::NetworkObjectMappingUnknown);
        return Result<NetworkObjectId>::Success(found->object);
    }

    /** @copydoc NetworkObjectMapping::Retire */
    Result<void> NetworkObjectMapping::Retire(const NetworkObjectId object) {
        if (const auto active = RequireActive(); active.HasError())
            return Result<void>::Failure(active.ErrorValue());
        if (!object.IsValid())
            return Result<void>::Failure(MakeError(NetworkErrors::NetworkObjectIdentityInvalid));
        if (object.Epoch() != epoch_)
            return Result<void>::Failure(MakeError(NetworkErrors::NetworkObjectMappingUnknown));
        const auto found = LowerBound(object.Slot());
        if (found == slots_.end() || found->slot != object.Slot() || !found->live.has_value() || found->generation != object.Generation())
            return Result<void>::Failure(MakeError(NetworkErrors::NetworkObjectMappingUnknown));
        const auto entity = LowerBound(found->live->entity);
        entityIndex_.erase(entity);
        found->live.reset();
        --liveCount_;
        return Result<void>::Success();
    }

    /** @copydoc NetworkObjectMapping::InvalidateScene */
    Result<void> NetworkObjectMapping::InvalidateScene(const Runtime::SceneRuntimeId scene) {
        if (const auto active = RequireActive(); active.HasError())
            return Result<void>::Failure(active.ErrorValue());
        if (!scene.IsValid() || scene != scene_)
            return Result<void>::Failure(MakeError(NetworkErrors::NetworkObjectMappingInvalid));
        for (auto &record : slots_)
            record.live.reset();
        entityIndex_.clear();
        liveCount_ = 0;
        state_ = NetworkObjectMappingState::SceneInvalidated;
        return Result<void>::Success();
    }

    /** @copydoc NetworkObjectMapping::BeginShutdown */
    void NetworkObjectMapping::BeginShutdown() noexcept {
        if (state_ == NetworkObjectMappingState::Active)
            state_ = NetworkObjectMappingState::ShuttingDown;
    }

    /** @copydoc NetworkObjectMapping::Snapshot */
    Result<NetworkObjectMappingSnapshot> NetworkObjectMapping::Snapshot() const {
        try {
            std::vector<NetworkObjectMappingEntry> entries;
            entries.reserve(liveCount_);
            for (const auto &record : slots_) {
                if (record.live.has_value())
                    entries.push_back(*record.live);
            }
            return Result<NetworkObjectMappingSnapshot>::Success(NetworkObjectMappingSnapshot{epoch_, scene_, state_, std::move(entries)});
        } catch (const std::bad_alloc &) {
            return Fail<NetworkObjectMappingSnapshot>(NetworkErrors::NetworkObjectMappingCapacityExceeded);
        }
    }
}  // namespace Horo::Network
