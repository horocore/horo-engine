#include "Horo/Network/NetworkGameSession.h"
#include "NetworkModeBindingTestSupport.h"

#include <catch2/catch_test_macros.hpp>
#include <functional>
#include <limits>
#include <thread>

namespace Horo::Network {
    namespace {
        using TestSupport::Connection;
        using TestSupport::Id;
        using TestSupport::Session;
        constexpr auto Server = AdmissionEndpoint::Server;

        struct GamePolicy final : INetworkPlayerPolicy {
            std::function<void()> callback;

            NetworkPlayerDecision Check(NetworkPrincipalId) override {
                if (callback)
                    callback();
                return NetworkPlayerDecision::Allow;
            }
        };

        struct GameWorld {
            ReplicationWorldLifecycle world{ReplicationWorldLifecycle::Create().Value()};
            ReplicationWorldActivationDescriptor descriptor{Runtime::SceneRuntimeId{10}, Id<NetworkSessionGeneration>(1),
                                                            Id<ReplicationAuthorityEpoch>(1), ReplicationExecutionRole::AuthorityServer};

            explicit GameWorld(ReplicationExecutionRole role = ReplicationExecutionRole::AuthorityServer) {
                descriptor.role = role;
                REQUIRE(world.Stage(descriptor).HasValue());
                REQUIRE(world.CommitAtSafePoint(descriptor.scene, descriptor.session).HasValue());
            }

            ReplicationWorldReadLease Acquire() const {
                return world.Acquire({descriptor.scene, descriptor.session, Runtime::RuntimePhase::FixedUpdate, 1, {}}).Value();
            }
        };

        struct GameFixture : GameWorld {
            ReplicationWorldReadLease lease{Acquire()};
            NetworkInitialStateStamp stamp{descriptor.session, descriptor.authority, 1};
            std::shared_ptr<GamePolicy> policy{std::make_shared<GamePolicy>()};
            NetworkSessionGeneration session{Id<NetworkSessionGeneration>(8)};
            std::shared_ptr<NetworkGameSession> game{NetworkGameSession::Start(session, lease, {1, 5, 4}, policy).Value()};
            std::shared_ptr<PeerSessionLifecycle> first{ModeBindingTests::Active(Connection(), Session(7))};

            NetworkGamePlayer Join() {
                const auto result = game->Join(Server, first, Session(7), 22);
                REQUIRE(result.player.has_value());
                return *result.player;
            }

            NetworkGamePlayer Play() {
                const auto player = Join();
                REQUIRE(game->StageInitial(player, lease, stamp, 22));
                REQUIRE(game->ConfirmInitial(player, lease, stamp, 23));
                REQUIRE(game->AdmitPlay(player, lease, 23));
                return player;
            }
        };
    }  // namespace

    TEST_CASE_METHOD(GameFixture, "Game start requires live server authority and bounded clocks", "[network][game]") {
        GameWorld client{ReplicationExecutionRole::SimulatedClient};
        CHECK(NetworkGameSession::Start(session, client.Acquire(), {1, 5, 4}, policy).HasError());
        CHECK(NetworkGameSession::Start(session, lease, {1, 0, 4}, policy).HasError());
        CHECK_FALSE(game->Advance(0));
        CHECK_FALSE(game->Join(Server, first, Session(7), std::numeric_limits<std::uint64_t>::max()).player);
        CHECK(game->Join(Server, first, Session(7), 22).player);
        world.BeginShutdown();
        CHECK(NetworkGameSession::Start(session, lease, {1, 5, 4}, policy).HasError());
    }

