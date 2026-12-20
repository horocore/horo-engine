#include "NetworkDebuggerLoopback.h"
#include "NetworkPreviewControl.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <thread>
#include <utility>

namespace Horo::Application::Internal {
    namespace {
        using namespace Network;

        /** @brief One isolated link, with a real preview profile and an independently published debugger session. */
        struct PreviewFixture {
            NetworkDebuggerService service;
            NetworkDiagnosticSource source{};
            std::array<ConnectionHandle, 1> topology{ConnectionHandle::Create(0, 1).Value()};
            NetworkChaosScenarioDescriptor descriptor;
            NetworkPreviewConditionGrant grant;
            std::array<DeterministicTransportEvent, 16> events{};

            PreviewFixture() {
                REQUIRE(service.Begin(12, 5, true, NetworkDiagnosticProvider::Deterministic));
                source = service.Producer().Source();
                REQUIRE(service.Publish(source));
                descriptor.profile = NetworkChaosProfile::Preview;
                descriptor.scope = {NetworkOperationGeneration::Create(source.process).Value(),
                                    NetworkOperationGeneration::Create(source.session).Value()};
                descriptor.revision = 1;
                descriptor.durationTicks = 15;
                descriptor.transport = TestSupport::DebuggerLoopbackDescriptor();
                descriptor.transport.mode = DeterministicTransportMode::Simulated;
                descriptor.topology = topology;
                grant = {descriptor.scope, topology.front()};
            }
        };
    }  // namespace

