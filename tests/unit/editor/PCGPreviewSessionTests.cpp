#include "Horo/Editor/PCGPreviewOverlay.h"
#include "Horo/Editor/PCGPreviewSession.h"
#include "Horo/Foundation/JobSystem.h"
#include "PCGDocumentTestSupport.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace Horo::Editor {
    namespace {
        using namespace PCGDocumentTestSupport;
        using namespace PCG;

        struct Fixture final {
            JobSystem jobs;
            PCGNodeCatalogSnapshot catalog;
            std::optional<PCGGraphDocument> document;
            PCGSpatialSnapshot spatial{Spatial()};
            PCGPreviewSession preview{jobs, Id<PCGWorldId>(90), 4};

            static PCGSpatialSnapshot Spatial(std::uint64_t revision = 1, std::uint32_t width = 2) {
                PCGSpatialSnapshotCandidate value;
                value.snapshot = Id<SpatialSnapshotId>(revision);
                value.provenance = {Id<SpatialProviderId>(1), Id<SpatialSourceId>(2), Id<SpatialRevision>(revision)};
                value.bounds = {{-10, -10, -10}, {10, 10, 10}};
                value.coverage = PCGSpatialCoverage::Complete;
                value.grids = {{Id<SpatialElementId>(8), {}, {1, 1, 1}, {width, 2, 2}}};
                return CapturePCGSpatialSnapshot(std::move(value)).Value();
            }

            explicit Fixture(JobSystemConfig config = {.workerCount = 1, .maxQueuedJobs = 8}) : jobs(config) {
                const std::array grants{PCGCapability::Validation, PCGCapability::OfflineBake, PCGCapability::EditorPreview};
                auto created = PCGNodeCatalog::Create(
                    ProjectPCGCapabilities(PCGHostProfile::Interactive, PCGCapabilitySet::Create(grants).Value()).Value());
                REQUIRE(created.HasValue());
                auto owner = std::move(created).Value();
                REQUIRE(owner.Register(PCGCpuNodeKind::SnapshotGrid).HasValue());
                catalog = owner.Snapshot().Value();
                PCGGraphSourceData graph;
                graph.generation = {Id<GraphId>(77), Id<GraphRevision>(1)};
                graph.nodes = {{Id<NodeId>(10),
                                PCGCpuNodeType(PCGCpuNodeKind::SnapshotGrid).Value(),
                                {1, 0},
                                {{Id<PinId>(101), PCGPinDirection::Output, PCGPinType::PointSet, PCGPinCardinality::Multiple, {}}},
                                {0, 0, 0, 0, 0, 0, 0, 8}}};
                PCGDocumentCatalog support{.revision = 1};
                for (const auto &node : catalog.Nodes())
                    support.types.push_back({node.type, node.version, node.version});
                auto source = PCGGraphAsset::Create(graph, {.supportedNodeTypes = support.types});
                REQUIRE(source.HasValue());
                auto bytes = SerializePCGGraphAsset(source.Value()).Value();
                const auto raw = std::as_bytes(std::span(bytes));
                Assets::AssetSourceCapture capture{{true, raw.size(), ComputeSha256(raw)}, {raw.begin(), raw.end()}};
                auto opened = PCGGraphDocument::Open(Asset(), Identity(), {Asset(9), 1}, capture, support);
                REQUIRE(opened.HasValue());
                document.emplace(std::move(opened).Value());
            }

            PCGDocumentSnapshot Snapshot() {
                return document->Snapshot().Value();
            }

            PCGPreviewRequest Request() {
                const std::array attributes{
                    PCGAttributeDescriptor{PCGAttributeKey::Create("pcg.weight").Value(), PCGAttributeType::Scalar}};
                auto schema = PCGPointSchema::Capture({PCGOperationalTier::Baseline, attributes});
                REQUIRE(schema.HasValue());
                const auto tier = LimitsForTier(PCGOperationalTier::Baseline).Value();
                PCGCpuEvaluationLimits limits{tier.maximumScratchBytes, tier.maximumCandidateBytes};
                limits.numericProfile.bytes[0] = 1;
                limits.providerContent.bytes[0] = 1;
                return {Snapshot(), catalog, spatial, std::make_shared<const PCGPointSchema>(std::move(schema).Value()), {}, limits, 8};
            }

            PCGPreviewSnapshot Advance() {
                const auto source = Snapshot();
                return preview.Advance(&source, &spatial).Value();
            }

            PCGPreviewSnapshot Complete() {
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
                auto view = Advance();
                while (view.phase == PCGPreviewPhase::Evaluating && std::chrono::steady_clock::now() < deadline) {
                    std::this_thread::yield();
                    view = Advance();
                }
                REQUIRE(view.phase != PCGPreviewPhase::Evaluating);
                return view;
            }
        };

        /** @brief Holds the only CPU lane to exercise queued cancellation/replacement without timing races. */
        struct Blocker final {
            std::mutex mutex;
            std::condition_variable changed;
            bool release{};
            JobHandle job;

            explicit Blocker(JobSystem &jobs) {
                auto submitted = jobs.SubmitResult({}, [this](const CancellationToken &) {
                    std::unique_lock lock(mutex);
                    changed.wait(lock, [this] {
                        return release;
                    });
                    return Result<void>::Success();
                });
                REQUIRE(submitted.HasValue());
                job = std::move(submitted).Value();
            }

            void Release() {
                {
                    std::lock_guard lock(mutex);
                    release = true;
                }
                changed.notify_all();
            }

            ~Blocker() {
                Release();
                static_cast<void>(job.Wait());
            }
        };
    }  // namespace

    TEST_CASE("PCG preview runs canonical cook and CPU evaluation without changing document authority", "[unit][editor][pcg][preview]") {
        Fixture fixture;
        const auto before = fixture.Snapshot();
        REQUIRE(fixture.preview.Request(fixture.Request()).HasValue());
        const auto view = fixture.Complete();
        REQUIRE(view.phase == PCGPreviewPhase::Ready);
        REQUIRE(view.overlay);
        REQUIRE(view.overlay->candidate.Outputs().size() == 1);
        CHECK(view.overlay->candidate.Outputs()[0].points->PointCount() == 8);
        CHECK(view.overlay->candidate.Outputs()[0].points->Transforms()[1].translation != Math::Vec3{});
        CHECK(view.overlay->fence.documentRevision == before.revision);
        CHECK(fixture.Snapshot().source == before.source);
        CHECK(fixture.Snapshot().state == before.state);
        CHECK_FALSE(fixture.Snapshot().dirty);
        CHECK(fixture.document->UndoCount() == 0);
        CHECK(fixture.preview.MaximumDrawPoints() == 4);
    }

    TEST_CASE("PCG preview retires outputs through repeated graph edits and provider loss", "[unit][editor][pcg][preview][soak]") {
        Fixture fixture{{.workerCount = 1, .maxQueuedJobs = 1, .maxRetainedTerminalJobs = 4}};
        constexpr std::uint64_t cycles = 64;
        for (std::uint64_t cycle = 1; cycle <= cycles; ++cycle) {
            CAPTURE(cycle);
            REQUIRE(fixture.document->Execute(Edit(fixture.Snapshot(), cycle + 100)).HasValue());
            REQUIRE(fixture.preview.Request(fixture.Request()).HasValue());
            auto initial = fixture.Complete();
            REQUIRE(initial.overlay);
            CHECK_FALSE(initial.reusedPlan);
            std::weak_ptr<const PCGPreviewOverlay> prior = initial.overlay;
            initial.overlay.reset();
            const auto source = fixture.Snapshot();
            const auto lost = fixture.preview.Advance(&source, nullptr);
            REQUIRE(lost.HasValue());
            CHECK(lost.Value().phase == PCGPreviewPhase::Cancelled);
            CHECK(prior.expired());

            fixture.spatial = Fixture::Spatial(cycle + 1);
            REQUIRE(fixture.preview.Request(fixture.Request()).HasValue());
            auto retry = fixture.Complete();
            REQUIRE(retry.overlay);
            CHECK(retry.reusedPlan);
            CHECK(retry.overlay->fence.sourceState == source.state);
            CHECK(retry.overlay->fence.snapshot == Id<SpatialSnapshotId>(cycle + 1));
            CHECK(retry.overlay->request == 2 * cycle);
            prior = retry.overlay;
            retry.overlay.reset();
            REQUIRE(fixture.preview.Cancel().HasValue());
            CHECK(prior.expired());

            const auto retained = fixture.jobs.SnapshotIfChanged(0);
            REQUIRE(retained);
            CHECK(retained->jobs.size() <= 4);
            CHECK(fixture.jobs.AdmissionSnapshot().queued == std::array<std::size_t, 3>{});
        }
        REQUIRE(fixture.preview.Shutdown(Duration::FromMilliseconds(5000)).HasValue());
        CHECK(fixture.preview.Request(fixture.Request()).HasError());
        CHECK(fixture.Advance().phase == PCGPreviewPhase::Closed);
    }

    TEST_CASE("PCG preview coalesces requests and cancelled completed work cannot replace newest output", "[unit][editor][pcg][preview]") {
        Fixture fixture;
        Blocker blocker{fixture.jobs};
        REQUIRE(fixture.preview.Request(fixture.Request()).Value() == 1);
        REQUIRE(fixture.Advance().phase == PCGPreviewPhase::Evaluating);
        REQUIRE(fixture.preview.Request(fixture.Request()).Value() == 2);
        REQUIRE(fixture.preview.Request(fixture.Request()).Value() == 3);
        blocker.Release();
        const auto view = fixture.Complete();
        REQUIRE(view.phase == PCGPreviewPhase::Ready);
        REQUIRE(view.overlay);
        CHECK(view.overlay->request == 3);
        CHECK(view.request == 3);
    }

    TEST_CASE("PCG preview invalidates both running and ready results on document/provider/close changes", "[unit][editor][pcg][preview]") {
        Fixture fixture;
        REQUIRE(fixture.preview.Request(fixture.Request()).HasValue());
        REQUIRE(fixture.Complete().overlay);
        SECTION("document edit") {
            REQUIRE(fixture.document->Execute(Edit(fixture.Snapshot(), 19)).HasValue());
            CHECK(fixture.Advance().phase == PCGPreviewPhase::Cancelled);
        }
        SECTION("catalog replacement") {
            auto snapshot = fixture.Snapshot();
            ++snapshot.catalogRevision;
            CHECK(fixture.preview.Advance(&snapshot, &fixture.spatial).Value().phase == PCGPreviewPhase::Cancelled);
        }
        SECTION("provider replacement") {
            fixture.spatial = Fixture::Spatial(2);
            CHECK(fixture.Advance().phase == PCGPreviewPhase::Cancelled);
        }
        SECTION("close") {
            REQUIRE(fixture.document->Close().HasValue());
            CHECK(fixture.preview.Advance(nullptr, &fixture.spatial).Value().phase == PCGPreviewPhase::Cancelled);
        }
        SECTION("reopen same source in new session") {
            auto snapshot = fixture.Snapshot();
            ++snapshot.session.generation;
            CHECK(fixture.preview.Advance(&snapshot, &fixture.spatial).Value().phase == PCGPreviewPhase::Cancelled);
        }
        CHECK_FALSE(fixture.preview.Advance(nullptr, nullptr).Value().overlay);
    }

    TEST_CASE("PCG preview cancellation fences already completed results and pending parents", "[unit][editor][pcg][preview]") {
        Fixture fixture;
        CancellationSource parent;
        auto request = fixture.Request();
        request.cancellation = parent.Token();
        REQUIRE(fixture.preview.Request(std::move(request)).HasValue());
        REQUIRE(fixture.Complete().overlay);
        parent.RequestCancellation();
        CHECK_FALSE(fixture.Advance().overlay);
        REQUIRE(fixture.preview.Request(fixture.Request()).HasValue());
        REQUIRE(fixture.preview.Cancel().HasValue());
        CHECK_FALSE(fixture.Advance().overlay);
        CHECK(fixture.Advance().phase == PCGPreviewPhase::Cancelled);
    }

    TEST_CASE("PCG preview rejects invalid inputs and exposes cooker/evaluator/queue failures", "[unit][editor][pcg][preview]") {
        Fixture fixture;
        auto request = fixture.Request();
        SECTION("zero points") {
            request.maximumPointsPerOutput = 0;
        }
        SECTION("unbounded points") {
            request.maximumPointsPerOutput = 65'537;
        }
        SECTION("missing source") {
            request.document.source.reset();
        }
        SECTION("missing schema") {
            request.schema.reset();
        }
        SECTION("missing catalog") {
            request.catalog = {};
        }
        SECTION("cancelled admission") {
            CancellationSource cancelled;
            cancelled.RequestCancellation();
            request.cancellation = cancelled.Token();
        }
        SECTION("evaluator budget failure") {
            request.evaluation.maximumCandidateBytes = 1;
            REQUIRE(fixture.preview.Request(std::move(request)).HasValue());
            const auto view = fixture.Complete();
            CHECK(view.phase == PCGPreviewPhase::Failed);
            CHECK(view.error.has_value());
            CHECK_FALSE(view.overlay);
            return;
        }
        SECTION("closed scheduler") {
            fixture.jobs.StopAccepting();
            REQUIRE(fixture.preview.Request(std::move(request)).HasValue());
            const auto view = fixture.Complete();
            CHECK(view.phase == PCGPreviewPhase::Failed);
            CHECK(view.error.has_value());
            return;
        }
        CHECK(fixture.preview.Request(std::move(request)).HasError());
        CHECK_FALSE(fixture.Advance().overlay);
    }

    TEST_CASE("PCG preview rejected replacement retains the ready overlay and request identity", "[unit][editor][pcg][preview]") {
        Fixture fixture;
        REQUIRE(fixture.preview.Request(fixture.Request()).HasValue());
        const auto ready = fixture.Complete();
        REQUIRE(ready.phase == PCGPreviewPhase::Ready);
        REQUIRE(ready.overlay);
        auto replacement = fixture.Request();
        SECTION("missing schema") {
            replacement.schema.reset();
        }
        SECTION("zero output bound") {
            replacement.maximumPointsPerOutput = 0;
        }
        SECTION("cancelled parent") {
            CancellationSource cancellation;
            cancellation.RequestCancellation();
            replacement.cancellation = cancellation.Token();
        }
        CHECK(fixture.preview.Request(std::move(replacement)).HasError());
        const auto current = fixture.Advance();
        CHECK(current.phase == PCGPreviewPhase::Ready);
        CHECK(current.request == ready.request);
        CHECK(current.overlay == ready.overlay);
        CHECK_FALSE(current.error);
        CHECK_FALSE(fixture.Snapshot().dirty);
    }

    TEST_CASE("PCG preview shutdown cancels queued capture and closes admission without scene work", "[unit][editor][pcg][preview]") {
        Fixture fixture;
        Blocker blocker{fixture.jobs};
        REQUIRE(fixture.preview.Request(fixture.Request()).HasValue());
        REQUIRE(fixture.Advance().phase == PCGPreviewPhase::Evaluating);
        REQUIRE(fixture.preview.Shutdown(Duration::FromMilliseconds(100)).HasValue());
        CHECK(fixture.preview.Request(fixture.Request()).HasError());
        CHECK(fixture.Advance().phase == PCGPreviewPhase::Closed);
        CHECK_FALSE(fixture.Advance().overlay);
        REQUIRE(fixture.preview.Shutdown(Duration::FromMilliseconds(100)).HasValue());
    }

    TEST_CASE("PCG preview rejects mutation from another owner thread", "[unit][editor][pcg][preview]") {
        Fixture fixture;
        auto request = fixture.Request();
        std::atomic<bool> rejected{};
        std::thread other([&] {
            rejected = fixture.preview.Request(std::move(request)).HasError();
        });
        other.join();
        CHECK(rejected.load());
    }

    TEST_CASE("PCG preview fences queued work after an edit and bounds retained overlay leases", "[unit][editor][pcg][preview]") {
        Fixture fixture;
        SECTION("edit before worker completion") {
            Blocker blocker{fixture.jobs};
            REQUIRE(fixture.preview.Request(fixture.Request()).HasValue());
            REQUIRE(fixture.Advance().phase == PCGPreviewPhase::Evaluating);
            REQUIRE(fixture.document->Execute(Edit(fixture.Snapshot(), 98)).HasValue());
            REQUIRE(fixture.Advance().phase == PCGPreviewPhase::Cancelled);
            blocker.Release();
            CHECK_FALSE(fixture.Advance().overlay);
        }
        SECTION("retained readers have finite admission") {
            std::vector<std::shared_ptr<const PCGPreviewOverlay>> leases;
            for (std::size_t index = 0; index < 16; ++index) {
                REQUIRE(fixture.preview.Request(fixture.Request()).HasValue());
                auto view = fixture.Complete();
                REQUIRE(view.overlay);
                leases.push_back(view.overlay);
            }
            CHECK(fixture.preview.Request(fixture.Request()).HasError());
            leases.clear();
            REQUIRE(fixture.preview.Request(fixture.Request()).HasValue());
            CHECK(fixture.Complete().phase == PCGPreviewPhase::Ready);
        }
        SECTION("explicit shutdown validates deadline before closing admission") {
            CHECK(fixture.preview.Shutdown(Duration{}).HasError());
            REQUIRE(fixture.preview.Request(fixture.Request()).HasValue());
            CHECK(fixture.Complete().phase == PCGPreviewPhase::Ready);
        }
    }

    TEST_CASE("Preview reuses only compilation and reevaluates fresh provider evidence", "[unit][editor][pcg][preview][cache]") {
        Fixture fixture;
        REQUIRE(fixture.preview.Request(fixture.Request()).HasValue());
        const auto first = fixture.Complete();
        REQUIRE(first.overlay);
        CHECK_FALSE(first.reusedPlan);
        const auto &cold = first.overlay->candidate;
        REQUIRE_FALSE(cold.Provenance().empty());
        auto request = fixture.Request();
        bool changed = false;
        SECTION("same inputs") {}
        SECTION("different provider content") {
            request.evaluation.providerContent.bytes[0] = 2;
            changed = true;
        }
        SECTION("different provider revision") {
            fixture.spatial = Fixture::Spatial(2);
            request.spatial = fixture.spatial;
            changed = true;
        }
        REQUIRE(fixture.preview.Request(std::move(request)).HasValue());
        const auto next = fixture.Complete();
        REQUIRE(next.overlay);
        CHECK(next.reusedPlan);
        CHECK(next.request != first.request);
        const auto &warm = next.overlay->candidate;
        CHECK(warm.Snapshot() == fixture.spatial.Id());
        CHECK(warm.SourceDigest() == cold.SourceDigest());
        REQUIRE(warm.Provenance().size() == cold.Provenance().size());
        CHECK((warm.Provenance()[0].Key() != cold.Provenance()[0].Key()) == changed);
        REQUIRE(warm.Outputs().size() == 1);
        CHECK(warm.Outputs()[0].points != cold.Outputs()[0].points);
        if (!changed)
            CHECK(std::ranges::equal(warm.Outputs()[0].points->Transforms(), cold.Outputs()[0].points->Transforms()));
    }

    TEST_CASE("Preview compilation invalidates on source and equal-counter catalog replacement", "[unit][editor][pcg][preview][cache]") {
        Fixture fixture;
        REQUIRE(fixture.preview.Request(fixture.Request()).HasValue());
        const auto initial = fixture.Complete();
        REQUIRE(initial.overlay);
        SECTION("authored seed") {
            REQUIRE(fixture.document->Execute(Edit(fixture.Snapshot(), 94)).HasValue());
        }
        SECTION("same generation from an independent catalog") {
            Fixture other;
            REQUIRE(other.catalog.Generation() == fixture.catalog.Generation());
            CHECK_FALSE(other.catalog.SharesPublication(fixture.catalog));
            fixture.catalog = other.catalog;
        }
        REQUIRE(fixture.preview.Request(fixture.Request()).HasValue());
        const auto refreshed = fixture.Complete();
        REQUIRE(refreshed.overlay);
        CHECK_FALSE(refreshed.reusedPlan);
        CHECK(refreshed.overlay->candidate.Catalog().SharesPublication(fixture.catalog));
        REQUIRE(fixture.preview.Request(fixture.Request()).HasValue());
        CHECK(fixture.Complete().reusedPlan);
    }

    TEST_CASE("An interrupted preview edit retries identically to an independent cold compilation",
              "[unit][editor][pcg][preview][cache][retry]") {
        Fixture fixture;
        REQUIRE(fixture.preview.Request(fixture.Request()).HasValue());
        const auto original = fixture.Complete();
        REQUIRE(original.overlay);
        const auto prior = original.overlay->candidate.SourceDigest();
        REQUIRE(fixture.document->Execute(Edit(fixture.Snapshot(), 94)).HasValue());
        auto edit = fixture.Request();
        SECTION("candidate exceeds the current budget") {
            edit.evaluation.maximumCandidateBytes = 1;
            REQUIRE(fixture.preview.Request(std::move(edit)).HasValue());
            const auto failed = fixture.Complete();
            REQUIRE(failed.phase == PCGPreviewPhase::Failed);
            CHECK_FALSE(failed.overlay);
        }
        SECTION("parent cancels the queued edit") {
            CancellationSource stop;
            edit.cancellation = stop.Token();
            Blocker barrier{fixture.jobs};
            REQUIRE(fixture.preview.Request(std::move(edit)).HasValue());
            REQUIRE(fixture.Advance().phase == PCGPreviewPhase::Evaluating);
            stop.RequestCancellation();
            const auto cancelled = fixture.Advance();
            REQUIRE(cancelled.phase == PCGPreviewPhase::Cancelled);
            CHECK_FALSE(cancelled.overlay);
        }

        Fixture independent;
        REQUIRE(independent.document->Execute(Edit(independent.Snapshot(), 94)).HasValue());
        REQUIRE(independent.preview.Request(independent.Request()).HasValue());
        const auto baseline = independent.Complete();
        REQUIRE(baseline.overlay);
        const auto &cold = baseline.overlay->candidate;
        REQUIRE(cold.SourceDigest() != prior);
        REQUIRE(cold.Outputs().size() == 1);
        REQUIRE_FALSE(cold.Provenance().empty());
        for (const bool reuse : {false, true}) {
            REQUIRE(fixture.preview.Request(fixture.Request()).HasValue());
            const auto retry = fixture.Complete();
            REQUIRE(retry.overlay);
            CHECK(retry.reusedPlan == reuse);
            const auto &candidate = retry.overlay->candidate;
            CHECK(candidate.SourceDigest() == cold.SourceDigest());
            REQUIRE(candidate.Provenance().size() == cold.Provenance().size());
            CHECK(candidate.Provenance().front().Key() == cold.Provenance().front().Key());
            REQUIRE(candidate.Outputs().size() == 1);
            CHECK(std::ranges::equal(candidate.Outputs().front().points->Transforms(), cold.Outputs().front().points->Transforms()));
            CHECK(original.overlay->candidate.SourceDigest() == prior);
        }
    }

    TEST_CASE("A failed or revoked preview cannot replace the accepted plan", "[unit][editor][pcg][preview][cache]") {
        Fixture fixture;
        REQUIRE(fixture.preview.Request(fixture.Request()).HasValue());
        REQUIRE(fixture.Complete().overlay);
        Fixture other;
        auto replacement = fixture.Request();
        replacement.catalog = other.catalog;
        SECTION("budget failure") {
            replacement.evaluation.maximumCandidateBytes = 1;
            REQUIRE(fixture.preview.Request(std::move(replacement)).HasValue());
            const auto failed = fixture.Complete();
            REQUIRE(failed.phase == PCGPreviewPhase::Failed);
            CHECK_FALSE(failed.reusedPlan);
            CHECK_FALSE(failed.overlay);
        }
        SECTION("cancel after submission") {
            Blocker barrier{fixture.jobs};
            REQUIRE(fixture.preview.Request(std::move(replacement)).HasValue());
            REQUIRE(fixture.Advance().phase == PCGPreviewPhase::Evaluating);
            REQUIRE(fixture.preview.Cancel().HasValue());
            barrier.Release();
        }
        REQUIRE(fixture.preview.Request(fixture.Request()).HasValue());
        const auto retry = fixture.Complete();
        REQUIRE(retry.overlay);
        CHECK(retry.reusedPlan);
        CHECK(retry.overlay->candidate.Catalog().SharesPublication(fixture.catalog));
    }

    TEST_CASE("PCG preview revokes spatial results when a provider reopens with identical revision counters",
              "[unit][editor][pcg][preview][cache][spatial]") {
        Fixture fixture;
        const auto retained = fixture.spatial;
        REQUIRE(fixture.preview.Request(fixture.Request()).HasValue());
        const auto ready = fixture.Complete();
        REQUIRE(ready.overlay);
        const auto document = fixture.Snapshot();
        CHECK(fixture.preview.Advance(&document, &retained).Value().overlay == ready.overlay);

        SECTION("published output") {
            fixture.spatial = Fixture::Spatial(1, 1);
            const auto view = fixture.Advance();
            CHECK(view.phase == PCGPreviewPhase::Cancelled);
            CHECK_FALSE(view.overlay);
        }
        SECTION("outstanding evaluation") {
            Blocker blocker{fixture.jobs};
            REQUIRE(fixture.preview.Request(fixture.Request()).HasValue());
            REQUIRE(fixture.Advance().phase == PCGPreviewPhase::Evaluating);
            fixture.spatial = Fixture::Spatial(1, 1);
            const auto view = fixture.Advance();
            CHECK(view.phase == PCGPreviewPhase::Cancelled);
            blocker.Release();
            CHECK_FALSE(fixture.Complete().overlay);
        }
        auto replacement = fixture.Request();
        replacement.evaluation.providerContent.bytes[0] = 2;
        REQUIRE(fixture.preview.Request(std::move(replacement)).HasValue());
        const auto retry = fixture.Complete();
        REQUIRE(retry.overlay);
        CHECK(retry.overlay != ready.overlay);
        CHECK(retry.reusedPlan);
        REQUIRE(retry.overlay->candidate.Outputs().size() == 1);
        CHECK(retry.overlay->candidate.Outputs().front().points->PointCount() == 4);
        CHECK(ready.overlay->candidate.Outputs().front().points->PointCount() == 8);
    }

    TEST_CASE("Spatial publication evidence cannot revive a retired capture", "[unit][editor][pcg][preview][spatial]") {
        PCGSpatialSnapshot::PublicationWitness witness;
        {
            auto original = Fixture::Spatial();
            witness = original.ObservePublication();
            const auto current = std::move(original);
            CHECK_FALSE(original.IsValid());
            CHECK_FALSE(witness.Matches(original));
            CHECK(witness.Matches(current));
            CHECK_FALSE(witness.Matches(Fixture::Spatial()));
        }
        CHECK_FALSE(witness.Matches(Fixture::Spatial()));
    }

    TEST_CASE("Preview admission requires an owning source lease even when the address matches", "[unit][editor][pcg][preview][cache]") {
        Fixture fixture;
        REQUIRE(fixture.preview.Request(fixture.Request()).HasValue());
        const auto initial = fixture.Complete();
        REQUIRE(initial.overlay);
        auto request = fixture.Request();
        auto &source = request.document.source;
        source = std::shared_ptr<const PCGGraphAsset>{std::shared_ptr<const PCGGraphAsset>{}, source.get()};
        REQUIRE(source);
        REQUIRE(source.use_count() == 0);
        CHECK(fixture.preview.Request(std::move(request)).HasError());
        CHECK(fixture.Advance().overlay == initial.overlay);
    }

    TEST_CASE("An accepted cached preview cannot cross source replacement with equal revision counters",
              "[unit][editor][pcg][preview][cache]") {
        Fixture fixture;
        REQUIRE(fixture.preview.Request(fixture.Request()).HasValue());
        REQUIRE(fixture.Complete().overlay);
        REQUIRE(fixture.preview.Request(fixture.Request()).HasValue());
        REQUIRE(fixture.Complete().reusedPlan);
        auto current = fixture.Snapshot();
        SECTION("source lease lost") {
            current.source.reset();
        }
        SECTION("different asset") {
            current.asset = Asset(8);
        }
        SECTION("a replacement owner keeps the exact same object alive") {
            const auto prior = current.source;
            const auto lease = std::make_shared<const std::shared_ptr<const PCGGraphAsset>>(prior);
            current.source = {lease, prior.get()};
            REQUIRE(current.source == prior);
            REQUIRE((current.source.owner_before(prior) || prior.owner_before(current.source)));
        }
        SECTION("a new immutable source root with identical bytes") {
            current.source = std::make_shared<const PCGGraphAsset>(*current.source);
        }
        const auto observed = fixture.preview.Advance(&current, &fixture.spatial);
        REQUIRE(observed.HasValue());
        CHECK(observed.Value().phase == PCGPreviewPhase::Cancelled);
        CHECK_FALSE(observed.Value().overlay);
        CHECK_FALSE(observed.Value().reusedPlan);
    }

    TEST_CASE("A queued cached preview cannot publish through a stale source or shutdown", "[unit][editor][pcg][preview][cache]") {
        Fixture fixture;
        REQUIRE(fixture.preview.Request(fixture.Request()).HasValue());
        REQUIRE(fixture.Complete().overlay);
        Blocker blocker{fixture.jobs};
        REQUIRE(fixture.preview.Request(fixture.Request()).HasValue());
        REQUIRE(fixture.Advance().phase == PCGPreviewPhase::Evaluating);
        SECTION("lost source") {
            auto current = fixture.Snapshot();
            current.source.reset();
            const auto view = fixture.preview.Advance(&current, &fixture.spatial);
            REQUIRE(view.HasValue());
            CHECK(view.Value().phase == PCGPreviewPhase::Cancelled);
            blocker.Release();
            CHECK_FALSE(fixture.Complete().overlay);
        }
        SECTION("shutdown") {
            blocker.Release();
            REQUIRE(fixture.preview.Shutdown(Duration::FromMilliseconds(5000)).HasValue());
            const auto view = fixture.Advance();
            CHECK(view.phase == PCGPreviewPhase::Closed);
            CHECK_FALSE(view.overlay);
            CHECK_FALSE(view.reusedPlan);
        }
    }
}  // namespace Horo::Editor
