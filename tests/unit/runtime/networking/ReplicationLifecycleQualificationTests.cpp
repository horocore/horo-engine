#include "AllocationProbe.h"
#include "Horo/Network/ReplicationSnapshotHistory.h"
#include "ReplicationInboundApplyTestSupport.h"

#include <algorithm>
#include <array>
#include <iostream>

namespace Horo::Network {
    namespace {
        using namespace InboundApplyTestSupport;
        using Link = RpcDispatchTestSupport::ImpairedTransport;

        /** @brief Duplicate every delivery except sends at tick two, when the link is blacked out. */
        NetworkChaosScenario MakeLink() {
            const auto base = Link::Make(false);
            auto descriptor = base.Descriptor();
            const auto loss = NetworkConditionPresets::Blackout.Replacement(descriptor.transport.scenario).Value();
            const NetworkConditionPreset duplicate{.latencyTicks = 1, .duplicatePerTenThousand = 10'000};
            const std::array actions{NetworkChaosAction{2, NetworkChaosActionKind::Impairment, {}, loss},
                                     NetworkChaosAction{3, NetworkChaosActionKind::Impairment, {}, duplicate.Replacement(loss).Value()}};
            descriptor.timeline = actions;
            return NetworkChaosScenario::Create(descriptor).Value();
        }

        /** @brief Transport carries only record bytes. The authenticated context and route come from the receiving fixture. */
        struct ImpairedReplica {
            static constexpr std::size_t StateBytes = sizeof(ReplicationDecodedState) + sizeof(ReplicationCapturedField);
            ApplyFixture host;
            NetworkChaosScenario link{MakeLink()};
            std::array<DeterministicTransportEvent, 16> events{};
            std::uint64_t tick{1};

            explicit ImpairedReplica(ReplicationInboundApplyMode mode = ReplicationInboundApplyMode::Incremental)
                : host({2, 2, 2 * StateBytes, 256}, mode) {
                REQUIRE(link.Advance(Link::Scope(), tick, events).Value() == 0);
            }

            void Deliver(const MessageEnvelope &record, std::size_t expectedCopies, const auto &receive) {
                const auto connection = host.peer.connection;
                const auto sent = link.Send(Link::Scope(), connection, ChannelId{}, TransportTrafficClass::Reliable, 0, record.payload);
                REQUIRE(sent.HasValue());
                REQUIRE(sent.Value().copyCount == expectedCopies);
                if (!expectedCopies)
                    REQUIRE(sent.Value().outcome == DeterministicSendOutcome::SimulatedLoss);
                const auto count = link.Advance(Link::Scope(), ++tick, events).Value();
                REQUIRE(count == expectedCopies);
                for (std::size_t i = 0; i < count; ++i) {
                    const auto &event = events[i];
                    REQUIRE(event.kind == DeterministicTransportEventKind::Packet);
                    REQUIRE(event.connection == connection);
                    REQUIRE(event.fragmentCount == 1);
                    MessageEnvelope received;
                    received.protocol = host.Authority().protocol;
                    received.message = host.Authority().message;
                    received.payload.assign(event.payload.begin(), event.payload.end());
                    receive(received, i);
                }
            }

            void State(const MessageEnvelope &record, std::size_t copies = 2) {
                Deliver(record, copies, [&](const auto &received, std::size_t) {
                    REQUIRE(host.Stage(received).HasValue());
                });
            }
        };

        /** @brief Build a detached receiver for the authority's projection, then retire the previous routes. */
        void InstallProjection(ApplyFixture &host, const ReplicationRoleBinding &publication) {
            const auto projection = publication.ProjectRecipient(host.Authority().localRecipient).Value();
            auto role = std::make_shared<ReplicationRoleState>(ReplicationRoleState::Create(projection).Value());
            auto codec = std::shared_ptr<ReplicationStateCodec>{
                ReplicationStateCodec::Create(host.sender.registry, projection, ReplicationRecordKind::Update, 1).Value()};
            auto replacement =
                ReplicationInboundApply::Create(host.Authority(), host.world, host.owner, 22, {2, 2, 2 * ImpairedReplica::StateBytes, 256})
                    .Value();
            REQUIRE(replacement->RegisterObject(Object(), role, codec).HasValue());
            REQUIRE(replacement->RegisterObject(Object(2), host.roles[1], host.codecs[1]).HasValue());
            REQUIRE(host.inbound->Shutdown().HasValue());
            host.inbound = std::move(replacement);
            host.roles[0] = std::move(role);
            host.codecs[0] = std::move(codec);
        }

        /** @brief Exact correlation retained after encoding and before the impaired transport accepts the send. */
        ReplicationAcknowledgedBaseline SentProjection(ApplyFixture &host) {
            const auto state = host.sender.Pin();
            const auto &codec = *host.codecs[0];
            return {state, state->PublicationRevision(), codec.Recipient().revision, codec.ProjectionFingerprint(),
                    codec.DescriptorGeneration()};
        }
    }  // namespace

