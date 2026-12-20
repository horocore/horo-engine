#include "Horo/Network/NetworkInputHistory.h"
#include "ReplicationDescriptorTestSupport.h"
#include "RpcAuthorizationPolicyTestSupport.h"

#include <array>
#include <limits>

namespace Horo::Network {
    using RpcAuthorizationPolicyTestSupport::PublishRole;
    using RpcDispatchTestSupport::Fixture;

    namespace {
        struct TransferFixture final {
            Fixture host;
            ReplicationOwnershipPeer previous{host.peer, host.connection, host.generation};
            ReplicationOwnershipPeer successor{NetworkPeerId::Create(11).Value(), ConnectionHandle::Create(3, 1).Value(),
                                               TestSupport::Session(8)};
            std::shared_ptr<PeerSessionLifecycle> second = Fixture::ActiveSessionFor(successor.connection, successor.generation);
            ReplicationOwnershipTransfer transfer{host.role->Snapshot().Value(), previous, successor};
            ReplicationWorldWorkRequest work = host.Work();

            explicit TransferFixture(const RpcDispatchLimits &limits = {})
                : host(false, RpcTarget::Authority, true, false, [](RpcDescriptor &) {
                  }, limits) {
                REQUIRE(
                    host.dispatch
                        ->RegisterPeer(second, successor.connection, successor.generation, successor.identity, RpcRemoteRole::Client, 22)
                        .HasValue());
            }

            Result<ReplicationRoleBinding> Commit() const {
                return host.dispatch->TransferOwnershipAtSafePoint(work, transfer, 23);
            }
        };
    }  // namespace

    TEST_CASE("First receipt of a delayed RPC cannot regain authority after an ownership round trip", "[unit][network][rpc][ownership]") {
        Fixture fixture;
        const auto delayed = fixture.Message(1);
        PublishRole(fixture, NetworkPeerId::Create(11).Value());
        PublishRole(fixture, fixture.peer);
        TestSupport::RequireError(fixture.dispatch->HandleAdmitted(fixture.Context(), delayed), NetworkErrors::RpcPermissionDenied);
        REQUIRE(fixture.dispatch->TerminalTotals().Value().accepted == 0);
    }

    TEST_CASE("An autonomous world still receives broadcasts for simulated objects", "[unit][network][rpc][ownership]") {
        Fixture fixture(true, RpcTarget::AllClients);
        auto replica = fixture.role->Snapshot().Value();
        replica.role = ReplicationExecutionRole::SimulatedClient;
        replica.autonomousOwner = NetworkPeerId::Create(11).Value();
        fixture.dispatch->RevokeObject(fixture.object);
        fixture.role = std::make_shared<ReplicationRoleState>(std::move(ReplicationRoleState::Create(replica)).Value());
        REQUIRE(fixture.dispatch->RegisterObject(fixture.object, fixture.role).HasValue());
        REQUIRE(fixture.dispatch->HandleAdmitted(fixture.Context(), fixture.Message(1)).HasValue());
        REQUIRE(fixture.dispatch->DrainAtGameplaySafePoint(fixture.Work()).Value().invoked == 1);
    }

