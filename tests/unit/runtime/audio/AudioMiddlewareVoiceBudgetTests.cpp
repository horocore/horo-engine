#include "AllocationProbe.h"
#include "Horo/Audio/AudioMiddlewareVoiceBudget.h"

#include <catch2/catch_test_macros.hpp>
#include <limits>

namespace Horo::Audio {
    namespace {
        using Status = AudioMiddlewareVoiceStatus;
        using Phase = AudioMiddlewareVoicePhase;
        using Mode = AudioConcurrencyMode;
        const auto Owner = AudioRuntimeId::Create(83).Value();
        const AudioMiddlewareVoiceLimits Limits{AudioMiddlewareModel::EventBridge, Owner, 2, 4, 3};
        const AudioEventVoiceCost Event{{Owner, 1, 1}, {Owner, 2, 1}, 20, 3, 2, true};

        /** @brief One physical native voice and the host's canonical proxy projection after a successful reservation. */
        struct Rig final {
            AudioMiddlewareVoiceBudget budget{Limits};
            std::array<AudioVoiceAdmissionCandidate, 2> voices{
                {{.snapshot = {{Owner, 1, 1}, AudioVoiceState::Playing}, .priority = 50, .physical = true},
                 {.snapshot = {Event.proxy, AudioVoiceState::Playing}, .priority = Event.priority, .physical = true}}};

            /** @brief Use exactly the immutable mode limits on each projection. */
            AudioVoiceAdmissionRequest Request(const std::size_t count, const Mode mode = Mode::Allow) const {
                return {Owner, Limits.physical, mode, {3, 10}, std::span{voices}.first(count), {}, Limits.virtualVoices};
            }

            /** @brief Report actual vendor work for the original generation. */
            Status Report(const Phase phase, const std::uint64_t sequence, const std::uint32_t physical = 0,
                          const std::uint32_t virtualVoices = 0) {
                return budget.Reconcile({Event.instance, sequence, phase, Event.priority, physical, virtualVoices});
            }
        };

        TEST_CASE("One native slot and three middleware children consume all four physical tokens", "[audio][middleware][budget]") {
            Rig rig;
            const auto before = Tests::AllocationProbe::Count();
            const auto post = rig.budget.Reserve(rig.Request(1), Event);
            const auto observed = rig.Report(Phase::Admitted, 1, 1);
            const auto native = rig.budget.EvaluateNative(rig.Request(2));
            const auto victim = rig.budget.EvaluateNative(rig.Request(2, Mode::StealLowestPriority));
            const auto after = Tests::AllocationProbe::Count();
            CHECK(after == before);
            REQUIRE(post.status == Status::Reserved);
            REQUIRE(observed == Status::Reported);
            CHECK(rig.budget.Usage().reportedPhysical == 1);
            CHECK(rig.budget.Usage().reservedPhysical == 3);
            CHECK(native.status == Status::Rejected);
            CHECK(native.admission.reason == AudioVoiceAdmissionReason::PhysicalCapacity);
            REQUIRE(victim.status == Status::StopRequired);
            CHECK(victim.admission.victim == Event.proxy);
            rig.voices[1].stealable = false;
            CHECK(rig.budget.EvaluateNative(rig.Request(2, Mode::StealLowestPriority)).admission.victim == rig.voices[0].snapshot.voice);
            CHECK(rig.Report(Phase::Stolen, 2, 1) == Status::Reported);
            CHECK(rig.Report(Phase::Tail, 3, 1) == Status::Reported);
            CHECK(rig.budget.EvaluateNative(rig.Request(2)).status == Status::Rejected);
            CHECK(rig.Report(Phase::Playing, 4, 1) == Status::Invalid);
            REQUIRE(rig.Report(Phase::Retired, 4) == Status::Released);
            CHECK(rig.budget.EvaluateNative(rig.Request(1)).status == Status::NativeEligible);
        }

