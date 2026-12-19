#include "AllocationProbe.h"
#include "AudioMiddlewareEventBridge.h"

#include <catch2/catch_test_macros.hpp>
#include <limits>

namespace Horo::Audio::Internal {
    namespace {
        using Status = MiddlewareEventStatus;
        using Op = AudioFrontendOperation;
        using Phase = AudioMiddlewareVoicePhase;
        using Budget = AudioMiddlewareVoiceStatus;

        struct TestAdapter final : MiddlewareEventAdapter {
            bool ready{true};
            bool accept{true};
            std::uint32_t calls{};
            MiddlewareDispatch last{};

            bool Ready(const MiddlewareBridgeConfig &) const noexcept override {
                return ready;
            }

            bool Submit(const MiddlewareDispatch &operation) noexcept override {
                ++calls;
                last = operation;
                return accept;
            }
        };

        struct BridgeFixture final {
            AudioRuntimeId owner = AudioRuntimeId::Create(83).Value();
            AudioSceneContextHandle scene{owner, 1, 2};
            AudioDeviceEpoch epoch{{owner, 1, 1}, 3, 5};
            AudioMiddlewareVoiceBudget budget{{AudioMiddlewareModel::EventBridge, owner, 2, 4, 3}};
            TestAdapter adapter;
            AudioMiddlewareEventBridge bridge{budget, adapter};
            StableEventId event = StableEventId::Create(9).Value();
            StableParameterId parameter = StableParameterId::Create(4).Value();
            AudioBusId bus = AudioBusId::Create(8).Value();
            MiddlewareEventBinding binding{event, 17, bus, 3, 2, true};
            MiddlewareParameterBinding schema{event, parameter, 42, -1.0F, 1.0F};
            MiddlewareBridgeConfig config{scene, epoch, 1, {&binding, 1}, {&schema, 1}};
            AudioVoiceAdmissionRequest request{owner, 4, AudioConcurrencyMode::Allow, {3, 10}, {}, {}, 3};
            AudioFrontendFrame frame{.scene = scene,
                                     .epoch = epoch,
                                     .contentGeneration = 1,
                                     .requestId = 1,
                                     .sampleFrame = 100,
                                     .instance = {owner, 1, 1},
                                     .event = event,
                                     .proxy = {owner, 1, 1},
                                     .priority = 30,
                                     .bus = bus,
                                     .emitter = {{scene, 1, 1}, {}},
                                     .listener = {{scene, 2, 1}, {}}};

            void Post() {
                REQUIRE(bridge.Activate(config) == Status::Activated);
                REQUIRE(bridge.Submit(frame, 90, &request).status == Status::Queued);
                REQUIRE(budget.Usage().reservedPhysical == 3);
            }

            MiddlewareEventOutcome Report(const Phase phase, const std::uint64_t sequence, const std::uint64_t at,
                                          const std::uint32_t physical = 0, const std::uint32_t virtualVoices = 0,
                                          const bool failed = false) {
                return bridge.Observe({frame.instance, sequence, phase, frame.priority, physical, virtualVoices}, at, failed);
            }
        };
    }  // namespace

    TEST_CASE("Frontend frames copy selected current poses and reject ambiguous subjects and cross-model proxy use",
              "[audio][middleware][frame]") {
        BridgeFixture f;
        AudioSpatialFrame spatial;
        spatial.context = f.scene;
        spatial.sequence = 4;
        spatial.sourceCount = spatial.listenerCount = 1;
        spatial.sources[0].identity = f.frame.emitter.identity;
        spatial.sources[0].motion.current.position.x = 7;
        spatial.listeners[0].identity = f.frame.listener.identity;
        spatial.listeners[0].motion.current.position.y = -4;
        constexpr auto model = AudioMiddlewareModel::EventBridge;
        const auto prepared = PrepareAudioFrontendFrame(f.frame, spatial, model);
        REQUIRE(prepared);
        REQUIRE(prepared->emitter.pose.position.x == 7);
        REQUIRE(prepared->listener.pose.position.y == -4);
        REQUIRE_FALSE(ValidateAudioFrontendFrame(f.frame, AudioMiddlewareModel::BackendReplacement));
        auto replacement = f.frame;
        replacement.proxy = {};
        REQUIRE(ValidateAudioFrontendFrame(replacement, AudioMiddlewareModel::BackendReplacement));
        REQUIRE_FALSE(ValidateAudioFrontendFrame(replacement, model));
        SECTION("duplicate source") {
            spatial.sourceCount = 2;
            spatial.sources[1] = spatial.sources[0];
        }
        SECTION("missing listener") {
            spatial.listenerCount = 0;
        }
        SECTION("capacity") {
            spatial.sourceCount = spatial.sources.size() + 1;
        }
        SECTION("invalid rotation") {
            spatial.listeners[0].motion.current.orientation.w = 0;
        }
        SECTION("nonfinite") {
            spatial.sources[0].motion.current.position.y = std::numeric_limits<float>::infinity();
        }
        SECTION("unsupported version") {
            ++f.frame.version;
        }
        SECTION("invalid operation") {
            f.frame.operation = static_cast<Op>(255);
        }
        SECTION("unexpected fade") {
            f.frame.fadeFrames = 1;
        }
        SECTION("unrepresentable fade end") {
            f.frame.operation = Op::Stop;
            f.frame.sampleFrame = std::numeric_limits<std::uint64_t>::max();
            f.frame.fadeFrames = 1;
        }
        REQUIRE_FALSE(PrepareAudioFrontendFrame(f.frame, spatial, model));
    }

