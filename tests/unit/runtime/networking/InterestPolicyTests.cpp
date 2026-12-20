#include "Horo/Network/InterestPolicy.h"
#include "ReplicationDescriptorTestSupport.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>

namespace Horo::Network {
    namespace {
        struct PolicyFixture final : IInterestProjection {
            InterestQuery cut{NetworkSessionGeneration::Create(1).Value(), ReplicationAuthorityEpoch::Create(2).Value(),
                              NetworkPeerId::Create(3).Value(), 9, 10};
            std::array<NetworkObjectId, 8> scratch{};
            std::span<const NetworkObjectId> visible;
            InterestProviders providers;

            std::array<InterestPolicyFact, 6> facts{};
            std::array<ReplicationRoleBinding, 6> roles{};
            std::array<InterestRoute, 6> routes{};
            InterestPolicySnapshot policy{cut, {0b10}, facts};

            PolicyFixture() {
                const auto revision = ReplicationRoleRevision::Create(1).Value();
                for (std::size_t i = 0; i < roles.size(); ++i) {
                    const auto object = Object(i + 1);
                    roles[i] = {revision,     cut.session,
                                object,       TestSupport::SchemaId(5),
                                {1, 0},       ReplicationExecutionRole::AuthorityServer,
                                std::nullopt, std::nullopt};
                    facts[i] = {object, revision, InterestAccess::Eligible};
                }
            }

            InterestPolicyResult Apply(const InterestResult &spatial, const std::uint32_t candidates = 6, const std::uint32_t relevant = 6,
                                       const std::stop_token cancel = {}, const NetworkObjectProbe *probe = nullptr) {
                auto input = DefaultNetworkProjectSettings(NetworkProjectSettingsId::Create(1).Value()).Value();
                input.profile.maxCandidatesPerConnectionPerTick = {candidates};
                input.profile.maxRelevantObjectsPerConnection = {relevant};
                const auto settings = NetworkProjectSettings::Create(input);
                REQUIRE(settings.HasValue());
                return ApplyInterestPolicy(cut, spatial, policy, roles, settings.Value(), routes, cancel, probe);
            }

            NetworkObjectId Object(std::uint64_t slot) const {
                return NetworkObjectId::Create(cut.authority, slot, 1).Value();
            }

            bool Collect(const InterestQuery &, InterestWriter &writer) const noexcept override {
                for (const auto object : visible)
                    if (!writer.Visit() || !writer.Emit(object))
                        return false;
                return true;
            }

            InterestResult Query(std::span<const NetworkObjectId> objects = {}) {
                visible = objects;
                REQUIRE(providers.Register(1, cut, *this) == InterestStatus::Complete);
                return providers.Query(cut, {8}, {8}, scratch);
            }
        };
    }  // namespace

    TEST_CASE("An empty spatial result is pinned to one recipient and tick", "[network][interest][policy]") {
        PolicyFixture fixture;
        const auto result = fixture.Query();
        REQUIRE(result.status == InterestStatus::Complete);
        CHECK(result.cut == fixture.cut);
    }

    TEST_CASE("Routing precedence is stable across input order and overlapping filters", "[network][interest][policy]") {
        PolicyFixture fixture;
        // Every lower-priority source also matches, including the denied owner.
        for (auto &fact : fixture.facts)
            fact.groups = {0b11};
        for (std::size_t index = 0; index < 4; ++index)
            fixture.facts[index].alwaysRelevant = true;
        fixture.facts[0].access = InterestAccess::Denied;
        fixture.facts[1].access = InterestAccess::Included;
        fixture.facts[2].access = InterestAccess::Included;
        fixture.facts[5].groups = {0b01};
        fixture.roles[0].autonomousOwner = fixture.roles[1].autonomousOwner = fixture.cut.recipient;
        std::array visible{fixture.Object(6), fixture.Object(4), fixture.Object(1),
                           fixture.Object(2), fixture.Object(3), fixture.Object(5)};
        constexpr std::array reasons{InterestReason::Owner, InterestReason::Explicit, InterestReason::Always, InterestReason::Group,
                                     InterestReason::Spatial};
        auto spatial = fixture.Query(visible);
        for (int pass = 0; pass < 2; ++pass) {
            const auto result = fixture.Apply(spatial);
            REQUIRE(result.status == InterestStatus::Complete);
            REQUIRE(result.routes.size() == reasons.size());
            for (std::size_t i = 0; i < reasons.size(); ++i) {
                CHECK(result.routes[i].authority == fixture.roles[i + 1]);
                CHECK(result.routes[i].reason == reasons[i]);
            }
            CHECK_FALSE(result.AllowsField(fixture.cut, fixture.roles[0], TestSupport::Field(), ReplicationRecordKind::Spawn).Value());
            std::ranges::reverse(visible);
            spatial = fixture.providers.Query(fixture.cut, {8}, {8}, fixture.scratch);
        }
    }