    TEST_CASE("Lost and duplicated deltas converge from the last committed projection within two retained states",
              "[network][apply][qualification]") {
        ImpairedReplica replica;
        auto &host = replica.host;
        host.Capture(1, 1, -1);
        replica.State(host.Message(0));
        REQUIRE(host.Apply().Value().applied == 1);
        REQUIRE(host.Value(0) == 1.0F);
        auto root = host.sender.capture->Latest(Object().object).Value();
        host.Capture(2, 2, -2);
        const auto lost = host.Message(0, Ack(root, *host.codecs[0]));
        REQUIRE(lost.payload.at(5) == std::byte{1});
        replica.State(lost, 0);
        CHECK(host.Apply().Value().applied == 0);
        CHECK(host.Value(0) == 1.0F);

        std::size_t maxRequests{}, maxBytes{};
        for (std::uint64_t tick = 3; tick <= 20; ++tick) {
            const auto value = static_cast<double>(tick);
            host.Capture(tick, value, -value);
            const auto delta = host.Message(0, Ack(root, *host.codecs[0]));
            REQUIRE(delta.payload.at(5) == std::byte{1});
            const auto before = host.scene->View();
            replica.State(delta);
            REQUIRE(before.IsCurrent());
            const auto applied = [&] {
                Tests::AllocationProbe::ScopedMeasurement probe;
                auto result = host.Apply();
                const auto sample = probe.Snapshot();
                maxRequests = std::max(maxRequests, sample.requests);
                maxBytes = std::max(maxBytes, sample.requestedBytes);
                return result;
            }();
            REQUIRE(applied.HasValue());
            REQUIRE(applied.Value().applied == 1);
            REQUIRE(host.Value(0) == value);
            root = host.sender.capture->Latest(Object().object).Value();
        }
        std::cout << "NET-004.12 retained_limit=" << 2 * ImpairedReplica::StateBytes << " max_apply_requests=" << maxRequests
                  << " max_apply_requested_bytes=" << maxBytes << '\n';
    }

