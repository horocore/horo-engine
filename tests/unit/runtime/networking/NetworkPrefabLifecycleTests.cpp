#include "Horo/Network/NetworkPrefabLifecycle.h"
#include "Horo/Runtime/Scene/SceneStructuralParticipant.h"
#include "NetworkTestUtils.h"

namespace Horo::Network {
    namespace {
        using TestSupport::RequireError;

        NetworkPrefabLifecycleRecord SparseSpawn() {
            const auto epoch = ReplicationAuthorityEpoch::Create(3).Value();
            const auto occurrence = NetworkObjectId::Create(epoch, 8, 2).Value();
            const auto other = NetworkObjectId::Create(epoch, 2, 7).Value();
            const auto schema = ReplicationSchemaId::Create(53).Value();
            return {NetworkSessionGeneration::Create(9).Value(), occurrence,
                    NetworkPrefabSpawnRecord{{Assets::AssetId::FromBytes({1}), Sha256Digest{{2}}, 3},
                                             {{0, occurrence, schema, {1, 0}}, {2, other, schema, {1, 7}}}}};
        }
    }  // namespace

    TEST_CASE("Prefab wire records round-trip sparse spawn and exact generation despawn", "[unit][network][replication][prefab]") {
        auto record = SparseSpawn();
        SECTION("spawn retains sparse recipe slots and independent network slot generations") {}
        SECTION("despawn contains only the exact occurrence") {
            record.spawn.reset();
        }
        const auto bytes = EncodeNetworkPrefabLifecycle(record).Value();
        CHECK(bytes.size() == (record.spawn ? 142 : 32));
        CHECK(DecodeNetworkPrefabLifecycle(bytes).Value() == record);
        for (std::size_t size = 0; size < bytes.size(); ++size)
            RequireError(DecodeNetworkPrefabLifecycle(std::span(bytes).first(size)), NetworkErrors::MessageEnvelopeInvalid);
        auto extended = bytes;
        extended.push_back(std::byte{});
        RequireError(DecodeNetworkPrefabLifecycle(extended), NetworkErrors::MessageEnvelopeInvalid);
    }

    TEST_CASE("Prefab wire codec rejects invalid framing and conflicting object identities", "[unit][network][replication][prefab]") {
        auto record = SparseSpawn();
        const auto reject = [&] {
            RequireError(EncodeNetworkPrefabLifecycle(record), NetworkErrors::MessageEnvelopeInvalid);
        };
        SECTION("duplicate prepared slot") {
            record.spawn->members.back().entitySlot = record.spawn->members.front().entitySlot;
            reject();
        }
        SECTION("duplicate object slot with another generation") {
            record.spawn->members.back().object = record.occurrence.NextGeneration().Value();
            reject();
        }
        SECTION("occurrence does not anchor the first member") {
            record.occurrence = record.spawn->members.back().object;
            reject();
        }
        SECTION("unknown version or record kind") {
            auto bytes = EncodeNetworkPrefabLifecycle(record).Value();
            bytes[1] = std::byte{3};
            RequireError(DecodeNetworkPrefabLifecycle(bytes), NetworkErrors::MessageEnvelopeInvalid);
            bytes[1] = std::byte{1};
            bytes[3] = std::byte{3};
            RequireError(DecodeNetworkPrefabLifecycle(bytes), NetworkErrors::MessageEnvelopeInvalid);
        }
        SECTION("byte budget is enforced before parsing") {
            RequireError(DecodeNetworkPrefabLifecycle(std::vector<std::byte>(MaximumNetworkPrefabLifecycleBytes + 1)),
                         NetworkErrors::MessageEnvelopeCapacityExceeded);
        }
        SECTION("declared member count must match the available bytes") {
            auto bytes = EncodeNetworkPrefabLifecycle(record).Value();
            constexpr std::size_t memberCountLowByte = 32 + 16 + 32 + 4 + 1;
            bytes[memberCountLowByte] = std::byte{3};
            RequireError(DecodeNetworkPrefabLifecycle(bytes), NetworkErrors::MessageEnvelopeInvalid);
        }
    }

