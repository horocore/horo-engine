#include "Horo/Foundation/JobSystem.h"
#include "Horo/VirtualTexture/PageDemand.h"
#include "Horo/VirtualTexture/PageReadAdmission.h"
#include "PageProviderFixture.h"

#include <algorithm>
#include <limits>

namespace Horo::VirtualTexture {
    namespace {
        struct DemandFixture final {
            Tests::ProviderFixture texture;
            std::shared_ptr<PageProvider> provider = texture.Create();
            PageDemandSource source{provider->Identity(), 3, 5, 7, 11, 42, 19};
            PageDemandLimits limits{4, 3, texture.request.operation, texture.request.maximumResultBytes};
            std::array<PageObservation, 4> samples{{{{0, 2, 0}, 4, 10}, {{0, 1, 0}, 5, 90}, {{0, 0, 0}, 5, 11}, {{0, 2, 0}, 2, 255}}};
            PageObservations observations{source, PageDemandCompleteness::Complete, samples};
            std::array<PageDemandCandidate, 4> workspace{};

            auto Aggregate() {
                return AggregatePageDemand(*provider, source, observations, limits, workspace);
            }

            void Reject(const ErrorCodeDescriptor &reason) {
                const auto result = Aggregate();
                REQUIRE(result.HasError());
                CHECK(result.ErrorValue().code.Value() == reason.code.Value());
            }
        };
    }  // namespace

    TEST_CASE("Virtual page evidence is deterministic and remains subject to ordinary CPU admission", "[vtx][demand]") {
        DemandFixture f;
        const auto batch = f.Aggregate();
        REQUIRE(batch.HasValue());
        CHECK(batch.Value().source == f.source);
        CHECK(batch.Value().omittedCandidates == 0);
        const auto pages = batch.Value().candidates;
        REQUIRE(pages.size() == 3);
        CHECK(pages.data() == f.workspace.data());
        CHECK((pages[2] == PageDemandCandidate{{0, 2, 0}, 6, 255}));
        CHECK(f.provider->ReadPressure()->outstanding == 0);

        std::array<PendingPageRead, 3> pending{};
        for (std::size_t i = 0; i < pages.size(); ++i) {
            auto request = f.texture.request;
            request.page = pages[i].page;
            request.operation += i;
            pending[i] = {{request, f.source.descriptorGeneration, f.source.deviceGeneration, 1, 1}, {i + 1, {}}, false, 1, 0};
        }
        JobSystem jobs{{.workerCount = 0, .maxQueuedJobs = 1}};
        const PageReadAllowance allowance{3, 5, 1, 1, 3, 1, 4096, 0, 1};
        const auto dispatch = DispatchPageRead(*f.provider, jobs, allowance, pending);
        REQUIRE(dispatch.HasValue());
        REQUIRE(dispatch.Value());
        CHECK(dispatch.Value()->index == 0);
        CHECK(jobs.AdmissionSnapshot().queued[2] == 1);
    }

    TEST_CASE("Page demand retains frequent pages and canonical ties under explicit overflow", "[vtx][demand]") {
        DemandFixture f;
        f.limits.maximumCandidates = 2;
        f.observations.completeness = PageDemandCompleteness::Sampled;
        const auto check = [&] {
            const auto batch = f.Aggregate();
            REQUIRE(batch.HasValue());
            CHECK(batch.Value().completeness == PageDemandCompleteness::Sampled);
            CHECK(batch.Value().omittedCandidates == 1);
            const auto pages = batch.Value().candidates;
            REQUIRE(pages.size() == 2);
            CHECK((pages[0] == PageDemandCandidate{{0, 0, 0}, 5, 11}));
            CHECK((pages[1] == PageDemandCandidate{{0, 2, 0}, 6, 255}));
        };
        check();
        std::ranges::reverse(f.samples);
        check();
        f.observations.completeness = PageDemandCompleteness::Complete;
        f.limits.requireComplete = true;
        f.Reject(ImportErrors::Capacity);
        ++f.limits.maximumCandidates;
        REQUIRE(f.Aggregate().HasValue());
    }

    TEST_CASE("Page observation gaps and large frequencies retain exact evidence", "[vtx][demand]") {
        DemandFixture f;
        constexpr auto maximum = std::numeric_limits<std::uint32_t>::max();
        f.samples.front().frequency = f.samples.back().frequency = maximum;
        f.observations.completeness = PageDemandCompleteness::Overflowed;
        const auto batch = f.Aggregate();
        REQUIRE(batch.HasValue());
        REQUIRE(batch.Value().candidates.size() == 3);
        CHECK(batch.Value().candidates.back().frequency == 2ULL * maximum);
        CHECK(batch.Value().completeness == PageDemandCompleteness::Overflowed);
        f.limits.requireComplete = true;
        f.Reject(ImportErrors::Capacity);
        f.limits.requireComplete = false;
        f.observations.completeness = PageDemandCompleteness::Cancelled;
        f.Reject(ImportErrors::InvalidSource);
        f.observations.samples = {};
        const auto gap = f.Aggregate();
        REQUIRE(gap.HasValue());
        CHECK(gap.Value().completeness == PageDemandCompleteness::Cancelled);
        CHECK(gap.Value().candidates.empty());
    }

    TEST_CASE("Page observation preflight rejects malformed and over-budget batches before writing", "[vtx][demand]") {
        DemandFixture f;
        const auto initial = f.workspace;
        SECTION("sample ceiling") {
            --f.limits.maximumSamples;
            f.Reject(ImportErrors::Capacity);
        }
        SECTION("short workspace") {
            const auto result = AggregatePageDemand(*f.provider, f.source, f.observations, f.limits, std::span{f.workspace}.first(3));
            REQUIRE(result.HasError());
            CHECK(result.ErrorValue().code.Value() == ImportErrors::Capacity.code.Value());
        }
        SECTION("missing page beyond candidate budget") {
            f.limits.maximumCandidates = 1;
            f.samples.back().page.x = 3;
            f.Reject(PageReadErrors::Missing);
        }
        SECTION("zero frequency") {
            f.samples.back().frequency = 0;
            f.Reject(ImportErrors::InvalidSource);
        }
        SECTION("unsupported schema") {
            ++f.observations.source.schema;
            f.Reject(ImportErrors::Unsupported);
        }
        CHECK(f.workspace == initial);
        CHECK(f.provider->ReadPressure()->outstanding == 0);
    }

    TEST_CASE("Page observations belong to one provider opening and source revision", "[vtx][demand]") {
        DemandFixture f;
        SECTION("source frame") {
            ++f.source.sourceFrame;
        }
        SECTION("revision") {
            ++f.source.revision;
        }
        SECTION("view generation") {
            ++f.source.viewGeneration;
        }
        SECTION("device generation") {
            ++f.source.deviceGeneration;
        }
        SECTION("reopened identical content") {
            f.provider = f.texture.Create();
            CHECK(f.provider->Identity().Manifest() == f.source.generation.Manifest());
        }
        SECTION("shutdown") {
            f.provider->Shutdown();
            f.Reject(PageReadErrors::Closed);
            return;
        }
        f.Reject(ImportErrors::Stale);
    }
}  // namespace Horo::VirtualTexture
