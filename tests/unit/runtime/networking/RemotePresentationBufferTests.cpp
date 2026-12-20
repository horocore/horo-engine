#include "Horo/Network/RemotePresentationBuffer.h"

#include <catch2/catch_test_macros.hpp>
#include <limits>

namespace Horo::Network {
    namespace {
        [[nodiscard]] RemotePresentationScope Scope() {
            const auto object = NetworkObjectId::Create(ReplicationAuthorityEpoch::Create(9).Value(), 2, 1).Value();
            return {{ReplicationRoleRevision::Create(1).Value(),
                     NetworkSessionGeneration::Create(4).Value(),
                     object,
                     ReplicationSchemaId::Create(5).Value(),
                     {1, 0},
                     ReplicationExecutionRole::SimulatedClient,
                     NetworkPeerId::Create(7).Value(),
                     NetworkPeerId::Create(8).Value()},
                    {6},
                    ConnectionHandle::Create(1, 1).Value(),
                    NetworkOperationGeneration::Create(3).Value(),
                    1};
        }

        [[nodiscard]] NetworkTickAlignmentSnapshot Clock(const std::uint64_t tick) {
            const auto scope = Scope();
            NetworkTickAlignmentSnapshot clock{scope.connection, scope.session, scope.clockEpoch};
            clock.hasMapping = true;
            clock.serverTick = tick;
            clock.quality = NetworkTimingQuality::Tracking;
            return clock;
        }

        [[nodiscard]] RemotePoseSample Sample(const std::uint64_t tick, const float x) {
            return {tick, tick, {{x, 0, 0}, {}}};
        }

        constexpr RemotePresentationPolicy Policy{3, 2, 5, 2};
        using Admission = RemoteSampleAdmission;
        using Mode = RemotePresentationMode;
    }  // namespace

    TEST_CASE("Remote presentation delays immutable committed poses on the aligned server clock", "[network][remote]") {
        const auto scope = Scope();
        auto mapper = NetworkTickAlignment::Create(scope.connection, scope.session, {8, 4, 2}).Value();
        REQUIRE(mapper.Observe({scope.connection, scope.session, scope.clockEpoch, 1, 10, 100, 4}).HasValue());
        auto buffer = RemotePresentationBuffer::Create(scope, Policy).Value();
        const auto &view = buffer;
        REQUIRE(view.Present(scope, mapper.Snapshot()).mode == Mode::Empty);
        const auto first = Sample(100, 2);
        REQUIRE(buffer.Observe(scope, first) == Admission::Accepted);
        REQUIRE(view.Present(scope, mapper.Snapshot()).mode == Mode::Exact);
        auto next = Sample(104, 10);
        next.pose.rotation = {0, 0, 1, 0};
        REQUIRE(buffer.Observe(scope, next) == Admission::Accepted);
        next.pose.translation.x = -100;
        REQUIRE(mapper.Advance(11).HasValue());
        const auto clock = mapper.Advance(12).Value();
        REQUIRE(clock.quality == NetworkTimingQuality::Holdover);
        const auto frame = view.Present(scope, clock);
        REQUIRE(frame.mode == Mode::Interpolated);
        REQUIRE(frame.pose.has_value());
        CHECK(frame.pose.value().translation.x == 6.0F);
        CHECK(Math::NearlyEqual(frame.pose->rotation.Rotate({1, 0, 0}), {0, 1, 0}));
        CHECK(view.Present(scope, clock, 0.5F).pose.value().translation.x == 7.0F);
        CHECK(view.Present(scope, clock).pose.value().translation.x == 6.0F);
        CHECK(mapper.Snapshot().localTick == 12);
        CHECK(first.pose.translation.x == 2.0F);
    }

