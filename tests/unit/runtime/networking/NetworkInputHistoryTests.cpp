#include "Horo/Network/NetworkInputHistory.h"
#include "NetworkInputTestSupport.h"

#include <algorithm>
#include <array>
#include <bit>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <thread>
#include <utility>
#include <vector>

namespace Horo::Network {
    using TestSupport::Id;
    using TestSupport::RequireError;

    namespace {
        using InputTest::Frame;
        using InputTest::Grant;

        /** @brief Caller-owned fake link with explicit delivery, drop, delay and duplication. */
        struct Link {
            NetworkInputGrant local = Grant(ReplicationExecutionRole::AutonomousClient);
            NetworkInputGrant remote = Grant(ReplicationExecutionRole::AuthorityServer);
            NetworkInputHistory client = NetworkInputHistory::Create(local, {4, 2}).Value();
            NetworkInputHistory server = NetworkInputHistory::Create(remote, {4, 2}).Value();

            std::vector<std::byte> Send(Input::SimulationTick first) {
                std::vector<std::byte> bytes(MaximumNetworkInputPacketBytes);
                const auto encoded = client.EncodeBatch(local, first, bytes);
                REQUIRE(encoded.HasValue());
                bytes.resize(encoded.Value());
                return bytes;
            }

            std::vector<std::byte> Receipt() {
                std::vector<std::byte> bytes(MaximumNetworkInputPacketBytes);
                const auto encoded = server.EncodeAcknowledgement(remote, bytes);
                REQUIRE(encoded.HasValue());
                bytes.resize(encoded.Value());
                return bytes;
            }
        };
    }  // namespace

    TEST_CASE("Network input resends preserve tick identity and only one command is consumed per player tick", "[network][input]") {
        Link link;
        auto frame = Frame(41);
        REQUIRE(link.client.Record(link.local, frame).Value() == NetworkInputRecordStatus::Queued);
        frame.jumpPressed = false;
        const auto lost = link.Send(41);
        RequireError(link.client.Record(link.local, frame), NetworkErrors::MessageDeliveryOutOfOrder);
        RequireError(link.client.Record(link.local, Frame(43)), NetworkErrors::MessageDeliveryOutOfOrder);
        REQUIRE(link.client.Record(link.local, Frame(42)).HasValue());
        REQUIRE(link.client.Record(link.local, Frame(43)).HasValue());
        const auto delayed = link.Send(41);
        const auto newer = link.Send(43);
        REQUIRE(link.server.ReceiveBatch(link.remote, newer).Value() == 1);
        REQUIRE(link.server.ReceiveBatch(link.remote, delayed).Value() == 2);
        REQUIRE(link.server.ReceiveBatch(link.remote, lost).Value() == 0);
        RequireError(link.server.Consume(link.remote, 42), NetworkErrors::MessageDeliveryOutOfOrder);
        const auto first = link.server.Consume(link.remote, 41).Value();
        REQUIRE_FALSE(first.missing);
        REQUIRE(first.sequence == 1);
        REQUIRE(first.frame == Frame(41));
        RequireError(link.server.Consume(link.remote, 41), NetworkErrors::MessageDeliveryOutOfOrder);
        REQUIRE(link.server.ReceiveBatch(link.remote, delayed).Value() == 0);
        const auto receipt = link.Receipt();
        REQUIRE(link.server.Consume(link.remote, 42).Value().frame == Frame(42));
        const auto cumulative = link.Receipt();
        const auto ack = link.client.Acknowledge(link.local, cumulative).Value();
        REQUIRE(cumulative.size() == 88);
        REQUIRE(ack.AcceptedFor(link.local, 0));
        REQUIRE_FALSE(ack.AcceptedFor(link.remote, 0));
        REQUIRE(ack.throughTick == 42);
        REQUIRE(ack.sequence == 2);
        REQUIRE_FALSE(ack.correctionRequired);
        RequireError(link.client.Acknowledge(link.local, receipt), NetworkErrors::MessageDeliveryOutOfOrder);
        RequireError(link.client.Acknowledge(link.local, cumulative), NetworkErrors::MessageDeliveryDuplicate);
        std::array<std::byte, MaximumNetworkInputPacketBytes> bytes;
        RequireError(link.client.EncodeBatch(link.local, 42, bytes), NetworkErrors::MessageDeliveryExpired);
        REQUIRE(link.Send(43) == newer);
    }