    TEST_CASE("Every relevance reason respects owner, skip-owner, initial and custom field gates", "[network][interest][policy]") {
        PolicyFixture fixture;
        fixture.roles[0].autonomousOwner = fixture.cut.recipient;
        fixture.facts[1].access = InterestAccess::Included;
        fixture.facts[2].alwaysRelevant = true;
        fixture.facts[3].groups = {0b10};
        const std::array visible{fixture.Object(5)};
        const auto result = fixture.Apply(fixture.Query(visible));
        REQUIRE(result.status == InterestStatus::Complete);
        REQUIRE(result.routes.size() == 5);
        auto field = TestSupport::Field();
        for (const auto &route : result.routes) {
            const bool owner = route.reason == InterestReason::Owner;
            field.condition = ReplicationCondition::OwnerOnly;
            CHECK(result.AllowsField(fixture.cut, route.authority, field, ReplicationRecordKind::Spawn).Value() == owner);
            field.condition = ReplicationCondition::SkipOwner;
            CHECK(result.AllowsField(fixture.cut, route.authority, field, ReplicationRecordKind::Update).Value() == !owner);
            field.condition = ReplicationCondition::InitialOnly;
            CHECK_FALSE(result.AllowsField(fixture.cut, route.authority, field, ReplicationRecordKind::Update).Value());
        }
        field.condition = ReplicationCondition::Custom;
        field.customCondition = ReplicationConditionId::Create(7).Value();
        CHECK(result.AllowsField(fixture.cut, fixture.roles[1], field, ReplicationRecordKind::Spawn).HasError());
        const ReplicationCustomConditionEvidence denied{*field.customCondition, false};
        CHECK_FALSE(result.AllowsField(fixture.cut, fixture.roles[1], field, ReplicationRecordKind::Spawn, denied).Value());
    }

    TEST_CASE("Boundary movement preserves off-screen subscriptions and releases ordinary spatial routes", "[network][interest][policy]") {
        for (const auto tick : {10u, 11u}) {
            PolicyFixture fixture;
            fixture.cut.tick = tick;
            fixture.policy.cut = fixture.cut;
            fixture.facts[0].access = InterestAccess::Included;
            fixture.facts[1].groups = {0b10};
            fixture.facts[2].alwaysRelevant = true;
            fixture.roles[3].autonomousOwner = fixture.cut.recipient;
            const std::array visible{fixture.Object(1), fixture.Object(2), fixture.Object(3), fixture.Object(4), fixture.Object(5)};
            const auto spatial = fixture.Query(tick == 10 ? std::span<const NetworkObjectId>{visible} : std::span<const NetworkObjectId>{});
            const auto result = fixture.Apply(spatial);
            REQUIRE(result.status == InterestStatus::Complete);
            REQUIRE(result.routes.size() == (tick == 10 ? 5 : 4));
            for (std::size_t i = 0; i < result.routes.size(); ++i)
                CHECK(result.routes[i].authority.object == fixture.Object(i + 1));
        }
    }

    TEST_CASE("Policy saturation publishes no low-ID prefix or cross-session inclusions", "[network][interest][policy]") {
        PolicyFixture first;
        PolicyFixture second;
        second.cut.recipient = NetworkPeerId::Create(10).Value();
        second.policy.cut = second.cut;
        for (auto &fact : first.facts)
            fact.access = InterestAccess::Included;
        second.facts.back().alwaysRelevant = true;
        const auto spatial = first.Query();
        const auto other = second.Query();
        const auto saturated = first.Apply(spatial, 6, 1);
        CHECK(saturated.status == InterestStatus::CandidateLimit);
        CHECK(saturated.routes.empty());
        CHECK(first.Apply(spatial, 5, 5).status == InterestStatus::CandidateLimit);
        CHECK(first.Apply(other).status == InterestStatus::Stale);
        const auto independent = second.Apply(other, 6, 1);
        REQUIRE(independent.status == InterestStatus::Complete);
        REQUIRE(independent.routes.size() == 1);
        CHECK(independent.routes.front().authority.object == second.Object(6));
        CHECK(first.Apply(spatial).routes.size() == 6);

        const std::array objects{first.Object(1), first.Object(2)};
        first.visible = objects;
        const auto incomplete = first.providers.Query(first.cut, {1}, {2}, first.scratch);
        CHECK(first.Apply(incomplete).status == InterestStatus::WorkLimit);
        CHECK(first.Apply(incomplete).routes.empty());
    }