    TEST_CASE("Remote half-turn interpolation preserves the path across equivalent quaternion corrections", "[network][remote]") {
        const auto scope = Scope();
        for (const float sign : {1.0F, -1.0F}) {
            auto buffer = RemotePresentationBuffer::Create(scope, Policy).Value();
            auto first = Sample(100, 2);
            first.pose.rotation = {0, 0, 0, sign};
            REQUIRE(buffer.Observe(scope, first) == Admission::Accepted);
            auto next = Sample(104, 10);
            next.pose.rotation = {0, 0, 1, 0};
            REQUIRE(buffer.Observe(scope, next) == Admission::Accepted);
            const auto before = buffer.Present(scope, Clock(104));
            REQUIRE(before.mode == Mode::Interpolated);
            const auto direction = before.pose.value().rotation.Rotate({1, 0, 0});
            CHECK(Math::NearlyEqual(direction, {0, 1, 0}));

            ++next.publicationRevision;
            next.pose.rotation = {0, 0, -1, 0};
            REQUIRE(buffer.Observe(scope, next) == Admission::Corrected);
            const auto corrected = buffer.Present(scope, Clock(104));
            REQUIRE(corrected.mode == Mode::Interpolated);
            CHECK(Math::NearlyEqual(corrected.pose.value().rotation.Rotate({1, 0, 0}), direction));
            CHECK(buffer.Present(scope, Clock(102)).pose.value().rotation.w == sign);
            CHECK(buffer.Present(scope, Clock(106)).pose.value().rotation.z == -1.0F);
        }
    }

    TEST_CASE("Remote extrapolation preserves a fractional tick past the newest pose", "[network][remote]") {
        const auto scope = Scope();
        for (const float sign : {-1.0F, 1.0F}) {
            auto buffer = RemotePresentationBuffer::Create(scope, Policy).Value();
            REQUIRE(buffer.Observe(scope, Sample(10, sign * 0x1p30F)) == Admission::Accepted);
            REQUIRE(buffer.Observe(scope, Sample(11, 0)) == Admission::Accepted);
            const auto frame = buffer.Present(scope, Clock(13), 0x1p-53F);
            REQUIRE(frame.mode == Mode::Extrapolated);
            CHECK(frame.pose.value().translation.x == -sign * 0x1p-23F);
            CHECK(buffer.Present(scope, Clock(13)).pose.value().translation.x == 0.0F);
        }
    }

    TEST_CASE("Remote extrapolation holds the zero crossing at a nonbinary horizon", "[network][remote]") {
        const auto scope = Scope();
        auto buffer = RemotePresentationBuffer::Create(scope, {2, 0, 3, 4}).Value();
        REQUIRE(buffer.Observe(scope, Sample(10, 7 * 0x1p50F)) == Admission::Accepted);
        REQUIRE(buffer.Observe(scope, Sample(13, 4 * 0x1p50F)) == Admission::Accepted);
        const auto boundary = buffer.Present(scope, Clock(17));
        REQUIRE(boundary.mode == Mode::Extrapolated);
        // A fused multiply-add can retain a quarter-unit rounding residual from the 4/3 ratio.
        const auto position = boundary.pose.value().translation.x;
        CHECK(position >= -0.5F);
        CHECK(position <= 0.5F);
        const auto past = buffer.Present(scope, Clock(18));
        REQUIRE(past.mode == Mode::Held);
        CHECK(past.pose.value().translation.x == position);
    }

    TEST_CASE("Remote loss reports hold immediately after the exact extrapolation horizon", "[network][remote]") {
        const auto scope = Scope();
        auto buffer = RemotePresentationBuffer::Create(scope, Policy).Value();
        REQUIRE(buffer.Observe(scope, Sample(10, 1)) == Admission::Accepted);
        REQUIRE(buffer.Observe(scope, Sample(12, 5)) == Admission::Accepted);
        const auto boundary = buffer.Present(scope, Clock(16));
        CHECK(boundary.mode == Mode::Extrapolated);
        CHECK(boundary.pose.value().translation.x == 9.0F);
        const auto past = buffer.Present(scope, Clock(16), 0x1p-53F);
        CHECK(past.mode == Mode::Held);
        CHECK(past.pose.value().translation.x == boundary.pose.value().translation.x);
    }