    TEST_CASE("Prefab wire codec accepts the complete bounded member inventory", "[unit][network][replication][prefab]") {
        auto record = SparseSpawn();
        record.spawn->members.resize(MaximumNetworkPrefabEntities);
        record.spawn->recipe.entityCount = static_cast<std::uint32_t>(MaximumNetworkPrefabEntities);
        const auto schema = record.spawn->members.front().schema;
        for (std::uint32_t slot = 0; slot < record.spawn->recipe.entityCount; ++slot)
            record.spawn->members[slot] = {slot, NetworkObjectId::Create(record.occurrence.Epoch(), 8 + slot, 2).Value(), schema, {1, 0}};
        SECTION("legacy framing") {}
        SECTION("intent uses its entire byte budget") {
            record.spawn->intent.assign(MaximumNetworkPrefabIntentBytes, std::byte{0x1a});
        }
        const auto bytes = EncodeNetworkPrefabLifecycle(record).Value();
        CHECK(bytes.size() == (record.spawn->intent.empty() ? MaximumNetworkPrefabLegacyBytes : MaximumNetworkPrefabLifecycleBytes));
        CHECK(DecodeNetworkPrefabLifecycle(bytes).Value() == record);
    }

    TEST_CASE("Prefab spawn intent rejects malformed length and version", "[unit][network][replication][prefab]") {
        auto record = SparseSpawn();
        const auto legacy = EncodeNetworkPrefabLifecycle(record).Value();
        record.spawn->intent = {std::byte{1}, std::byte{2}};
        auto bytes = EncodeNetworkPrefabLifecycle(record).Value();
        CHECK(bytes[1] == std::byte{2});
        CHECK(DecodeNetworkPrefabLifecycle(bytes).Value() == record);
        SECTION("truncated intent") {
            bytes.pop_back();
        }
        SECTION("empty intent in the extended format") {
            bytes.resize(legacy.size() + 2);
            bytes.back() = std::byte{};
        }
        SECTION("oversized declared intent") {
            bytes[legacy.size()] = std::byte{0xff};
        }
        SECTION("unexpected trailing data") {
            bytes.push_back(std::byte{});
        }
        SECTION("extended despawn") {
            record.spawn.reset();
            bytes = EncodeNetworkPrefabLifecycle(record).Value();
            bytes[1] = std::byte{2};
        }
        RequireError(DecodeNetworkPrefabLifecycle(bytes), NetworkErrors::MessageEnvelopeInvalid);
    }

    namespace {
        struct PrefabWorld {
            const NetworkPrefabLifecycleRecord spawn = SparseSpawn();
            const Runtime::SceneRuntimeId scene{7};
            const std::array<Runtime::EntityRef, 3> members{Runtime::EntityRef{scene, {1, 1}}, Runtime::EntityRef{scene, {2, 1}},
                                                            Runtime::EntityRef{scene, {3, 1}}};
            ReplicationWorldLifecycle lifecycle = ReplicationWorldLifecycle::Create({.maximumObjects = 4}).Value();
            ReplicationWorldWorkRequest work{scene, spawn.session, Runtime::RuntimePhase::CommitDeferredLifecycleChanges, 1, {}};

            void Activate(ReplicationExecutionRole role) {
                REQUIRE(lifecycle.Stage({scene, spawn.session, spawn.occurrence.Epoch(), role}).HasValue());
                REQUIRE(lifecycle.CommitAtSafePoint(scene, spawn.session).HasValue());
            }

            void Publish(Result<std::unique_ptr<Runtime::SceneStructuralCandidate>> candidate) const {
                REQUIRE(candidate.HasValue());
                REQUIRE(candidate.Value()->ValidatePublication().HasValue());
                candidate.Value()->Publish();
                REQUIRE(candidate.Value()->AfterPublication().HasValue());
            }