    TEST_CASE("One authority publication changes RPC permission and field routing together", "[unit][network][rpc][ownership]") {
        TransferFixture fixture;
        auto &host = fixture.host;
        REQUIRE(host.dispatch->HandleAdmitted(host.Context(), host.Message(1)).HasValue());

        const auto accepted = fixture.Commit();
        REQUIRE(accepted.HasValue());
        const auto &published = accepted.Value();
        REQUIRE(published == host.role->Snapshot().Value());
        REQUIRE(published.autonomousOwner == fixture.successor.identity);
        REQUIRE(published.revision.Value() == 2);
        TestSupport::RequireError(fixture.Commit(), NetworkErrors::ReplicationRoleTransitionStale);
        REQUIRE(host.role->Snapshot().Value() == published);

        const auto before = published.ProjectRecipient(host.peer).Value();
        const auto after = published.ProjectRecipient(fixture.successor.identity).Value();
        REQUIRE(before.revision == after.revision);
        REQUIRE(before.role == ReplicationExecutionRole::SimulatedClient);
        REQUIRE(after.role == ReplicationExecutionRole::AutonomousClient);
        auto field = TestSupport::Field();
        field.condition = ReplicationCondition::OwnerOnly;
        REQUIRE_FALSE(EvaluateReplicationCondition(field, before, ReplicationRecordKind::Update).Value());
        REQUIRE(EvaluateReplicationCondition(field, after, ReplicationRecordKind::Update).Value());
        field.condition = ReplicationCondition::SkipOwner;
        REQUIRE(EvaluateReplicationCondition(field, before, ReplicationRecordKind::Update).Value());
        REQUIRE_FALSE(EvaluateReplicationCondition(field, after, ReplicationRecordKind::Update).Value());
        TestSupport::RequireError(before.ProjectRecipient(host.peer), NetworkErrors::ReplicationRoleContextInvalid);

        TestSupport::RequireError(host.dispatch->HandleAdmitted(host.Context(), host.Message(2)),
                                  NetworkErrors::ReplicationAuthorityDenied);
        const InboundMessageContext next{fixture.successor.connection, fixture.successor.generation, fixture.second, 23, {}};
        REQUIRE(host.dispatch->HandleAdmitted(next, host.Message(1)).HasValue());
        const auto report = host.dispatch->DrainAtGameplaySafePoint(host.Work()).Value();
        REQUIRE(report.rejected == 1);
        REQUIRE(report.invoked == 1);
        REQUIRE(host.handler->calls == 1);
    }

    TEST_CASE("A successor reconnect keeps the committed owner and fences both previous RPC contexts", "[unit][network][rpc][ownership]") {
        TransferFixture fixture;
        auto &host = fixture.host;
        const auto delayed = host.Message(1);
        const auto published = fixture.Commit().Value();
        const auto &owner = fixture.successor;
        const InboundMessageContext original{owner.connection, owner.generation, fixture.second, 23};
        const auto invocation = host.Message(1);
        REQUIRE(host.dispatch->HandleAdmitted(original, invocation).HasValue());
        host.dispatch->RevokePeer(owner.connection);

        const auto connection = ConnectionHandle::Create(3, 2).Value();
        const auto generation = TestSupport::Session(9);
        const auto session = Fixture::ActiveSessionFor(connection, generation);
        REQUIRE(host.dispatch->RegisterPeer(session, connection, generation, owner.identity, RpcRemoteRole::Client, 23).HasValue());
        const InboundMessageContext current{connection, generation, session, 23};
        TestSupport::RequireError(host.dispatch->HandleAdmitted(original, invocation), NetworkErrors::GameplayDispatchRejected);
        const InboundMessageContext former{host.connection, host.generation, host.session, 23};
        TestSupport::RequireError(host.dispatch->HandleAdmitted(former, invocation), NetworkErrors::ReplicationAuthorityDenied);
        TestSupport::RequireError(host.dispatch->HandleAdmitted(current, delayed), NetworkErrors::RpcPermissionDenied);
        fixture.transfer = {published, owner, fixture.previous};
        TestSupport::RequireError(fixture.Commit(), NetworkErrors::NetworkLifecycleOperationStale);
        REQUIRE(host.role->Snapshot().Value() == published);
        REQUIRE(host.dispatch->HandleAdmitted(current, invocation).HasValue());
        REQUIRE(host.dispatch->DrainAtGameplaySafePoint(host.Work()).Value().invoked == 1);
        const auto terminals = host.dispatch->TerminalTotals().Value();
        CHECK(terminals.accepted == 2);
        CHECK(terminals.cancelled == 1);
        CHECK(terminals.succeeded == 1);
        CHECK(host.handler->calls == 1);
    }