    TEST_CASE("A committed handoff rejects delayed owner work and converges through a fresh full state and delta",
              "[network][apply][qualification][ownership]") {
        ImpairedReplica replica;
        auto &host = replica.host;
        RpcDispatchTestSupport::Fixture caller;
        const ReplicationOwnershipPeer previous{caller.peer, caller.connection, caller.generation};
        const ReplicationOwnershipPeer successor{NetworkPeerId::Create(11).Value(), ConnectionHandle::Create(3, 1).Value(),
                                                 TestSupport::Session(8)};
        const auto second = RpcDispatchTestSupport::Fixture::ActiveSessionFor(successor.connection, successor.generation);
        const ReplicationRoleBinding initial{Recipient().revision,
                                             World().session,
                                             Object().object,
                                             SchemaId(10),
                                             {1, 0},
                                             ReplicationExecutionRole::AuthorityServer,
                                             {},
                                             previous.identity};
        auto authority = std::make_shared<ReplicationRoleState>(ReplicationRoleState::Create(initial).Value());
        auto dispatch = RpcGameplayDispatch::Create(caller.descriptors, host.sender.lifecycle).Value();
        REQUIRE(
            dispatch->RegisterPeer(caller.session, previous.connection, previous.generation, previous.identity, RpcRemoteRole::Client, 22)
                .HasValue());
        REQUIRE(dispatch->RegisterPeer(second, successor.connection, successor.generation, successor.identity, RpcRemoteRole::Client, 22)
                    .HasValue());
        REQUIRE(dispatch->RegisterObject(initial.object, authority).HasValue());
        REQUIRE(dispatch->RegisterHandler(caller.rpc, caller.handler, {}, caller.moduleLease).HasValue());
        InstallProjection(host, authority->Snapshot().Value());
        auto history = ReplicationSnapshotHistory::Create({host.peer.connection, World().session, World().scene, 1}, {4, 4096, 20}).Value();
        const auto baseline = [&] {
            const auto &codec = *host.codecs[0];
            return history
                ->Baseline(host.sender.Pin(), codec.Recipient().revision, codec.DescriptorGeneration(), codec.ProjectionFingerprint(),
                           replica.tick)
                .Value();
        };

        host.Capture(1, 4, -4);
        const auto first = host.Message(0);
        const auto oldReceipt = history->RetainSent(SentProjection(host), replica.tick).Value();
        replica.State(first);
        REQUIRE(host.Apply().Value().applied == 1);
        REQUIRE(history->Acknowledge(oldReceipt, replica.tick).HasValue());
        const auto before = host.scene->View();
        host.Capture(2, 7, -7);
        const auto oldDelta = host.Message(0, baseline());
        REQUIRE(oldDelta.payload.at(5) == std::byte{1});
        replica.State(oldDelta, 0);
        const auto delayed = caller.Message(2, initial.object);
        replica.Deliver(caller.Message(1, initial.object), 2, [&](const auto &message, std::size_t copy) {
            const auto accepted = dispatch->HandleAdmitted(caller.Context(), message);
            if (copy == 0)
                REQUIRE(accepted.HasValue());
            else
                TestSupport::RequireError(accepted, NetworkErrors::MessageDeliveryInvalid);
        });

        const ReplicationWorldWorkRequest work{World().scene, World().session, Runtime::RuntimePhase::FixedUpdate, 23, {}};
        const auto published = dispatch->TransferOwnershipAtSafePoint(work, {initial, previous, successor}, 23);
        REQUIRE(published.HasValue());
        REQUIRE(authority->IsCurrent(published.Value()));
        REQUIRE(published.Value().autonomousOwner == successor.identity);
        REQUIRE(published.Value().revision.Value() == 2);
        InstallProjection(host, published.Value());
        REQUIRE(dispatch->DrainAtGameplaySafePoint(work).Value().rejected == 1);
        const InboundMessageContext delayedContext{previous.connection, previous.generation, caller.session, 24, {}};
        replica.Deliver(delayed, 2, [&](const auto &message, std::size_t) {
            TestSupport::RequireError(dispatch->HandleAdmitted(delayedContext, message), NetworkErrors::ReplicationAuthorityDenied);
        });
        CHECK(caller.handler->calls == 0);
        replica.Deliver(oldDelta, 2, [&](const auto &message, std::size_t) {
            TestSupport::RequireError(host.Stage(message), ReplicationStateErrors::Stale);
        });
        REQUIRE(host.Apply().Value().applied == 0);
        REQUIRE(before.IsCurrent());
        REQUIRE(host.Value(0) == 4.0F);

        host.Capture(3, 11, -11);
        REQUIRE(history->Acknowledge(oldReceipt, replica.tick).HasValue());
        REQUIRE_FALSE(baseline().state);
        const auto full = host.Message(0, baseline());
        REQUIRE(full.payload.at(5) == std::byte{0});
        const auto currentReceipt = history->RetainSent(SentProjection(host), replica.tick).Value();
        replica.State(full);
        REQUIRE(before.IsCurrent());
        REQUIRE(host.Apply().Value().applied == 1);
        CHECK(host.Value(0) == 11.0F);
        REQUIRE(history->Acknowledge(currentReceipt, replica.tick).HasValue());
        host.Capture(4, 17, -17);
        REQUIRE(baseline().publicationRevision == currentReceipt.publicationRevision);
        const auto delta = host.Message(0, baseline());
        REQUIRE(delta.payload.at(5) == std::byte{1});
        replica.State(delta);
        CHECK(host.Value(0) == 11.0F);
        REQUIRE(host.Apply().Value().applied == 1);
        CHECK(host.Value(0) == 17.0F);
        CHECK(host.Value(1) == 0.0F);
        CHECK(host.Apply().Value().applied == 0);
    }

    TEST_CASE("Interrupted late join requires the complete authored and prefab inventory after packet loss",
              "[network][apply][qualification]") {
        ImpairedReplica replica{ReplicationInboundApplyMode::InitialSnapshot};
        auto &host = replica.host;
        host.Capture(1, 7, 9);
        const auto authored = host.Message(0);
        const auto prefab = host.Message(1);
        const auto before = host.scene->View();
        replica.State(authored);
        replica.State(prefab, 0);
        CHECK_FALSE(host.Apply().Value().initialPublished);
        CancellationSource cancel;
        cancel.RequestCancellation();
        REQUIRE(host.Apply(cancel.Token()).HasError());
        replica.State(prefab);
        REQUIRE_FALSE(host.Apply().Value().initialPublished);
        REQUIRE(before.IsCurrent());
        replica.State(authored);
        REQUIRE(before.IsCurrent());
        const auto complete = host.Apply().Value();
        CHECK(complete.initialPublished);
        CHECK(complete.applied == 2);
        CHECK(host.Value(0) == 7.0F);
        CHECK(host.Value(1) == 9.0F);
        const auto published = host.scene->View();
        CHECK(host.Apply().Value().applied == 0);
        CHECK(published.IsCurrent());
    }

