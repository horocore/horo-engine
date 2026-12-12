#include "NetworkDebuggerLoopback.h"
#include "NetworkPreviewControl.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <thread>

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

    TEST_CASE_METHOD(PreviewFixture, "Test-only links cannot acquire interactive preview authority", "[network][preview]") {
        descriptor.profile = NetworkChaosProfile::Test;
        auto scenario = NetworkChaosScenario::Create(descriptor).Value();
        NetworkPreviewControl control{service, scenario, grant};
        REQUIRE_FALSE(control.Status().enabled);
        for (unsigned i = 0; i < 32; ++i)
            CHECK_FALSE(control.Submit(source, service.Query().snapshot.revision, NetworkPreviewAction::Blackout));
        CHECK(control.Status().audit.size == 16);
        CHECK(control.Status().audit.dropped == 16);
        CHECK(scenario.Descriptor().timeline.empty());
    }
}  // namespace Horo::Application::Internal