    TEST_CASE("Policy and field evidence cannot cross authority handoff, travel or reconnect", "[network][interest][policy]") {
        PolicyFixture fixture;
        fixture.roles[0].autonomousOwner = fixture.cut.recipient;
        const auto spatial = fixture.Query();
        const auto selected = fixture.Apply(spatial);
        REQUIRE(selected.routes.size() == 1);
        auto field = TestSupport::Field();
        field.condition = ReplicationCondition::OwnerOnly;
        REQUIRE(selected.AllowsField(fixture.cut, fixture.roles[0], field, ReplicationRecordKind::Update).Value());
        SECTION("ownership transferred away and back") {
            fixture.roles[0].revision = ReplicationRoleRevision::Create(3).Value();
        }
        SECTION("world replacement") {
            ++fixture.cut.generation;
        }
        SECTION("new session") {
            fixture.cut.session = NetworkSessionGeneration::Create(4).Value();
        }
        SECTION("new cut") {
            ++fixture.cut.tick;
        }
        SECTION("new object generation in same slot") {
            fixture.roles[0].object = fixture.Object(1).NextGeneration().Value();
        }
        CHECK(selected.AllowsField(fixture.cut, fixture.roles[0], field, ReplicationRecordKind::Update).HasError());
        CHECK(fixture.Apply(spatial).status == InterestStatus::Stale);
    }

    TEST_CASE("Explicit inclusion after slot reuse never restores the former owner's fields", "[network][interest][policy]") {
        PolicyFixture original;
        auto &owner = original.roles.front();
        owner.autonomousOwner = original.cut.recipient;
        original.facts.front() = {owner.object, owner.revision, InterestAccess::Included, original.policy.subscriptions, true};
        const std::array visible{owner.object};
        const auto before = original.Apply(original.Query(visible));
        REQUIRE(before.routes.size() == 1);
        REQUIRE(before.routes.front().reason == InterestReason::Owner);
        auto field = TestSupport::Field();
        field.condition = ReplicationCondition::OwnerOnly;
        REQUIRE(before.AllowsField(original.cut, owner, field, ReplicationRecordKind::Update).Value());

        PolicyFixture replacement;
        ++replacement.cut.tick;
        replacement.policy.cut = replacement.cut;
        auto &successor = replacement.roles.front();
        successor.object = owner.object.NextGeneration().Value();
        successor.autonomousOwner = NetworkPeerId::Create(8).Value();
        replacement.facts.front() = original.facts.front();
        replacement.facts.front().object = successor.object;
        const std::array stillVisible{successor.object};
        const auto after = replacement.Apply(replacement.Query(stillVisible));
        REQUIRE(after.routes.size() == 1);
        CHECK(after.routes.front().reason == InterestReason::Explicit);
        CHECK(after.AllowsField(replacement.cut, owner, field, ReplicationRecordKind::Spawn).HasError());
        for (const auto kind : {ReplicationRecordKind::Spawn, ReplicationRecordKind::Update})
            CHECK_FALSE(after.AllowsField(replacement.cut, successor, field, kind).Value());
    }

    TEST_CASE("Reusing route storage cannot restore denied owner fields from a different cut", "[network][interest][policy]") {
        PolicyFixture fixture;
        const auto original = fixture.cut;
        fixture.facts[0].access = InterestAccess::Included;
        fixture.facts[1].access = InterestAccess::Denied;
        fixture.roles[1].autonomousOwner = original.recipient;
        const auto selected = fixture.Apply(fixture.Query());
        REQUIRE(selected.routes.size() == 1);
        auto field = TestSupport::Field();
        field.condition = ReplicationCondition::OwnerOnly;
        const auto &owner = fixture.roles[1];
        REQUIRE_FALSE(selected.AllowsField(original, owner, field, ReplicationRecordKind::Update).Value());

        SECTION("another peer in the same session") {
            fixture.cut.recipient = NetworkPeerId::Create(8).Value();
        }
        SECTION("another world generation") {
            ++fixture.cut.generation;
        }
        SECTION("the following tick") {
            ++fixture.cut.tick;
        }
        fixture.policy.cut = fixture.cut;
        fixture.facts[0].access = InterestAccess::Denied;
        fixture.facts[1].groups = fixture.policy.subscriptions;
        fixture.facts[1].access = InterestAccess::Eligible;
        InterestProviders next;
        REQUIRE(next.Register(1, fixture.cut, fixture) == InterestStatus::Complete);
        const auto replacement = fixture.Apply(next.Query(fixture.cut, {8}, {8}, fixture.scratch));
        REQUIRE(replacement.routes.size() == 1);
        REQUIRE(replacement.routes.front().authority == owner);
        CHECK(replacement.AllowsField(fixture.cut, owner, field, ReplicationRecordKind::Update).Value() ==
              (owner.autonomousOwner == fixture.cut.recipient));
        CHECK(selected.AllowsField(original, owner, field, ReplicationRecordKind::Update).HasError());
    }