    TEST_CASE("A lost input remains resendable within one packet budget as later commands queue", "[network][input][resend]") {
        Link link;
        REQUIRE(link.client.Record(link.local, Frame(41)).HasValue());
        const auto lost = link.Send(41);
        REQUIRE(link.client.Record(link.local, Frame(42)).HasValue());
        const auto pair = link.Send(41);
        REQUIRE(pair.size() > lost.size());
        REQUIRE(link.server.ReceiveBatch(link.remote, link.Send(42)).Value() == 1);

        // A non-integral row budget must produce a complete packet without touching spare bytes.
        std::vector<std::byte> bytes(pair.size(), std::byte{0xff});
        const auto untouched = bytes;
        for (std::size_t budget = 0; budget < pair.size(); ++budget) {
            CAPTURE(budget);
            const auto sent = link.client.EncodeBatch(link.local, 41, std::span{bytes}.first(budget));
            if (budget < lost.size()) {
                RequireError(sent, NetworkErrors::MessageEnvelopeCapacityExceeded);
                REQUIRE(bytes == untouched);
                continue;
            }
            REQUIRE(sent.HasValue());
            REQUIRE(sent.Value() == lost.size());
            const auto packet = std::span{bytes}.first(sent.Value());
            REQUIRE(std::ranges::equal(packet, lost));
            REQUIRE(std::ranges::equal(std::span{bytes}.subspan(sent.Value()), std::span{untouched}.subspan(sent.Value())));
            REQUIRE(link.server.ReceiveBatch(link.remote, packet).Value() == (budget == lost.size() ? 1U : 0U));
        }
        REQUIRE(link.client.EncodeBatch(link.local, 41, bytes).Value() == pair.size());
        REQUIRE(bytes == pair);
        REQUIRE(link.server.ReceiveBatch(link.remote, bytes).Value() == 0);
        REQUIRE(link.server.Consume(link.remote, 41).Value().frame == Frame(41));
        REQUIRE(link.server.Consume(link.remote, 42).Value().frame == Frame(42));
        const auto receipt = link.Receipt();
        const auto ack = link.client.Acknowledge(link.local, receipt).Value();
        CHECK(ack.sequence == 2);
        CHECK_FALSE(ack.correctionRequired);
        RequireError(link.client.Acknowledge(link.local, receipt), NetworkErrors::MessageDeliveryDuplicate);
        RequireError(link.client.EncodeBatch(link.local, 41, bytes), NetworkErrors::MessageDeliveryExpired);
    }

    TEST_CASE("Network input gaps produce neutral commands and a cumulative correction even after ack loss", "[network][input]") {
        Link link;
        for (auto tick : {41, 42, 43})
            REQUIRE(link.client.Record(link.local, Frame(tick)).HasValue());
        const auto delayed = link.Send(41);
        REQUIRE(link.server.ReceiveBatch(link.remote, link.Send(42)).Value() == 2);
        const auto gap = link.server.Consume(link.remote, 41).Value();
        REQUIRE(gap.missing);
        REQUIRE(gap.frame == Input::GameplayInputFrame{41});
        REQUIRE(link.server.ReceiveBatch(link.remote, delayed).Value() == 0);
        REQUIRE(link.server.Consume(link.remote, 42).Value().frame == Frame(42));
        const auto ack = link.client.Acknowledge(link.local, link.Receipt()).Value();
        REQUIRE(ack.latestMissingTick == 41);
        REQUIRE(ack.correctionRequired);
        REQUIRE(link.server.Consume(link.remote, 43).Value().frame == Frame(43));
        const auto next = link.client.Acknowledge(link.local, link.Receipt()).Value();
        REQUIRE_FALSE(next.correctionRequired);
        REQUIRE(next.AcceptedFor(link.local, 2));
        REQUIRE_FALSE(next.AcceptedFor(link.local, 0));
        REQUIRE(ack.AcceptedFor(link.local, 0));
        auto edited = ack;
        edited.latestMissingTick = 42;
        REQUIRE_FALSE(edited.AcceptedFor(link.local, 0));
        edited = ack;
        edited.correctionRequired = false;
        REQUIRE_FALSE(edited.AcceptedFor(link.local, 0));
        edited = ack;
        ++edited.throughTick;
        ++edited.sequence;
        REQUIRE_FALSE(edited.AcceptedFor(link.local, 0));
    }

