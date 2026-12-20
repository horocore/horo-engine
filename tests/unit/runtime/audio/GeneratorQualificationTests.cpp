#include "Horo/Audio/AudioErrors.h"
#include "Horo/Audio/GeneratorVoicePool.h"
#include "Horo/Audio/Internal/AudioCallbackSafetyHooks.h"
#include "Horo/Audio/ScheduledAudioCommandBatch.h"
#include "MixerTestFixture.h"

#include <limits>
#include <numeric>
#include <vector>

namespace {
    using namespace Horo::Tests::MixerFixture;
    using Status = GeneratorVoiceStatus;
    namespace Allocations = Horo::Tests::AllocationProbe;

    constexpr std::uint64_t Seed = 0x800000000000002AULL;
    const auto Key = Assets::AssetId::Parse("00000000-0000-0000-0000-000000000663").Value();
    const auto Clip = AudioClipId::Create(Key).Value();
    const auto Parameter = IdOf<AudioParameterId>(7);
    const auto Gate = IdOf<AudioEventId>(12);
    constexpr std::array Pcm{0.25F, -0.25F, 0.125F, -0.5F};

    /** @brief Stable authored identities also define the canonical control indices used below. */
    GeneratorNodeId NodeId(const std::uint32_t id) {
        return IdOf<GeneratorNodeId>(id);
    }