    TEST_CASE("A valid first route cannot mask another recipient's route later in the selection", "[network][interest][policy]") {
        PolicyFixture fixture;
        fixture.facts[0].alwaysRelevant = true;
        fixture.facts[1].alwaysRelevant = true;
        const auto selected = fixture.Apply(fixture.Query());
        REQUIRE(selected.routes.size() == 2);
        fixture.routes[1].cut.recipient = NetworkPeerId::Create(8).Value();
        CHECK(selected.AllowsField(fixture.cut, fixture.roles[1], TestSupport::Field(), ReplicationRecordKind::Update).HasError());
    }

    TEST_CASE("Policy rejects partial, malformed or cancelled cuts before publication", "[network][interest][policy]") {
        PolicyFixture fixture;
        const std::array visible{fixture.Object(1), fixture.Object(6)};
        const auto spatial = fixture.Query(visible);
        SECTION("client input cannot confer routing authority") {
            fixture.roles.back() = fixture.roles.back().ProjectRecipient(fixture.cut.recipient).Value();
        }
        SECTION("two entries claim one slot") {
            fixture.facts.back() = fixture.facts.front();
            fixture.roles.back() = fixture.roles.front();
        }
        SECTION("unrecognized access") {
            fixture.facts.back().access = InterestAccess::Count;
        }
        SECTION("scratch too small") {
            CHECK(fixture.Apply(spatial, 7, 7).status == InterestStatus::Invalid);
            return;
        }
        SECTION("missing spatial occurrence") {
            fixture.facts.back().object = fixture.roles.back().object = fixture.Object(7);
            CHECK(fixture.Apply(spatial).status == InterestStatus::Stale);
            return;
        }
        SECTION("cancellation") {
            std::stop_source owner;
            owner.request_stop();
            const auto cancelled = fixture.Apply(spatial, 6, 6, owner.get_token());
            CHECK(cancelled.status == InterestStatus::Cancelled);
            CHECK(cancelled.routes.empty());
            return;
        }
        const auto result = fixture.Apply(spatial);
        CHECK(result.status == InterestStatus::Invalid);
        CHECK(result.routes.empty());
    }

    TEST_CASE("An interest probe reports only complete decisions for its pinned object", "[network][interest][debugger]") {
        PolicyFixture f;
        NetworkDebugger debugger;
        const NetworkDiagnosticSource source{1, 2, 3, 4};
        REQUIRE(debugger.Begin(source, true));
        NetworkObjectProbe probe{debugger, source, f.cut.session, f.cut.recipient, f.Object(1)};
        const auto spatial = f.Query();
        auto collect = [&] {
            return f.Apply(spatial, 6, 6, {}, &probe);
        };
        REQUIRE(collect().routes.empty());
        f.facts[0].groups = {2};
        REQUIRE(collect().routes.size() == 1);
        f.facts[0].access = InterestAccess::Denied;
        REQUIRE(collect().routes.empty());
        f.facts[1].revision = {};
        REQUIRE(collect().status != InterestStatus::Complete);
        f.facts[1].revision = f.roles[1].revision;
        probe.recipient = NetworkPeerId::Create(8).Value();
        REQUIRE(collect().status == InterestStatus::Complete);
        REQUIRE(debugger.Publish(source, 1));
        const auto history = debugger.Snapshot().interest;
        REQUIRE(history.size == 3);
        CHECK(history.records[0].outcome == NetworkInterestOutcome::Outside);
        CHECK(history.records[1].outcome == NetworkInterestOutcome::Group);
        CHECK(history.records[1].relevant == 1);
        CHECK(history.records[2].outcome == NetworkInterestOutcome::Denied);
        CHECK(history.records[2].object == f.Object(1));
        CHECK(history.records[2].tick == f.cut.tick);
    }
}  // namespace Horo::Network