            ReplicationWorldReadLease Snapshot() const {
                return lifecycle.Acquire({scene, spawn.session, Runtime::RuntimePhase::FixedUpdate, 1, {}}).Value();
            }
        };
    }  // namespace

    TEST_CASE_METHOD(PrefabWorld, "Replica Prefab groups require distinct Scene slots even for local-only siblings",
                     "[unit][network][replication][prefab]") {
        Activate(ReplicationExecutionRole::SimulatedClient);
        auto aliased = members;
        aliased[1] = members[0];
        SECTION("same entity appears in both cooked slots") {}
        SECTION("two generations of the same Scene slot cannot coexist") {
            ++aliased[1].entity.generation;
        }

        const auto initial = lifecycle.ObjectMappingRevision();
        const auto invalidSpawn = lifecycle.PrepareReplicaPrefab(work, spawn, aliased, true);
        CHECK(invalidSpawn.HasError());
        if (invalidSpawn.HasError())
            CHECK(invalidSpawn.ErrorValue().code.Value() == NetworkErrors::ReplicationWorldInvalid.code.Value());
        CHECK(lifecycle.ObjectMappingRevision() == initial);
        CHECK(Snapshot().Mapping().Entries().empty());

        Publish(lifecycle.PrepareReplicaPrefab(work, spawn, members, true));
        const auto published = lifecycle.ObjectMappingRevision();
        const auto before = Snapshot();
        RequireError(lifecycle.PrepareReplicaPrefab(work, spawn, aliased, false), NetworkErrors::ReplicationWorldInvalid);
        CHECK(lifecycle.ObjectMappingRevision() == published);
        const auto after = Snapshot();
        REQUIRE(after.Mapping().Entries().size() == 2);
        CHECK(after.Mapping().Entries()[0] == before.Mapping().Entries()[0]);
        CHECK(after.Mapping().Entries()[1] == before.Mapping().Entries()[1]);

        Publish(lifecycle.PrepareReplicaPrefab(work, spawn, members, false));
        CHECK(Snapshot().Mapping().Entries().empty());
    }

    TEST_CASE_METHOD(PrefabWorld, "Replica Prefab retirement requires every replicated member of a sparse occurrence",
                     "[unit][network][replication][prefab]") {
        Activate(ReplicationExecutionRole::SimulatedClient);
        Publish(lifecycle.PrepareReplicaPrefab(work, spawn, members, true));
        const auto revision = lifecycle.ObjectMappingRevision();
        SECTION("omitted member would leave an orphan even when the cooked entity count agrees") {
            auto incomplete = spawn;
            incomplete.spawn->members.pop_back();
            REQUIRE(ValidateNetworkPrefabLifecycle(incomplete).HasValue());
            RequireError(lifecycle.PrepareReplicaPrefab(work, incomplete, members, false), NetworkErrors::NetworkObjectMappingInvalid);
        }
        SECTION("duplicate occurrence cannot overwrite the published group") {
            RequireError(lifecycle.PrepareReplicaPrefab(work, spawn, members, true), NetworkErrors::NetworkObjectMappingConflict);
        }
        SECTION("cancellation prevents a complete prepared retirement") {
            CancellationSource cancel;
            auto cancelled = work;
            cancelled.cancellation = cancel.Token();
            auto candidate = lifecycle.PrepareReplicaPrefab(cancelled, spawn, members, false).Value();
            cancel.RequestCancellation();
            RequireError(candidate->ValidatePublication(), NetworkErrors::ReplicationWorldCancelled);
        }
        CHECK(lifecycle.ObjectMappingRevision() == revision);
        REQUIRE(Snapshot().Mapping().Entries().size() == 2);
        Publish(lifecycle.PrepareReplicaPrefab(work, spawn, members, false));
        CHECK(Snapshot().Mapping().Entries().empty());
        auto replacement = spawn;
        for (auto &row : replacement.spawn->members)
            row.object = row.object.NextGeneration().Value().NextGeneration().Value();
        replacement.occurrence = replacement.spawn->members.front().object;
        Publish(lifecycle.PrepareReplicaPrefab(work, replacement, members, true));
        RequireError(lifecycle.PrepareReplicaPrefab(work, spawn, members, false), NetworkErrors::NetworkObjectMappingUnknown);
        CHECK(Snapshot().Mapping().Entries().size() == 2);
        auto pending = lifecycle.PrepareReplicaPrefab(work, replacement, members, false).Value();
        lifecycle.BeginShutdown();
        RequireError(pending->ValidatePublication(), NetworkErrors::ReplicationWorldStale);
    }