    /** @brief Exercise all nine scalar node kinds in one stereo program, including a looping dependency. */
    CompiledSoundGenerator Compile(const std::uint32_t order, const std::uint64_t revision = 1, const std::uint32_t frames = 3) {
        std::array nodes{GeneratorNode{NodeId(1), GeneratorConstant{12'000}},
                         GeneratorNode{NodeId(2), GeneratorParameter{Parameter, 0, 1, 0}},
                         GeneratorNode{NodeId(3), GeneratorTone{GeneratorWaveform::Square}},
                         GeneratorNode{NodeId(4), GeneratorWhiteNoise{}},
                         GeneratorNode{NodeId(5), GeneratorShape{Gate, {2, 0, 1, 2}}},
                         GeneratorNode{NodeId(6), GeneratorSample{Clip, {static_cast<std::uint8_t>(frames)}, frames, true}},
                         GeneratorNode{NodeId(7), GeneratorScale{}},
                         GeneratorNode{NodeId(8), GeneratorProduct{}},
                         GeneratorNode{NodeId(9), GeneratorSum{}}};
        const auto link = [](const unsigned id, const unsigned from, const unsigned to, const std::uint8_t pin) {
            return GeneratorLink{IdOf<GeneratorLinkId>(id), NodeId(from), NodeId(to), pin};
        };
        std::array links{link(1, 1, 3, 0), link(2, 3, 7, 0), link(3, 2, 7, 1), link(4, 5, 8, 0),
                         link(5, 6, 8, 1), link(6, 7, 9, 0), link(7, 8, 9, 1)};
        std::ranges::rotate(nodes, nodes.begin() + order % nodes.size());
        std::ranges::rotate(links, links.begin() + order % links.size());
        const std::array outputs{NodeId(9), NodeId(4)};
        GeneratorProfile profile{1, AudioSpeakerPreset::Stereo, 48'000, 16};
        profile.maximumEvents = 6;
        auto result = CompiledSoundGenerator::Compile({GeneratorAssetId::Create(Key).Value(), revision, 1, nodes, links, outputs}, profile);
        REQUIRE(result.HasValue());
        return std::move(result).Value();
    }

    /** @brief One pinned mono binding with the exact authored sample count. */
    auto Resources(const std::size_t frames = 3) {
        return std::array{GeneratorResource{Clip, {static_cast<std::uint8_t>(frames)}, 48'000, std::span{Pcm}.first(frames)}};
    }

    /** @brief Reserve both physical and virtual slots at their combined operation ceiling. */
    GeneratorPoolLimits Limits(const CompiledSoundGenerator &plan) {
        return {Owner, 1, 2, 32'768, 2 * plan.Costs().operationsPerBlock};
    }

    /** @brief Probe only real callback operations, keeping assertion machinery outside the measured interval. */
    auto Checked(const auto &invoke) {
        std::uint32_t attempts{};
        const auto count = [](void *context, Safety::AudioCallbackAttempt) noexcept {
            ++*static_cast<std::uint32_t *>(context);
        };
        const auto acquired = Allocations::Count();
        const auto released = Allocations::FreeCount();
        const auto result = [&] {
            Safety::AudioCallbackSafetyScope scope{&attempts, count};
            return invoke();
        }();
        const auto allocations = Allocations::Count() - acquired;
        const auto frees = Allocations::FreeCount() - released;
        REQUIRE(allocations == 0);
        REQUIRE(frees == 0);
        REQUIRE(attempts == 0);
        return result;
    }

    /** @brief Voice-local sample offsets. Equal-frame control precedes gate in compiled instruction order. */
    auto Schedule(const AudioVoiceHandle voice) {
        return std::array{GeneratorEvent{voice, 0, 1, Parameter, 0.5F, 4}, GeneratorEvent{voice, 0, 4, Gate, 1},
                          GeneratorEvent{voice, 5, 1, Parameter, 0, 2},    GeneratorEvent{voice, 6, 4, Gate, 0},
                          GeneratorEvent{voice, 10, 1, Parameter, 0.25F},  GeneratorEvent{voice, 10, 4, Gate, 1}};
    }

    constexpr std::array NoiseQ23{1340741, 378312,  4858454, -600677,  -5256031, -4158249, 2315195,  3540718,
                                  4195458, 4650168, 3837173, -7632626, -35532,   -8310454, -4311577, 6672149};

    /** @brief Dyadic quarter-period square times ramp plus ADSR times three-frame PCM. Right is node 4's signed Q23 stream. */
    void CheckReference(const Block &block, const std::size_t offset) {
        constexpr std::array signal{0.25F, 0.0F, -0.25F,  -0.25F,  0.25F, 0.375F, 0.125F,  0.0F,
                                    0.0F,  0.0F, -0.375F, -0.125F, 0.5F,  0.0F,   -0.125F, 0.0F};
        for (std::size_t frame = offset; frame < signal.size(); ++frame) {
            CHECK(block.left[frame - offset] == signal[frame]);
            CHECK(block.right[frame - offset] == static_cast<float>(NoiseQ23[frame]) * 0x1p-23F);
        }
    }

    TEST_CASE("Canonical generator graphs match pinned stereo samples after every virtual split", "[generator][qualification]") {
        const auto reference = Compile(0);
        // Nine nodes and seven links have 63 distinct pairs of cyclic orderings.
        for (std::uint32_t order = 0; order < 63; ++order) {
            const auto split = order % 16;
            CAPTURE(order, split);
            const auto plan = Compile(order);
            REQUIRE(std::ranges::equal(reference.Bytes(), plan.Bytes()));
            auto pool = GeneratorVoicePool::Prepare(plan, Resources(), Limits(plan)).Value();
            Block block;
            MixerVoiceInput input{{Owner, 1, 1}, 1, 0, block.View()};
            const auto events = Schedule(input.voice);
            const auto first = std::ranges::lower_bound(events, split, {}, &GeneratorEvent::frame);
            const auto ready = Checked([&] {
                return pool.Start(input.voice, Seed);
            });
            REQUIRE(ready == Status::Ready);
            if (split) {
                block.Fill(7);
                input.samples.validFrames = split;
                const auto silent = Checked([&] {
                    return pool.RenderScheduled(input, 1, true, {events.begin(), first});
                });
                REQUIRE(silent == Status::Virtual);
                for (const auto *plane : input.samples.planes) {
                    REQUIRE(std::ranges::all_of(std::span(plane, split), [](float value) {
                        return value == 0;
                    }));
                    REQUIRE(plane[split] == 7);
                }
            }
            block.Fill(9);
            input.samples.validFrames = 16 - split;
            const auto audible = Checked([&] {
                return pool.RenderScheduled(input, 1, false, {first, events.end()});
            });
            REQUIRE(audible == Status::Rendered);
            CheckReference(block, split);
            if (split) {
                CHECK(block.left[16 - split] == 9);
                CHECK(block.right[16 - split] == 9);
            }
        }
    }

    TEST_CASE("Alternating virtual samples reproduce the pinned schedule across a generator restart", "[generator][qualification]") {
        const auto plan = Compile(0);
        auto pool = GeneratorVoicePool::Prepare(plan, Resources(), Limits(plan)).Value();
        Block scratch, reconstructed;
        MixerVoiceInput input{{Owner, 1, 1}, 1, 0, scratch.View()};
        input.samples.validFrames = 1;
        const auto events = Schedule(input.voice);
        // Replay complementary masks so every audible sample has a reference, including gate and ramp boundaries.
        for (unsigned pass = 0; pass < 2; ++pass) {
            REQUIRE(Checked([&] {
                return pass == 0 ? pool.Start(input.voice, Seed) : pool.Restart(input.voice);
            }) == Status::Ready);
            auto first = events.begin();
            for (unsigned frame = 0; frame < 16; ++frame) {
                CAPTURE(pass, frame);
                const auto last = std::ranges::upper_bound(first, events.end(), frame, {}, &GeneratorEvent::frame);
                const bool silent = frame % 2 == pass;
                scratch.Fill(7);
                const auto status = Checked([&] {
                    return pool.RenderScheduled(input, 1, silent, {first, last});
                });
                REQUIRE(status == (silent ? Status::Virtual : Status::Rendered));
                CHECK(scratch.left[1] == 7);
                CHECK(scratch.right[1] == 7);
                if (silent) {
                    CHECK(scratch.left[0] == 0);
                    CHECK(scratch.right[0] == 0);
                } else {
                    reconstructed.left[frame] = scratch.left[0];
                    reconstructed.right[frame] = scratch.right[0];
                }
                first = last;
            }
            REQUIRE(first == events.end());
        }
        CheckReference(reconstructed, 0);
    }

    /** @brief Resolve the two frame-zero controls to a retained batch for the exact generation and content revision. */
    ScheduledAudioCommandBatch Opening(const AudioVoiceHandle voice, const std::uint64_t revision) {
        const AudioGeneratorRequest request{voice, Key, revision, 1};
        ScheduledAudioCommandBatch batch;
        batch.target = {AudioCommandTargetKind::ExactSampleFrame, 128, 2, 1};
        batch.commandCount = 2;
        batch.commands[0] = {Scope, AudioGeneratorCommand{request, {Parameter, 0.5F, 4}, 1}};
        batch.commands[1] = {Scope, AudioGeneratorCommand{request, {Gate, 1}, 4}};
        return batch;
    }

    TEST_CASE("Detached replacement preserves the previous graph and fences controls across content and voice generations",
              "[generator][qualification]") {
        const auto oldPlan = Compile(0);
        const auto nextPlan = Compile(1, 2, 4);
        auto active = GeneratorVoicePool::Prepare(oldPlan, Resources(), Limits(oldPlan)).Value();
        Block oldBlock, nextBlock;
        const MixerVoiceInput old{{Owner, 1, 1}, 1, 0, oldBlock.View()};
        const MixerVoiceInput next{{Owner, 1, 2}, 1, 0, nextBlock.View()};
        const AudioSampleClock clock{Owner, Scope.epoch, 2, 1, 128, 48'000, {1, 1}};
        const auto events = Schedule(old.voice);
        const auto first = Opening(old.voice, 1);
        const auto begin = Checked([&] {
            const auto admitted = active.Start(old.voice, Seed);
            const auto applied = active.ApplyBatch(Scope, clock, first);
            return std::array{admitted, applied.status};
        });
        REQUIRE(begin == std::array{Status::Ready, Status::Ready});

        // An incompatible candidate fails while the admitted pool still holds the pending ramp.
        REQUIRE(GeneratorVoicePool::Prepare(nextPlan, Resources(), Limits(nextPlan)).HasError());
        auto replacement = GeneratorVoicePool::Prepare(nextPlan, Resources(4), Limits(nextPlan)).Value();
        const auto drained = Checked([&] {
            const auto rendered = active.RenderScheduled(old, 1, false, std::span{events}.subspan(2));
            return std::array{rendered, active.Retire(old.voice)};
        });
        REQUIRE(drained == std::array{Status::Rendered, Status::Ready});
        CheckReference(oldBlock, 0);

        const auto staleRevision = Opening(next.voice, 1);
        const auto staleVoice = Opening(old.voice, 2);
        const auto current = Opening(next.voice, 2);
        const auto actions = Checked([&] {
            return std::array{replacement.Start(next.voice, Seed),
                              replacement.ApplyBatch(Scope, clock, staleRevision).status,
                              replacement.ApplyBatch(Scope, clock, staleVoice).status,
                              replacement.ApplyBatch(Scope, clock, current).status,
                              replacement.ApplyBatch(Scope, clock, current).status,
                              replacement.Render(next, 1, false)};
        });
        REQUIRE(actions == std::array{Status::Ready, Status::Stale, Status::Stale, Status::Ready, Status::Stale, Status::Rendered});
        CHECK(nextBlock.left[3] == -1.0F);
        CHECK(nextBlock.right == oldBlock.right);
        const auto replay = Checked([&] {
            return std::array{replacement.Restart(next.voice), replacement.ApplyBatch(Scope, clock, current).status,
                              replacement.Render(next, 1, false)};
        });
        REQUIRE(replay == std::array{Status::Ready, Status::Stale, Status::Rendered});
        CHECK(nextBlock.right == oldBlock.right);
        CHECK(std::ranges::all_of(nextBlock.left, [](float value) {
            return value == 0;
        }));
    }

    /** @brief Locate the first accepted pool byte budget without depending on the private platform ABI of a slot. */
    std::uint64_t MinimumBytes(const CompiledSoundGenerator &plan) {
        auto limits = Limits(plan);
        REQUIRE(GeneratorVoicePool::Prepare(plan, Resources(), limits).HasValue());
        std::uint64_t rejected{};
        auto accepted = limits.maximumBytes;
        while (rejected + 1 < accepted) {
            limits.maximumBytes = std::midpoint(rejected, accepted);
            if (GeneratorVoicePool::Prepare(plan, Resources(), limits).HasValue())
                accepted = limits.maximumBytes;
            else
                rejected = limits.maximumBytes;
        }
        return accepted;
    }

    TEST_CASE("Generator pool preparation releases every partial allocation before a full retry",
              "[generator][qualification][allocation]") {
        const auto plan = Compile(0);
        const auto resources = Resources();
        const auto limits = Limits(plan);
        GeneratorBudgetRejection rejection;
        const auto prepare = [&] {
            return GeneratorVoicePool::Prepare(plan, resources, limits, &rejection);
        };
        const auto requests = [&] {
            Allocations::ScopedMeasurement measurement;
            const auto prepared = prepare();
            return prepared.HasValue() ? measurement.Snapshot().requests : 0U;
        }();
        REQUIRE(requests > 0);

        std::vector<Allocations::LiveAllocation> storage(requests);
        for (std::size_t index = 0; index < requests; ++index) {
            CAPTURE(index);
            rejection.dimension = GeneratorBudget::PoolBytes;
            bool failed{};
            Allocations::LiveMeasurement after;
            {
                Allocations::ScopedLiveMeasurement live(storage);
                {
                    Allocations::ScopedFailure failure(index);
                    const auto result = prepare();
                    failed = result.HasError() && result.ErrorValue().code.Value() == AudioErrors::MemoryAllocationFailed.code.Value();
                }
                after = live.Snapshot();
            }
            REQUIRE(failed);
            CHECK(rejection.dimension == GeneratorBudget::None);
            CHECK_FALSE(after.incomplete);
            CHECK(after.liveBytes == 0);
        }

        auto retry = [&] {
            Allocations::ScopedFailure failure(requests);
            return prepare();
        }();
        REQUIRE(retry.HasValue());
        auto pool = std::move(retry).Value();
        Block one, two;
        const MixerVoiceInput a{{Owner, 1, 1}, 1, 0, one.View()};
        const MixerVoiceInput b{{Owner, 2, 1}, 1, 0, two.View()};
        const auto actions = Checked([&] {
            return std::array{pool.Start(a.voice, Seed), pool.Start(b.voice, Seed), pool.Render(a, 1, false),
                              pool.Render(b, 1, true),   pool.Retire(a.voice),      pool.Retire(b.voice)};
        });
        CHECK(actions == std::array{Status::Ready, Status::Ready, Status::Rendered, Status::Virtual, Status::Ready, Status::Ready});
    }

    TEST_CASE("Full pool charges shared PCM once and advances distinct seeds at exact operation and byte ceilings",
              "[generator][qualification]") {
        const auto plan = Compile(0);
        auto limits = Limits(plan);
        limits.maximumBytes = MinimumBytes(plan);
        --limits.maximumBlockOperations;
        REQUIRE(GeneratorVoicePool::Prepare(plan, Resources(), limits).HasError());
        ++limits.maximumBlockOperations;
        const auto longer = Compile(0, 2, 4);
        limits.maximumBytes += sizeof(float) - 1;
        REQUIRE(GeneratorVoicePool::Prepare(longer, Resources(4), limits).HasError());
        ++limits.maximumBytes;
        auto pool = GeneratorVoicePool::Prepare(longer, Resources(4), limits).Value();

        Block one, two;
        const MixerVoiceInput a{{Owner, 1, 1}, 1, 0, one.View()};
        const MixerVoiceInput b{{Owner, 2, 1}, 1, 0, two.View()};
        const auto fullA = Schedule(a.voice);
        const auto fullB = Schedule(b.voice);
        const auto actions = Checked([&] {
            return std::array{pool.Start(a.voice, Seed), pool.Start(b.voice, Seed ^ (1ULL << 63)), pool.RenderScheduled(a, 1, false, fullA),
                              pool.RenderScheduled(b, 1, false, fullB)};
        });
        REQUIRE(actions == std::array{Status::Ready, Status::Ready, Status::Rendered, Status::Rendered});
        CHECK(one.left == two.left);
        CHECK(one.right != two.right);
        const auto reference = two.right;
        const auto replay = Checked([&] {
            return std::array{pool.Restart(b.voice), pool.RenderScheduled(b, 1, false, fullB)};
        });
        REQUIRE(replay == std::array{Status::Ready, Status::Rendered});
        CHECK(two.right == reference);
    }

    TEST_CASE("Invalid generator dispatch identity cannot open a gate or consume its request", "[generator][qualification]") {
        const auto plan = Compile(0);
        auto pool = GeneratorVoicePool::Prepare(plan, Resources(), Limits(plan)).Value();
        Block block;
        const MixerVoiceInput input{{Owner, 1, 1}, 1, 0, block.View()};
        REQUIRE(pool.Start(input.voice, Seed) == Status::Ready);
        auto scope = Scope;
        AudioSampleClock clock{Owner, Scope.epoch, 2, 1, 128, 48'000, {1, 1}};
        SECTION("Foreign runtime") {
            clock.owner = IdOf<AudioRuntimeId>(18);
            scope = {clock.owner, Scope.epoch, {clock.owner, 1, 1}};
        }
        SECTION("Missing clock domain") {
            clock.observedAt.clockDomain = 0;
        }
        auto batch = Opening(input.voice, 1);
        for (auto &item : std::span{batch.commands}.first(batch.commandCount))
            item.scope = scope;
        CHECK(Checked([&] {
            return pool.ApplyBatch(scope, clock, batch).status;
        }) == Status::InvalidBlock);
        REQUIRE(pool.Render(input, 1, false) == Status::Rendered);
        CHECK(std::ranges::all_of(block.left, [](float value) {
            return value == 0;
        }));

        const AudioSampleClock local{Owner, Scope.epoch, 2, 1, 144, 48'000, {1, 0}};
        batch = Opening(input.voice, 1);
        batch.target.sampleFrame = local.sampleFrame;
        CHECK(Checked([&] {
            return pool.ApplyBatch(Scope, local, batch).status;
        }) == Status::Ready);
    }

    TEST_CASE("A shared noise node advances once per sample across both sum inputs and a direct output", "[generator][qualification]") {
        const auto noise = NodeId(4);
        const auto sum = NodeId(1);
        std::array nodes{GeneratorNode{noise, GeneratorWhiteNoise{}}, GeneratorNode{sum, GeneratorSum{}}};
        std::array links{GeneratorLink{IdOf<GeneratorLinkId>(1), noise, sum, 0}, GeneratorLink{IdOf<GeneratorLinkId>(2), noise, sum, 1}};
        const std::array outputs{sum, noise};
        const auto compile = [&] {
            return CompiledSoundGenerator::Compile({GeneratorAssetId::Create(Key).Value(), 1, 1, nodes, links, outputs},
                                                   {1, AudioSpeakerPreset::Stereo, 48'000, 16});
        };
        const auto plan = compile().Value();
        std::ranges::reverse(nodes);
        std::ranges::reverse(links);
        const auto reordered = compile().Value();
        REQUIRE(std::ranges::equal(plan.Bytes(), reordered.Bytes()));

        auto pool = GeneratorVoicePool::Prepare(reordered, {}, Limits(reordered)).Value();
        Block block;
        MixerVoiceInput input{{Owner, 1, 1}, 1, 0, block.View()};
        REQUIRE(Checked([&] {
            return pool.Start(input.voice, Seed);
        }) == Status::Ready);
        constexpr unsigned Prefix = 5;
        input.samples.validFrames = Prefix;
        REQUIRE(Checked([&] {
            return pool.Render(input, 1, true);
        }) == Status::Virtual);
        // Reject competing writers on either pin while the live producer retains its virtual cursor.
        for (std::uint8_t pin = 0; pin < 2; ++pin) {
            links[0].input = pin;
            links[1].input = pin;
            REQUIRE(compile().HasError());
        }

        const auto checkOutput = [&](unsigned offset) {
            input.samples.validFrames = 16 - offset;
            REQUIRE(Checked([&] {
                return pool.Render(input, 1, false);
            }) == Status::Rendered);
            for (std::size_t i = 0; i < input.samples.validFrames; ++i) {
                const auto expected = static_cast<float>(NoiseQ23[offset + i]) * 0x1p-23F;
                CHECK(block.right[i] == expected);
                CHECK(block.left[i] == 2 * expected);
            }
        };
        checkOutput(Prefix);
        REQUIRE(Checked([&] {
            return pool.Restart(input.voice);
        }) == Status::Ready);
        checkOutput(0);
    }

    /** @brief Stereo output exposes both the scaled signal and its unmodified PCM source. */
    GeneratorVoicePool ScalePool() {
        const std::array pcm{0.25F, -0.5F, 2.0F, -0.25F};
        const std::array resources{GeneratorResource{Clip, {4}, 48'000, pcm}};
        const std::array nodes{GeneratorNode{NodeId(1), GeneratorParameter{Parameter, 0, std::numeric_limits<float>::max(), 1}},
                               GeneratorNode{NodeId(2), GeneratorSample{Clip, {4}, 4, true}}, GeneratorNode{NodeId(3), GeneratorScale{}}};
        const std::array links{GeneratorLink{IdOf<GeneratorLinkId>(1), NodeId(2), NodeId(3), 0},
                               GeneratorLink{IdOf<GeneratorLinkId>(2), NodeId(1), NodeId(3), 1}};
        const std::array outputs{NodeId(3), NodeId(2)};
        const auto plan = CompiledSoundGenerator::Compile({GeneratorAssetId::Create(Key).Value(), 1, 1, nodes, links, outputs},
                                                          {1, AudioSpeakerPreset::Stereo, 48'000, 16})
                              .Value();
        return GeneratorVoicePool::Prepare(plan, resources, Limits(plan)).Value();
    }

    TEST_CASE("An overflowing generator cell retires only its voice even under virtualization", "[generator][qualification]") {
        for (const bool silent : {false, true}) {
            CAPTURE(silent);
            auto pool = ScalePool();
            Block block, sibling;
            block.Fill(9);
            MixerVoiceInput input{{Owner, 1, 1}, 1, 0, block.View(4)};
            const MixerVoiceInput healthy{{Owner, 2, 1}, 1, 0, sibling.View(1)};
            REQUIRE(pool.Start(input.voice, Seed) == Status::Ready);
            REQUIRE(pool.Start(healthy.voice, Seed) == Status::Ready);
            REQUIRE(pool.Render(healthy, 1, false) == Status::Rendered);
            REQUIRE(sibling.left[0] == 0.25F);

            // Frame two overflows inside the scale instruction, before output gain or virtual muting.
            const std::array events{GeneratorEvent{input.voice, 2, 0, Parameter, std::numeric_limits<float>::max(), 0}};
            REQUIRE(Checked([&] {
                return pool.RenderScheduled(input, silent ? 0.0F : 1.0F, silent, events);
            }) == Status::Fault);
            for (std::size_t frame = 0; frame < block.left.size(); ++frame) {
                const float expected = frame < input.samples.validFrames ? 0.0F : 9.0F;
                CHECK(block.left[frame] == expected);
                CHECK(block.right[frame] == expected);
            }
            REQUIRE(pool.Restart(input.voice) == Status::Stale);
            REQUIRE(pool.Start(input.voice, Seed) == Status::Stale);
            REQUIRE(pool.Render(healthy, 1, false) == Status::Rendered);
            CHECK(sibling.left[0] == -0.5F);
            CHECK(sibling.right[0] == -0.5F);

            ++input.voice.generation;
            REQUIRE(pool.Start(input.voice, Seed) == Status::Ready);
            REQUIRE(pool.Render(input, 1, false) == Status::Rendered);
            CHECK(block.left[0] == 0.25F);
            CHECK(block.left[2] == 2.0F);
        }
    }
}  // namespace
