#include "AllocationProbe.h"
#include "AudioVoicePlaybackTestFixture.h"
#include "Horo/Audio/AudioErrors.h"
#include "Horo/Audio/AudioVoiceAdmission.h"

#include <optional>
#include <vector>

namespace Horo::Audio {
    namespace {
        using namespace PlaybackTest;

        /** @brief Own actual PCM voices and project their canonical registry state at the physical ceiling. */
        struct CapacityRig final {
            AudioVoiceStateMachine registry;
            Samples samples;
            std::vector<std::optional<AudioVoicePlayback>> voices;
            std::vector<AudioVoiceAdmissionCandidate> candidates;
            std::uint32_t capacity;

            CapacityRig(const std::uint32_t limit, const bool virtualSlot)
                : registry(Registry(limit + (virtualSlot ? 1U : 0U))), capacity(limit) {
                voices.reserve(limit);
                candidates.reserve(limit);
                for (std::uint32_t index = 0; index < limit; ++index) {
                    voices.emplace_back(Playback(registry, samples, 0.5, {true, 3, 7}));
                    auto &voice = *voices.back();
                    Control(voice, AudioVoiceControl::Start);
                    REQUIRE(voice.Render(samples.Destination(16)).error == nullptr);
                    candidates.push_back({.snapshot = registry.Snapshot(voice.Voice()).Value(),
                                          .admissionOrder = index + 1U,
                                          .audibleGain = 1.0F,
                                          .priority = 100,
                                          .listenerDistance = 1.0,
                                          .physical = true});
                }
            }

            /** @brief Reevaluate one immutable projection without changing ownership or allocating on the decision path. */
            AudioVoiceAdmissionDecision Decide(const AudioConcurrencyMode mode) const {
                const AudioVoiceAdmissionRequest request{.runtime = Owner(),
                                                         .maximumPhysicalVoices = capacity,
                                                         .mode = mode,
                                                         .time = {1, 100},
                                                         .voices = candidates,
                                                         .maximumVirtualVoices = 1};
                const auto before = Tests::AllocationProbe::Count();
                const auto result = EvaluateAudioVoiceAdmission(request);
                const auto after = Tests::AllocationProbe::Count();
                REQUIRE(result.HasValue());
                CHECK(after == before);
                return result.Value();
            }
        };

        /** @brief Recycle a detached owner and reject controls issued against the retired generation. */
        void ReuseSlot(CapacityRig &rig, std::optional<AudioVoicePlayback> &selected, const AudioVoiceHandle victim,
                       const AudioVoiceControl start = AudioVoiceControl::Start) {
            selected.reset();  // This exclusive test host has no queued callback/mixer borrows.
            selected.emplace(Playback(rig.registry, rig.samples));
            CHECK(selected->Voice().slot == victim.slot);
            CHECK(selected->Voice().generation != victim.generation);
            CHECK(rig.registry.State(victim).HasError());
            CHECK(selected->Apply({victim, AudioVoiceControl::Cancel}) == &AudioErrors::HandleStale);
            Control(*selected, start);
            const auto rendered = selected->Render(rig.samples.Destination(16));
            REQUIRE(rendered.error == nullptr);
            CHECK(rendered.produced == (start == AudioVoiceControl::Start ? 16U : 0U));
        }

        /** @brief The retirement callback reports exactly one terminal edge without reclaiming its PCM owner. */
        void CheckRetirement(AudioVoicePlayback &selected, Samples &samples, const AudioVoiceControl control) {
            const auto allocations = Tests::AllocationProbe::Count();
            const auto frees = Tests::AllocationProbe::FreeCount();
            const auto *error = selected.Apply({selected.Voice(), control});
            const auto terminal = selected.Render(samples.Destination(16));
            const auto firstSample = samples.output.front();
            const auto repeated = selected.Render(samples.Destination(1));
            const auto allocationEnd = Tests::AllocationProbe::Count();
            const auto freeEnd = Tests::AllocationProbe::FreeCount();
            REQUIRE(error == nullptr);
            REQUIRE(terminal.error == nullptr);
            CHECK(terminal.terminal);
            if (control == AudioVoiceControl::Cancel) {
                CHECK(terminal.produced == 0);
                CHECK(firstSample == 0.0F);
            }
            CHECK(repeated.error == nullptr);
            CHECK_FALSE(repeated.terminal);
            CHECK(repeated.produced == 0);
            CHECK(allocationEnd == allocations);
            CHECK(freeEnd == frees);
        }

