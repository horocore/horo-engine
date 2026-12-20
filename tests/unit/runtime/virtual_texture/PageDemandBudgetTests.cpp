#include "AllocationProbe.h"
#include "Horo/VirtualTexture/PageFeedback.h"
#include "Horo/VirtualTexture/PagePriority.h"
#include "PageProviderFixture.h"

namespace Horo::VirtualTexture {
    namespace {
        /** @brief Exercise bounded coalescing, truncation and fallback without admission or dynamic scratch. */
        bool RunPressureFrame(const PageProvider &provider, const PendingPageRead &pending, std::uint64_t frame) {
            const PageDemandSource source{provider.Identity(), 3, 5, 7, 9, frame, 11};
            std::array<PageObservation, 96> samples{};
            for (std::size_t index = 0; index < samples.size(); ++index) {
                const auto x = static_cast<std::uint32_t>((frame + index) % 3);
                samples[index] = {{0, x, 0}, x + 1, 200};
            }
            const PageDemandLimits limits{96, 2, 17, 4096, false};
            std::array<PageDemandCandidate, 96> workspace{};
            auto observed = AggregatePageDemand(provider, source, {source, PageDemandCompleteness::Complete, samples}, limits, workspace);
            if (observed.HasError() || observed.Value().omittedCandidates != 1)
                return false;
            const std::array<PageObservation, 1> hint{{{pending.scope.request.page, 1, 80}}};
            std::array<PageDemandCandidate, 1> hintWorkspace{};
            auto hints = AggregatePageDemand(provider, source, {source, PageDemandCompleteness::Complete, hint}, limits, hintWorkspace);
            if (hints.HasError())
                return false;
            auto selection = SelectPageFeedback(provider, source, observed.Value(), hints.Value(), frame, {0, 1, 1, false});
            if (selection.HasError() || selection.Value().action != FeedbackAction::Hints || selection.Value().candidates.size() != 1)
                return false;
            const auto score = ScorePageDemand(provider, source, hints.Value(), 0, pending, frame, 0, {1, 0, 0, 40, 0});
            return score.HasValue() && score.Value().priority == 40 && score.Value().mayPrefetch;
        }
    }  // namespace

    TEST_CASE("Repeated CPU feedback pressure uses only caller scratch and no page slots", "[vtx][demand][pressure]") {
        Tests::ProviderFixture fixture;
        const auto provider = fixture.Create();
        const PendingPageRead pending{{fixture.request, 3, 5, 7, 9}, {1, {}}, false, 0, 0};
        std::uint64_t frame{};
        Horo::Tests::AllocationProbe::Measurement allocations;
        {
            Horo::Tests::AllocationProbe::ScopedMeasurement probe;
            for (; frame < 256; ++frame) {
                if (!RunPressureFrame(*provider, pending, frame))
                    break;
            }
            allocations = probe.Snapshot();
        }
        CHECK(frame == 256);
        CHECK(allocations.requests == 0);
        const auto pressure = provider->ReadPressure();
        REQUIRE(pressure);
        CHECK(pressure->outstanding == 0);
        CHECK(provider->BeginRead(fixture.request).HasValue());
    }
}  // namespace Horo::VirtualTexture