    TEST_CASE("An authority handoff retires buffered inputs even when the caller reuses the old grant",
              "[unit][network][ownership][input]") {
        TransferFixture fixture;
        auto &host = fixture.host;
        NetworkInputGrant grant{fixture.transfer.expected,
                                host.connection,
                                host.generation,
                                host.peer,
                                TestSupport::Id<NetworkInputStreamId>(1),
                                TestSupport::WireIdentity<MessageSchemaId>(1),
                                23};
        auto clientGrant = grant;
        clientGrant.binding = grant.binding.ProjectRecipient(host.peer).Value();
        clientGrant.remote = TestSupport::Id<NetworkPeerId>(90);
        auto client = NetworkInputHistory::Create(clientGrant, {2, 2}).Value();
        auto server = NetworkInputHistory::CreateBound(grant, {2, 2}, host.role).Value();
        REQUIRE(client.Record(clientGrant, {.tick = 23, .jumpPressed = true}).HasValue());
        std::array<std::byte, MaximumNetworkInputPacketBytes> bytes;
        const auto packet = std::span{bytes}.first(client.EncodeBatch(clientGrant, 23, bytes).Value());
        REQUIRE(server.ReceiveBatch(grant, packet).Value() == 1);
        SECTION("rejection leaves the original command intact") {
            fixture.transfer.successor->generation = TestSupport::Session(9);
            REQUIRE(fixture.Commit().HasError());
            REQUIRE(server.Consume(grant, 23).Value().frame.jumpPressed);
        }
        SECTION("return to the original owner still requires a new input stream") {
            const auto successor = fixture.Commit();
            REQUIRE(successor.HasValue());
            fixture.transfer = {successor.Value(), fixture.successor, fixture.previous};
            const auto restored = fixture.Commit();
            REQUIRE(restored.HasValue());
            REQUIRE(restored.Value().autonomousOwner == host.peer);
            REQUIRE(restored.Value().revision.Value() == 3);
            TestSupport::RequireError(server.Consume(grant, 23), NetworkErrors::ReplicationWorldStale);
        }
        SECTION("successful handoff discards pending and delayed commands") {
            const auto published = fixture.Commit().Value();
            TestSupport::RequireError(server.Consume(grant, 23), NetworkErrors::ReplicationWorldStale);
            TestSupport::RequireError(server.ReceiveBatch(grant, packet), NetworkErrors::MessageDeliveryTerminal);
            grant.binding = published;
            grant.remote = fixture.successor.identity;
            grant.connection = fixture.successor.connection;
            grant.admission = fixture.successor.generation;
            grant.stream = TestSupport::Id<NetworkInputStreamId>(2);
            auto successor = NetworkInputHistory::CreateBound(grant, {2, 2}, host.role).Value();
            TestSupport::RequireError(successor.ReceiveBatch(grant, packet), NetworkErrors::ReplicationWorldStale);
            REQUIRE(successor.Consume(grant, 23).Value().missing);
        }
    }

    TEST_CASE("Revoking an RPC route cannot roll back a live authority handoff", "[unit][network][rpc][ownership]") {
        TransferFixture fixture;
        auto &host = fixture.host;
        const auto delayed = host.Message(1);
        const auto published = fixture.Commit().Value();
        host.dispatch->RevokeObject(host.object);
        auto stale = fixture.transfer.expected;
        SECTION("reconstructed previous publication") {
            REQUIRE(stale.revision < published.revision);
        }
        SECTION("same revision with a conflicting owner") {
            stale.revision = published.revision;
        }
        const auto replacement = std::make_shared<ReplicationRoleState>(ReplicationRoleState::Create(stale).Value());
        const auto rebound = host.dispatch->RegisterObject(host.object, replacement);
        CHECK(host.dispatch->HandleAdmitted(host.Context(), delayed).HasError());
        TestSupport::RequireError(rebound, NetworkErrors::ReplicationRoleTransitionStale);
        REQUIRE(host.dispatch->RegisterObject(host.object, host.role).HasValue());
        const InboundMessageContext next{fixture.successor.connection, fixture.successor.generation, fixture.second, 23};
        REQUIRE(host.dispatch->HandleAdmitted(next, host.Message(1)).HasValue());
        REQUIRE(host.dispatch->DrainAtGameplaySafePoint(host.Work()).Value().invoked == 1);
    }