    TEST_CASE_METHOD(GameFixture, "Gameplay requires an exact authenticated route and staged world receipt", "[network][game]") {
        const auto player = Join();
        GameWorld other;
        CHECK_FALSE(game->AdmitPlay(player, lease, 22));
        CHECK_FALSE(game->ConfirmInitial(player, lease, stamp, 22));
        CHECK_FALSE(game->StageInitial(player, other.Acquire(), stamp, 22));
        CHECK_FALSE(game->StageInitial(player, lease, {}, 22));
        REQUIRE(game->StageInitial(player, lease, stamp, 22));
        CHECK(game->StageInitial(player, lease, stamp, 22));
        auto newer = stamp;
        ++newer.tick;
        REQUIRE(game->StageInitial(player, lease, newer, 23));
        CHECK_FALSE(game->StageInitial(player, lease, stamp, 23));
        CHECK_FALSE(game->ConfirmInitial(player, lease, stamp, 23));
        CHECK_FALSE(game->ConfirmInitial(player, other.Acquire(), newer, 23));
        REQUIRE(game->ConfirmInitial(player, lease, newer, 23));
        CHECK(game->ConfirmInitial(player, lease, newer, 23));
        auto wrong = player;
        wrong.connection = Connection(4);
        CHECK_FALSE(game->AdmitPlay(wrong, lease, 23));
        wrong = player;
        wrong.generation = Session(8);
        CHECK_FALSE(game->AdmitPlay(wrong, lease, 23));
        CHECK_FALSE(game->AdmitPlay(player, lease, 22));
        CHECK(game->AdmitPlay(player, lease, 23));
    }

    TEST_CASE_METHOD(GameFixture, "Changed initial object cohort requires a fresh snapshot", "[network][game]") {
        const auto player = Join();
        REQUIRE(game->StageInitial(player, lease, stamp, 22));
        const NetworkObjectMappingEntry object{NetworkObjectId::Create(descriptor.authority, 1, 1).Value(),
                                               Runtime::EntityRef{descriptor.scene, Runtime::EntityId{1, 1}},
                                               {ReplicationSchemaId::Create(7).Value(), {1, 0}, std::nullopt}};
        REQUIRE(world.RegisterObject(descriptor.scene, descriptor.session, object).HasValue());
        auto current = Acquire();
        CHECK_FALSE(game->ConfirmInitial(player, lease, stamp, 23));
        CHECK_FALSE(game->ConfirmInitial(player, current, stamp, 23));
        CHECK_FALSE(game->StageInitial(player, current, stamp, 23));
        ++stamp.tick;
        REQUIRE(game->StageInitial(player, current, stamp, 23));
        CHECK(game->ConfirmInitial(player, current, stamp, 23));
    }

    TEST_CASE_METHOD(GameFixture, "Confirmed disconnect reserves only the verified principal and requires another initial receipt",
                     "[network][game]") {
        const auto player = Play();
        const auto work = game->AdmitPlay(player, lease, 23).value();
        REQUIRE(game->Disconnect(player, 24));
        CHECK(work.IsCancellationRequested());
        CHECK_FALSE(game->Disconnect(player, 24));
        auto next = ModeBindingTests::Active(Connection(4), Session(8));
        SECTION("exclusive grace deadline") {
            CHECK(game->Join(Server, next, Session(8), 28, player.ticket).status == NetworkPlayerStatus::TimedOut);
            CHECK(game->Join(Server, next, Session(8), 28).player);
        }
        SECTION("replacement") {
            auto wrong = ModeBindingTests::Negotiating(Connection(4), Session(8));
            ModeBindingTests::CompleteAdmission(wrong, Session(8), {}, {}, {}, Id<NetworkPrincipalId>(21));
            CHECK_FALSE(game->Join(Server, wrong, Session(8), 25, player.ticket).player);
            auto result = game->Join(Server, next, Session(8), 27, player.ticket);
            REQUIRE(result.player);
            auto replacement = *result.player;
            CHECK(replacement.ticket.revision > player.ticket.revision);
            CHECK_FALSE(game->AdmitPlay(replacement, lease, 27));
            REQUIRE(game->StageInitial(replacement, lease, stamp, 27));
            CHECK_FALSE(game->ConfirmInitial(player, lease, stamp, 27));
            REQUIRE(game->ConfirmInitial(replacement, lease, stamp, 27));
            CHECK_FALSE(game->Disconnect(player, 27));
            CHECK(game->AdmitPlay(replacement, lease, 27));
        }
    }

