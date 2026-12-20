#include "Horo/VirtualTexture/PagePriority.h"
#include "PageProviderFixture.h"

#include <limits>

namespace Horo::VirtualTexture {
    namespace {
        struct PriorityFixture final {
            Tests::ProviderFixture texture;
            std::shared_ptr<PageProvider> provider = texture.Create();
            PageDemandSource source{provider->Identity(), 3, 5, 7, 9, 10, 11};
            PendingPageRead pending{{texture.request, 3, 5, 1, 2}, {7, {}}, false, 60, 9};
            PagePriorityPolicy policy{1, 2, 1, 60, 3};
            PageDemandCandidate candidate{texture.request.page, 8, 100};
            PageDemandBatch batch{source, PageDemandCompleteness::Complete, {&candidate, 1}, 0};

            auto Evaluate(std::uint64_t frame = 13, std::size_t index = 0) const {
                return ScorePageDemand(*provider, source, batch, index, pending, frame, 32, policy);
            }
        };
    }  // namespace

    TEST_CASE("Observed page priority explains integer weighting, hysteresis and optional prefetch", "[virtual-texture][demand]") {
        PriorityFixture f;
        const auto scored = f.Evaluate();
        REQUIRE(scored.HasValue());
        const auto &score = scored.Value();
        CHECK(score.coveragePoints == 50);
        CHECK(score.frequencyPoints == 3);
        CHECK(score.mipPoints == 0);
        CHECK(score.motionPoints == 4);
        CHECK(score.retained);
        CHECK(score.priority == 60);
        CHECK(score.mayPrefetch);
        f.policy.hysteresis = 0;
        const auto changed = f.Evaluate();
        REQUIRE(changed.HasValue());
        CHECK(changed.Value().priority == 59);
        CHECK_FALSE(changed.Value().mayPrefetch);
        f.pending.scope.request.page = f.candidate.page = {1, 0, 0};
        const auto coarse = f.Evaluate();
        REQUIRE(coarse.HasValue());
        CHECK(coarse.Value().priority == 60);
        CHECK(f.pending.priority == 60);
        f.pending.required = true;
        f.candidate.frequency = std::numeric_limits<std::uint64_t>::max();
        f.policy.bias = 255;
        const auto high = f.Evaluate();
        REQUIRE(high.HasValue());
        CHECK(high.Value().frequencyPoints == 63);
        CHECK(high.Value().priority == 255);
        CHECK_FALSE(high.Value().mayPrefetch);
        f.policy.bias = -255;
        REQUIRE(f.Evaluate().HasValue());
        CHECK(f.Evaluate().Value().priority == 0);
    }

    TEST_CASE("Page priority rejects expired, replaced and malformed evidence without changing the pending read",
              "[virtual-texture][demand]") {
        PriorityFixture f;
        CHECK(f.Evaluate(14).HasError());
        CHECK(f.Evaluate(9).HasError());
        CHECK(f.Evaluate(13, 1).HasError());
        SECTION("unsupported settings") {
            f.policy.version = 2;
            CHECK(f.Evaluate().HasError());
            f.policy.version = 1;
            f.policy.bias = 256;
        }
        SECTION("foreign view") {
            ++f.batch.source.viewGeneration;
        }
        SECTION("foreign device") {
            ++f.pending.scope.deviceGeneration;
        }
        SECTION("wrong coordinate") {
            --f.candidate.page.x;
        }
        SECTION("absent observation") {
            f.candidate.frequency = 0;
        }
        SECTION("failed readback cannot authorize a candidate") {
            f.batch.completeness = PageDemandCompleteness::ReadbackFailed;
        }
        SECTION("unknown feedback schema value") {
            f.batch.completeness = static_cast<PageDemandCompleteness>(255);
        }
        SECTION("missing reservation") {
            f.pending.scope.reservation = 0;
        }
        SECTION("unbound reservation generation") {
            f.pending.scope.reservationGeneration = 0;
        }
        SECTION("missing consumer") {
            f.pending.consumer.id = 0;
        }
        SECTION("same bytes reopened") {
            f.provider = f.texture.Create();
        }
        SECTION("shutdown") {
            f.provider->Shutdown();
        }
        SECTION("cancelled consumer") {
            CancellationSource stop;
            f.pending.consumer.cancellation = stop.Token();
            stop.RequestCancellation();
        }
        CHECK(f.Evaluate().HasError());
        CHECK(f.pending.priority == 60);
    }
}  // namespace Horo::VirtualTexture
