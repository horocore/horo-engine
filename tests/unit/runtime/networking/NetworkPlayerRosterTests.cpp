#include "Horo/Network/NetworkPlayerRoster.h"
#include "NetworkModeBindingTestSupport.h"

#include <catch2/catch_test_macros.hpp>
#include <functional>
#include <limits>
#include <stdexcept>
#include <thread>

namespace Horo::Network {
    namespace {
        using TestSupport::Id;
        using TestSupport::Session;
        using enum NetworkPlayerStatus;
        constexpr auto Server = AdmissionEndpoint::Server;

        struct Policy final : INetworkPlayerPolicy {
            std::function<void()> callback;
            NetworkPlayerDecision decision{NetworkPlayerDecision::Allow};
            NetworkPrincipalId seen{};
            unsigned calls{};

            NetworkPlayerDecision Check(NetworkPrincipalId principal) override {
                ++calls;
                seen = principal;
                if (callback)
                    callback();
                return decision;
            }
        };

        /** @brief Each candidate passes the real negotiation, authentication and channel activation barriers. */
        std::shared_ptr<PeerSessionLifecycle> Peer(std::uint32_t slot, std::uint32_t generation, std::uint64_t principal) {
            auto peer = ModeBindingTests::Negotiating(ConnectionHandle::Create(slot, generation).Value(), Session(generation));
            ModeBindingTests::CompleteAdmission(peer, Session(generation), {}, {}, {}, Id<NetworkPrincipalId>(principal));
            return peer;
        }

        struct RosterFixture {
            NetworkSessionGeneration game{Id<NetworkSessionGeneration>(5)};
            std::shared_ptr<Policy> policy{std::make_shared<Policy>()};
            std::shared_ptr<NetworkPlayerRoster> roster{NetworkPlayerRoster::Create(game, 1, policy).Value()};
            std::shared_ptr<PeerSessionLifecycle> first{Peer(1, 1, 20)};

            NetworkPlayerTicket Join() {
                const auto admitted = roster->Admit(Server, first, Session(1), 22);
                REQUIRE(admitted.status == Accepted);
                REQUIRE(admitted.ticket.has_value());
                REQUIRE(admitted.ticket->IsValid());
                return *admitted.ticket;
            }
        };
    }  // namespace

    TEST_CASE_METHOD(RosterFixture, "Player slots require a bounded game, activated server peer and product decision",
                     "[network][roster]") {
        CHECK(NetworkPlayerRoster::Create({}, 1, policy).HasError());
        CHECK(NetworkPlayerRoster::Create(game, 0, policy).HasError());
        CHECK(NetworkPlayerRoster::Create(game, MaximumProtectedAdmissions + 1, policy).HasError());
        CHECK(NetworkPlayerRoster::Create(game, 1, {}).HasError());
        auto pending = ModeBindingTests::Negotiating(TestSupport::Connection(), Session());
        CHECK(roster->Admit(Server, pending, Session(), 22).status == Rejected);
        CHECK(roster->Admit(AdmissionEndpoint::Client, first, Session(1), 22).status == Rejected);
        CHECK(roster->Admit(Server, first, Session(2), 22).status == Stale);
        CHECK(policy->calls == 0);
        CHECK(roster->Size() == 0);
        SECTION("policy can ban a verified principal") {
            policy->decision = NetworkPlayerDecision::Banned;
            const auto result = roster->Admit(Server, first, Session(1), 22);
            CHECK(result.status == Banned);
            CHECK_FALSE(result.ticket);
            CHECK(policy->seen == Id<NetworkPrincipalId>(20));
        }
        SECTION("rejection and exception fail closed") {
            policy->decision = NetworkPlayerDecision::Rejected;
            CHECK(roster->Admit(Server, first, Session(1), 22).status == Rejected);
            policy->callback = [] {
                throw std::runtime_error("test policy");
            };
            CHECK(roster->Admit(Server, first, Session(1), 22).status == Rejected);
        }
        SECTION("deadline has the same outcome before and after terminal publication") {
            const auto deadline = first->ActivityDeadline();
            CHECK(roster->Admit(Server, first, Session(1), deadline).status == TimedOut);
            REQUIRE(first->Expire(deadline));
            CHECK(roster->Admit(Server, first, Session(1), deadline).status == TimedOut);
            CHECK(policy->calls == 0);
        }
        CHECK(roster->Size() == 0);
    }