        /** @brief Retire the chosen physical voice before reusing its slot, then fence the previous generation. */
        void ReplaceVictim(CapacityRig &rig, const AudioVoiceHandle victim) {
            REQUIRE(victim == rig.voices.front()->Voice());
            auto &selected = rig.voices.front();
            CheckRetirement(*selected, rig.samples, AudioVoiceControl::Stop);
            CHECK(rig.registry.State(victim).Value() == AudioVoiceState::Stopped);
            ReuseSlot(rig, selected, victim);
        }

        /** @brief A paused virtual voice still holds its logical slot and the single virtual reservation. */
        void CheckVirtualCapacity(CapacityRig &rig, const AudioVoiceState expected) {
            auto &candidate = rig.candidates.back();
            candidate.snapshot = rig.registry.Snapshot(candidate.snapshot.voice).Value();
            REQUIRE(candidate.snapshot.state == expected);
            CHECK(rig.registry.CreateVoice().HasError());
            const auto decision = rig.Decide(AudioConcurrencyMode::Virtualize);
            CHECK(decision.action == AudioVoiceAdmissionAction::Reject);
            CHECK(decision.reason == AudioVoiceAdmissionReason::VirtualCapacity);
            CHECK_FALSE(decision.victim.has_value());
        }

        /** @brief Keep the fractional cursor immediately before the loop boundary while the virtual budget is full. */
        void AdmitVirtual(CapacityRig &rig) {
            using enum AudioVoiceControl;
            std::optional extra{Playback(rig.registry, rig.samples, 0.5, {true, 3, 7})};
            const auto original = extra->Voice();
            Control(*extra, StartVirtual);
            rig.candidates.push_back(
                {.snapshot = rig.registry.Snapshot(original).Value(), .admissionOrder = rig.capacity + 1U, .physical = false});
            const auto rendered = extra->Render(rig.samples.Destination(45));
            REQUIRE(rendered.error == nullptr);
            CHECK(rendered.produced == 0);
            CHECK(extra->Cursor().frame == 6);
            CHECK(extra->Cursor().fraction == 0.5);
            CheckVirtualCapacity(rig, AudioVoiceState::Virtual);
            Control(*extra, Pause);
            REQUIRE(extra->Render(rig.samples.Destination(16)).error == nullptr);
            CHECK(extra->Cursor().frame == 6);
            CHECK(extra->Cursor().fraction == 0.5);
            CheckVirtualCapacity(rig, AudioVoiceState::Paused);
            Control(*extra, Resume);
            REQUIRE(extra->Render(rig.samples.Destination(1)).error == nullptr);
            CHECK(extra->Cursor().frame == 3);
            CHECK(extra->Cursor().fraction == 0.0);
            CheckVirtualCapacity(rig, AudioVoiceState::Virtual);

            CheckRetirement(*extra, rig.samples, Cancel);
            extra.reset();
            rig.candidates.pop_back();
            REQUIRE(rig.Decide(AudioConcurrencyMode::Virtualize).action == AudioVoiceAdmissionAction::AdmitVirtual);
            ReuseSlot(rig, extra, original, StartVirtual);
        }

        /** @brief Every logical slot can be admitted again after the exclusive processing owners retire. */
        void CheckAllSlotsReusable(CapacityRig &rig, const std::uint32_t slots) {
            rig.voices.clear();
            std::vector<AudioVoiceHandle> admitted;
            admitted.reserve(slots);
            for (std::uint32_t index = 0; index < slots; ++index) {
                const auto voice = rig.registry.CreateVoice();
                REQUIRE(voice.HasValue());
                admitted.push_back(voice.Value());
            }
            CHECK(rig.registry.CreateVoice().HasError());
            for (const auto voice : admitted) {
                REQUIRE(rig.registry.Cancel(voice).HasValue());
                REQUIRE(rig.registry.Release(voice).HasValue());
            }
        }

