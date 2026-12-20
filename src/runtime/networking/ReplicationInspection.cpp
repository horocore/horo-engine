#include "Horo/Network/ReplicationInspection.h"

#include <algorithm>
#include <memory>

namespace Horo::Network {
    namespace {
        /** @brief Use descriptor identities only. An unknown ID must remain inspectable without creating an error or reading fields. */
        void ProjectFields(NetworkObjectRecord &record, const ReplicationDescriptorSnapshot *descriptors) {
            if (!descriptors)
                return;
            const auto schemas = descriptors->Schemas();
            const auto found = std::ranges::lower_bound(schemas, record.schema, {}, &ReplicationSchemaDescriptor::id);
            if (found == schemas.end() || found->id != record.schema || found->version != record.version)
                return;
            record.descriptorKnown = true;
            record.fieldCount = found->fields.size();
            for (std::size_t i = 0; i < std::min(record.fieldCount, record.fields.size()); ++i)
                record.fields[i] = found->fields[i].id;
        }

        /** @brief Preserve unknown cadence separately from actual irrelevance. */
        NetworkObjectCadence Cadence(std::optional<ReplicationFrequency> frequency) {
            if (!frequency)
                return NetworkObjectCadence::Unknown;
            switch (*frequency) {
                case ReplicationFrequency::Irrelevant:
                    return NetworkObjectCadence::Irrelevant;
                case ReplicationFrequency::Active:
                    return NetworkObjectCadence::Active;
                case ReplicationFrequency::Reduced:
                    return NetworkObjectCadence::Reduced;
                case ReplicationFrequency::Dormant:
                    return NetworkObjectCadence::Dormant;
            }
            return NetworkObjectCadence::Count;
        }

        /** @brief Match exact pin provenance without retaining the prefab intent or a world lease. */
        bool Matches(const ReplicationCapturedState &state, const ReplicationWorldReadLease &world,
                     const NetworkObjectMappingEntry &entry) {
            // Both leases pin their world record's immutable descriptor. Independent hosts may reuse every numeric ID.
            return state.IsCurrent() && std::addressof(state.World().Descriptor()) == std::addressof(world.Descriptor()) &&
                   state.World().MappingRevision() == world.MappingRevision() && state.Object().object == entry.object &&
                   state.Object().entity == entry.entity && state.Object().provenance == entry.provenance;
        }

        /** @brief Resolve only the requested client's binding. Authority bindings have no local peer. */
        const NetworkObjectMappingEntry *ResolveMapping(const ReplicationWorldReadLease &world, const ReplicationRoleBinding &binding,
                                                        NetworkPeerId recipient) {
            if (!binding.IsValidFor(world.Descriptor().role) || binding.session != world.Descriptor().session ||
                binding.object.Epoch() != world.Descriptor().authority || (binding.localPeer && *binding.localPeer != recipient))
                return nullptr;
            const auto entries = world.Mapping().Entries();
            const auto found = std::ranges::lower_bound(entries, binding.object.Slot(), {}, [](const auto &entry) {
                return entry.object.Slot();
            });
            if (found == entries.end() || found->object != binding.object || found->provenance.schema != binding.schema ||
                found->provenance.schemaVersion != binding.schemaVersion)
                return nullptr;
            return std::addressof(*found);
        }

        /** @brief Reject mixed object generations, foreign mappings and old ownership before projecting a row. */
        bool ProjectObject(NetworkObjectRecord &record, const ReplicationWorldReadLease &world, const ReplicationInspectionTarget &target,
                           NetworkPeerId recipient) {
            const auto &binding = target.binding;
            const auto *found = ResolveMapping(world, binding, recipient);
            if (!found)
                return false;
            record.object = binding.object;
            record.schema = binding.schema;
            record.version = binding.schemaVersion;
            record.entityIndex = found->entity.entity.index;
            record.entityGeneration = found->entity.entity.generation;
            if (found->provenance.authoredObject)
                record.authoredObject = found->provenance.authoredObject->value;
            record.role = binding.role;
            record.owner = binding.autonomousOwner.value_or(NetworkPeerId{});
            record.groups = target.groups.bits;
            record.cadence = Cadence(target.cadence);
            if (target.latest) {
                if (!Matches(*target.latest, world, *found))
                    return false;
                record.lastUpdate = target.latest->SimulationTick();
            }
            if (const auto *base = target.baseline) {
                if (!base->state || base->roleRevision != binding.revision ||
                    base->publicationRevision != base->state->PublicationRevision() || !Matches(*base->state, world, *found) ||
                    (target.latest && base->publicationRevision > target.latest->PublicationRevision()))
                    return false;
                record.baselineRevision = base->publicationRevision;
            }
            return true;
        }
    }  // namespace

    /** @copydoc InspectReplicationObjects */
    bool InspectReplicationObjects(NetworkDebugger &debugger, const NetworkDiagnosticSource &source, const ReplicationWorldReadLease &world,
                                   NetworkPeerId recipient, std::span<const ReplicationInspectionTarget> relevant,
                                   const ReplicationDescriptorSnapshot *descriptors) {
        if (!world.IsValid() || !world.HasCurrentMapping() || world.Descriptor().scene.value != source.scene || !recipient.IsValid() ||
            source != debugger.Source())
            return false;
        NetworkObjectPage page;
        page.session = world.Descriptor().session;
        page.recipient = recipient;
        page.mappingRevision = world.MappingRevision();
        page.total = relevant.size();
        const auto first = debugger.ObjectOffset(page.session, recipient);
        page.first = first < page.total ? first : 0;
        page.size = std::min(page.records.size(), page.total - page.first);
        for (std::size_t i = 0; i < page.size; ++i) {
            const auto &target = relevant[page.first + i];
            auto &record = page.records[i];
            if (!ProjectObject(record, world, target, recipient))
                return false;
            ProjectFields(record, descriptors);
        }
        return world.HasCurrentMapping() && debugger.Observe(source, page);
    }
}  // namespace Horo::Network