        TEST_CASE("Virtual fallback requires capability and preserves both ceilings after realization reports",
                  "[audio][middleware][budget]") {
            Rig rig;
            REQUIRE(rig.budget.Reserve(rig.Request(1), Event).status == Status::Reserved);
            REQUIRE(rig.Report(Phase::Admitted, 1, 2, 1) == Status::Reported);
            REQUIRE(rig.Report(Phase::Virtualized, 2, 0, 2) == Status::Reported);
            rig.voices[1].snapshot.state = AudioVoiceState::Virtual;
            rig.voices[1].physical = false;
            const auto projection = rig.Request(2, Mode::Virtualize);
            CHECK(rig.budget.EvaluateNative(rig.Request(2)).status == Status::Rejected);
            AudioEventVoiceCost second{{Owner, 2, 1}, {Owner, 3, 1}, 22, 1, 1, false};
            CHECK(rig.budget.Reserve(projection, second).status == Status::Rejected);
            second.supportsVirtualStart = true;
            second.virtualVoices = 2;
            CHECK(rig.budget.Reserve(projection, second).status == Status::Rejected);
            second.virtualVoices = 1;
            REQUIRE(rig.budget.Reserve(projection, second).status == Status::ReservedVirtual);
            CHECK(rig.budget.Usage().reservedVirtual == 3);
            CHECK(rig.budget.Usage().reservedPhysical == 3);
            REQUIRE(rig.budget.Reconcile({second.instance, 1, Phase::Admitted, second.priority, 0, 1}) == Status::Reported);
            REQUIRE(rig.Report(Phase::Playing, 3, 3) == Status::Reported);
            CHECK(rig.budget.Usage().reportedPhysical == 3);
            CHECK(rig.budget.Usage().reportedVirtual == 1);
            CHECK(rig.budget.Reconcile({second.instance, 2, Phase::Playing, second.priority, 1}) == Status::BudgetViolation);
            CHECK(rig.budget.EvaluateNative(rig.Request(2)).status == Status::BudgetViolation);
            CHECK(rig.budget.Reconcile({second.instance, 3, Phase::Retired, second.priority}) == Status::Released);
            CHECK_FALSE(rig.budget.Usage().blocked);
        }

        TEST_CASE("Event generation and projection mismatches never release or duplicate a reservation", "[audio][middleware][budget]") {
            Rig rig;
            REQUIRE(rig.budget.Reserve(rig.Request(1), Event).status == Status::Reserved);
            CHECK(rig.budget.EvaluateNative(rig.Request(1)).status == Status::ProjectionMismatch);
            ++rig.voices[1].priority;
            CHECK(rig.budget.EvaluateNative(rig.Request(2)).status == Status::ProjectionMismatch);
            --rig.voices[1].priority;
            ++rig.voices[1].snapshot.voice.generation;
            CHECK(rig.budget.EvaluateNative(rig.Request(2)).status == Status::ProjectionMismatch);
            --rig.voices[1].snapshot.voice.generation;
            auto next = Event;
            ++next.instance.generation;
            ++next.proxy.generation;
            CHECK(rig.budget.Reserve(rig.Request(2), next).status == Status::Occupied);
            CHECK(rig.Report(Phase::Rejected, 1, 1) == Status::Invalid);
            CHECK(rig.Report(Phase::Rejected, 1) == Status::Released);
            CHECK(rig.budget.Reserve(rig.Request(1), Event).status == Status::Stale);
            REQUIRE(rig.budget.Reserve(rig.Request(1), next).status == Status::Reserved);
            CHECK(rig.Report(Phase::Retired, 10) == Status::Stale);
            CHECK(rig.budget.Usage().active == 1);
            CHECK(rig.budget.Reconcile({next.instance, 1, Phase::Admitted, next.priority, 4}) == Status::BudgetViolation);
            CHECK(rig.budget.Usage().blocked);
            CHECK(rig.budget.Reconcile({next.instance, 1, Phase::Retired, next.priority}) == Status::Stale);
            CHECK(rig.budget.Reconcile({next.instance, 2, Phase::Retired, next.priority}) == Status::Released);
        }

        TEST_CASE("Middleware reserves the final report sequence for releasing the event", "[audio][middleware][budget]") {
            constexpr auto last = std::numeric_limits<std::uint64_t>::max();
            Rig rig;
            SECTION("An active tail cannot consume its own retirement sequence") {
                REQUIRE(rig.budget.Reserve(rig.Request(1), Event).status == Status::Reserved);
                REQUIRE(rig.Report(Phase::Admitted, last - 1, 1) == Status::Reported);
                CHECK(rig.Report(Phase::Tail, last, 1) == Status::Invalid);
                CHECK(rig.budget.Usage().reservedPhysical == Event.physical);
                CHECK(rig.Report(Phase::Retired, last) == Status::Released);
                CHECK(rig.budget.Usage().active == 0);
            }
            SECTION("Replacement cannot open an instance with no retirement sequence left") {
                auto limits = Limits;
                limits.model = AudioMiddlewareModel::BackendReplacement;
                AudioMiddlewareVoiceBudget budget{limits};
                const auto event = Event.instance;
                CHECK(budget.Reconcile({event, last, Phase::Admitted, Event.priority, 1}) == Status::Invalid);
                CHECK(budget.Usage().active == 0);
                CHECK(budget.Reconcile({event, last, Phase::Rejected, Event.priority}) == Status::Released);
                CHECK(budget.Reconcile({event, last, Phase::Rejected, Event.priority}) == Status::Stale);
            }
        }