    TEST_CASE("Bridge registry activation rejects missing or ambiguous bindings and preserves its last ready mapping",
              "[audio][middleware][bridge]") {
        BridgeFixture f;
        REQUIRE(f.bridge.Submit(f.frame, 0, &f.request).status == Status::NotReady);
        REQUIRE(f.bridge.Activate(f.config) == Status::Activated);
        ++f.config.contentGeneration;
        std::array events{f.binding, f.binding};
        std::array parameters{f.schema, f.schema};
        auto expected = Status::InvalidRegistry;
        SECTION("duplicate event") {
            f.config.events = events;
        }
        SECTION("alias event token") {
            events[1].event = StableEventId::Create(2).Value();
            f.config.events = events;
        }
        SECTION("duplicate parameter") {
            f.config.parameters = parameters;
        }
        SECTION("unknown event") {
            f.schema.event = StableEventId::Create(99).Value();
        }
        SECTION("schema type mismatch") {
            f.schema.maximum = 1;
        }
        SECTION("reversed range") {
            f.schema.maximum = -2.0F;
        }
        SECTION("unacknowledged epoch") {
            ++f.config.epoch.callbackEpoch;
            f.adapter.ready = false;
            expected = Status::NotReady;
        }
        REQUIRE(f.bridge.Activate(f.config) == expected);
        f.binding.token = 999;
        REQUIRE(f.bridge.Submit(f.frame, 90, &f.request).status == Status::Queued);
        REQUIRE(f.adapter.last.eventToken == 17);
        REQUIRE(f.Report(Phase::Retired, 2, 101).status == Status::Completed);
    }

    TEST_CASE("Output reconfiguration rechecks readiness without admitting a changed registry at the same generation",
              "[audio][middleware][bridge]") {
        BridgeFixture f;
        REQUIRE(f.bridge.Activate(f.config) == Status::Activated);
        ++f.config.epoch.callbackEpoch;
        ++f.binding.token;
        REQUIRE(f.bridge.Activate(f.config) == Status::InvalidRegistry);
        --f.binding.token;
        f.adapter.ready = false;
        REQUIRE(f.bridge.Activate(f.config) == Status::NotReady);
        f.adapter.ready = true;
        REQUIRE(f.bridge.Activate(f.config) == Status::Activated);
        const auto stale = f.bridge.Submit(f.frame, 90, &f.request);
        REQUIRE(stale.status == Status::Stale);
        REQUIRE(stale.requestId == f.frame.requestId);
        f.frame.epoch = f.config.epoch;
        REQUIRE(f.bridge.Submit(f.frame, 90, &f.request).status == Status::Queued);
        REQUIRE(f.Report(Phase::Retired, 2, 101).status == Status::Completed);
    }