    TEST_CASE("Replacing a registered role in place cannot reactivate a superseded grant", "[unit][network][rpc][ownership]") {
        TransferFixture fixture;
        auto &host = fixture.host;
        const auto delayed = host.Message(1);
        REQUIRE(fixture.Commit().HasValue());
        *host.role = ReplicationRoleState::Create(fixture.transfer.expected).Value();
        TestSupport::RequireError(host.dispatch->HandleAdmitted(host.Context(), delayed), NetworkErrors::ReplicationRoleTransitionStale);
        TestSupport::RequireError(fixture.Commit(), NetworkErrors::ReplicationRoleTransitionStale);
        CHECK(host.dispatch->TerminalTotals().Value().accepted == 0);
    }

    TEST_CASE("Replacing a role with identical values invalidates its RPC route until explicit rebind",
              "[unit][network][rpc][ownership][replacement]") {
        TransferFixture fixture;
        auto &host = fixture.host;
        const auto initial = fixture.transfer.expected;
        const auto queued = host.Message(1);
        REQUIRE(host.dispatch->HandleAdmitted(host.Context(), queued).HasValue());
        REQUIRE(host.role->Shutdown().HasValue());
        *host.role = ReplicationRoleState::Create(initial).Value();
        REQUIRE(host.role->IsCurrent(initial));
        const auto drained = host.dispatch->DrainAtGameplaySafePoint(host.Work()).Value();
        CHECK(drained.invoked == 0);
        CHECK(drained.rejected == 1);
        CHECK(host.handler->calls == 0);
        TestSupport::RequireError(host.dispatch->HandleAdmitted(host.Context(), host.Message(2)),
                                  NetworkErrors::ReplicationRoleTransitionStale);
        TestSupport::RequireError(fixture.Commit(), NetworkErrors::ReplicationRoleTransitionStale);
        CHECK(host.role->IsCurrent(initial));
        host.dispatch->RevokeObject(host.object);
        REQUIRE(host.dispatch->RegisterObject(host.object, host.role).HasValue());
        REQUIRE(host.dispatch->HandleAdmitted(host.Context(), host.Message(2)).HasValue());
        CHECK(host.dispatch->DrainAtGameplaySafePoint(host.Work()).Value().invoked == 1);
        REQUIRE(fixture.Commit().HasValue());
    }

    TEST_CASE("An unregistered replacement cannot advance the retired ownership revision", "[unit][network][rpc][ownership][replacement]") {
        TransferFixture fixture;
        auto &host = fixture.host;
        const auto grant = fixture.Commit().Value();
        auto unrelated = grant;
        unrelated.revision = ReplicationRoleRevision::Create(grant.revision.Value() + 1).Value();
        unrelated.autonomousOwner = host.peer;
        *host.role = ReplicationRoleState::Create(unrelated).Value();
        SECTION("replacement is still live") {}
        SECTION("replacement already stopped") {
            REQUIRE(host.role->Shutdown().HasValue());
        }
        host.dispatch->RevokeObject(host.object);
        const auto current = std::make_shared<ReplicationRoleState>(ReplicationRoleState::Create(grant).Value());
        REQUIRE(host.dispatch->RegisterObject(host.object, current).HasValue());
        host.role = current;
        const InboundMessageContext owner{fixture.successor.connection, fixture.successor.generation, fixture.second, 23};
        REQUIRE(host.dispatch->HandleAdmitted(owner, host.Message(1)).HasValue());
        CHECK(host.dispatch->DrainAtGameplaySafePoint(host.Work()).Value().invoked == 1);
    }