    TEST_CASE("Accepted input receipts expire with the original client ledger", "[network][input][lifecycle]") {
        Link link;
        REQUIRE(link.client.Record(link.local, Frame(41)).HasValue());
        REQUIRE(link.server.Consume(link.remote, 41).Value().missing);
        const auto ack = link.client.Acknowledge(link.local, link.Receipt()).Value();
        REQUIRE(ack.AcceptedFor(link.local, 0));
        auto active = std::move(link.client);
        REQUIRE(link.client.Shutdown().HasValue());
        REQUIRE(ack.AcceptedFor(link.local, 0));

        SECTION("Disconnect explicitly retires the client") {
            REQUIRE(active.Shutdown().HasValue());
        }
        SECTION("Overflow requires a fresh authoritative stream") {
            for (auto tick : {42, 43, 44, 45})
                REQUIRE(active.Record(link.local, Frame(tick)).Value() == NetworkInputRecordStatus::Queued);
            REQUIRE(ack.AcceptedFor(link.local, 0));
            REQUIRE(active.Record(link.local, Frame(46)).Value() == NetworkInputRecordStatus::ResyncRequired);
        }
        SECTION("Destruction retires the final owner") {
            const auto finalOwner = std::move(active);
            REQUIRE(ack.AcceptedFor(link.local, 0));
        }
        SECTION("Replacement destroys the prior ledger even if the caller still supplies its grant") {
            auto replacement = link.local;
            replacement.stream = Id<NetworkInputStreamId>(18);
            active = NetworkInputHistory::Create(replacement, {4, 2}).Value();
        }
        CHECK_FALSE(ack.AcceptedFor(link.local, 0));
        CHECK(ack.correctionRequired);
        CHECK(ack.latestMissingTick == 41);
    }

    TEST_CASE("Network input history overflow terminally requires an authoritative resync", "[network][input]") {
        Link link;
        for (auto tick : {41, 42, 43, 44})
            REQUIRE(link.client.Record(link.local, Frame(tick)).Value() == NetworkInputRecordStatus::Queued);
        const auto old = link.Send(41);
        REQUIRE(link.client.Record(link.local, Frame(45)).Value() == NetworkInputRecordStatus::ResyncRequired);
        std::array<std::byte, MaximumNetworkInputPacketBytes> bytes;
        RequireError(link.client.EncodeBatch(link.local, 41, bytes), NetworkErrors::MessageDeliveryTerminal);
        RequireError(link.client.Record(link.local, Frame(45)), NetworkErrors::MessageDeliveryTerminal);
        REQUIRE(link.server.Shutdown().HasValue());
        REQUIRE(link.server.Shutdown().HasValue());
        RequireError(link.server.ReceiveBatch(link.remote, old), NetworkErrors::MessageDeliveryTerminal);
        link.remote.stream = Id<NetworkInputStreamId>(18);
        auto replacement = NetworkInputHistory::Create(link.remote, {4, 2}).Value();
        RequireError(replacement.ReceiveBatch(link.remote, old), NetworkErrors::ReplicationWorldStale);
        REQUIRE(replacement.Consume(link.remote, 41).Value().missing);
    }