    TEST_CASE_METHOD(PrefabWorld, "Generic world additions must publish complete anchored Prefab occurrences",
                     "[unit][network][replication][prefab]") {
        Activate(ReplicationExecutionRole::AuthorityServer);
        const auto row = [&](const NetworkPrefabMemberRecord &member) {
            const NetworkPrefabMemberProvenance prefab{{spawn.spawn->recipe, member.entitySlot}, spawn.occurrence};
            return NetworkObjectMappingEntry{member.object, members[member.entitySlot], {member.schema, member.version, {}, prefab}, {}};
        };
        const auto anchor = row(spawn.spawn->members.front());
        const auto sibling = row(spawn.spawn->members.back());
        const auto initial = lifecycle.ObjectMappingRevision();
        SECTION("a single registration cannot leave a member without its anchor") {
            RequireError(lifecycle.RegisterObject(scene, spawn.session, sibling), NetworkErrors::NetworkObjectMappingInvalid);
        }
        SECTION("a detached batch cannot omit its anchor") {
            RequireError(lifecycle.PrepareObjectBatch(work, std::array{sibling}, {}), NetworkErrors::NetworkObjectMappingInvalid);
        }
        SECTION("a later addition cannot extend a previously announced occurrence") {
            REQUIRE(lifecycle.RegisterObject(scene, spawn.session, anchor).HasValue());
            const auto published = lifecycle.ObjectMappingRevision();
            RequireError(lifecycle.RegisterObject(scene, spawn.session, sibling), NetworkErrors::NetworkObjectMappingInvalid);
            RequireError(lifecycle.PrepareObjectBatch(work, std::array{sibling}, {}), NetworkErrors::NetworkObjectMappingInvalid);
            CHECK(lifecycle.ObjectMappingRevision() == published);
            const auto records = CaptureNetworkPrefabSpawns(Snapshot()).Value();
            REQUIRE(records.size() == 1);
            REQUIRE(records.front().spawn->members.size() == 1);
            CHECK(records.front().spawn->members.front() == spawn.spawn->members.front());
            return;
        }
        SECTION("a batch cannot mix recipes or reuse a cooked slot") {
            auto invalid = sibling;
            SECTION("conflicting recipes") {
                invalid.provenance.prefab->source.recipe.artifactDigest.bytes.front() = 3;
            }
            SECTION("duplicate cooked slot") {
                invalid.provenance.prefab->source.entitySlot = 0;
            }
            RequireError(lifecycle.PrepareObjectBatch(work, std::array{anchor, invalid}, {}), NetworkErrors::NetworkObjectMappingInvalid);
        }
        SECTION("the full recipe must fit the wire even with a single mapped member") {
            auto oversized = anchor;
            oversized.provenance.prefab->source.recipe.entityCount = MaximumNetworkPrefabEntities + 1;
            RequireError(lifecycle.RegisterObject(scene, spawn.session, oversized), NetworkErrors::NetworkObjectMappingInvalid);
            RequireError(lifecycle.PrepareObjectBatch(work, std::array{oversized}, {}), NetworkErrors::NetworkObjectMappingInvalid);
            const std::array dynamic{ReplicationDynamicSceneObject{oversized.entity,
                                                                   oversized.provenance.schema,
                                                                   oversized.provenance.schemaVersion,
                                                                   oversized.provenance.prefab->source,
                                                                   {}}};
            RequireError(lifecycle.PrepareDynamicObjectBatch(work, dynamic, {}), NetworkErrors::NetworkObjectMappingInvalid);
        }

        CHECK(lifecycle.ObjectMappingRevision() == initial);
        CHECK(Snapshot().Mapping().Entries().empty());
        // Generic batches do not require callers to order their entries by cooked slot.
        Publish(lifecycle.PrepareObjectBatch(work, std::array{sibling, anchor}, {}));
        const auto captured = CaptureNetworkPrefabSpawns(Snapshot()).Value();
        REQUIRE(captured.size() == 1);
        CHECK(captured.front() == spawn);
        Publish(lifecycle.PrepareObjectBatch(work, {}, std::array{anchor.object, sibling.object}));
        CHECK(Snapshot().Mapping().Entries().empty());
    }