    TEST_CASE("Middleware parameter and spatial operations honor generation timing and retain costs through fade tails",
              "[audio][middleware][bridge]") {
        BridgeFixture f;
        f.Post();
        REQUIRE(f.bridge.Activate(f.config) == Status::Busy);
        REQUIRE(f.Report(Phase::Playing, 2, 99, 2).status == Status::Stale);
        REQUIRE(f.Report(Phase::Playing, 2, 100, 2).status == Status::Playing);
        REQUIRE(f.Report(Phase::Playing, 2, 100, 2).status == Status::Stale);
        f.frame.operation = Op::UpdateSpatial;
        ++f.frame.requestId;
        f.frame.sampleFrame = 110;
        ++f.frame.listener.identity.generation;
        REQUIRE(f.bridge.Submit(f.frame, 101).status == Status::Stale);
        --f.frame.listener.identity.generation;
        f.frame.emitter.pose.position.x = 4.0F;
        REQUIRE(f.bridge.Submit(f.frame, 101).status == Status::Queued);
        REQUIRE(f.adapter.last.frame.emitter.pose.position.x == 4.0F);
        REQUIRE(f.bridge.Submit(f.frame, 101).status == Status::Stale);
        f.frame.operation = Op::SetParameter;
        ++f.frame.requestId;
        f.frame.parameter = StableParameterId::Create(5).Value();
        const auto missing = f.bridge.Submit(f.frame, 101);
        REQUIRE(missing.status == Status::MissingParameter);
        REQUIRE(missing.requestId == f.frame.requestId);
        f.frame.parameter = f.parameter;
        f.frame.value = std::numeric_limits<float>::quiet_NaN();
        REQUIRE(f.bridge.Submit(f.frame, 101).status == Status::InvalidFrame);
        f.frame.value = true;
        REQUIRE(f.bridge.Submit(f.frame, 101).status == Status::OutOfRange);
        f.frame.value = 2.0F;
        REQUIRE(f.bridge.Submit(f.frame, 101).status == Status::OutOfRange);
        f.frame.value = 0.25F;
        const auto before = Tests::AllocationProbe::Count();
        const auto result = f.bridge.Submit(f.frame, 101);
        const auto after = Tests::AllocationProbe::Count();
        REQUIRE(after == before);
        REQUIRE(result.status == Status::Queued);
        REQUIRE(result.postRequest == 1);
        REQUIRE(result.requestId == 3);
        REQUIRE(f.adapter.last.parameterToken == 42);
        REQUIRE(std::get<float>(f.adapter.last.frame.value) == 0.25F);
        f.frame.operation = Op::Stop;
        f.frame.parameter = {};
        f.frame.value = 0.0F;
        ++f.frame.requestId;
        f.frame.fadeFrames = 15;
        f.frame.sampleFrame = 109;
        REQUIRE(f.bridge.Submit(f.frame, 101).status == Status::Stale);
        f.frame.sampleFrame = 120;
        f.adapter.accept = false;
        REQUIRE(f.bridge.Submit(f.frame, 101).status == Status::AdapterRejected);
        f.adapter.accept = true;
        REQUIRE(f.bridge.Submit(f.frame, 101).status == Status::Queued);
        REQUIRE(f.adapter.last.frame.fadeFrames == 15);
        REQUIRE(f.adapter.last.frame.sampleFrame == 120);
        REQUIRE(f.Report(Phase::Tail, 3, 135, 1).status == Status::Tail);
        REQUIRE(f.budget.Usage().reservedPhysical == 3);
        const auto done = f.Report(Phase::Retired, 4, 140);
        REQUIRE(done.status == Status::Stopped);
        REQUIRE(done.postRequest == 1);
        REQUIRE(f.budget.Usage().active == 0);
        REQUIRE(f.Report(Phase::Retired, 5, 141).status == Status::Stale);
    }

    TEST_CASE("An over-budget observation fences backdated middleware commands and retirements", "[audio][middleware][bridge]") {
        BridgeFixture f;
        f.Post();
        REQUIRE(f.Report(Phase::Playing, 2, 100, 2).status == Status::Playing);
        const auto excess = f.Report(Phase::Playing, 3, 150, 4);
        REQUIRE(excess.status == Status::BudgetRejected);
        REQUIRE(excess.budget.status == Budget::BudgetViolation);
        CHECK(f.budget.Usage().blocked);
        SECTION("commands cannot precede observed usage") {
            ++f.frame.requestId;
            f.frame.operation = Op::Stop;
            f.frame.sampleFrame = 149;
            CHECK(f.bridge.Submit(f.frame, 100).status == Status::Stale);
            CHECK(f.adapter.calls == 1);
            f.frame.sampleFrame = 150;
            REQUIRE(f.bridge.Submit(f.frame, 150).status == Status::Queued);
            CHECK(f.Report(Phase::Retired, 4, 150).status == Status::Stopped);
        }
        SECTION("a higher report sequence cannot retire work before the violation") {
            CHECK(f.Report(Phase::Retired, 4, 149).status == Status::Stale);
            CHECK(f.budget.Usage().blocked);
            CHECK(f.budget.Usage().reservedPhysical == 3);
            // A replay at a later timestamp must not delay the genuine retirement.
            CHECK(f.Report(Phase::Playing, 3, 200, 1).status == Status::Stale);
            CHECK(f.Report(Phase::Retired, 4, 150).status == Status::Completed);
        }
        CHECK_FALSE(f.budget.Usage().blocked);
        CHECK(f.budget.Usage().active == 0);
    }