    TEST_CASE("Network input rejects invalid grants, non-owner calls and stale bindings before consumption", "[network][input]") {
        Link link;
        for (const NetworkInputLimits limits : {NetworkInputLimits{0, 0},
                                                {1, 0},
                                                {1, 2},
                                                {MaximumNetworkInputWindow + 1, 1},
                                                {MaximumNetworkInputWindow, MaximumNetworkInputBatch + 1}})
            RequireError(NetworkInputHistory::Create(link.local, limits), NetworkErrors::TransportBudgetInvalid);
        auto foreign = link.remote;
        foreign.remote = Id<NetworkPeerId>(8);
        RequireError(NetworkInputHistory::Create(foreign, {1, 1}), NetworkErrors::ReplicationAuthorityDenied);
        auto simulated = link.local;
        simulated.binding.role = ReplicationExecutionRole::SimulatedClient;
        simulated.binding.autonomousOwner.reset();
        RequireError(NetworkInputHistory::Create(simulated, {1, 1}), NetworkErrors::ReplicationAuthorityDenied);
        RequireError(link.server.Record(link.remote, Frame(41)), NetworkErrors::ReplicationAuthorityDenied);
        RequireError(link.client.Consume(link.local, 41), NetworkErrors::ReplicationAuthorityDenied);

        REQUIRE(link.client.Record(link.local, Frame(41)).HasValue());
        const auto original = link.Send(41);
        RequireError(link.server.ReceiveBatch(foreign, original), NetworkErrors::ReplicationWorldStale);
        REQUIRE(link.server.ReceiveBatch(link.remote, original).Value() == 1);
        auto changed = link.remote;
        changed.binding.revision = Id<ReplicationRoleRevision>(7);
        RequireError(link.server.Consume(changed, 41), NetworkErrors::ReplicationWorldStale);
        auto afterTransfer = NetworkInputHistory::Create(changed, {4, 2}).Value();
        RequireError(afterTransfer.ReceiveBatch(changed, original), NetworkErrors::ReplicationWorldStale);
        changed = link.remote;
        changed.admission = TestSupport::Session(9);
        RequireError(link.server.Consume(changed, 41), NetworkErrors::ReplicationWorldStale);
        changed = link.remote;
        changed.connection = TestSupport::Connection(8);
        RequireError(link.server.Consume(changed, 41), NetworkErrors::ReplicationWorldStale);
        changed = link.remote;
        changed.binding.object = changed.binding.object.NextGeneration().Value();
        auto afterReuse = NetworkInputHistory::Create(changed, {4, 2}).Value();
        RequireError(afterReuse.ReceiveBatch(changed, original), NetworkErrors::ReplicationWorldStale);
        const auto offThread = [&] {
            auto result = Result<NetworkInputDecision>::Success({});
            std::thread worker([&] {
                result = link.server.Consume(link.remote, 41);
            });
            worker.join();
            return result;
        }();
        RequireError(offThread, NetworkErrors::ReplicationRoleWrongThread);
        REQUIRE(link.server.Consume(link.remote, 41).Value().frame == Frame(41));
    }

    TEST_CASE("Network input malformed and conflicting batch suffixes never admit a prefix", "[network][input]") {
        Link link;
        auto invalid = Frame(41);
        invalid.moveY = std::numeric_limits<float>::quiet_NaN();
        RequireError(link.client.Record(link.local, invalid), NetworkErrors::MessageEnvelopeInvalid);
        REQUIRE(link.client.Record(link.local, Frame(41)).HasValue());
        REQUIRE(link.client.Record(link.local, Frame(42)).HasValue());
        const auto valid = link.Send(41);
        for (std::size_t n = 0; n < valid.size(); ++n)
            RequireError(link.server.ReceiveBatch(link.remote, std::span{valid}.first(n)), NetworkErrors::MessageEnvelopeInvalid);
        auto malformed = valid;
        malformed.push_back(std::byte{});
        RequireError(link.server.ReceiveBatch(link.remote, malformed), NetworkErrors::MessageEnvelopeInvalid);
        malformed = valid;
        malformed.back() |= std::byte{0x80};
        RequireError(link.server.ReceiveBatch(link.remote, malformed), NetworkErrors::MessageEnvelopeInvalid);
        malformed = valid;
        malformed[79] = std::byte{0};  // sequence zero
        RequireError(link.server.ReceiveBatch(link.remote, malformed), NetworkErrors::MessageEnvelopeInvalid);
        malformed = valid;
        malformed[80] = std::byte{0xff};  // invalid count
        RequireError(link.server.ReceiveBatch(link.remote, malformed), NetworkErrors::MessageEnvelopeInvalid);
        malformed = valid;
        malformed[98] = std::byte{0x7f};
        malformed[99] = std::byte{0x80};  // second frame's moveX = +infinity
        RequireError(link.server.ReceiveBatch(link.remote, malformed), NetworkErrors::MessageEnvelopeInvalid);
        REQUIRE(link.server.ReceiveBatch(link.remote, link.Send(42)).Value() == 1);
        malformed = valid;
        malformed.back() ^= std::byte{1};
        RequireError(link.server.ReceiveBatch(link.remote, malformed), NetworkErrors::MessageDeliveryDuplicate);
        REQUIRE(link.server.Consume(link.remote, 41).Value().missing);
        REQUIRE(link.server.Consume(link.remote, 42).Value().frame == Frame(42));
    }