    TEST_CASE("Remote loss freezes at the extrapolation horizon and never bridges a large gap", "[network][remote]") {
        const auto scope = Scope();
        auto buffer = RemotePresentationBuffer::Create(scope, Policy).Value();
        REQUIRE(buffer.Observe(scope, Sample(10, 1)) == Admission::Accepted);
        CHECK(buffer.Present(scope, Clock(13)).mode == Mode::Held);
        REQUIRE(buffer.Observe(scope, Sample(12, 5)) == Admission::Accepted);
        CHECK(buffer.Present(scope, Clock(15)).mode == Mode::Extrapolated);
        CHECK(buffer.Present(scope, Clock(15)).pose.value().translation.x == 7.0F);
        CHECK(buffer.Present(scope, Clock(16)).pose.value().translation.x == 9.0F);
        CHECK(buffer.Present(scope, Clock(17)).mode == Mode::Held);
        CHECK(buffer.Present(scope, Clock(1000)).pose.value().translation.x == 9.0F);
        REQUIRE(buffer.Observe(scope, Sample(22, 100)) == Admission::Accepted);
        CHECK(buffer.Present(scope, Clock(23)).mode == Mode::Gap);
        CHECK(buffer.Present(scope, Clock(23)).pose.value().translation.x == 5.0F);
        CHECK(buffer.Present(scope, Clock(24)).pose.value().translation.x == 100.0F);
        CHECK(buffer.Present(scope, Clock(25)).mode == Mode::Held);
    }

    TEST_CASE("Remote samples obey committed publication order through corrections and overrun", "[network][remote]") {
        const auto scope = Scope();
        auto buffer = RemotePresentationBuffer::Create(scope, Policy).Value();
        for (std::uint64_t tick = 1; tick <= 3; ++tick)
            REQUIRE(buffer.Observe(scope, Sample(tick, static_cast<float>(tick))) == Admission::Accepted);
        REQUIRE(buffer.Observe(scope, Sample(4, 4)) == Admission::EvictedOldest);
        auto correction = Sample(4, 10);
        REQUIRE(buffer.Observe(scope, correction) == Admission::Stale);
        correction.publicationRevision = 5;
        REQUIRE(buffer.Observe(scope, correction) == Admission::Corrected);
        auto late = Sample(3, 20);
        late.publicationRevision = 6;
        REQUIRE(buffer.Observe(scope, late) == Admission::Stale);
        CHECK(buffer.Present(scope, Clock(1)).mode == Mode::BeforeHistory);
        CHECK_FALSE(buffer.Present(scope, Clock(3)).pose);
        CHECK(buffer.Present(scope, Clock(4)).pose.value().translation.x == 2.0F);
        CHECK(buffer.Present(scope, Clock(6)).pose.value().translation.x == 10.0F);
        auto teleport = Sample(7, 100);
        teleport.discontinuity = true;
        REQUIRE(buffer.Observe(scope, teleport) == Admission::Reset);
        CHECK(buffer.Present(scope, Clock(8)).mode == Mode::BeforeHistory);
        CHECK(buffer.Present(scope, Clock(10)).mode == Mode::Held);
    }

    TEST_CASE("Remote history keeps the exact bounded window after repeated wraps", "[network][remote]") {
        const auto scope = Scope();
        for (const auto capacity : {std::size_t{2}, std::size_t{7}, MaximumRemotePoseSamples}) {
            auto buffer = RemotePresentationBuffer::Create(scope, {capacity, 0, 1, 0}).Value();
            for (std::uint64_t tick = 1; tick <= 3 * capacity; ++tick) {
                const auto outcome = tick <= capacity ? Admission::Accepted : Admission::EvictedOldest;
                REQUIRE(buffer.Observe(scope, Sample(tick, static_cast<float>(tick))) == outcome);
                if (tick <= capacity)
                    continue;
                CHECK(buffer.Present(scope, Clock(tick - capacity)).mode == Mode::BeforeHistory);
                const auto oldest = tick - capacity + 1;
                CHECK(buffer.Present(scope, Clock(oldest), 0.5F).pose.value().translation.x == static_cast<float>(oldest) + 0.5F);
                const auto underrun = buffer.Present(scope, Clock(tick), 0.5F);
                CHECK(underrun.mode == Mode::Held);
                CHECK(underrun.pose.value().translation.x == static_cast<float>(tick));
            }
        }
    }