    TEST_CASE_METHOD(RosterFixture, "Occupied and reserved player slots preserve identity until a fresh reconnect", "[network][roster]") {
        const auto ticket = Join();
        CHECK(ticket.session == game);
        CHECK(ticket.slot == 1);
        auto other = Peer(2, 2, 21);
        auto returning = Peer(1, 3, 20);
        CHECK(roster->Admit(Server, returning, Session(3), 23).status == Duplicate);
        CHECK(roster->Admit(Server, other, Session(2), 23).status == Full);
        CHECK(policy->calls == 1);
        REQUIRE(roster->Disconnect(ticket, 23, 10));
        CHECK_FALSE(roster->IsActive(ticket, 23));
        CHECK_FALSE(roster->Disconnect(ticket, 23, 10));
        CHECK(roster->Admit(Server, other, Session(2), 24).status == Full);
        CHECK(roster->Admit(Server, other, Session(2), 24, ticket).status == Stale);
        CHECK(roster->Admit(Server, first, Session(1), 24, ticket).status == Stale);
        CHECK(roster->Admit(Server, returning, Session(3), 24).status == Duplicate);
        policy->decision = NetworkPlayerDecision::Banned;
        CHECK(roster->Admit(Server, returning, Session(3), 24, ticket).status == Banned);
        REQUIRE(roster->Size() == 1);
        policy->decision = NetworkPlayerDecision::Allow;
        const auto replacement = roster->Admit(Server, returning, Session(3), 32, ticket);
        REQUIRE(replacement.status == Accepted);
        REQUIRE(replacement.ticket);
        CHECK(replacement.ticket->slot == ticket.slot);
        CHECK(replacement.ticket->revision > ticket.revision);
        CHECK_FALSE(roster->Release(ticket));
        CHECK_FALSE(roster->Disconnect(ticket, 32, 1));
        CHECK(roster->IsActive(*replacement.ticket, 32));
        REQUIRE(roster->Release(*replacement.ticket));
        CHECK(roster->Admit(Server, first, Session(1), 33).status == Stale);
        CHECK(roster->Admit(Server, returning, Session(3), 33).status == Stale);
        CHECK(roster->Size() == 0);
    }

    TEST_CASE_METHOD(RosterFixture, "Independent connection slots may finish authentication out of operation order", "[network][roster]") {
        roster = NetworkPlayerRoster::Create(game, 2, policy).Value();
        const auto second = Peer(2, 2, 21);
        const auto earlier = roster->Admit(Server, second, Session(2), 22);
        REQUIRE(earlier.ticket);
        const auto later = Join();
        REQUIRE(later.slot != earlier.ticket->slot);
        REQUIRE(roster->Size() == 2);
        REQUIRE(roster->Release(later));
        CHECK(roster->IsActive(*earlier.ticket, 23));
        CHECK(roster->Admit(Server, first, Session(1), 23).status == Stale);
        const auto third = Peer(1, 3, 22);
        const auto reused = roster->Admit(Server, third, Session(3), 24);
        REQUIRE(reused.ticket);
        CHECK(reused.ticket->slot == later.slot);
        CHECK(reused.ticket->revision > later.revision);
        CHECK_FALSE(roster->Release(later));
    }

    TEST_CASE_METHOD(RosterFixture, "Terminal and expired weak peers release through exact game tickets", "[network][roster]") {
        const auto original = Join();
        SECTION("the admission owner has shut down") {
            REQUIRE(first->Shutdown(23));
        }
        SECTION("the last owner has gone away") {
            const std::weak_ptr weak = first;
            first.reset();
            REQUIRE(weak.expired());
        }
        CHECK_FALSE(roster->IsActive(original, 23));
        roster->Expire(23);
        REQUIRE(roster->Disconnect(original, 23, 2));
        roster->Expire(24);
        CHECK(roster->Size() == 1);
        auto other = Peer(2, 2, 21);
        roster->Expire(25);
        REQUIRE(roster->Size() == 0);
        const auto next = roster->Admit(Server, other, Session(2), 25);
        REQUIRE(next.ticket);
        CHECK(next.ticket->revision > original.revision);
        auto stale = *next.ticket;
        stale.session = Id<NetworkSessionGeneration>(6);
        CHECK_FALSE(roster->Release(stale));
        CHECK_FALSE(roster->IsActive(*next.ticket, 24));
        CHECK(roster->IsActive(*next.ticket, 25));
        CHECK_FALSE(roster->Disconnect(*next.ticket, 25, std::numeric_limits<std::uint64_t>::max()));
        CHECK(roster->Disconnect(*next.ticket, 25, 0));
        CHECK(roster->Size() == 0);
    }

