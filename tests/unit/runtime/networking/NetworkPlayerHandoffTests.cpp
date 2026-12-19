#include "Horo/Network/NetworkPlayerHandoff.h"
#include "NetworkModeBindingTestSupport.h"

#include <catch2/catch_test_macros.hpp>
#include <thread>

namespace Horo::Network {
    namespace {
        using TestSupport::Connection;
        using TestSupport::Id;
        using TestSupport::Session;
        constexpr auto Commit = Runtime::RuntimePhase::CommitDeferredLifecycleChanges;

        struct AllowPlayer final : INetworkPlayerPolicy {
            NetworkPlayerDecision Check(NetworkPrincipalId) override {
                return NetworkPlayerDecision::Allow;
            }
        };

        struct Authority {
            ReplicationWorldLifecycle world{ReplicationWorldLifecycle::Create().Value()};
            ReplicationWorldActivationDescriptor descriptor;
            std::shared_ptr<NetworkGameSession> game;
            NetworkGamePlayer player;

            Authority(std::uint32_t id, const std::shared_ptr<PeerSessionLifecycle> &peer, bool confirm = true)
                : descriptor{Runtime::SceneRuntimeId{id}, Id<NetworkSessionGeneration>(id), Id<ReplicationAuthorityEpoch>(id),
                             ReplicationExecutionRole::AuthorityServer} {
                REQUIRE(world.Stage(descriptor).HasValue());
                REQUIRE(world.CommitAtSafePoint(descriptor.scene, descriptor.session).HasValue());
                auto lease = Acquire();
                game = NetworkGameSession::Start(Id<NetworkSessionGeneration>(id + 100), lease, {1, 5, 4}, std::make_shared<AllowPlayer>())
                           .Value();
                const auto admission = game->Join(AdmissionEndpoint::Server, peer, Session(7), 22);
                REQUIRE(admission.player);
                player = *admission.player;
                NetworkInitialStateStamp stamp{descriptor.session, descriptor.authority, 1};
                REQUIRE(game->StageInitial(player, lease, stamp, 22));
                if (confirm)
                    REQUIRE(game->ConfirmInitial(player, lease, stamp, 23));
            }

            ReplicationWorldReadLease Acquire() const {
                return world.Acquire({descriptor.scene, descriptor.session, Commit, 1, {}}).Value();
            }
        };

        struct Overlap {
            std::shared_ptr<PeerSessionLifecycle> peer{ModeBindingTests::Active(Connection(), Session(7))};
            Authority oldGame{1, peer};
            Authority newGame{2, peer};
            ReplicationWorldReadLease outgoing{oldGame.Acquire()};
            ReplicationWorldReadLease incoming{newGame.Acquire()};
            NetworkPlayerHandoffEndpoint source{*oldGame.game, oldGame.player, outgoing};
            NetworkPlayerHandoffEndpoint target{*newGame.game, newGame.player, incoming};
            NetworkPlayerHandoff handoff;
            std::array<NetworkPlayerHandoffField, 3> fields{{{FieldId::Create(1).Value(), ReplicationValueKind::Boolean},
                                                             {FieldId::Create(2).Value(), ReplicationValueKind::SignedInteger},
                                                             {FieldId::Create(4).Value(), ReplicationValueKind::UnsignedInteger}}};
            NetworkPlayerHandoffDescriptor schema{ReplicationSchemaId::Create(7).Value(), {1, 0}, fields};
            std::array<NetworkPlayerHandoffValue, 3> values{true, std::int64_t{-20}, std::uint64_t{44}};
            decltype(values) output{};

            bool Prepare() {
                return handoff.Prepare(source, target, schema, values, 24, 28);
            }

            bool Take(std::uint64_t now = 25, Runtime::RuntimePhase phase = Commit) {
                return handoff.Take(source, target, schema, output, now, phase);
            }
        };
    }  // namespace

    TEST_CASE_METHOD(Overlap, "Only declared player scalars cross confirmed authority worlds once", "[network][handoff]") {
        const auto snapshot = values;
        REQUIRE(Prepare());
        values = {};
        bool workerResult = true;
        std::thread worker([&] {
            workerResult = Take();
        });
        worker.join();
        CHECK_FALSE(workerResult);
        REQUIRE(Take());
        CHECK(output == snapshot);
        CHECK_FALSE(Take());
        CHECK_FALSE(Prepare());
        CHECK(oldGame.game->AdmitPlay(source.player, outgoing, 26));
        CHECK(newGame.game->AdmitPlay(target.player, incoming, 26));
    }