    TEST_CASE("Queued duplicate updates cannot cross ownership, travel or disconnect boundaries", "[network][apply][qualification]") {
        ImpairedReplica replica;
        auto &host = replica.host;
        host.Capture(1, 3, -3);
        replica.State(host.Message(0));
        REQUIRE(host.Apply().Value().applied == 1);
        const auto published = host.scene->View();
        const auto root = host.sender.capture->Latest(Object().object).Value();
        host.Capture(2, 8, -8);
        const auto delta = host.Message(0, Ack(root, *host.codecs[0]));
        replica.State(delta, 0);
        replica.State(delta);
        SECTION("ownership migrates before Scene publication") {
            auto next = host.roles[0]->Snapshot().Value();
            next.revision = ReplicationRoleRevision::Create(2).Value();
            next.autonomousOwner = NetworkPeerId::Create(8).Value();
            REQUIRE(host.roles[0]->Stage({Recipient().revision, next}).HasValue());
            REQUIRE(host.roles[0]->CommitAtSafePoint(next.revision).HasValue());
            REQUIRE(host.Apply().HasError());
            CHECK(host.roles[0]->Snapshot().Value() == next);
        }
        SECTION("cancelled travel preserves the original world until the replacement commits") {
            auto next = World(2, ReplicationExecutionRole::SimulatedClient);
            next.scene = Runtime::SceneRuntimeId{11};
            CancellationSource cancel;
            REQUIRE(host.world.Stage(next, cancel.Token()).HasValue());
            cancel.RequestCancellation();
            REQUIRE(host.world.CommitAtSafePoint(next.scene, next.session).HasError());
            CHECK(host.world.CommittedObjectCount() == 2);
            REQUIRE(host.world.Stage(next).HasValue());
            REQUIRE(host.world.CommitAtSafePoint(next.scene, next.session).HasValue());
            REQUIRE(host.Apply().HasError());
            CHECK(host.world.ActiveDescriptor().Value() == next);
            CHECK(host.world.CommittedObjectCount() == 0);
        }
        SECTION("teardown retires queued state and an unexecuted RPC on the same connection") {
            auto &peer = host.peer;
            replica.Deliver(peer.Message(1), 2, [&](const auto &record, std::size_t copy) {
                const auto result = peer.dispatch->HandleAdmitted(peer.Context(), record);
                if (copy == 0)
                    REQUIRE(result.HasValue());
                else
                    TestSupport::RequireError(result, NetworkErrors::MessageDeliveryInvalid);
            });
            REQUIRE(replica.link.Send(Link::Scope(), peer.connection, ChannelId{}, TransportTrafficClass::Reliable, 0, delta.payload)
                        .Value()
                        .copyCount == 2);
            SECTION("disconnect discards both in-flight copies before peer revocation") {
                REQUIRE(replica.link.Close(Link::Scope(), peer.connection).Value() == 2);
                REQUIRE(replica.link.Advance(Link::Scope(), ++replica.tick, replica.events).Value() == 1);
                REQUIRE(replica.events.front().kind == DeterministicTransportEventKind::Disconnected);
                REQUIRE(replica.events.front().connection == peer.connection);
                peer.dispatch->RevokePeer(peer.connection);
                CHECK(peer.dispatch->DrainAtGameplaySafePoint(peer.Work()).Value().invoked == 0);
            }
            SECTION("shutdown preempts delivery and Gameplay drain") {
                CHECK(replica.link.Shutdown() == 2);
                CHECK(replica.link.Advance(Link::Scope(), ++replica.tick, replica.events).HasError());
            }
            peer.dispatch->Shutdown();
            CHECK(peer.dispatch->TerminalTotals().Value().cancelled == 1);
            CHECK(peer.handler->calls == 0);
            peer.world.BeginShutdown();
            CHECK(peer.world.CommittedObjectCount() == 0);
            const std::weak_ptr codec = host.codecs[0];
            host.codecs[0].reset();
            REQUIRE_FALSE(codec.expired());
            REQUIRE(host.inbound->Shutdown().HasValue());
            CHECK(codec.expired());
            host.sender.capture->Shutdown();
            CHECK_FALSE(root->IsCurrent());
            REQUIRE(peer.session->Shutdown(23));
            host.world.BeginShutdown();
            CHECK(host.world.CommittedObjectCount() == 0);
            CHECK(host.Apply().HasError());
            CHECK(host.Stage(delta).HasError());
            CHECK(replica.link.Shutdown() == 0);
        }
        CHECK(published.IsCurrent());
        CHECK(host.Value(0) == 3.0F);
    }
}  // namespace Horo::Network