    TEST_CASE("Failed middleware posts cannot leak reservations or revive a consumed generation", "[audio][middleware][bridge]") {
        BridgeFixture f;
        REQUIRE(f.bridge.Activate(f.config) == Status::Activated);
        auto invalid = f.frame;
        ++invalid.epoch.callbackEpoch;
        REQUIRE(f.bridge.Submit(invalid, 0, &f.request).status == Status::Stale);
        invalid = f.frame;
        ++invalid.contentGeneration;
        REQUIRE(f.bridge.Submit(invalid, 0, &f.request).status == Status::Stale);
        invalid = f.frame;
        invalid.event = StableEventId::Create(2).Value();
        const auto missing = f.bridge.Submit(invalid, 0, &f.request);
        REQUIRE(missing.status == Status::MissingEvent);
        REQUIRE(missing.requestId == invalid.requestId);
        REQUIRE(f.bridge.Submit(f.frame, 101, &f.request).status == Status::Stale);
        REQUIRE(f.adapter.calls == 0);
        f.adapter.accept = false;
        REQUIRE(f.bridge.Submit(f.frame, 90, &f.request).status == Status::AdapterRejected);
        REQUIRE(f.budget.Usage().active == 0);
        ++f.frame.requestId;
        f.adapter.accept = true;
        REQUIRE(f.bridge.Submit(f.frame, 90, &f.request).budget.status == Budget::Stale);
        REQUIRE(f.adapter.calls == 1);
        const auto old = f.frame.instance;
        ++f.frame.instance.generation;
        ++f.frame.proxy.generation;
        REQUIRE(f.bridge.Submit(f.frame, 90, &f.request).status == Status::Queued);
        REQUIRE(f.bridge.Observe({old, 3, Phase::Retired, f.frame.priority}, 100).status == Status::Stale);
        REQUIRE(f.budget.Usage().active == 1);
        REQUIRE(f.Report(Phase::Retired, 2, 91, 0, 0, true).status == Status::Failed);
        REQUIRE(f.budget.Usage().active == 0);
    }

    TEST_CASE("A middleware failure may precede playback but cannot predate submission", "[audio][middleware][bridge]") {
        BridgeFixture f;
        f.Post();
        CHECK(f.Report(Phase::Retired, 2, 89, 0, 0, true).status == Status::Stale);
        CHECK(f.budget.Usage().active == 1);
        CHECK(f.budget.Usage().reservedPhysical == f.binding.physical);

        const auto failure = f.Report(Phase::Retired, 2, 90, 0, 0, true);
        CHECK(failure.status == Status::Failed);
        CHECK(failure.postRequest == f.frame.requestId);
        CHECK(f.budget.Usage().active == 0);
        CHECK(f.budget.Usage().reservedPhysical == 0);
    }

    TEST_CASE("Cancellation retains middleware tokens until a correlated retirement", "[audio][middleware][bridge]") {
        BridgeFixture f;
        f.Post();
        ++f.frame.requestId;
        f.frame.operation = Op::Cancel;
        REQUIRE(f.bridge.Submit(f.frame, 90).status == Status::Stale);
        f.frame.sampleFrame = 95;
        REQUIRE(f.bridge.Submit(f.frame, 90).status == Status::Queued);
        REQUIRE(f.Report(Phase::Playing, 2, 101, 1).status == Status::Stale);
        REQUIRE(f.budget.Usage().active == 1);
        REQUIRE(f.Report(Phase::Retired, 3, 96).status == Status::Cancelled);
        REQUIRE(f.budget.Usage().active == 0);
    }

    TEST_CASE("Middleware bridge consumes actual admission decisions before adapter dispatch", "[audio][middleware][bridge]") {
        BridgeFixture f;
        f.binding.physical = 5;
        REQUIRE(f.bridge.Activate(f.config) == Status::Activated);
        REQUIRE(f.bridge.Submit(f.frame, 90, &f.request).status == Status::BudgetRejected);
        REQUIRE(f.adapter.calls == 0);
        f.request.mode = AudioConcurrencyMode::Virtualize;
        const auto admitted = f.bridge.Submit(f.frame, 90, &f.request);
        REQUIRE(admitted.budget.status == Budget::ReservedVirtual);
        REQUIRE(f.adapter.last.virtualStart);
        REQUIRE(f.Report(Phase::Virtualized, 2, 100, 0, 2).status == Status::Virtualized);
        REQUIRE(f.Report(Phase::Playing, 3, 101, 1).budget.status == Budget::BudgetViolation);
        REQUIRE(f.budget.Usage().blocked);
        REQUIRE(f.Report(Phase::Retired, 4, 102, 0, 0, true).status == Status::Failed);
        REQUIRE_FALSE(f.budget.Usage().blocked);
    }
}  // namespace Horo::Audio::Internal