    TEST_CASE_METHOD(PrefabWorld, "Authority Prefab retirement cannot publish a partially mapped occurrence",
                     "[unit][network][replication][prefab]") {
        Activate(ReplicationExecutionRole::AuthorityServer);
        const auto &recipe = spawn.spawn->recipe;
        const auto schema = spawn.spawn->members.front().schema;
        const std::array rows{ReplicationDynamicSceneObject{members[0], schema, {1, 0}, NetworkPrefabMemberSource{recipe, 0}, {}},
                              ReplicationDynamicSceneObject{members[2], schema, {1, 0}, NetworkPrefabMemberSource{recipe, 2}, {}}};
        Publish(lifecycle.PrepareDynamicObjectBatch(work, rows, {}));
        const auto revision = lifecycle.ObjectMappingRevision();
        const auto before = CaptureNetworkPrefabSpawns(Snapshot()).Value();
        REQUIRE(before.size() == 1);
        for (const auto &row : before.front().spawn->members) {
            RequireError(lifecycle.PrepareDynamicObjectBatch(work, {}, std::array{members[row.entitySlot]}),
                         NetworkErrors::NetworkObjectMappingInvalid);
            RequireError(lifecycle.PrepareObjectBatch(work, {}, std::array{row.object}), NetworkErrors::NetworkObjectMappingInvalid);
            RequireError(lifecycle.RetireObject(scene, spawn.session, row.object), NetworkErrors::NetworkObjectMappingInvalid);
        }
        CHECK(lifecycle.ObjectMappingRevision() == revision);
        CHECK(CaptureNetworkPrefabSpawns(Snapshot()).Value() == before);
        const std::array retired{members[2], members[0]};
        Publish(lifecycle.PrepareDynamicObjectBatch(work, rows, retired));
        const auto after = CaptureNetworkPrefabSpawns(Snapshot()).Value();
        REQUIRE(after.size() == 1);
        CHECK(after.front().occurrence == before.front().occurrence.NextGeneration().Value());
        Publish(lifecycle.PrepareDynamicObjectBatch(work, {}, retired));
        CHECK(Snapshot().Mapping().Entries().empty());
    }

    TEST_CASE_METHOD(PrefabWorld, "A Prefab with local-only siblings can retire its sole mapped occurrence",
                     "[unit][network][replication][prefab]") {
        Activate(ReplicationExecutionRole::AuthorityServer);
        const auto &source = *spawn.spawn;
        const std::array rows{ReplicationDynamicSceneObject{members[2],
                                                            source.members.front().schema,
                                                            {1, 0},
                                                            NetworkPrefabMemberSource{source.recipe, 2},
                                                            {}}};
        Publish(lifecycle.PrepareDynamicObjectBatch(work, rows, {}));
        const auto occurrence = CaptureNetworkPrefabSpawns(Snapshot()).Value().front().occurrence;
        REQUIRE(lifecycle.RetireObject(scene, spawn.session, occurrence).HasValue());
        CHECK(Snapshot().Mapping().Entries().empty());
    }
}  // namespace Horo::Network