    TEST_CASE("A newer role publication cannot be rolled back to the last RPC handoff", "[unit][network][rpc][ownership]") {
        TransferFixture fixture;
        auto &host = fixture.host;
        const auto transferred = fixture.Commit().Value();
        const auto delayed = host.Message(1);
        const InboundMessageContext previous{fixture.successor.connection, fixture.successor.generation, fixture.second, 23};
        PublishRole(host, host.peer);
        const auto latest = host.role->Snapshot().Value();
        const auto obsolete = std::make_shared<ReplicationRoleState>(ReplicationRoleState::Create(transferred).Value());

        SECTION("revoking a route observes the final live role") {
            host.dispatch->RevokeObject(host.object);
        }
        SECTION("shutdown still leaves a retirement record") {
            REQUIRE(host.role->Shutdown().HasValue());
            host.dispatch->RevokeObject(host.object);
        }
        SECTION("a staged revision never replaces the last published one") {
            auto pending = latest;
            pending.revision = ReplicationRoleRevision::Create(latest.revision.Value() + 1).Value();
            pending.autonomousOwner = transferred.autonomousOwner;
            REQUIRE(host.role->Stage({latest.revision, pending}).HasValue());
            host.dispatch->RevokeObject(host.object);
        }
        SECTION("re-registering an advanced role retains its revision even after shutdown") {
            const auto advanced = std::make_shared<ReplicationRoleState>(ReplicationRoleState::Create(latest).Value());
            *host.role = ReplicationRoleState::Create(transferred).Value();
            host.dispatch->RevokeObject(host.object);
            REQUIRE(host.dispatch->RegisterObject(host.object, advanced).HasValue());
            REQUIRE(advanced->Shutdown().HasValue());
            host.dispatch->RevokeObject(host.object);
        }
        SECTION("observing the new publication fences later in-place replacement") {
            REQUIRE(host.dispatch->HandleAdmitted(host.Context(), host.Message(1)).HasValue());
            *host.role = ReplicationRoleState::Create(transferred).Value();
            TestSupport::RequireError(host.dispatch->HandleAdmitted(previous, delayed), NetworkErrors::ReplicationRoleTransitionStale);
            return;
        }
        TestSupport::RequireError(host.dispatch->RegisterObject(host.object, obsolete), NetworkErrors::ReplicationRoleTransitionStale);
        const auto current = std::make_shared<ReplicationRoleState>(ReplicationRoleState::Create(latest).Value());
        REQUIRE(host.dispatch->RegisterObject(host.object, current).HasValue());
    }

    TEST_CASE("Ownership evidence only reclaims retired mappings at bounded capacity", "[unit][network][rpc][ownership]") {
        TransferFixture fixture({.maximumObjects = 1});
        auto &host = fixture.host;
        REQUIRE(fixture.Commit().HasValue());
        host.dispatch->RevokeObject(host.object);
        auto &expected = fixture.transfer.expected;
        expected.object = NetworkObjectId::Create(host.epoch, 8, 1).Value();
        const Runtime::EntityRef entity{host.entity.runtime, Runtime::EntityId{8, 1}};
        REQUIRE(
            host.world
                .RegisterObject(entity.runtime, host.worldSession, {expected.object, entity, {expected.schema, expected.schemaVersion, {}}})
                .HasValue());
        const auto second = std::make_shared<ReplicationRoleState>(ReplicationRoleState::Create(expected).Value());
        REQUIRE(host.dispatch->RegisterObject(expected.object, second).HasValue());
        TestSupport::RequireError(fixture.Commit(), NetworkErrors::RpcCapacityExceeded);
        REQUIRE(second->IsCurrent(expected));
        REQUIRE(host.world.RetireObject(host.entity.runtime, host.worldSession, host.object).HasValue());
        REQUIRE(fixture.Commit().HasValue());
        REQUIRE(second->Snapshot().Value().autonomousOwner == fixture.successor.identity);
    }