    TEST_CASE_METHOD(GameFixture, "Initial admission expires without a reservation even after duplicate staging", "[network][game]") {
        const auto player = Join();
        REQUIRE(game->StageInitial(player, lease, stamp, 22));
        REQUIRE(game->StageInitial(player, lease, stamp, 26));
        CHECK_FALSE(game->ConfirmInitial(player, lease, stamp, 27));
        auto next = ModeBindingTests::Active(Connection(4), Session(8));
        CHECK_FALSE(game->Join(Server, next, Session(8), 27, player.ticket).player);
        CHECK(game->Join(Server, next, Session(8), 27).player);
    }

    TEST_CASE_METHOD(GameFixture, "Committed travel retires the old game and cancels all play before another tick", "[network][game]") {
        const auto player = Play();
        const auto work = game->AdmitPlay(player, lease, 23).value();
        const ReplicationWorldActivationDescriptor next{Runtime::SceneRuntimeId{11}, Id<NetworkSessionGeneration>(2),
                                                        Id<ReplicationAuthorityEpoch>(2), ReplicationExecutionRole::AuthorityServer};
        REQUIRE(world.Stage(next).HasValue());
        CHECK(game->AdmitPlay(player, lease, 24));
        REQUIRE(world.CommitAtSafePoint(next.scene, next.session).HasValue());
        CHECK(work.IsCancellationRequested());
        CHECK_FALSE(game->Advance(25));
        game->Stop();
        CHECK(game->Terminal() == NetworkGameEnd::WorldRetired);
        CHECK_FALSE(game->AdmitPlay(player, lease, 26));
    }

    TEST_CASE_METHOD(GameFixture, "Peer loss, explicit stop and destruction cancel outstanding game work", "[network][game]") {
        const auto player = Play();
        const auto work = game->AdmitPlay(player, lease, 23).value();
        SECTION("lost peer") {
            first.reset();
            REQUIRE(game->Advance(24));
            CHECK_FALSE(game->AdmitPlay(player, lease, 24));
        }
        SECTION("stop") {
            game->Stop();
            world.BeginShutdown();
            game->Stop();
            CHECK(game->Terminal() == NetworkGameEnd::Stopped);
            CHECK_FALSE(game->Advance(24));
        }
        SECTION("last owner") {
            game.reset();
        }
        CHECK(work.IsCancellationRequested());
    }

    TEST_CASE_METHOD(GameFixture, "Game admission cannot outlive the peer released by player policy", "[network][game]") {
        policy->callback = [&] {
            first.reset();
        };
        const auto rejected = game->Join(Server, first, Session(7), 22);
        CHECK_FALSE(rejected.player);
        CHECK(rejected.status == NetworkPlayerStatus::Stale);

        // No binding was published, so a retry may use the same connection generation.
        policy->callback = {};
        first = ModeBindingTests::Active(Connection(), Session(7));
        const auto retry = Join();
        CHECK(retry.ticket.revision == 1);
    }

    TEST_CASE_METHOD(GameFixture, "Admission survives reentrant shutdown and rejects foreign threads", "[network][game]") {
        bool advanced = true;
        std::thread other([&] {
            advanced = game->Advance(60);
            game->Stop();
        });
        other.join();
        CHECK_FALSE(advanced);
        CHECK_FALSE(game->Terminal());
        const std::weak_ptr<NetworkGameSession> weak = game;
        policy->callback = [&] {
            game->Stop();
            game.reset();
        };
        CHECK_FALSE(game->Join(Server, first, Session(7), 22).player);
        CHECK(weak.expired());
    }

