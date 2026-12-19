#include "Horo/Runtime/Render/RenderGraphExecutionErrors.h"
#include "unit/runtime/vfx/VfxRenderTestSupport.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <optional>

namespace {
    using namespace Horo::Render;
    using namespace Test::VfxRender;
    constexpr std::size_t StorageBytes = 64U * 1024U * 1024U;
    constexpr std::size_t Warmup = 4;
    constexpr std::size_t Samples = 64;

    struct Profile final {
        std::uint32_t keys;
        std::uint64_t targetNanoseconds;
    };

    /** @brief Measure all CPU scheduling work separately from the production sort deadline.
     * Each traversal starts with a fresh graph. Keep missing or late orders out of the accepted timing distribution. */
    std::optional<std::uint64_t> Schedule(RenderFrontend &frontend, const RenderWorldSnapshot &snapshot, Profile profile,
                                          std::optional<std::uint64_t> deadline) {
        auto builder = Builder();
        auto request = Request(frontend, builder);
        request.maximumInstances = profile.keys;
        request.maximumSortInstances = profile.keys;
        request.remainingDrawCalls = static_cast<std::uint32_t>(profile.keys / MaximumVfxDrawInstances);
        request.sortBudgetNanoseconds = deadline;
        const auto start = std::chrono::steady_clock::now();
        const auto result = frontend.ScheduleVfx(builder, snapshot, request);
        const auto elapsed = std::chrono::steady_clock::now() - start;
        if (result.HasError()) {
            REQUIRE(deadline);
            REQUIRE(result.FailureDescriptor() == &RenderGraphExecutionErrors::VfxSortBudgetExceeded);
            REQUIRE(result.SortBudgetBatch() == snapshot.Batches().front().id);
            const auto evidence = result.SortBudgetEvidence();
            REQUIRE(evidence);
            REQUIRE(evidence->limit == VfxSortLimit::CpuTime);
            REQUIRE(evidence->keys == profile.keys);
            REQUIRE(evidence->deadlineNanoseconds == deadline);
            REQUIRE(evidence->elapsedNanoseconds);
            REQUIRE(*evidence->elapsedNanoseconds >= *deadline);
            return std::nullopt;
        }
        REQUIRE(result.Value().sortedInstances == profile.keys);
        const auto &work = std::get<RenderGraphVfx>(result.Value().Workloads().front().workload);
        REQUIRE(work.order->instances.size() == profile.keys);
        REQUIRE(std::ranges::is_sorted(work.order->instances, {}, &VfxDrawReference::depthKey));
        return std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();
    }

    /** @brief Uncapped samples include every scheduled view. An independent capped run counts real per-view refusals. */
    void Measure(const RenderWorldSnapshot &snapshot, Profile profile) {
        auto frontend = Frontend();
        REQUIRE(frontend->PrepareVfxScheduling({profile.keys, 1, StorageBytes}).HasValue());
        for (std::size_t index = 0; index < Warmup; ++index)
            REQUIRE(Schedule(*frontend, snapshot, profile, std::nullopt));
        std::array<std::uint64_t, Samples> timings{};
        for (auto &sample : timings)
            sample = Schedule(*frontend, snapshot, profile, std::nullopt).value();
        std::size_t denied{};
        for (std::size_t index = 0; index < Samples; ++index)
            if (!Schedule(*frontend, snapshot, profile, profile.targetNanoseconds))
                ++denied;
        std::ranges::sort(timings);
        std::cout << "keys=" << profile.keys << " samples=" << Samples << " schedule_p50_ns=" << timings[Samples / 2 - 1]
                  << " schedule_p95_ns=" << timings[(95 * Samples + 99) / 100 - 1] << " sort_target_ns=" << profile.targetNanoseconds
                  << " sort_denials=" << denied << '\n';
    }

    TEST_CASE("Measure one frozen translucent view at the ADR 125 CPU ceilings", "[vfx][benchmark]") {
        constexpr std::array profiles{Profile{8192, 250000}, Profile{16384, 350000}, Profile{32768, 500000}};
        for (const auto profile : profiles) {
            CAPTURE(profile.keys);
            auto binding = Binding(0, VfxParticlePass::Translucent);
            binding.particles.capacity = profile.keys;
            const auto draws = static_cast<std::uint32_t>(profile.keys / MaximumVfxDrawInstances);
            auto world = World(std::array{binding}, {1, profile.keys, draws, 2, StorageBytes});
            Populate(*world, binding, profile.keys);
            {
                auto particles = world->Particles(binding.effect, binding.emitter).Value()->View().Value();
                for (std::uint32_t i = 0; i < profile.keys; ++i)
                    particles.positionZ[i] = -static_cast<float>(1 + ((i * 2654435761U) % profile.keys));
            }
            const auto extracted = world->Extract(1, {}, 1);
            REQUIRE(extracted.report.status == Horo::Vfx::VfxExtractionStatus::Complete);
            Measure(extracted.snapshot, profile);
        }
    }
}  // namespace