    TEST_CASE("Queued privileged RPCs do not survive an ownership round trip or double-count shutdown", "[unit][network][rpc][ownership]") {
        TransferFixture fixture({.maximumObjects = 1});
        auto &host = fixture.host;
        REQUIRE(host.dispatch->HandleAdmitted(host.Context(), host.Message(1)).HasValue());
        const auto next = fixture.Commit().Value();
        fixture.transfer = {next, fixture.successor, fixture.previous};
        REQUIRE(fixture.Commit().HasValue());
        SECTION("round trip to the original owner") {
            const auto report = host.dispatch->DrainAtGameplaySafePoint(host.Work()).Value();
            REQUIRE(report.rejected == 1);
            REQUIRE(report.lastError);
            CHECK(report.lastError->code.Value() == NetworkErrors::RpcPermissionDenied.code.Value());
        }
        SECTION("disconnect followed by shutdown") {
            host.dispatch->RevokePeer(host.connection);
            host.dispatch->Shutdown();
            host.dispatch->Shutdown();
        }
        const auto totals = host.dispatch->TerminalTotals().Value();
        CHECK(totals.accepted == 1);
        CHECK(totals.cancelled + totals.failed == 1);
        CHECK(host.handler->calls == 0);
    }

    TEST_CASE("A transfer rejection preserves all ownership facts", "[unit][network][rpc][ownership]") {
        TransferFixture fixture;
        auto &host = fixture.host;
        const auto original = host.role->Snapshot().Value();
        CancellationSource cancellation;
        const auto *error = &NetworkErrors::ReplicationRoleTransitionStale;
        SECTION("stale world") {
            fixture.work.session = NetworkSessionGeneration::Create(2).Value();
            error = &NetworkErrors::ReplicationWorldStale;
        }
        SECTION("retired generation") {
            REQUIRE(host.world.RetireObject(host.entity.runtime, host.worldSession, host.object).HasValue());
            error = &NetworkErrors::NetworkObjectMappingUnknown;
        }
        SECTION("wrong safe point") {
            fixture.work.phase = Runtime::RuntimePhase::NetworkPoll;
            error = &NetworkErrors::ReplicationWorldPhaseInvalid;
        }
        SECTION("reordered revision") {
            fixture.transfer.expected.revision = ReplicationRoleRevision::Create(2).Value();
        }
        SECTION("previous grant omitted") {
            fixture.transfer.previous.reset();
            error = &NetworkErrors::ReplicationRoleContextInvalid;
        }
        SECTION("no change") {
            fixture.transfer.successor = fixture.previous;
            error = &NetworkErrors::ReplicationRoleContextInvalid;
        }
        SECTION("stale successor admission") {
            fixture.transfer.successor->generation = TestSupport::Session(9);
            error = &NetworkErrors::NetworkLifecycleOperationStale;
        }
        SECTION("current owner revoked") {
            host.dispatch->RevokePeer(host.connection);
            error = &NetworkErrors::NetworkLifecycleOperationStale;
        }
        SECTION("successor disconnected") {
            REQUIRE(fixture.second->Shutdown(23));
            error = &NetworkErrors::NetworkLifecycleOperationStale;
        }
        SECTION("transfer cancelled") {
            fixture.work.cancellation = cancellation.Token();
            cancellation.RequestCancellation();
            error = &NetworkErrors::ReplicationWorldCancelled;
        }
        SECTION("shutdown") {
            host.dispatch->Shutdown();
            error = &NetworkErrors::SessionShuttingDown;
        }
        SECTION("another host publication is already staged") {
            auto pending = original;
            pending.revision = ReplicationRoleRevision::Create(2).Value();
            REQUIRE(host.role->Stage({original.revision, pending}).HasValue());
            error = &NetworkErrors::ReplicationRoleTransitionPending;
        }
        TestSupport::RequireError(fixture.Commit(), *error);
        REQUIRE(host.role->Snapshot().Value() == original);
    }