    TEST_CASE("Network input receipts never release a future, foreign or contradictory prefix", "[network][input]") {
        Link link;
        std::array<std::byte, 8> shortOutput{};
        RequireError(link.server.EncodeAcknowledgement(link.remote, shortOutput), NetworkErrors::MessageDeliveryOutOfOrder);
        REQUIRE(link.server.Consume(link.remote, 41).Value().missing);
        RequireError(link.server.EncodeAcknowledgement(link.remote, shortOutput), NetworkErrors::MessageEnvelopeCapacityExceeded);
        const auto receipt = link.Receipt();
        RequireError(link.client.Acknowledge(link.local, receipt), NetworkErrors::MessageDeliveryOutOfOrder);
        REQUIRE(link.client.Record(link.local, Frame(41)).HasValue());
        RequireError(link.client.EncodeBatch(link.local, 41, shortOutput), NetworkErrors::MessageEnvelopeCapacityExceeded);
        REQUIRE(shortOutput == std::array<std::byte, 8>{});
        const auto original = link.Send(41);
        for (std::size_t n = 0; n < receipt.size(); ++n)
            RequireError(link.client.Acknowledge(link.local, std::span{receipt}.first(n)), NetworkErrors::MessageEnvelopeInvalid);
        auto changed = receipt;
        changed[9] ^= std::byte{1};  // foreign session
        RequireError(link.client.Acknowledge(link.local, changed), NetworkErrors::ReplicationWorldStale);
        changed = receipt;
        changed.back() = std::byte{42};  // missing tick beyond this decision
        RequireError(link.client.Acknowledge(link.local, changed), NetworkErrors::MessageEnvelopeInvalid);
        REQUIRE(link.Send(41) == original);
        REQUIRE(link.client.Acknowledge(link.local, receipt).Value().correctionRequired);
        changed = receipt;
        changed.back() = std::byte{};  // same decision tick, contradictory cumulative evidence
        RequireError(link.client.Acknowledge(link.local, changed), NetworkErrors::MessageEnvelopeInvalid);
        REQUIRE(link.client.Record(link.local, Frame(42)).HasValue());
        REQUIRE(link.server.Consume(link.remote, 42).Value().missing);
        changed = link.Receipt();
        changed.back() = std::byte{};  // forget already acknowledged gap
        RequireError(link.client.Acknowledge(link.local, changed), NetworkErrors::MessageEnvelopeInvalid);
        REQUIRE(link.client.Acknowledge(link.local, link.Receipt()).Value().correctionRequired);
    }