        TEST_CASE("A victim nomination cannot double-spend an event proxy or its fan-out", "[audio][middleware][budget]") {
            Rig rig;
            REQUIRE(rig.budget.Reserve(rig.Request(1), Event).status == Status::Reserved);
            const AudioEventVoiceCost second{{Owner, 2, 1}, {Owner, 3, 1}, 200, 1, 0, false};
            const auto victim = rig.budget.Reserve(rig.Request(2, Mode::StealLowestPriority), second);
            REQUIRE(victim.status == Status::StopRequired);
            CHECK(victim.admission.victim == Event.proxy);
            CHECK(rig.budget.Usage().active == 1);
            CHECK(rig.budget.Reserve(rig.Request(2), second).status == Status::Rejected);
            REQUIRE(rig.Report(Phase::Rejected, 1) == Status::Released);
            CHECK(rig.budget.Reserve(rig.Request(1), second).status == Status::Reserved);
        }

        TEST_CASE("Only replacement may originate unreserved events and every count remains accountable", "[audio][middleware][budget]") {
            Rig rig;
            auto replacement = Limits;
            replacement.model = AudioMiddlewareModel::BackendReplacement;
            AudioMiddlewareVoiceBudget budget{replacement};
            CHECK(budget.Limits().model == AudioMiddlewareModel::BackendReplacement);
            CHECK(budget.Reserve(rig.Request(0), Event).status == Status::Replacement);
            CHECK(budget.EvaluateNative(rig.Request(0)).status == Status::Replacement);
            CHECK(rig.Report(Phase::Admitted, 1, 1) == Status::Stale);
            const AudioEventInstanceId second{Owner, 2, 1};
            REQUIRE(budget.Reconcile({Event.instance, 1, Phase::Admitted, 20, 3, 1}) == Status::Reported);
            REQUIRE(budget.Reconcile({second, 1, Phase::Admitted, 21, 1, 2}) == Status::Reported);
            CHECK(budget.Usage().reservedPhysical == 0);
            CHECK(budget.Usage().reportedPhysical == 4);
            CHECK(budget.Usage().reportedVirtual == 3);
            CHECK(budget.Reconcile({second, 2, Phase::Playing, 21, 2, 1}) == Status::BudgetViolation);
            CHECK(budget.Usage().reportedPhysical == 4);
            CHECK(budget.EvaluateNative(rig.Request(0)).status == Status::BudgetViolation);
            CHECK(budget.Reconcile({second, 3, Phase::Retired, 21}) == Status::Released);
            CHECK(budget.Reconcile({Event.instance, 2, Phase::Virtualized, 20, 0, 3}) == Status::Reported);
            CHECK(budget.Reconcile({Event.instance, 3, Phase::Retired, 20}) == Status::Released);
            CHECK(budget.Usage().active == 0);
        }

        TEST_CASE("Event eligibility follows aggregate remaining capacity including zero ceilings", "[audio][middleware][budget]") {
            Rig rig;
            const auto one = rig.Request(1, Mode::Virtualize);
            for (std::uint32_t physical = 0; physical <= 5; ++physical) {
                for (std::uint32_t virtualVoices = 0; virtualVoices <= 4; ++virtualVoices) {
                    CAPTURE(physical, virtualVoices);
                    AudioMiddlewareVoiceBudget budget{{Limits.model, Owner, 1, physical, virtualVoices}};
                    auto request = one;
                    request.maximumPhysicalVoices = physical;
                    request.maximumVirtualVoices = virtualVoices;
                    const auto post = budget.Reserve(request, Event);
                    if (physical == 0 || virtualVoices < Event.virtualVoices) {
                        CHECK(post.status == Status::Rejected);
                        CHECK(budget.Usage().active == 0);
                    } else {
                        const auto expected = physical >= 1 + Event.physical ? Status::Reserved : Status::ReservedVirtual;
                        REQUIRE(post.status == expected);
                        CHECK(1 + budget.Usage().reservedPhysical <= physical);
                        CHECK(budget.Usage().reservedVirtual <= virtualVoices);
                    }
                }
            }
        }

        TEST_CASE("A caller cannot enlarge configured budgets or supply unknown fan-out", "[audio][middleware][budget]") {
            Rig rig;
            auto altered = rig.Request(1);
            ++altered.maximumPhysicalVoices;
            CHECK(rig.budget.EvaluateNative(altered).status == Status::Invalid);
            auto event = Event;
            event.physical = 0;
            CHECK(rig.budget.Reserve(rig.Request(1), event).status == Status::Invalid);
            event = Event;
            event.instance.slot = Limits.instances + 1;
            CHECK(rig.budget.Reserve(rig.Request(1), event).status == Status::Invalid);
            event = Event;
            event.proxy.slot = 1;
            CHECK(rig.budget.Reserve(rig.Request(1), event).status == Status::Occupied);
            CHECK(rig.budget.Usage().active == 0);
        }
    }  // namespace
}  // namespace Horo::Audio