    TEST_CASE_METHOD(PreviewFixture, "Custom conditions apply only to one authorized preflight link", "[network][preview]") {
        const auto transport = NetworkTransportProviderId::Create(17).Value();
        PlayTopologyProfile profile{.id = 1,
                                    .name = "Preview",
                                    .kind = PlayTopologyKind::Listen,
                                    .serverCount = 1,
                                    .clientCount = 1,
                                    .map = "assets/test.horo",
                                    .transport = transport,
                                    .port = 7777,
                                    .simulationPreset = 21};
        PlayTopologyCatalog project{.profiles = {profile}, .presets = {{.id = 21, .lossPerTenThousand = 10'000}}};
        PlayTopologyCapabilities caps{.generation = grant.scope.host.Value(),
                                      .enabled = true,
                                      .preview = true,
                                      .roles = NetworkProjectRoleSet::ListenServer | NetworkProjectRoleSet::Client,
                                      .transports = {transport},
                                      .simulationPresets = {21},
                                      .maps = {profile.map},
                                      .customConditions = true};
        const auto plan = PreflightPlayTopology(project, {}, 1, caps);
        REQUIRE(plan.HasValue());
        auto open = [&] {
            return CreateCustomPreviewLink(plan.Value(), project, {}, caps, grant, descriptor);
        };
        auto created = open();
        REQUIRE(created.HasValue());
        auto scenario = std::move(created).Value();
        CHECK(scenario.Descriptor().transport.scenario.seed == descriptor.transport.scenario.seed);
        CHECK(descriptor.transport.scenario.lossPerTenThousand == 0);
        REQUIRE(scenario.Advance(grant.scope, 1, events).HasValue());
        const std::array payload{std::byte{1}};
        CHECK(
            scenario.Send(descriptor.scope, topology.front(), ChannelId{}, TransportTrafficClass::Reliable, 0, payload).Value().copyCount ==
            0);
        SECTION("withdrawn capability") {
            caps.customConditions = false;
        }
        SECTION("different link") {
            grant.connection = grant.connection.NextGeneration().Value();
        }
        SECTION("changed catalog") {
            ++project.revision;
        }
        SECTION("wrong host") {
            descriptor.scope.host = grant.scope.host = NetworkOperationGeneration::Create(88).Value();
        }
        SECTION("wrong profile") {
            descriptor.profile = NetworkChaosProfile::Test;
        }
        CHECK(open().HasError());
    }

    TEST_CASE_METHOD(PreviewFixture, "Authored conditions replay only on the selected preview link", "[network][preview][timeline]") {
        using enum PlayConditionAction;
        const auto provider = NetworkTransportProviderId::Create(17).Value();
        PlayTopologyProfile profile{.id = 1,
                                    .name = "Scheduled",
                                    .kind = PlayTopologyKind::Listen,
                                    .serverCount = 1,
                                    .clientCount = 1,
                                    .map = "assets/test.horo",
                                    .transport = provider,
                                    .port = 7777,
                                    .simulationPreset = 21};
        PlayTopologyCatalog project{.profiles = {profile},
                                    .presets = {{.id = 21,
                                                 .latencyTicks = 2,
                                                 .timeline = {{1, Blackout},
                                                              {2, Clear},
                                                              {3, Stall},
                                                              {4, Resume},
                                                              {5, Congested},
                                                              {6, Restore},
                                                              {7, Disconnect},
                                                              {9, Restart},
                                                              {11, Restart}}}}};
        PlayTopologyCapabilities caps{.generation = grant.scope.host.Value(),
                                      .enabled = true,
                                      .preview = true,
                                      .roles = NetworkProjectRoleSet::ListenServer | NetworkProjectRoleSet::Client,
                                      .transports = {provider},
                                      .simulationPresets = {21},
                                      .maps = {profile.map},
                                      .customConditions = true,
                                      .conditionTimeline = true};
        const auto plan = PreflightPlayTopology(project, {}, 1, caps).Value();
        const auto open = [&] {
            return CreateCustomPreviewLink(plan, project, {}, caps, grant, descriptor);
        };
        SECTION("temporary UI presets resume the authored link and a queued edit cannot cross restart") {
            project.presets.front().timeline = {{3, Clear}, {5, Restart}, {8, Blackout}};
            const auto selected = PreflightPlayTopology(project, {}, 1, caps).Value();
            descriptor.allowPreviewOverrides = true;
            auto scenario = CreateCustomPreviewLink(selected, project, {}, caps, grant, descriptor).Value();
            NetworkPreviewControl control{service, scenario, grant};
            const std::array payload{std::byte{1}};
            const auto copies = [&](ConnectionHandle connection) {
                return scenario.Send(grant.scope, connection, ChannelId{}, TransportTrafficClass::Reliable, 0, payload).Value().copyCount;
            };
            REQUIRE(control.Submit(source, service.Query().snapshot.revision, NetworkPreviewAction::Blackout));
            REQUIRE(control.ApplyPending(grant, 1, events).HasValue());
            CHECK(copies(grant.connection) == 0);
            REQUIRE(scenario.Advance(grant.scope, 2, events).HasValue());
            REQUIRE(scenario.Advance(grant.scope, 3, events).HasValue());
            CHECK(copies(grant.connection) == 1);
            REQUIRE(scenario.Advance(grant.scope, 4, events).HasValue());
            REQUIRE(service.Publish(source));
            REQUIRE(control.Submit(source, service.Query().snapshot.revision, NetworkPreviewAction::Blackout));
            REQUIRE(scenario.Advance(grant.scope, 5, events).HasValue());
            const NetworkPreviewConditionGrant successor{grant.scope, scenario.RestartedConnection(grant.scope, grant.connection).Value()};
            CHECK(control.ApplyPending(grant, 6, events).HasError());
            CHECK_FALSE(control.Status().enabled);
            CHECK(scenario.Evidence().tick == 5);
            CHECK(copies(successor.connection) == 1);
            REQUIRE(service.Publish(source));
            NetworkPreviewControl current{service, scenario, successor};
            REQUIRE(current.Submit(source, service.Query().snapshot.revision, NetworkPreviewAction::Clear));
            REQUIRE(current.ApplyPending(successor, 6, events).HasValue());
            REQUIRE(scenario.Advance(grant.scope, 7, events).HasValue());
            REQUIRE(scenario.Advance(grant.scope, 8, events).HasValue());
            CHECK(copies(successor.connection) == 0);
            CHECK(scenario.Evidence().actions == 5);
        }
        SECTION("a host schedule or a shorter run cannot silently truncate authored events") {
            descriptor.durationTicks = 10;
            CHECK(open().HasError());
            descriptor.durationTicks = 15;
            const std::array host{NetworkChaosAction{1, NetworkChaosActionKind::Stall}};
            descriptor.timeline = host;
            CHECK(open().HasError());
            descriptor.timeline = {};
            caps.conditionTimeline = false;
            CHECK(open().HasError());
        }
        SECTION("an explicit owner close cannot be undone by a later authored restart") {
            const PlayTopologyUserSettings overrides{.presets = project.presets};
            const auto local = ParsePlayTopologyOverrides(SerializePlayTopologyOverrides(overrides).Value()).Value();
            project.presets.front().timeline = {{1, Disconnect}};
            const auto catalog = ParsePlayTopologies(SerializePlayTopologies(project).Value()).Value();
            const auto selected = PreflightPlayTopology(catalog, local, profile.id, caps).Value();
            auto closed = CreateCustomPreviewLink(selected, catalog, local, caps, grant, descriptor).Value();
            const std::array otherTopology{ConnectionHandle::Create(1, 1).Value()};
            auto otherDescriptor = descriptor;
            otherDescriptor.topology = otherTopology;
            const NetworkPreviewConditionGrant other{grant.scope, otherTopology.front()};
            auto independent = CreateCustomPreviewLink(selected, catalog, local, caps, other, otherDescriptor).Value();
            for (std::uint64_t tick = 1; tick <= 8; ++tick) {
                REQUIRE(closed.Advance(grant.scope, tick, events).HasValue());
                REQUIRE(independent.Advance(grant.scope, tick, events).HasValue());
            }
            REQUIRE(closed.Evidence().disconnects == 1);
            REQUIRE(closed.Close(grant.scope, grant.connection).HasValue());
            auto moved = std::move(closed);
            const auto rejected = moved.Advance(grant.scope, 9, events);
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == NetworkChaosErrors::Invalid.code.Value());
            CHECK(moved.RestartedConnection(grant.scope, grant.connection).HasError());
            const NetworkPreviewConditionGrant successor{grant.scope, grant.connection.NextGeneration().Value()};
            CHECK_FALSE(moved.AcceptsPreviewGrant(successor));
            CHECK_FALSE(NetworkPreviewControl(service, moved, successor).Status().enabled);

            // The identical timeline on the independent endpoint may still complete both restarts.
            for (std::uint64_t tick = 9; tick <= 11; ++tick)
                REQUIRE(independent.Advance(grant.scope, tick, events).HasValue());
            const auto restarted = other.connection.NextGeneration().Value();
            const NetworkPreviewConditionGrant current{other.scope, restarted.NextGeneration().Value()};
            NetworkPreviewControl control{service, independent, current};
            REQUIRE(control.Submit(source, service.Query().snapshot.revision, NetworkPreviewAction::Blackout));
            REQUIRE(control.ApplyPending(current, 12, events).HasValue());
            const std::array payload{std::byte{1}};
            CHECK(independent.Send(grant.scope, current.connection, ChannelId{}, TransportTrafficClass::Reliable, 0, payload)
                      .Value()
                      .copyCount == 0);
        }
        SECTION("fixed seed, exact disconnects, active generation and subsequent owner command") {
            for (int repeat = 0; repeat < 2; ++repeat) {
                auto result = open();
                REQUIRE(result.HasValue());
                auto scenario = std::move(result).Value();
                const auto actions = scenario.Descriptor().timeline;
                REQUIRE(actions.size() == 9);
                CHECK(actions[5].impairment.latencyTicks == 2);
                CHECK(actions[5].impairment.seed == descriptor.transport.scenario.seed);
                const std::array payload{std::byte{1}};
                const auto send = [&] {
                    return scenario.Send(grant.scope, grant.connection, ChannelId{}, TransportTrafficClass::Reliable, 0, payload)
                        .Value()
                        .copyCount;
                };
                for (std::uint64_t tick = 1; tick <= 11; ++tick) {
                    const auto step = scenario.Advance(grant.scope, tick, events);
                    REQUIRE(step.HasValue());
                    if (tick == 1)
                        CHECK(send() == 0);
                    if (tick == 2)
                        CHECK(send() == 1);
                    if (tick == 3)
                        CHECK(step.Value() == 0);
                    if (tick == 4)
                        CHECK(step.Value() == 1);
                    if (tick == 7)
                        CHECK_FALSE(scenario.AcceptsPreviewGrant(grant));
                }
                CHECK(scenario.Evidence().actions == 9);
                CHECK(scenario.Evidence().disconnects == 2);
                const auto first = grant.connection.NextGeneration().Value();
                const NetworkPreviewConditionGrant current{grant.scope, first.NextGeneration().Value()};
                CHECK(scenario.AcceptsPreviewGrant(current));
                CHECK_FALSE(scenario.AcceptsPreviewGrant(grant));
                CHECK(scenario
                          .AdvancePreview(current,
                                          {grant.scope, current.connection, descriptor.revision, 12, NetworkConditionPresets::Clear},
                                          events)
                          .HasValue());
            }
        }
    }

    TEST_CASE_METHOD(PreviewFixture, "Preview control follows the active generation without rewriting the replay origin",
                     "[network][preview]") {
        const std::array actions{NetworkChaosAction{1, NetworkChaosActionKind::Restart, grant.connection}};
        descriptor.timeline = actions;
        auto scenario = NetworkChaosScenario::Create(descriptor).Value();
        REQUIRE(scenario.Advance(grant.scope, 1, events).HasValue());
        const auto next = scenario.RestartedConnection(grant.scope, grant.connection);
        REQUIRE(next.HasValue());
        const NetworkPreviewConditionGrant current{grant.scope, next.Value()};
        NetworkPreviewControl retired{service, scenario, grant};
        CHECK_FALSE(retired.Status().enabled);
        NetworkPreviewControl replacement{service, scenario, current};
        REQUIRE(replacement.Status().enabled);
        REQUIRE(replacement.Submit(source, service.Query().snapshot.revision, NetworkPreviewAction::Blackout));
        REQUIRE(replacement.ApplyPending(current, 2, events).HasValue());
        CHECK(scenario.Descriptor().topology.front() == grant.connection);
        CHECK(scenario.Descriptor().timeline.size() == 2);
    }

    TEST_CASE_METHOD(PreviewFixture, "Retired links cannot enable new preview controls", "[network][preview]") {
        descriptor.durationTicks = 1;
        auto scenario = NetworkChaosScenario::Create(descriptor).Value();
        SECTION("closed") {
            REQUIRE(scenario.Close(grant.scope, grant.connection).HasValue());
        }
        SECTION("expired") {
            REQUIRE(scenario.Advance(grant.scope, 1, events).HasValue());
        }
        SECTION("shutdown") {
            (void)scenario.Shutdown();
        }
        NetworkPreviewControl retired{service, scenario, grant};
        CHECK_FALSE(retired.Status().enabled);
    }

    TEST_CASE_METHOD(PreviewFixture, "Preview commands require live evidence and a second owner grant before mutation",
                     "[network][preview]") {
        auto scenario = NetworkChaosScenario::Create(descriptor).Value();
        NetworkPreviewControl control{service, scenario, grant};
        const auto revision = service.Query().snapshot.revision;
        REQUIRE(control.Status().enabled);
        CHECK_FALSE(control.Submit(source, revision - 1, NetworkPreviewAction::Clear));
        REQUIRE(control.Submit(source, revision, NetworkPreviewAction::Blackout));
        CHECK_FALSE(control.Submit(source, revision, NetworkPreviewAction::Clear));
        CHECK(scenario.Descriptor().timeline.empty());
        bool rejected = false;
        std::thread wrong([&] {
            rejected = control.ApplyPending(grant, 1, events).HasError();
        });
        wrong.join();
        CHECK(rejected);
        CHECK(control.Status().pending);
        REQUIRE(control.ApplyPending(grant, 1, events).HasValue());
        REQUIRE(scenario.Descriptor().timeline.size() == 1);
        CHECK(scenario.Descriptor().revision == 2);
        const std::array payload{std::byte{1}};
        CHECK(
            scenario.Send(descriptor.scope, topology.front(), ChannelId{}, TransportTrafficClass::Reliable, 0, payload).Value().copyCount ==
            0);
        CHECK_FALSE(control.Submit(source, revision, NetworkPreviewAction::Clear));
        REQUIRE(service.Publish(source));
        REQUIRE(control.Submit(source, service.Query().snapshot.revision, NetworkPreviewAction::Clear));
        REQUIRE(control.ApplyPending(grant, 2, events).HasValue());
        CHECK(
            scenario.Send(descriptor.scope, topology.front(), ChannelId{}, TransportTrafficClass::Reliable, 0, payload).Value().copyCount ==
            1);
        const auto audit = control.Status().audit;
        REQUIRE(audit.size > 0);
        CHECK(audit.records[audit.size - 1].outcome == NetworkPreviewOutcome::Applied);
        CHECK(audit.records[audit.size - 1].tick == 2);
    }

    TEST_CASE_METHOD(PreviewFixture, "Retired preview commands never cross grants or replacement sessions", "[network][preview]") {
        auto scenario = NetworkChaosScenario::Create(descriptor).Value();
        NetworkPreviewControl control{service, scenario, grant};
        const auto revision = service.Query().snapshot.revision;
        REQUIRE(control.Submit(source, revision, NetworkPreviewAction::Congested));
        SECTION("session replaced before the owner tick") {
            REQUIRE(service.Begin(12, 6, true, NetworkDiagnosticProvider::Deterministic));
            REQUIRE(service.Publish(service.Producer().Source()));
            NetworkPreviewControl replacement{service, scenario, grant};
            CHECK_FALSE(replacement.Status().enabled);
        }
        SECTION("link closed after enqueue") {
            REQUIRE(scenario.Close(grant.scope, grant.connection).HasValue());
            REQUIRE(control.ApplyPending(grant, 1, events).HasError());
            CHECK_FALSE(control.Status().enabled);
        }
        SECTION("grant withdrawn") {
            grant = {};
        }
        SECTION("owner retired") {
            control.Revoke();
        }
        SECTION("publication changed") {
            REQUIRE(service.Publish(source));
        }
        REQUIRE(control.ApplyPending(grant, 1, events).HasError());
        CHECK_FALSE(control.Status().pending);
        CHECK(scenario.Descriptor().timeline.empty());
        CHECK(scenario.Descriptor().revision == 1);
        REQUIRE(scenario.Advance(descriptor.scope, 1, events).HasValue());
    }

    TEST_CASE_METHOD(PreviewFixture, "Preview control retires on a superseding owner edit but survives a mistimed drain",
                     "[network][preview]") {
        auto scenario = NetworkChaosScenario::Create(descriptor).Value();
        NetworkPreviewControl control{service, scenario, grant};
        const auto revision = service.Query().snapshot.revision;
        REQUIRE(control.Submit(source, revision, NetworkPreviewAction::Blackout));

        SECTION("an independent owner edit invalidates the pinned revision on the same live connection") {
            const NetworkPreviewConditionCommand edit{grant.scope, grant.connection, descriptor.revision, 1,
                                                      NetworkConditionPresets::Clear};
            REQUIRE(scenario.AdvancePreview(grant, edit, events).HasValue());
            REQUIRE(scenario.AcceptsPreviewGrant(grant));
            const auto rejected = control.ApplyPending(grant, 2, events);
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == NetworkChaosErrors::StaleScope.code.Value());
            const auto status = control.Status();
            CHECK_FALSE(status.enabled);
            CHECK_FALSE(status.pending);
            REQUIRE(status.audit.size == 2);
            CHECK(status.audit.records[0].outcome == NetworkPreviewOutcome::Queued);
            const auto &denied = status.audit.records[1];
            CHECK(denied.outcome == NetworkPreviewOutcome::Denied);
            CHECK(denied.action == NetworkPreviewAction::Blackout);
            CHECK(denied.revision == revision);
            CHECK(denied.tick == 2);
            CHECK(control.ApplyPending(grant, 2, events).HasError());
            CHECK(control.Status().audit.size == 2);
            CHECK(scenario.Evidence().tick == 1);
            CHECK(scenario.Descriptor().revision == descriptor.revision + 1);
            CHECK(scenario.Descriptor().timeline.size() == 1);

            REQUIRE(service.Publish(source));
            const auto current = service.Query().snapshot.revision;
            CHECK_FALSE(control.Submit(source, current, NetworkPreviewAction::Blackout));
            NetworkPreviewControl replacement{service, scenario, grant};
            REQUIRE(replacement.Submit(source, current, NetworkPreviewAction::Blackout));
            REQUIRE(replacement.ApplyPending(grant, 2, events).HasValue());
            CHECK(scenario.Evidence().tick == 2);
        }

        SECTION("a skipped tick is retryable with a new publication on the original control") {
            REQUIRE(control.ApplyPending(grant, 2, events).HasError());
            const auto status = control.Status();
            CHECK(status.enabled);
            CHECK_FALSE(status.pending);
            REQUIRE(status.audit.size == 2);
            CHECK(status.audit.records[1].outcome == NetworkPreviewOutcome::Failed);
            REQUIRE(service.Publish(source));
            REQUIRE(control.Submit(source, service.Query().snapshot.revision, NetworkPreviewAction::Blackout));
            REQUIRE(control.ApplyPending(grant, 1, events).HasValue());
        }
    }

    TEST_CASE_METHOD(PreviewFixture, "Test-only links cannot acquire interactive preview authority", "[network][preview]") {
        descriptor.profile = NetworkChaosProfile::Test;
        auto scenario = NetworkChaosScenario::Create(descriptor).Value();
        NetworkPreviewControl control{service, scenario, grant};
        REQUIRE_FALSE(control.Status().enabled);
        CHECK_FALSE(control.Submit(source, service.Query().snapshot.revision, NetworkPreviewAction::PauseTraffic));
        for (unsigned i = 0; i < 31; ++i)
            CHECK_FALSE(control.Submit(source, service.Query().snapshot.revision, NetworkPreviewAction::Blackout));
        CHECK(control.Status().audit.size == 16);
        CHECK(control.Status().audit.dropped == 16);
        CHECK(scenario.Descriptor().timeline.empty());
    }

    TEST_CASE_METHOD(PreviewFixture, "Preview pause retains queued traffic and replays bounded delivery on the exact resume tick",
                     "[network][preview][pause]") {
        descriptor.maximumEventsPerTick = 1;
        auto scenario = NetworkChaosScenario::Create(descriptor).Value();
        NetworkPreviewControl control{service, scenario, grant};
        const auto send = [&](NetworkChaosScenario &link, std::byte value) {
            const std::array payload{value};
            const auto sent = link.Send(grant.scope, grant.connection, ChannelId{}, TransportTrafficClass::Reliable, 0, payload);
            REQUIRE(sent.HasValue());
            REQUIRE(sent.Value().copyCount == 1);
        };
        const auto start = [&](NetworkChaosScenario &link) {
            REQUIRE(link.Advance(grant.scope, 1, events).Value() == 0);
            send(link, std::byte{1});
        };
        start(scenario);
        const auto revision = service.Query().snapshot.revision;
        REQUIRE(control.Submit(source, revision, NetworkPreviewAction::PauseTraffic));
        CHECK(scenario.Descriptor().timeline.empty());
        const auto applied = control.ApplyPending(grant, 2, events);
        REQUIRE(applied.HasValue());
        REQUIRE(applied.Value() == 0);
        const auto status = control.Status();
        REQUIRE(status.audit.size == 2);
        CHECK(status.audit.records[0].outcome == NetworkPreviewOutcome::Queued);
        CHECK(status.audit.records[1].outcome == NetworkPreviewOutcome::Applied);
        CHECK(status.audit.records[1].action == NetworkPreviewAction::PauseTraffic);
        CHECK(status.audit.records[1].tick == 2);
        CHECK_FALSE(control.Submit(source, revision, NetworkPreviewAction::PauseTraffic));

        const auto journal = scenario.Descriptor();
        CHECK(journal.revision == 2);
        REQUIRE(journal.timeline.size() == 2);
        CHECK(journal.timeline[0].kind == NetworkChaosActionKind::Stall);
        CHECK(journal.timeline[0].tick == 2);
        CHECK(journal.timeline[1].kind == NetworkChaosActionKind::Resume);
        CHECK(journal.timeline[1].tick == 5);
        auto replay = NetworkChaosScenario::Create(journal).Value();
        start(replay);
        REQUIRE(replay.Advance(grant.scope, 2, events).Value() == 0);
        for (auto *link : {&scenario, &replay}) {
            send(*link, std::byte{2});
            for (std::uint64_t tick = 3; tick <= 7; ++tick) {
                CAPTURE(tick);
                const auto delivered = link->Advance(grant.scope, tick, events);
                REQUIRE(delivered.HasValue());
                if (tick == 5 || tick == 6) {
                    REQUIRE(delivered.Value() == 1);
                    REQUIRE(events.front().connection == grant.connection);
                    REQUIRE(events.front().payload.size() == 1);
                    CHECK(events.front().payload.front() == (tick == 5 ? std::byte{1} : std::byte{2}));
                } else
                    CHECK(delivered.Value() == 0);
            }
        }
        CHECK(scenario.Evidence() == replay.Evidence());
        CHECK(scenario.Evidence().packets == 2);
        CHECK(scenario.Evidence().actions == 2);
    }

    TEST_CASE_METHOD(PreviewFixture, "Preview pause rejects incomplete recovery and preserves authored work", "[network][preview][pause]") {
        std::array<NetworkChaosAction, 127> actions{};
        const std::array checkpoints{NetworkChaosCheckpoint{3}};
        SECTION("resume cannot occur at shutdown") {
            descriptor.durationTicks = 5;
        }
        SECTION("pending checkpoint") {
            descriptor.checkpoints = checkpoints;
        }
        SECTION("temporary overrides may not displace a planned condition") {
            descriptor.allowPreviewOverrides = true;
            actions[0] = {4,
                          NetworkChaosActionKind::Impairment,
                          {},
                          NetworkConditionPresets::Clear.Replacement(descriptor.transport.scenario).Value()};
            descriptor.timeline = std::span{actions}.first(1);
        }
        SECTION("cannot unpause an existing authored stall") {
            actions[0] = {1, NetworkChaosActionKind::Stall};
            descriptor.timeline = std::span{actions}.first(1);
        }
        SECTION("one journal slot cannot hold both transitions") {
            auto current = descriptor.transport.scenario;
            for (auto &step : actions) {
                ++current.revision;
                step = {1, NetworkChaosActionKind::Impairment, {}, current};
            }
            descriptor.timeline = actions;
        }
        auto scenario = NetworkChaosScenario::Create(descriptor).Value();
        REQUIRE(scenario.Advance(grant.scope, 1, events).HasValue());
        NetworkPreviewControl control{service, scenario, grant};
        REQUIRE(control.Submit(source, service.Query().snapshot.revision, NetworkPreviewAction::PauseTraffic));
        const auto before = scenario.Evidence();
        REQUIRE(control.ApplyPending(grant, 2, events).HasError());
        CHECK(scenario.Evidence() == before);
        CHECK(scenario.Descriptor().revision == descriptor.revision);
        CHECK(scenario.Descriptor().timeline.size() == descriptor.timeline.size());
        const auto status = control.Status();
        REQUIRE(status.audit.size == 2);
        CHECK(status.audit.records[1].outcome == NetworkPreviewOutcome::Failed);
        REQUIRE(scenario.Advance(grant.scope, 2, events).HasValue());
    }

    TEST_CASE_METHOD(PreviewFixture, "Preview pause is exclusive and cannot cross a link replacement", "[network][preview][pause]") {
        auto scenario = NetworkChaosScenario::Create(descriptor).Value();
        NetworkPreviewConditionCommand command{.scope = grant.scope,
                                               .connection = grant.connection,
                                               .expectedRevision = 1,
                                               .tick = 1,
                                               .pauseTraffic = true};
        SECTION("lag spike and pause are mutually exclusive") {
            command.lagSpike = true;
        }
        SECTION("pause cannot silently ignore a preset") {
            command.preset = NetworkConditionPresets::Congested;
        }
        SECTION("only the exact live link retains the grant") {
            NetworkPreviewControl control{service, scenario, grant};
            REQUIRE(control.Submit(source, service.Query().snapshot.revision, NetworkPreviewAction::PauseTraffic));
            const NetworkPreviewConditionGrant other{grant.scope, grant.connection.NextGeneration().Value()};
            REQUIRE(control.ApplyPending(other, 1, events).HasError());
            const auto audit = control.Status().audit;
            REQUIRE(audit.size == 2);
            CHECK(audit.records[1].outcome == NetworkPreviewOutcome::Denied);
            command.connection = other.connection;
        }
        REQUIRE(scenario.AdvancePreview(grant, command, events).HasError());
        CHECK(scenario.Descriptor().timeline.empty());
        CHECK(scenario.Evidence().tick == 0);
        CHECK(scenario.Descriptor().revision == descriptor.revision);
    }

    TEST_CASE_METHOD(PreviewFixture, "Lag spike applies only with two reserved transitions on the authorized link", "[network][preview]") {
        descriptor.transport.scenario.latencyTicks = 2;
        descriptor.transport.scenario.jitterTicks = 1;
        descriptor.transport.scenario.lossPerTenThousand = 10000;
        descriptor.transport.scenario.bandwidthBytesPerTick = 15;
        bool accepted = false;
        SECTION("A blackout stays active and the owner records one complete spike") {
            accepted = true;
        }
        SECTION("The run has no usable send tick after the requested recovery") {
            descriptor.durationTicks = 4;
        }
        SECTION("The transport cannot represent both revisions") {
            descriptor.transport.scenario.revision = std::numeric_limits<std::uint64_t>::max() - 1;
        }
        SECTION("The delay with jitter cannot be represented") {
            descriptor.transport.scenario.latencyTicks = std::numeric_limits<std::uint32_t>::max() - 4;
        }
        auto scenario = NetworkChaosScenario::Create(descriptor).Value();
        NetworkPreviewControl control{service, scenario, grant};
        REQUIRE(control.Submit(source, service.Query().snapshot.revision, NetworkPreviewAction::LagSpike));
        const auto applied = control.ApplyPending(grant, 1, events);
        const auto status = control.Status();
        REQUIRE_FALSE(status.pending);
        REQUIRE(status.audit.size == 2);
        CHECK(status.audit.records[1].action == NetworkPreviewAction::LagSpike);
        CHECK(status.audit.records[1].tick == 1);
        CHECK(status.audit.records[1].outcome == (accepted ? NetworkPreviewOutcome::Applied : NetworkPreviewOutcome::Failed));
        REQUIRE(applied.HasValue() == accepted);
        if (!accepted) {
            REQUIRE(scenario.Descriptor().timeline.empty());
            CHECK(scenario.Descriptor().revision == 1);
            CHECK(scenario.Evidence().tick == 0);
            CHECK(scenario.Advance(grant.scope, 1, events).HasValue());
            return;
        }
        REQUIRE(scenario.Descriptor().timeline.size() == 2);
        auto expected = descriptor.transport.scenario;
        ++expected.revision;
        expected.latencyTicks += 4;
        CHECK(scenario.Descriptor().timeline.front().impairment == expected);
        ++expected.revision;
        expected.latencyTicks -= 4;
        CHECK(scenario.Descriptor().timeline.back().impairment == expected);
    }
}  // namespace Horo::Application::Internal