    TEST_CASE("Withdraw and regrant invalidates legacy and intermediate RPC publications", "[unit][network][rpc][ownership]") {
        TransferFixture fixture;
        auto &host = fixture.host;
        const auto legacy = host.Message(1);
        fixture.transfer.successor.reset();
        const auto revoked = fixture.Commit();
        REQUIRE(revoked.HasValue());
        REQUIRE_FALSE(revoked.Value().autonomousOwner);
        const auto intermediate = host.Message(1);
        fixture.transfer = {revoked.Value(), {}, fixture.previous};
        REQUIRE(fixture.Commit().HasValue());
        TestSupport::RequireError(host.dispatch->HandleAdmitted(host.Context(), legacy), NetworkErrors::RpcPermissionDenied);
        TestSupport::RequireError(host.dispatch->HandleAdmitted(host.Context(), intermediate), NetworkErrors::RpcPermissionDenied);
        REQUIRE(host.dispatch->HandleAdmitted(host.Context(), host.Message(1)).HasValue());
        REQUIRE(host.dispatch->DrainAtGameplaySafePoint(host.Work()).Value().invoked == 1);
    }

    TEST_CASE("A transfer cannot interrupt a running Gameplay callback or wrap an exhausted publication",
              "[unit][network][rpc][ownership]") {
        TransferFixture fixture;
        auto &host = fixture.host;
        SECTION("callback") {
            host.handler->duringExecute = [&fixture] {
                TestSupport::RequireError(fixture.Commit(), NetworkErrors::ReplicationWorldPhaseInvalid);
            };
            REQUIRE(host.dispatch->HandleAdmitted(host.Context(), host.Message(1)).HasValue());
            REQUIRE(host.dispatch->DrainAtGameplaySafePoint(host.Work()).Value().invoked == 1);
            REQUIRE(host.role->Snapshot().Value() == fixture.transfer.expected);
            REQUIRE(fixture.Commit().HasValue());
        }
        SECTION("revision exhausted") {
            auto &last = fixture.transfer.expected;
            const auto previous = last.revision;
            last.revision = ReplicationRoleRevision::Create(std::numeric_limits<std::uint64_t>::max()).Value();
            REQUIRE(host.role->Stage({previous, last}).HasValue());
            REQUIRE(host.role->CommitAtSafePoint(last.revision).HasValue());
            TestSupport::RequireError(fixture.Commit(), NetworkErrors::ReplicationRoleTransitionStale);
            REQUIRE(host.role->Snapshot().Value() == last);
        }
    }

    TEST_CASE("Extended RPC counts require the canonical revision and preserve typed parameters", "[unit][network][rpc][ownership]") {
        Fixture fixture(false, RpcTarget::Authority, true, true);
        PublishRole(fixture, fixture.peer);
        const auto valid = fixture.Message(1);
        for (std::size_t length = 50; length < 58; ++length) {
            auto message = valid;
            message.payload.resize(length);
            TestSupport::RequireError(fixture.dispatch->HandleAdmitted(fixture.Context(), message), NetworkErrors::RpcDescriptorInvalid);
        }
        for (const auto invalid : {std::byte{0}, std::byte{1}}) {
            auto message = valid;
            message.payload[50] = invalid;
            TestSupport::RequireError(fixture.dispatch->HandleAdmitted(fixture.Context(), message), NetworkErrors::RpcDescriptorInvalid);
        }
        auto excessive = valid;
        excessive.payload[48] = std::byte{65};
        TestSupport::RequireError(fixture.dispatch->HandleAdmitted(fixture.Context(), excessive), NetworkErrors::RpcDescriptorInvalid);
        REQUIRE(fixture.dispatch->HandleAdmitted(fixture.Context(), valid).HasValue());
        REQUIRE(fixture.dispatch->DrainAtGameplaySafePoint(fixture.Work()).Value().invoked == 1);
    }
}  // namespace Horo::Network
