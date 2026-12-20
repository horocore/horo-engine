#include "Horo/VirtualTexture/PageFeedback.h"
#include "Horo/VirtualTexture/PageHints.h"
#include "PageProviderFixture.h"

namespace Horo::VirtualTexture {
    namespace {
        struct HintFixture final {
            Tests::ProviderFixture texture;
            std::shared_ptr<PageProvider> provider = texture.Create();
            PageDemandSource source{provider->Identity(), 3, 5, 7, 9, 10, 11};
            std::array<PageHintOwner, 5> owners{{
                {PageHintKind::Camera, 1, 2, 3, 10, 11},
                {PageHintKind::Lod, 1, 3, 4, 8, 10},
                {PageHintKind::PredictedPath, 2, 5, 6, 9, 11},
                {PageHintKind::WorldStreaming, 3, 7, 8, 10, 10},
                {PageHintKind::Producer, 4, 9, 10, 10, 12},
            }};
            PageHintScope scope{source, 23, owners};
            std::array<PageObservation, 6> observations{{
                {{0, 0, 0}, 2, 50},
                {{0, 1, 0}, 1, 30},
                {{0, 0, 0}, 3, 90},
                {{0, 2, 0}, 1, 10},
                {{0, 1, 0}, 1, 20},
                {{0, 2, 0}, 2, 60},
            }};
            std::array<PageHints, 5> hints{};
            PageDemandLimits limits{6, 3, 17, 4096};
            std::array<PageObservation, 6> samples{};
            std::array<PageDemandCandidate, 6> workspace{};

            HintFixture() {
                for (std::size_t i = 0; i < hints.size(); ++i)
                    hints[i] = {source, scope.originGeneration, owners[i], std::span{observations}.subspan(i, 1)};
                hints.back().samples = std::span{observations}.last(2);
            }

            auto Aggregate() {
                return AggregatePageHints(*provider, scope, hints, limits, samples, workspace);
            }

            void Reject(const ErrorCodeDescriptor &error) {
                const auto result = Aggregate();
                REQUIRE(result.HasError());
                CHECK(result.ErrorValue().code.Value() == error.code.Value());
            }
        };
    }  // namespace

    TEST_CASE("Current page hints retain owner provenance and never replace required feedback", "[vtx][hints]") {
        HintFixture f;
        const auto batch = f.Aggregate();
        REQUIRE(batch.HasValue());
        const auto &hints = batch.Value();
        CHECK(hints.originGeneration == f.scope.originGeneration);
        CHECK(hints.owners.data() == f.owners.data());
        CHECK(hints.owners.size() == f.owners.size());
        CHECK(hints.demand.source == f.source);
        REQUIRE(hints.demand.candidates.size() == 3);
        CHECK((hints.demand.candidates[0] == PageDemandCandidate{{0, 0, 0}, 5, 90}));
        CHECK((hints.demand.candidates[1] == PageDemandCandidate{{0, 1, 0}, 2, 30}));
        CHECK((hints.demand.candidates[2] == PageDemandCandidate{{0, 2, 0}, 3, 60}));

        auto earlier = f.source;
        earlier.sourceFrame -= 2;
        std::array<PageDemandCandidate, 1> scratch{};
        const PageObservations feedback{earlier, PageDemandCompleteness::Complete, std::span{f.observations}.last(1)};
        const auto observed = AggregatePageDemand(*f.provider, earlier, feedback, f.limits, scratch);
        REQUIRE(observed.HasValue());
        const auto select = [&](FeedbackPolicy policy) {
            return SelectPageFeedback(*f.provider, earlier, observed.Value(), hints.demand, f.source.sourceFrame, policy);
        };
        const auto late = select({1, 2, 1, false});
        REQUIRE(late.HasValue());
        CHECK(late.Value().action == FeedbackAction::Hints);
        CHECK(late.Value().candidates.data() == hints.demand.candidates.data());
        CHECK(late.Value().droppedHints == 1);
        const auto required = select({1, 2, 1, true});
        REQUIRE(required.HasValue());
        CHECK(required.Value().action == FeedbackAction::Suspend);
        CHECK(required.Value().candidates.empty());
        const auto timely = select({2, 2, 1, false});
        REQUIRE(timely.HasValue());
        CHECK(timely.Value().action == FeedbackAction::Observed);
        CHECK(timely.Value().candidates.data() == scratch.data());
        CHECK(f.provider->ReadPressure()->outstanding == 0);
    }

    TEST_CASE("Page hints reject a stale projection before copying any owner's samples", "[vtx][hints]") {
        HintFixture f;
        auto &last = f.hints.back();
        SECTION("origin rebase") {
            ++last.originGeneration;
        }
        SECTION("producer generation") {
            ++last.owner.generation;
        }
        SECTION("producer revision") {
            ++last.owner.revision;
        }
        SECTION("view discontinuity") {
            ++last.source.viewGeneration;
        }
        SECTION("source revision") {
            ++last.source.revision;
        }
        SECTION("different projected frame") {
            --last.source.sourceFrame;
        }
        SECTION("before window") {
            f.owners.back().validFrom = last.owner.validFrom = 11;
        }
        SECTION("after window") {
            f.owners.back().validFrom = last.owner.validFrom = 8;
            f.owners.back().validThrough = last.owner.validThrough = 9;
        }
        f.Reject(ImportErrors::Stale);
        CHECK(f.samples.front().coverage == 0);
        CHECK(f.workspace.front().frequency == 0);
        CHECK(f.provider->ReadPressure()->outstanding == 0);
    }

    TEST_CASE("Hint projections share a bounded budget and the provider's page inventory", "[vtx][hints]") {
        HintFixture f;
        SECTION("total samples exceed the reservation by one") {
            --f.limits.maximumSamples;
            f.Reject(ImportErrors::Capacity);
        }
        SECTION("duplicate owner") {
            f.hints.back().owner = f.owners.back() = f.owners[3];
            f.Reject(ImportErrors::InvalidSource);
        }
        SECTION("unsupported authority") {
            f.hints.back().owner.kind = static_cast<PageHintKind>(99);
            f.Reject(ImportErrors::Unsupported);
        }
        SECTION("last page is missing") {
            f.observations.back().page.x = 3;
            f.Reject(PageReadErrors::Missing);
        }
        SECTION("candidate overflow") {
            --f.limits.maximumCandidates;
            const auto limited = f.Aggregate();
            REQUIRE(limited.HasValue());
            CHECK(limited.Value().demand.omittedCandidates == 1);
            REQUIRE(limited.Value().demand.candidates.size() == 2);
            CHECK(limited.Value().demand.candidates.back().page.x == 2);
        }
        SECTION("same bytes opened again") {
            f.provider = f.texture.Create();
            f.Reject(ImportErrors::Stale);
        }
        SECTION("closed provider") {
            f.provider->Shutdown();
            f.Reject(PageReadErrors::Closed);
        }
    }
}  // namespace Horo::VirtualTexture