    TEST_CASE("Network input wraps ring storage without wrapping the tick or sequence", "[network][input]") {
        Link link;
        for (Input::SimulationTick tick = 41; tick < 61; ++tick) {
            REQUIRE(link.client.Record(link.local, Frame(tick)).HasValue());
            const auto sent = link.Send(tick);
            REQUIRE(link.server.ReceiveBatch(link.remote, sent).Value() == 1);
            REQUIRE(link.server.Consume(link.remote, tick).Value().frame == Frame(tick));
            REQUIRE(link.client.Acknowledge(link.local, link.Receipt()).Value().sequence == tick - 40);
        }
        constexpr auto last = std::numeric_limits<Input::SimulationTick>::max();
        auto local = Grant(ReplicationExecutionRole::AutonomousClient, last - 1);
        auto remote = Grant(ReplicationExecutionRole::AuthorityServer, last - 1);
        auto client = NetworkInputHistory::Create(local, {2, 2}).Value();
        auto server = NetworkInputHistory::Create(remote, {2, 2}).Value();
        REQUIRE(client.Record(local, Frame(last - 1)).HasValue());
        REQUIRE(client.Record(local, Frame(last)).HasValue());
        RequireError(client.Record(local, Frame(0)), NetworkErrors::MessageDeliveryOutOfOrder);
        std::array<std::byte, MaximumNetworkInputPacketBytes> bytes;
        const auto size = client.EncodeBatch(local, last - 1, bytes).Value();
        REQUIRE(server.ReceiveBatch(remote, std::span{bytes}.first(size)).Value() == 2);
        REQUIRE(server.Consume(remote, last - 1).Value().frame == Frame(last - 1));
        REQUIRE(server.Consume(remote, last).Value().frame == Frame(last));
        RequireError(server.Consume(remote, 0), NetworkErrors::MessageDeliveryOutOfOrder);
        const auto count = server.EncodeAcknowledgement(remote, bytes).Value();
        const auto finalAck = client.Acknowledge(local, std::span{bytes}.first(count)).Value();
        REQUIRE(finalAck.throughTick == last);
        REQUIRE(finalAck.AcceptedFor(local, 0));
    }

    TEST_CASE("Network input preserves finite subnormals and detects conflicting retransmissions bit for bit", "[network][input]") {
        Link link;
        auto frame = Frame(41);
        frame.moveX = std::bit_cast<float>(0x00000001U);
        frame.moveY = std::bit_cast<float>(0x807fffffU);
        frame.lookX = std::bit_cast<float>(0x007fffffU);
        frame.lookY = std::bit_cast<float>(0x80000001U);
        REQUIRE(link.client.Record(link.local, frame).HasValue());
        const auto packet = link.Send(41);
        REQUIRE(link.server.ReceiveBatch(link.remote, packet).Value() == 1);
        REQUIRE(link.server.ReceiveBatch(link.remote, link.Send(41)).Value() == 0);

        auto changed = packet;
        changed[84] = std::byte{2};  // Another positive subnormal in moveX.
        RequireError(link.server.ReceiveBatch(link.remote, changed), NetworkErrors::MessageDeliveryDuplicate);
        changed[84] = std::byte{0};  // Positive zero is also distinct.
        RequireError(link.server.ReceiveBatch(link.remote, changed), NetworkErrors::MessageDeliveryDuplicate);
        const auto decision = link.server.Consume(link.remote, 41).Value();
        CHECK(std::bit_cast<std::uint32_t>(decision.frame.moveX) == 0x00000001U);
        CHECK(std::bit_cast<std::uint32_t>(decision.frame.moveY) == 0x807fffffU);
        CHECK(std::bit_cast<std::uint32_t>(decision.frame.lookX) == 0x007fffffU);
        CHECK(std::bit_cast<std::uint32_t>(decision.frame.lookY) == 0x80000001U);
    }