    TEST_CASE_METHOD(Overlap, "Handoff requires independent confirmed games on the exact authenticated peer", "[network][handoff]") {
        SECTION("same world") {
            CHECK_FALSE(handoff.Prepare(source, source, schema, values, 24, 28));
        }
        SECTION("initial state still pending") {
            Authority joining{3, peer, false};
            CHECK_FALSE(handoff.Prepare(source, {*joining.game, joining.player, joining.Acquire()}, schema, values, 24, 28));
        }
        SECTION("matching route numbers on an independent peer") {
            auto other = ModeBindingTests::Negotiating(Connection(), Session(7));
            auto principal = Id<NetworkPrincipalId>(20);
            SECTION("same principal") {}
            SECTION("different principal") {
                principal = Id<NetworkPrincipalId>(21);
            }
            ModeBindingTests::CompleteAdmission(other, Session(7), {}, {}, {}, principal);
            Authority another{2, other};
            REQUIRE(another.player == target.player);
            CHECK_FALSE(handoff.Prepare(source, {*another.game, another.player, another.Acquire()}, schema, values, 24, 28));
        }
        CHECK_FALSE(Prepare());
        CHECK(oldGame.game->AdmitPlay(source.player, outgoing, 25));
    }

    TEST_CASE_METHOD(Overlap, "Handoff rejects unbounded or ambiguous player declarations", "[network][handoff]") {
        SECTION("duplicate") {
            fields[1].id = fields[0].id;
        }
        SECTION("unsorted") {
            fields[2].id = fields[0].id;
        }
        SECTION("zero") {
            fields[0].id = {};
        }
        SECTION("wrong type") {
            values[1] = false;
        }
        SECTION("unsupported type") {
            fields[0].kind = ReplicationValueKind::ByteSequence;
        }
        SECTION("invalid schema") {
            schema.schema = {};
        }
        SECTION("invalid version") {
            schema.version = {};
        }
        SECTION("extra value") {
            schema.fields = schema.fields.first(2);
        }
        SECTION("over limit") {
            std::array<NetworkPlayerHandoffField, NetworkPlayerHandoff::MaximumFields + 1> many{};
            std::array<NetworkPlayerHandoffValue, many.size()> data{};
            std::uint32_t id = 1;
            for (auto &field : many)
                field = {FieldId::Create(id++).Value(), ReplicationValueKind::Boolean};
            schema.fields = many;
            CHECK_FALSE(handoff.Prepare(source, target, schema, data, 24, 28));
            return;
        }
        CHECK_FALSE(Prepare());
        CHECK_FALSE(Take());
    }

    TEST_CASE_METHOD(Overlap, "Rejected overlap never publishes a partial player or leaves replayable work", "[network][handoff]") {
        CancellationSource cancel;
        REQUIRE(handoff.Prepare(source, target, schema, values, 24, 28, cancel.Token()));
        auto phase = Commit;
        std::uint64_t now = 25;
        SECTION("target changes declaration") {
            fields[2].id = FieldId::Create(5).Value();
        }
        SECTION("target changes version") {
            ++schema.version.minor;
        }
        SECTION("expired") {
            now = 28;
        }
        SECTION("clock rollback") {
            now = 23;
        }
        SECTION("outside commit") {
            phase = Runtime::RuntimePhase::FixedUpdate;
        }
        SECTION("host cancellation") {
            cancel.RequestCancellation();
        }
        SECTION("discard") {
            handoff.Cancel();
        }
        SECTION("retired world") {
            oldGame.world.BeginShutdown();
        }
        SECTION("destination stopped") {
            newGame.game->Stop();
        }
        SECTION("draining") {
            REQUIRE(oldGame.game->BeginDrain(25, 27));
        }
        SECTION("disconnected") {
            REQUIRE(newGame.game->Disconnect(target.player, 25));
        }
        const auto untouched = output;
        CHECK_FALSE(Take(now, phase));
        CHECK_FALSE(Take());
        CHECK(output == untouched);
    }

    TEST_CASE_METHOD(Overlap, "Handoff pins the admission lifetime and mapping revision beyond numeric tickets", "[network][handoff]") {
        REQUIRE(Prepare());
        SECTION("new game reuses identities") {
            Authority replacement{2, peer};
            REQUIRE(replacement.player == target.player);
            CHECK_FALSE(handoff.Take(source, {*replacement.game, replacement.player, replacement.Acquire()}, schema, output, 25, Commit));
        }
        SECTION("fresh lease after structural change") {
            const auto &descriptor = newGame.descriptor;
            const NetworkObjectMappingEntry object{NetworkObjectId::Create(descriptor.authority, 1, 1).Value(),
                                                   Runtime::EntityRef{descriptor.scene, Runtime::EntityId{1, 1}},
                                                   {ReplicationSchemaId::Create(7).Value(), {1, 0}, std::nullopt}};
            REQUIRE(newGame.world.RegisterObject(descriptor.scene, descriptor.session, object).HasValue());
            auto current = newGame.Acquire();
            REQUIRE(newGame.game->AdmitPlay(target.player, current, 25));
            CHECK_FALSE(handoff.Take(source, {*newGame.game, target.player, current}, schema, output, 25, Commit));
        }
        CHECK_FALSE(Take());
        CHECK(output == decltype(output){});
    }
}  // namespace Horo::Network
