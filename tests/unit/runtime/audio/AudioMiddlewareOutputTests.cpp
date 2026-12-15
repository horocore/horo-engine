#include "Horo/Audio/Internal/AudioMiddlewareOutput.h"

#include <catch2/catch_test_macros.hpp>
#include <thread>

namespace Horo::Audio::Backend {
    namespace {
        using Status = MiddlewareOutputStatus;
        using Phase = MiddlewareOutputPhase;
        constexpr auto Replacement = AudioMiddlewareModel::BackendReplacement;

        struct OutputPeer final : IMiddlewareOutput {
            bool initialize{true}, focus{true}, detached{true}, focused{};
            std::uint32_t starts{}, posts{}, stops{};
            MiddlewareSubmission outcome{MiddlewareSubmission::Accepted};
            MiddlewareStatsStatus observation{};
            AudioMiddlewareOutput *reenter{};
            Status nested{};

            bool Initialize(const MiddlewareOutputConfig &config, AudioMiddlewareStatsBridge &stats) noexcept override {
                ++starts;
                AudioMiddlewareStatsSnapshot snapshot;
                snapshot.scope = config.scope;
                snapshot.revision = 1;
                snapshot.provenance = MiddlewareProvenance::Simulation;
                observation = stats.Publish(snapshot);
                return initialize;
            }

            MiddlewareSubmission Submit(const AudioFrontendFrame &) noexcept override {
                ++posts;
                if (reenter)
                    nested = reenter->Close();
                return outcome;
            }

            bool SetFocus(const bool active) noexcept override {
                focused = active;
                return focus;
            }

            bool Shutdown() noexcept override {
                ++stops;
                return detached;
            }
        };

        struct OutputFixture final {
            AudioRuntimeId owner{AudioRuntimeId::Create(3).Value()};
            AudioDeviceEpoch epoch{{owner, 1, 1}, 1, 4};
            MiddlewareOutputCapabilities caps{AudioContributionId::Create(13).Value(), 9, true, false};
            MiddlewareOutputConfig config{{caps.adapter, Replacement, epoch, 7, 9},
                                          {owner, 2, 1},
                                          {Replacement, owner, 2, 1, 1},
                                          true,
                                          false};
            OutputPeer peer;
            AudioFrontendFrame frame{};

            OutputFixture() {
                frame.scene = config.scene;
                frame.epoch = epoch;
                frame.contentGeneration = 7;
                frame.requestId = 1;
                frame.instance = {owner, 1, 1};
                frame.event = StableEventId::Create(11).Value();
                frame.bus = AudioBusId::Create(4).Value();
                frame.emitter.identity = {frame.scene, 1, 1};
                frame.listener.identity = {frame.scene, 2, 1};
                frame.emitter.pose.orientation.w = frame.listener.pose.orientation.w = 1;
            }
        };
    }  // namespace

    TEST_CASE("Middleware replacement requires an exclusive output and exact native submix capability", "[middleware][output]") {
        OutputFixture f;
        SECTION("Missing output grant") {
            f.config.exclusiveOutput = false;
        }
        SECTION("Wrong integration model") {
            f.config.scope.model = AudioMiddlewareModel::EventBridge;
        }
        SECTION("Native sources unmapped") {
            f.config.requiresNativeSubmix = true;
        }
        SECTION("Normalized event support missing") {
            f.caps.normalizedEvents = false;
        }
        AudioMiddlewareOutput output(f.config, f.peer);
        REQUIRE(output.Open(f.caps) == Status::Unsupported);
        REQUIRE(output.Phase() == Phase::Idle);
        REQUIRE(f.peer.starts == 0);
        REQUIRE(output.Close() == Status::Ok);
        REQUIRE(f.peer.stops == 0);
    }

    TEST_CASE("Middleware replacement serializes frames and preserves request outcomes", "[middleware][output]") {
        OutputFixture f;
        AudioMiddlewareOutput output(f.config, f.peer);
        ++f.caps.generation;
        REQUIRE(output.Open(f.caps) == Status::Stale);
        --f.caps.generation;
        REQUIRE(output.Open(f.caps) == Status::Ok);
        REQUIRE(output.Open(f.caps) == Status::Busy);
        REQUIRE(f.peer.starts == 1);
        REQUIRE(f.peer.observation == MiddlewareStatsStatus::Published);
        AudioMiddlewareStatsReport report;
        REQUIRE(output.Stats({}, report) == MiddlewareStatsStatus::Consumed);
        REQUIRE(report.snapshot.scope == f.config.scope);
        Status foreign{};
        std::thread other([&] {
            foreign = output.Submit(f.frame);
        });
        other.join();
        REQUIRE(foreign == Status::WrongOwner);
        f.frame.proxy = {f.owner, 1, 1};
        REQUIRE(output.Submit(f.frame) == Status::Invalid);
        f.frame.proxy = {};
        ++f.frame.contentGeneration;
        REQUIRE(output.Submit(f.frame) == Status::Stale);
        --f.frame.contentGeneration;
        ++f.frame.epoch.callbackEpoch;
        REQUIRE(output.Submit(f.frame) == Status::Stale);
        --f.frame.epoch.callbackEpoch;
        f.peer.reenter = &output;
        REQUIRE(output.Submit(f.frame) == Status::Ok);
        REQUIRE(f.peer.nested == Status::Busy);
        REQUIRE(output.Submit(f.frame) == Status::Stale);
        ++f.frame.requestId;
        f.peer.outcome = MiddlewareSubmission::Rejected;
        REQUIRE(output.Submit(f.frame) == Status::Rejected);
        REQUIRE(output.Submit(f.frame) == Status::Stale);
        REQUIRE(f.peer.posts == 2);
        REQUIRE(output.Phase() == Phase::Active);
        REQUIRE(output.Close() == Status::Ok);
    }