    TEST_CASE("Network input v1 uses canonical binary32 rows and checks the full lookahead window", "[network][input]") {
        Link link;
        auto frame = Frame(41);
        frame.lookX = -0.0F;
        frame.interactPressed = true;
        frame.moveReleased = true;
        REQUIRE(link.client.Record(link.local, frame).HasValue());
        const auto first = link.Send(41);
        REQUIRE(first.size() == 98);
        constexpr std::array<unsigned char, 17> golden{0x3e, 0x80, 0, 0, 0xbf, 0, 0, 0, 0, 0, 0, 0, 0xbf, 0xc0, 0, 0, 0x1f};
        for (std::size_t i = 0; i < golden.size(); ++i)
            REQUIRE(first[81 + i] == static_cast<std::byte>(golden[i]));
        auto malformed = first;
        malformed[89] = std::byte{0x80};  // negative zero
        RequireError(link.server.ReceiveBatch(link.remote, malformed), NetworkErrors::MessageEnvelopeInvalid);
        REQUIRE(link.server.ReceiveBatch(link.remote, first).Value() == 1);
        for (auto tick : {42, 43, 44})
            REQUIRE(link.client.Record(link.local, Frame(tick)).HasValue());
        auto smallWindow = NetworkInputHistory::Create(link.remote, {3, 2}).Value();
        const auto delayed = link.Send(43);
        RequireError(smallWindow.ReceiveBatch(link.remote, delayed), NetworkErrors::MessageDeliveryOutOfOrder);
        REQUIRE(smallWindow.Consume(link.remote, 41).Value().missing);
        REQUIRE(smallWindow.ReceiveBatch(link.remote, delayed).Value() == 2);
    }

    TEST_CASE("An attached local prediction loses both resend and receipt evidence when the live role ends",
              "[network][input][ownership]") {
        Link link;
        auto role = std::make_shared<ReplicationRoleState>(ReplicationRoleState::Create(link.local.binding).Value());
        link.client = NetworkInputHistory::CreateBound(link.local, {4, 2}, role).Value();
        const auto initial = link.client.PredictionPosition(link.local).Value();
        REQUIRE(link.client.Record(link.local, Frame(41)).HasValue());
        REQUIRE(link.client.Record(link.local, Frame(42)).HasValue());
        REQUIRE(link.server.ReceiveBatch(link.remote, link.Send(41)).Value() == 2);
        REQUIRE(link.server.Consume(link.remote, 41).HasValue());
        const auto ack = link.client.Acknowledge(link.local, link.Receipt()).Value();
        REQUIRE(ack.AcceptedFor(link.local, 0));
        const auto current = link.client.PredictionPosition(link.local, &ack).Value();
        REQUIRE(initial.SameActivation(current));
        SECTION("ownership is committed to another player") {
            auto next = link.local.binding;
            next.role = ReplicationExecutionRole::SimulatedClient;
            next.autonomousOwner = Id<NetworkPeerId>(8);
            next.revision = Id<ReplicationRoleRevision>(6);
            REQUIRE(role->Stage({link.local.binding.revision, next}).HasValue());
            REQUIRE(ack.AcceptedFor(link.local, 0));
            REQUIRE(initial.SameActivation(current));
            REQUIRE_FALSE(link.Send(42).empty());
            REQUIRE(role->CommitAtSafePoint(next.revision).HasValue());
        }
        SECTION("client shuts down before the role owner") {
            REQUIRE(link.client.Shutdown().HasValue());
            REQUIRE(role->IsCurrent(link.local.binding));
            REQUIRE_FALSE(initial.SameActivation(current));
            REQUIRE_FALSE(ack.AcceptedFor(link.local, 0));
            return;
        }
        SECTION("state shuts down") {
            REQUIRE(role->Shutdown().HasValue());
        }
        SECTION("replacing a stopped role in place cannot revive the old input stream") {
            REQUIRE(role->Shutdown().HasValue());
            *role = ReplicationRoleState::Create(link.local.binding).Value();
            REQUIRE(role->IsCurrent(link.local.binding));
            auto fresh = link.local;
            fresh.stream = Id<NetworkInputStreamId>(18);
            auto replacement = NetworkInputHistory::CreateBound(fresh, {4, 2}, role).Value();
            CHECK(replacement.Record(fresh, Frame(41)).HasValue());
        }
        SECTION("moving the role out leaves no second live publication") {
            auto moved = std::move(*role);
            REQUIRE(moved.IsCurrent(link.local.binding));
            CHECK_FALSE(role->IsCurrent(link.local.binding));
        }
        SECTION("state is destroyed") {
            const std::weak_ptr<ReplicationRoleState> weak = role;
            role.reset();
            REQUIRE(weak.expired());
        }
        // Observe revocation before a ledger operation gets a chance to release its ring.
        CHECK_FALSE(initial.SameActivation(current));
        CHECK_FALSE(current.SameActivation(initial));
        CHECK_FALSE(ack.AcceptedFor(link.local, 0));
        std::array<std::byte, MaximumNetworkInputPacketBytes> bytes;
        RequireError(link.client.EncodeBatch(link.local, 42, bytes), NetworkErrors::ReplicationWorldStale);
        RequireError(link.client.Record(link.local, Frame(43)), NetworkErrors::MessageDeliveryTerminal);
    }