    TEST_CASE("Remote presentation retires across ownership, scene, clock and session changes", "[network][remote]") {
        const auto scope = Scope();
        auto buffer = RemotePresentationBuffer::Create(scope, Policy).Value();
        REQUIRE(buffer.Observe(scope, Sample(10, 1)) == Admission::Accepted);
        auto replaced = scope;
        SECTION("Ownership handoff") {
            replaced.role.revision = ReplicationRoleRevision::Create(2).Value();
        }
        SECTION("World travel") {
            ++replaced.scene.value;
        }
        SECTION("Reused object slot") {
            replaced.role.object = replaced.role.object.NextGeneration().Value();
        }
        SECTION("Reconnected session") {
            replaced.session = NetworkOperationGeneration::Create(4).Value();
        }
        REQUIRE(buffer.Observe(replaced, Sample(11, 5)) == Admission::Stale);
        REQUIRE(buffer.Present(replaced, Clock(12)).mode == Mode::Unavailable);
        auto clock = Clock(12);
        clock.state = NetworkTickAlignmentState::Paused;
        CHECK_FALSE(buffer.Present(scope, clock).pose);
        clock = Clock(12);
        clock.quality = NetworkTimingQuality::Stale;
        CHECK_FALSE(buffer.Present(scope, clock).pose);
        clock = Clock(12);
        ++clock.clockEpoch;
        CHECK_FALSE(buffer.Present(scope, clock).pose);
        clock = Clock(12);
        clock.connection = ConnectionHandle::Create(1, 2).Value();
        CHECK_FALSE(buffer.Present(scope, clock).pose);
        buffer.Shutdown();
        buffer.Shutdown();
        CHECK(buffer.Observe(scope, Sample(11, 9)) == Admission::Closed);
        CHECK_FALSE(buffer.Present(scope, Clock(12)).pose);
        auto replacement = RemotePresentationBuffer::Create(replaced, Policy).Value();
        CHECK(replacement.Observe(scope, Sample(11, 9)) == Admission::Stale);
    }

    TEST_CASE("Remote presentation rejects unbounded policy, local authority and malformed samples", "[network][remote]") {
        auto scope = Scope();
        CHECK(RemotePresentationBuffer::Create(scope, {1, 1, 3, 0}).HasError());
        CHECK(RemotePresentationBuffer::Create(scope, {MaximumRemotePoseSamples + 1, 1, 3, 0}).HasError());
        CHECK(RemotePresentationBuffer::Create(scope, {3, 1, 0, 0}).HasError());
        auto buffer = RemotePresentationBuffer::Create(scope, Policy).Value();
        auto malformed = Sample(1, 2);
        malformed.pose.rotation = {0, 0, 0, 0};
        CHECK(buffer.Observe(scope, malformed) == Admission::Invalid);
        CHECK(buffer.Observe(scope, Sample(1, std::numeric_limits<float>::infinity())) == Admission::Invalid);
        CHECK(buffer.Observe(scope, Sample(0, 2)) == Admission::Invalid);
        CHECK(buffer.Observe(scope, Sample(1, 2)) == Admission::Accepted);
        CHECK_FALSE(buffer.Present(scope, Clock(3), std::numeric_limits<float>::quiet_NaN()).pose);
        CHECK_FALSE(buffer.Present(scope, Clock(3), 1.0F).pose);
        scope.role.role = ReplicationExecutionRole::AutonomousClient;
        scope.role.autonomousOwner = scope.role.localPeer;
        CHECK(RemotePresentationBuffer::Create(scope, Policy).HasError());
        scope.role.role = ReplicationExecutionRole::AuthorityServer;
        scope.role.localPeer.reset();
        CHECK(RemotePresentationBuffer::Create(scope, Policy).HasError());
    }

    TEST_CASE("Remote presentation never wraps tick arithmetic or returns infinite positions", "[network][remote]") {
        const auto scope = Scope();
        auto buffer = RemotePresentationBuffer::Create(scope, {2, 0, 2, 1}).Value();
        constexpr auto last = std::numeric_limits<std::uint64_t>::max();
        constexpr auto edge = std::numeric_limits<float>::max();
        REQUIRE(buffer.Observe(scope, Sample(last - 2, -edge)) == Admission::Accepted);
        REQUIRE(buffer.Observe(scope, Sample(last - 1, edge)) == Admission::Accepted);
        CHECK(buffer.Present(scope, Clock(last - 2), 0.5F).pose.value().translation.x == 0.0F);
        const auto held = buffer.Present(scope, Clock(last));
        CHECK(held.mode == Mode::Held);
        CHECK(held.pose.value().translation.x == edge);
    }
}  // namespace Horo::Network
