#include "Horo/VirtualTexture/PageFeedback.h"
#include "PageProviderFixture.h"

#include <limits>

namespace Horo::VirtualTexture {
    namespace {
        struct FeedbackFixture final {
            Tests::ProviderFixture texture;
            std::shared_ptr<PageProvider> provider = texture.Create();
            PageDemandSource source{provider->Identity(), 3, 5, 7, 9, 10, 11};
            std::array<PageDemandCandidate, 2> pages{{{{0, 0, 0}, 2, 50}, {{0, 1, 0}, 1, 30}}};
            PageDemandBatch observed{source, PageDemandCompleteness::Complete, pages, 0};
            PageDemandBatch hints{source, PageDemandCompleteness::Complete, pages, 0};
            FeedbackPolicy policy{2, 1, 2, false};

            auto Select(std::uint64_t frame, const std::optional<FeedbackHistory> &previous = {}) const {
                return SelectPageFeedback(*provider, source, observed, hints, frame, policy, previous);
            }
        };
    }  // namespace

    TEST_CASE("Delayed feedback uses bounded current hints only beyond the age limit", "[virtual-texture][demand]") {
        FeedbackFixture f;
        f.hints.source.sourceFrame = 12;
        auto exact = f.Select(12);
        REQUIRE(exact.HasValue());
        CHECK(exact.Value().action == FeedbackAction::Observed);
        CHECK(exact.Value().candidates.size() == 2);
        REQUIRE(f.Select(13).HasError());
        ++f.hints.source.sourceFrame;
        auto late = f.Select(13);
        REQUIRE(late.HasValue());
        CHECK(late.Value().late);
        CHECK(late.Value().action == FeedbackAction::Hints);
        CHECK(late.Value().droppedHints == 1);
        REQUIRE(late.Value().candidates.size() == 1);
        CHECK(late.Value().candidates.front() == f.pages.front());
        f.policy.required = true;
        auto required = f.Select(13);
        REQUIRE(required.HasValue());
        CHECK(required.Value().action == FeedbackAction::Suspend);
        CHECK(required.Value().candidates.empty());
    }

    TEST_CASE("Overflow, failed readback and recovery retain distinct bounded diagnostics", "[virtual-texture][demand]") {
        FeedbackFixture f;
        f.hints.source.sourceFrame = 12;
        f.observed.omittedCandidates = 1;
        const auto first = f.Select(12);
        REQUIRE(first.HasValue());
        const auto prior = first.Value().history;
        CHECK(prior.overflows == 1);
        CHECK_FALSE(first.Value().starved);
        CHECK(f.Select(12, prior).HasError());
        ++f.source.sourceFrame;
        f.observed = {f.source, PageDemandCompleteness::Overflowed, f.pages, 0};
        const auto second = f.Select(12, prior);
        REQUIRE(second.HasValue());
        CHECK(second.Value().history.overflows == 2);
        CHECK(second.Value().starved);
        ++f.source.sourceFrame;
        f.observed = {f.source, PageDemandCompleteness::ReadbackFailed, {}, 0};
        auto history = second.Value().history;
        history.gaps = std::numeric_limits<std::uint32_t>::max();
        const auto failed = f.Select(12, history);
        REQUIRE(failed.HasValue());
        CHECK(failed.Value().history.gaps == history.gaps);
        CHECK(failed.Value().history.failures == 1);
        CHECK(failed.Value().history.overflows == 0);
        ++f.source.sourceFrame;
        f.hints.source = f.source;
        f.observed = {f.source, PageDemandCompleteness::Complete, {}, 0};
        const auto recovered = f.Select(13, failed.Value().history);
        REQUIRE(recovered.HasValue());
        CHECK(recovered.Value().history.failures == 0);
        CHECK(recovered.Value().history.gaps == 0);
        CHECK(recovered.Value().candidates.empty());
        CHECK(recovered.Value().action == FeedbackAction::Observed);
    }

    TEST_CASE("Feedback fallback rejects stale identities and shutdown before returning hints", "[virtual-texture][demand]") {
        FeedbackFixture f;
        f.observed = {f.source, PageDemandCompleteness::Skipped, {}, 0};
        SECTION("view replacement") {
            ++f.hints.source.viewGeneration;
        }
        SECTION("foreign revision") {
            ++f.observed.source.revision;
        }
        SECTION("reopened generation") {
            f.provider = f.texture.Create();
        }
        SECTION("shutdown") {
            f.provider->Shutdown();
        }
        SECTION("unsupported threshold") {
            f.policy.starvationThreshold = 0;
        }
        CHECK(f.Select(10).HasError());
    }
}  // namespace Horo::VirtualTexture