    TEST_CASE_METHOD(GameFixture, "Draining closes admission before the last synchronized player leaves", "[network][game]") {
        const auto player = Play();
        const auto jobs = game->AdmitPlay(player, lease, 23);
        REQUIRE(jobs);
        CHECK_FALSE(game->BeginDrain(22, 30));
        CHECK_FALSE(game->BeginDrain(23, 22));
        REQUIRE(game->BeginDrain(23, 30));
        CHECK(game->BeginDrain(24, 30));
        CHECK_FALSE(game->BeginDrain(24, 31));
        policy->callback = [] {
            FAIL("Admission policy must not run while draining");
        };
        CHECK_FALSE(game->Join(Server, first, Session(7), 24).player);
        CHECK_FALSE(game->Join(Server, first, Session(7), 24, player.ticket).player);
        CHECK(game->AdmitPlay(player, lease, 29));
        CHECK_FALSE(jobs->IsCancellationRequested());
        REQUIRE(game->Disconnect(player, 29));
        CHECK(jobs->IsCancellationRequested());
        CHECK(game->Terminal() == NetworkGameEnd::Drained);
        REQUIRE(game->Drain());
        CHECK(game->Drain()->forced == 0);
        CHECK(game->Drain()->deadline == 30);
    }

    TEST_CASE_METHOD(GameFixture, "Drain deadline cancels remaining work even without an intervening idle tick", "[network][game]") {
        const auto player = Play();
        const auto jobs = game->AdmitPlay(player, lease, 23);
        REQUIRE(jobs);
        REQUIRE(game->BeginDrain(23, 24));
        CHECK_FALSE(game->AdmitPlay(player, lease, 24));
        CHECK(jobs->IsCancellationRequested());
        game->Stop();
        CHECK(game->Terminal() == NetworkGameEnd::DrainExpired);
        REQUIRE(game->Drain());
        CHECK(game->Drain()->forced == 1);
    }

    TEST_CASE_METHOD(GameFixture, "Past drain deadlines distinguish initial requests from overdue retries", "[network][game]") {
        const auto player = Play();
        const auto jobs = game->AdmitPlay(player, lease, 23);
        REQUIRE(jobs);
        SECTION("an invalid first request leaves the admission clock unchanged") {
            CHECK_FALSE(game->BeginDrain(25, 24));
            CHECK_FALSE(game->Drain());
            CHECK(game->AdmitPlay(player, lease, 23));
            CHECK_FALSE(jobs->IsCancellationRequested());
        }
        SECTION("an overdue retry enforces the existing deadline without an idle tick") {
            REQUIRE(game->BeginDrain(23, 24));
            CHECK_FALSE(game->BeginDrain(25, 24));
            CHECK(jobs->IsCancellationRequested());
            CHECK(game->Terminal() == NetworkGameEnd::DrainExpired);
            REQUIRE(game->Drain());
            CHECK(game->Drain()->deadline == 24);
            CHECK(game->Drain()->forced == 1);
        }
    }

    TEST_CASE_METHOD(GameFixture, "Draining drops incomplete streams and observes world retirement first", "[network][game]") {
        SECTION("waiting for receipt") {
            const auto player = Join();
            REQUIRE(game->StageInitial(player, lease, stamp, 22));
            REQUIRE(game->BeginDrain(22, 22));
            CHECK_FALSE(game->ConfirmInitial(player, lease, stamp, 22));
            CHECK(game->Terminal() == NetworkGameEnd::Drained);
        }
        SECTION("world revoked") {
            Play();
            REQUIRE(game->BeginDrain(23, 24));
            world.BeginShutdown();
            CHECK_FALSE(game->Advance(24));
            CHECK(game->Terminal() == NetworkGameEnd::WorldRetired);
        }
        SECTION("callback cannot change admission") {
            policy->callback = [&] {
                CHECK_FALSE(game->BeginDrain(22, 23));
            };
            Join();
            CHECK_FALSE(game->Drain());
        }
    }
}  // namespace Horo::Network