    TEST_CASE("Middleware focus recovery is explicit and loss fences output until detach", "[middleware][output]") {
        OutputFixture f;
        AudioMiddlewareOutput output(f.config, f.peer);
        REQUIRE(output.Open(f.caps) == Status::Ok);
        DeviceInterruption edge{f.epoch, InterruptionState::Began};
        REQUIRE(output.Observe(edge) == Status::Ok);
        REQUIRE(output.Submit(f.frame) == Status::Busy);
        REQUIRE(output.Resume() == Status::Busy);
        edge.state = InterruptionState::Ended;
        REQUIRE(output.Observe(edge) == Status::Ok);
        REQUIRE_FALSE(f.peer.focused);
        REQUIRE(output.Phase() == Phase::AwaitingResume);
        REQUIRE(output.Resume() == Status::Ok);
        REQUIRE(f.peer.focused);
        DeviceLost loss{f.epoch, DeviceLossCause::ServiceRestart};
        ++loss.epoch.formatRevision;
        REQUIRE(output.Observe(loss) == Status::Stale);
        --loss.epoch.formatRevision;
        REQUIRE(output.Observe(loss) == Status::HostPolicyRequired);
        REQUIRE(output.Phase() == Phase::Lost);
        REQUIRE(output.Resume() == Status::Busy);
        REQUIRE(output.Submit(f.frame) == Status::Busy);
        f.peer.detached = false;
        REQUIRE(output.Close() == Status::AwaitingDetach);
        REQUIRE(output.Phase() == Phase::Closing);
        REQUIRE(output.Open(f.caps) == Status::Busy);
        f.peer.detached = true;
        REQUIRE(output.Close() == Status::Ok);
        REQUIRE(output.Close() == Status::Ok);
        REQUIRE(output.Phase() == Phase::Closed);
        REQUIRE(f.peer.stops == 2);
        REQUIRE(f.peer.starts == 1);
    }

    TEST_CASE("An unrecognized loss cause faults only the matching replacement session", "[middleware][output]") {
        OutputFixture f;
        AudioMiddlewareOutput output(f.config, f.peer);
        REQUIRE(output.Open(f.caps) == Status::Ok);
        DeviceLost loss{f.epoch, static_cast<DeviceLossCause>(255)};
        ++loss.epoch.callbackEpoch;
        REQUIRE(output.Observe(loss) == Status::Stale);
        REQUIRE(output.Phase() == Phase::Active);
        --loss.epoch.callbackEpoch;
        REQUIRE(output.Observe(loss) == Status::HostPolicyRequired);
        CHECK(output.Phase() == Phase::Failed);
        CHECK(output.Submit(f.frame) == Status::Busy);
        CHECK(output.Resume() == Status::Busy);
        REQUIRE(output.Close() == Status::Ok);
        CHECK(f.peer.stops == 1);
    }

    TEST_CASE("Faulted replacement requires shutdown even after partial initialization", "[middleware][output]") {
        OutputFixture f;
        AudioMiddlewareOutput output(f.config, f.peer);
        SECTION("Initialize") {
            f.peer.initialize = false;
            REQUIRE(output.Open(f.caps) == Status::HostPolicyRequired);
        }
        SECTION("Focus") {
            f.peer.focus = false;
            REQUIRE(output.Open(f.caps) == Status::Ok);
            REQUIRE(output.Observe(DeviceInterruption{f.epoch, InterruptionState::Began}) == Status::HostPolicyRequired);
        }
        SECTION("Submission") {
            f.peer.outcome = MiddlewareSubmission::Fault;
            REQUIRE(output.Open(f.caps) == Status::Ok);
            REQUIRE(output.Submit(f.frame) == Status::HostPolicyRequired);
        }
        REQUIRE(output.Phase() == Phase::Failed);
        REQUIRE(output.Submit(f.frame) == Status::Busy);
        REQUIRE(output.Close() == Status::Ok);
        REQUIRE(f.peer.stops == 1);
    }
}  // namespace Horo::Audio::Backend