    TEST_CASE_METHOD(RosterFixture, "Reconnect expires exactly at the exclusive deadline", "[network][roster]") {
        const auto ticket = Join();
        REQUIRE(roster->Disconnect(ticket, 22, 3));
        auto returning = Peer(1, 2, 20);
        CHECK(roster->Admit(Server, returning, Session(2), 25, ticket).status == TimedOut);
        CHECK(roster->Size() == 0);
        CHECK(roster->Admit(Server, returning, Session(2), 24, ticket).status == Stale);
        CHECK(policy->calls == 1);
    }

    TEST_CASE_METHOD(RosterFixture, "Player decisions cannot bypass peer lifetime or shutdown reentrantly", "[network][roster]") {
        SECTION("a nested join cannot publish twice") {
            NetworkPlayerAdmission nested;
            policy->callback = [&] {
                nested = roster->Admit(Server, first, Session(1), 22);
            };
            const auto ticket = Join();
            CHECK(nested.status == Unavailable);
            CHECK(roster->Size() == 1);
            CHECK(roster->IsActive(ticket, 22));
        }
        SECTION("a terminal peer invalidates a positive decision") {
            policy->callback = [&] {
                (void)first->Shutdown(22);
            };
            CHECK(roster->Admit(Server, first, Session(1), 22).status == Stale);
            CHECK(roster->Size() == 0);
        }
        SECTION("shutdown while dropping the host's last references") {
            const std::weak_ptr weakRoster = roster;
            const std::weak_ptr weakPolicy = policy;
            policy->callback = [&] {
                roster->Shutdown();
                roster.reset();
                policy.reset();
                first.reset();
            };
            CHECK(roster->Admit(Server, first, Session(1), 22).status == Unavailable);
            CHECK(weakRoster.expired());
            CHECK(weakPolicy.expired());
        }
    }

    TEST_CASE_METHOD(RosterFixture, "Roster admission rechecks the original peer lifetime after policy", "[network][roster]") {
        SECTION("dropping the last peer owner leaves the player slot unused") {
            const std::weak_ptr original = first;
            policy->callback = [&] {
                first.reset();
            };
            const auto result = roster->Admit(Server, first, Session(1), 22);
            CHECK(original.expired());
            CHECK(result.status == Stale);
            CHECK_FALSE(result.ticket);
            CHECK(roster->Size() == 0);
            policy->callback = {};
            const auto other = Peer(2, 2, 21);
            const auto admitted = roster->Admit(Server, other, Session(2), 23);
            REQUIRE(admitted.ticket);
            CHECK(admitted.ticket->revision == 1);
        }
        SECTION("losing a reconnect peer preserves the original reservation") {
            const auto ticket = Join();
            REQUIRE(roster->Disconnect(ticket, 23, 10));
            auto returning = Peer(1, 2, 20);
            policy->callback = [&] {
                returning.reset();
            };
            const auto result = roster->Admit(Server, returning, Session(2), 24, ticket);
            CHECK(result.status == Stale);
            CHECK_FALSE(result.ticket);
            CHECK(roster->Size() == 1);
            policy->callback = {};
            const auto retry = Peer(1, 3, 20);
            const auto replacement = roster->Admit(Server, retry, Session(3), 25, ticket);
            REQUIRE(replacement.ticket);
            CHECK(replacement.ticket->slot == ticket.slot);
            CHECK(replacement.ticket->revision == ticket.revision + 1);
            CHECK(roster->IsActive(*replacement.ticket, 25));
        }
        SECTION("the original peer remains admissible through another owner") {
            const auto otherOwner = first;
            policy->callback = [&] {
                first.reset();
            };
            const auto ticket = Join();
            CHECK_FALSE(first);
            CHECK(roster->IsActive(ticket, 22));
            CHECK(otherOwner->State() == PeerSessionState::Active);
        }
    }

    TEST_CASE_METHOD(RosterFixture, "Only the owner lane may admit, release or stop the roster", "[network][roster]") {
        const auto ticket = Join();
        NetworkPlayerAdmission nested;
        bool released{};
        std::thread worker([&] {
            nested = roster->Admit(Server, first, Session(1), 22);
            released = roster->Release(ticket);
            roster->Shutdown();
        });
        worker.join();
        CHECK(nested.status == Unavailable);
        CHECK_FALSE(released);
        CHECK(roster->IsActive(ticket, 22));
        roster->Shutdown();
        roster->Shutdown();
        CHECK(roster->Size() == 0);
        CHECK_FALSE(roster->IsActive(ticket, 23));
        CHECK(roster->Admit(Server, first, Session(1), 23).status == Unavailable);
    }
}  // namespace Horo::Network