        /** @brief A pending stop or retained terminal still reserves capacity, but neither can be stolen again. */
        void CheckRetainedReservation(CapacityRig &rig, const AudioVoiceState expected) {
            auto &candidate = rig.candidates.back();
            candidate.snapshot = rig.registry.Snapshot(candidate.snapshot.voice).Value();
            REQUIRE(candidate.snapshot.state == expected);
            CHECK(rig.registry.CreateVoice().HasError());
            for (const auto mode :
                 {AudioConcurrencyMode::StealOldest, AudioConcurrencyMode::StealQuietest, AudioConcurrencyMode::StealLowestPriority,
                  AudioConcurrencyMode::StealFurthest, AudioConcurrencyMode::Replace}) {
                CAPTURE(mode);
                const auto decision = rig.Decide(mode);
                CHECK(decision.action == AudioVoiceAdmissionAction::Reject);
                CHECK(decision.reason == AudioVoiceAdmissionReason::NoEligibleVictim);
                CHECK_FALSE(decision.victim.has_value());
            }
        }

        TEST_CASE("Cancellation during a stolen voice fade keeps its reservation until detached reuse",
                  "[audio][admission][playback][qualification]") {
            for (const std::uint32_t capacity : {1U, 64U, 256U, 1024U}) {
                CAPTURE(capacity);
                CapacityRig rig{capacity, false};
                for (auto &candidate : rig.candidates)
                    candidate.stealable = false;
                rig.candidates.back().stealable = true;
                auto &selected = rig.voices.back();
                const auto victim = selected->Voice();
                REQUIRE(rig.Decide(AudioConcurrencyMode::StealOldest).victim == victim);
                Control(*selected, AudioVoiceControl::Stop);
                const auto partial = selected->Render(rig.samples.Destination(1));
                REQUIRE(partial.error == nullptr);
                REQUIRE(partial.produced == 1);
                REQUIRE_FALSE(partial.terminal);
                REQUIRE(rig.samples.output.front() > 0.0F);
                CheckRetainedReservation(rig, AudioVoiceState::Stopping);

                CheckRetirement(*selected, rig.samples, AudioVoiceControl::Cancel);
                CheckRetainedReservation(rig, AudioVoiceState::Cancelled);
                ReuseSlot(rig, selected, victim);
                CheckAllSlotsReusable(rig, capacity);
            }
        }

        TEST_CASE("Every capacity policy commits against real PCM owners and retires reusable generations",
                  "[audio][admission][playback][qualification]") {
            for (const std::uint32_t capacity : {1U, 64U, 256U, 1024U}) {
                for (const auto mode :
                     {AudioConcurrencyMode::Allow, AudioConcurrencyMode::RejectNew, AudioConcurrencyMode::StealOldest,
                      AudioConcurrencyMode::StealQuietest, AudioConcurrencyMode::StealLowestPriority, AudioConcurrencyMode::StealFurthest,
                      AudioConcurrencyMode::Replace, AudioConcurrencyMode::Virtualize}) {
                    CAPTURE(capacity, mode);
                    const bool virtualSlot = mode == AudioConcurrencyMode::Virtualize;
                    CapacityRig rig{capacity, virtualSlot};
                    const auto decision = rig.Decide(mode);
                    CHECK(rig.Decide(mode) == decision);
                    if (mode == AudioConcurrencyMode::Allow || mode == AudioConcurrencyMode::RejectNew) {
                        CHECK(decision.action == AudioVoiceAdmissionAction::Reject);
                        CHECK_FALSE(decision.victim.has_value());
                        CHECK(rig.registry.CreateVoice().HasError());
                    } else if (virtualSlot) {
                        REQUIRE(decision.action == AudioVoiceAdmissionAction::AdmitVirtual);
                        AdmitVirtual(rig);
                    } else {
                        REQUIRE(decision.action == AudioVoiceAdmissionAction::Replace);
                        REQUIRE(decision.victim.has_value());
                        ReplaceVictim(rig, *decision.victim);
                    }
                    for (const auto &voice : rig.voices)
                        CHECK(rig.registry.State(voice->Voice()).Value() == AudioVoiceState::Playing);
                    CheckAllSlotsReusable(rig, capacity + (virtualSlot ? 1U : 0U));
                }
            }
        }
    }  // namespace
}  // namespace Horo::Audio