    TEST_CASE("Restoring a prior binding in place cannot authorize queued authority input", "[network][input][ownership]") {
        Link link;
        auto role = std::make_shared<ReplicationRoleState>(ReplicationRoleState::Create(link.remote.binding).Value());
        link.server = NetworkInputHistory::CreateBound(link.remote, {4, 2}, role).Value();
        REQUIRE(link.client.Record(link.local, Frame(41)).HasValue());
        REQUIRE(link.server.ReceiveBatch(link.remote, link.Send(41)).Value() == 1);
        auto next = link.remote.binding;
        next.revision = Id<ReplicationRoleRevision>(6);
        next.autonomousOwner = Id<NetworkPeerId>(8);
        REQUIRE(role->Stage({link.remote.binding.revision, next}).HasValue());
        SECTION("self move preserves the staged commit and active ledger") {
            auto &alias = *role;
            *role = std::move(alias);
            REQUIRE(link.server.Consume(link.remote, 41).Value().frame == Frame(41));
            REQUIRE(role->CommitAtSafePoint(next.revision).HasValue());
            CHECK(role->IsCurrent(next));
        }
        SECTION("commit then replace before the next ledger operation") {
            REQUIRE(role->CommitAtSafePoint(next.revision).HasValue());
            auto prior = ReplicationRoleState::Create(link.remote.binding).Value();
            *role = std::move(prior);
            REQUIRE(role->IsCurrent(link.remote.binding));
            CHECK_FALSE(prior.IsCurrent(link.remote.binding));
            RequireError(link.server.Consume(link.remote, 41), NetworkErrors::ReplicationWorldStale);
            RequireError(link.server.Consume(link.remote, 41), NetworkErrors::MessageDeliveryTerminal);
        }
    }

    TEST_CASE("An input history attaches only to the exact committed local role", "[network][input][ownership]") {
        const auto grant = Grant(ReplicationExecutionRole::AutonomousClient);
        const auto role = std::make_shared<ReplicationRoleState>(ReplicationRoleState::Create(grant.binding).Value());
        RequireError(NetworkInputHistory::CreateBound(grant, {2, 2}, {}), NetworkErrors::ReplicationRoleContextInvalid);
        auto stale = grant;
        stale.binding.revision = Id<ReplicationRoleRevision>(4);
        RequireError(NetworkInputHistory::CreateBound(stale, {2, 2}, role), NetworkErrors::ReplicationWorldStale);
        auto history = NetworkInputHistory::CreateBound(grant, {2, 2}, role).Value();
        const auto cursor = history.PredictionPosition(grant).Value();
        auto separate = NetworkInputHistory::CreateBound(grant, {2, 2}, role).Value();
        CHECK_FALSE(cursor.SameActivation(separate.PredictionPosition(grant).Value()));
        bool observed{}, sameActivation{};
        std::jthread foreign([&] {
            observed = role->IsCurrent(grant.binding);
            sameActivation = cursor.SameActivation(cursor);
        });
        foreign.join();
        CHECK_FALSE(observed);
        CHECK_FALSE(sameActivation);
        CHECK(cursor.SameActivation(history.PredictionPosition(grant).Value()));
        RequireError(history.Record(stale, Frame(41)), NetworkErrors::ReplicationWorldStale);
        REQUIRE(history.Record(grant, Frame(41)).HasValue());
        REQUIRE(role->Shutdown().HasValue());
        RequireError(NetworkInputHistory::CreateBound(grant, {2, 2}, role), NetworkErrors::ReplicationRoleShuttingDown);
    }
}  // namespace Horo::Network
