#include "Horo/Foundation/JobSystem.h"
#include "Horo/VirtualTexture/PageFeedback.h"
#include "Horo/VirtualTexture/PagePriority.h"
#include "PageProviderFixture.h"

#include <algorithm>
#include <array>
#include <catch2/generators/catch_generators.hpp>

namespace Horo::VirtualTexture {
    namespace {
        /** @brief Synthetic observations exercise CPU admission only. No renderer readback timing is inferred. */
        struct FeedbackReplay final {
            Tests::ProviderFixture texture;
            std::shared_ptr<PageProvider> provider = texture.Create();
            JobSystem jobs{{.workerCount = 0, .maxQueuedJobs = 1}};
            PageDemandSource source{provider->Identity(), 3, 5, 7, 9, 10, 11};
            PageDemandLimits limits{3, 2, texture.request.operation, texture.request.maximumResultBytes};
            std::array<PageDemandCandidate, 3> observedStorage{};
            std::array<PageDemandCandidate, 2> hintStorage{};

            void CheckIdle() const {
                CHECK(provider->ReadPressure()->outstanding == 0);
                CHECK(jobs.AdmissionSnapshot().queued[2] == 0);
            }

            /** @brief Score only the selected prefix, preserving the frame and identity of its own source. */
            void QualifyRead(const PageDemandBatch &batch, const FeedbackDecision &decision, std::uint64_t frame, PageCoordinate expected,
                             std::byte firstPixel) {
                std::array<PendingPageRead, 2> entries{};
                REQUIRE(decision.candidates.size() <= entries.size());
                auto pending = std::span{entries}.first(decision.candidates.size());
                for (std::size_t i = 0; i < pending.size(); ++i) {
                    auto request = texture.request;
                    request.page = decision.candidates[i].page;
                    request.operation += i;
                    pending[i] = {{request, source.descriptorGeneration, source.deviceGeneration, 1, 1}, {i + 1, {}}, false, 0, frame};
                    const auto score = ScorePageDemand(*provider, batch.source, batch, i, pending[i], frame, 0, {.maximumAge = 2});
                    REQUIRE(score.HasValue());
                    pending[i].priority = score.Value().priority;
                }
                CheckIdle();
                PageReadAllowance allowance{3, 5, 1, 1, 2, 1, 4095, frame, 1};
                const auto denied = DispatchPageRead(*provider, jobs, allowance, pending);
                REQUIRE(denied.HasError());
                CHECK(denied.ErrorValue().code.Value() == ImportErrors::Capacity.code.Value());
                CheckIdle();

                allowance.decodedBytes = 4096;
                auto dispatch = DispatchPageRead(*provider, jobs, allowance, pending).Value();
                REQUIRE(dispatch);
                REQUIRE(dispatch->index < pending.size());
                const auto &selected = pending[dispatch->index];
                REQUIRE(selected.scope.request.page == expected);
                CHECK(jobs.AdmissionSnapshot().queued[2] == 1);
                CHECK(provider->ReadPressure()->outstanding == 1);
                const auto retirement = dispatch->group->Retirement().value();
                CHECK_FALSE(dispatch->group->Poll(*provider, selected.scope).Value());
                jobs.Shutdown(ShutdownPolicy::Drain);
                CHECK_FALSE(retirement.IsRetired());
                const auto page = dispatch->group->Poll(*provider, selected.scope).Value();
                REQUIRE(page);
                CHECK(retirement.IsRetired());
                CheckIdle();
                const auto bytes = page->Borrow(*provider, selected.scope, selected.consumer).Value();
                REQUIRE(bytes.size() == allowance.decodedBytes);
                CHECK(bytes.front() == firstPixel);
                const auto replacement = texture.Create();
                CHECK(page->Borrow(*replacement, selected.scope, selected.consumer).HasError());
                provider->Shutdown();
                CHECK(page->Borrow(*provider, selected.scope, selected.consumer).HasError());
            }
        };
    }  // namespace

    TEST_CASE("CPU feedback replay ranks duplicate observations and bounds fallback before admission", "[vtx][feedback][qualification]") {
        FeedbackReplay replay;
        std::array<PageObservation, 3> samples{{{{0, 2, 0}, 2, 1}, {{0, 1, 0}, 3, 90}, {{0, 2, 0}, 2, 255}}};
        if (GENERATE(false, true))
            std::ranges::reverse(samples);
        PageObservations input{replay.source, PageDemandCompleteness::Complete, samples};
        std::uint64_t frame = 12;
        FeedbackAction expected = FeedbackAction::Hints;
        SECTION("exact age and capacity") {
            expected = FeedbackAction::Observed;
        }
        SECTION("one frame late") {
            ++frame;
        }
        SECTION("one locally omitted page") {
            replay.limits.maximumCandidates = 1;
        }
        SECTION("source overflow") {
            input.completeness = PageDemandCompleteness::Overflowed;
        }
        SECTION("missing observation") {
            input = {replay.source, PageDemandCompleteness::Skipped, {}};
        }
        const auto observed = AggregatePageDemand(*replay.provider, replay.source, input, replay.limits, replay.observedStorage).Value();
        auto current = replay.source;
        current.sourceFrame = frame;
        // The second hint would win on priority if the fallback cap were ignored.
        const std::array<PageObservation, 2> hints{{{{0, 0, 0}, 1, 10}, {{0, 1, 0}, 8, 255}}};
        replay.limits.maximumCandidates = 2;
        const auto fallback = AggregatePageDemand(*replay.provider, current, {current, PageDemandCompleteness::Complete, hints},
                                                  replay.limits, replay.hintStorage)
                                  .Value();
        const auto select = [&](bool required) {
            return SelectPageFeedback(*replay.provider, replay.source, observed, fallback, frame, {2, 1, 2, required}).Value();
        };
        const auto decision = select(false);
        REQUIRE(decision.action == expected);
        if (expected == FeedbackAction::Observed) {
            REQUIRE(decision.candidates.size() == 2);
            CHECK(decision.candidates.back().frequency == 4);
            CHECK(decision.candidates.back().coverage == 255);
            replay.QualifyRead(observed, decision, frame, {0, 2, 0}, std::byte{127});
        } else {
            const auto required = select(true);
            CHECK(required.action == FeedbackAction::Suspend);
            CHECK(required.candidates.empty());
            REQUIRE(decision.candidates.size() == 1);
            CHECK(decision.droppedHints == 1);
            replay.QualifyRead(fallback, decision, frame, {0, 0, 0}, std::byte{0});
        }
    }
}  // namespace Horo::VirtualTexture
