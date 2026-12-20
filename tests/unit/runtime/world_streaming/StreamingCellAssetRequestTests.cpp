#include "AllocationProbe.h"
#include "Horo/Assets/AssetProvider.h"
#include "Horo/Assets/AssetRegistry.h"
#include "Horo/WorldStreaming/StreamingCellAssetRequest.h"
#include "Horo/WorldStreaming/StreamingCellDirection.h"
#include "Horo/WorldStreaming/WorldStreamingErrors.h"
#include "StreamingCellCandidateTestSupport.h"
#include "WorldStreamingTestUtils.h"

#include <array>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>

namespace Horo::WorldStreaming {
    namespace {
        using namespace CandidateTestSupport;
        using TestSupport::Asset;
        using TestSupport::IdentityFrom;
        using TestSupport::RequireError;

        Assets::AssetRecord Record(const Assets::AssetId id, const std::size_t index) {
            const auto source = "assets/cell" + std::to_string(index) + ".bin";
            return {id, Assets::AssetTypeId::Parse("core.cell").Value(), ProjectPath::Parse(source).Value(),
                    ProjectPath::Parse(source + ".horo").Value()};
        }

        /** @brief Publishes the fixture records under a new revision of the specified registry. */
        Assets::AssetRegistrySnapshot PublishRecords(Assets::AssetRegistry &registry, const std::span<const Assets::AssetId> ids) {
            std::vector<Assets::AssetRecord> records;
            for (std::size_t index{}; index < ids.size(); ++index)
                records.push_back(Record(ids[index], index));
            REQUIRE(registry.Publish(std::move(records)).status == Assets::AssetRegistryBuildStatus::Complete);
            return registry.Snapshot();
        }

        Assets::AssetRegistrySnapshot Registry(const std::span<const Assets::AssetId> ids) {
            Assets::AssetRegistry registry;
            return PublishRecords(registry, ids);
        }

        /** @brief Builds the owner's canonical load snapshot at the asset publication boundary. */
        StreamingCellOperation PreparingLoad(const StreamingCellOperationHandle handle) {
            const auto operation = StreamingCellOperation::Create(handle, StreamingCellOperationKind::Load).Value();
            const auto admitted = operation.Advance(handle, StreamingCellOperationTransition::Admit).Value();
            return admitted.Advance(handle, StreamingCellOperationTransition::BeginPreparation).Value();
        }

        StreamingCellAssetRequestContext AssetRequestContext() {
            return {IdentityFrom<StreamingCellAssetRequestId>(3), Operation(), 3, StreamingCellAssetRequestLifecycle::Active};
        }

        /** @brief Create the bounded scheduler used by the asset-retirement regression. */
        StreamingSchedulerAdmissionLedger RetirementScheduler() {
            auto result = StreamingSchedulerAdmissionLedger::Create(IdentityFrom<StreamingSchedulerLedgerId>(1),
                                                                    {1,
                                                                     5,
                                                                     {WorldPartitionProjectProfile::Editor,
                                                                      IdentityFrom<StreamingConcurrencyRevision>(1), 1, 1, 1}});
            REQUIRE(result.HasValue());
            return std::move(result).Value();
        }

        struct RequestFixture final {
            std::array<Assets::AssetId, 3> ids{Asset(4), Asset(5), Asset(6)};
            CookedWorldIndexManifest manifest{Manifest()};
            StreamingCellCandidate candidate{Candidate(manifest)};
            Assets::AssetRegistrySnapshot registry{Registry(ids)};
        };

        /** @brief Exact release fixture shared by package admission, lifecycle and replacement regressions. */
        struct PackageRequestFixture final {
            RequestFixture cell;
            Assets::AssetChunkId base{Assets::AssetChunkId::Parse("base").Value()};
            Assets::AssetChunkId optional{Assets::AssetChunkId::Parse("optional").Value()};
            std::array<Assets::AssetChunkDefinition, 2>
                definitions{Assets::AssetChunkDefinition{base, Assets::AssetChunkKind::Base, {Asset(4), Asset(5)}, {}, 0, {}},
                            Assets::AssetChunkDefinition{optional, Assets::AssetChunkKind::Optional, {Asset(6)}, {base}, 1, {}}};
            Assets::AssetChunkPlan plan{Assets::AssetChunkPlan::Create(definitions).Value()};
            WorldPackageAssignmentBinding binding{IdentityFrom<WorldPackageAssignmentId>(1),
                                                  IdentityFrom<WorldPackageAssignmentRevision>(1), Operation().fence.epoch};
            WorldPackageChunkAssignment assignment{
                WorldPackageChunkAssignment::Create(cell.manifest, plan, binding, Hash(20), {3, 2, 3, 8}).Value()};
            WorldPackageAvailabilityRevision revision{IdentityFrom<WorldPackageAvailabilityRevision>(1)};
            WorldPackageContentContext context{binding, revision, WorldPackageContentLifecycle::Active};
            std::array<WorldPackageChunkAvailability, 2> installedStates{WorldPackageChunkAvailability{base,
                                                                                                       WorldPackageChunkState::Installed},
                                                                         WorldPackageChunkAvailability{optional,
                                                                                                       WorldPackageChunkState::Installed}};
            WorldPackageAvailabilitySnapshot installed{
                WorldPackageAvailabilitySnapshot::Create(assignment, revision, installedStates).Value()};
        };

        class LoadHarness final {
        public:
            LoadHarness(const Assets::IAssetProvider &provider, const std::size_t workers, const std::size_t maximumOutstanding = 128)
                : jobs_{JobSystemConfig{workers, 8}}, service_{jobs_, provider, maximumOutstanding} {}

            Assets::AssetLoadService &Service() noexcept {
                return service_;
            }

        private:
            JobSystem jobs_;
            Assets::AssetLoadService service_;
        };

        Result<StreamingCellAssetRequest> Submit(LoadHarness &loads, const RequestFixture &fixture) {
            return RequestStreamingCellAssets(loads.Service(), fixture.registry, fixture.manifest, fixture.candidate,
                                              AssetRequestContext());
        }

        void WaitTerminal(StreamingCellAssetRequest &request) {
            while (request.State() == StreamingCellAssetRequestState::Loading ||
                   request.State() == StreamingCellAssetRequestState::Cancelling)
                std::this_thread::yield();
        }

        /** @brief Keeps successful existence checks identical across delayed-load lifecycle fixtures. */
        class KnownAssetProvider : public Assets::IAssetProvider {
        public:
            Result<bool> Exists(Assets::AssetId, const CancellationToken &) const final {
                return Result<bool>::Success(true);
            }
        };

        class BlockingProvider final : public KnownAssetProvider {
        public:
            Result<std::vector<std::uint8_t>> Load(Assets::AssetId, const CancellationToken &cancellation) const override {
                entered.store(true);
                while (!cancellation.IsCancellationRequested())
                    std::this_thread::yield();
                return Result<std::vector<std::uint8_t>>::Failure(
                    Error{ErrorCode{"asset.load.cancelled"}, ErrorDomainId{"horo.asset"}, ErrorSeverity::Warning, "cancelled", {}});
            }

            mutable std::atomic<bool> entered{};
        };
    }  // namespace

    TEST_CASE("Cell asset request joins candidate and dependency bytes in canonical order", "[unit][world_streaming][asset_request]") {
        RequestFixture fixture;
        Assets::MemoryAssetProvider provider;
        provider.Insert(Asset(4), {4});
        provider.Insert(Asset(5), {5});
        provider.Insert(Asset(6), {6});
        LoadHarness loads{provider, 2};
        auto result = Submit(loads, fixture);
        REQUIRE(result.HasValue());
        auto request = std::move(result).Value();
        WaitTerminal(request);
        auto batch = request.TakeCurrentResult(AssetRequestContext().request, PreparingLoad(Operation()), fixture.registry);
        REQUIRE(batch.HasValue());
        REQUIRE(batch.Value().request == AssetRequestContext().request);
        REQUIRE(batch.Value().operation == Operation());
        REQUIRE(batch.Value().registryRevision == fixture.registry.Revision());
        REQUIRE(batch.Value().assets.size() == 3);
        REQUIRE(batch.Value().assets[0].asset == Asset(4));
        REQUIRE((batch.Value().assets[0].bytes == std::vector<std::uint8_t>{4}));
        REQUIRE(batch.Value().assets[1].asset == Asset(5));
        REQUIRE(batch.Value().assets[2].asset == Asset(6));
        RequireError(request.TakeResult(), WorldStreamingErrors::CellAssetRequestConsumed);
        static_assert(!std::is_copy_constructible_v<StreamingCellAssetRequest>);
        static_assert(std::is_move_constructible_v<StreamingCellAssetRequest>);
    }

    TEST_CASE("Cell publication allocation stays bounded as ready payloads grow under queue pressure",
              "[unit][world_streaming][asset_request][budget]") {
        const RequestFixture fixture;
        const auto measure = [&](std::size_t payloadBytes) {
            Assets::MemoryAssetProvider provider;
            for (std::size_t i = 0; i < fixture.ids.size(); ++i)
                provider.Insert(fixture.ids[i], std::vector<std::uint8_t>(payloadBytes, static_cast<std::uint8_t>(i + 1)));
            JobSystem jobs{{.workerCount = 0, .maxQueuedJobs = fixture.ids.size()}};
            Assets::AssetLoadService service{jobs, provider, fixture.ids.size()};
            const auto context = AssetRequestContext();
            auto request = RequestStreamingCellAssets(service, fixture.registry, fixture.manifest, fixture.candidate, context).Value();
            const auto overflow = service.LoadAsync(fixture.registry, fixture.ids.front());
            REQUIRE(overflow.HasError());
            CHECK(overflow.ErrorValue().code.Value() == "asset.load.queue_full");
            constexpr auto normal = static_cast<std::size_t>(JobPriority::Normal);
            REQUIRE(jobs.AdmissionSnapshot().queued[normal] == fixture.ids.size());
            jobs.Shutdown(ShutdownPolicy::Drain);
            REQUIRE(request.State() == StreamingCellAssetRequestState::Ready);

            // Count owner-thread allocation requests during publication only, excluding provider reads and scheduler work.
            const auto operation = PreparingLoad(context.operation);
            Tests::AllocationProbe::Measurement allocations;
            const auto result = [&] {
                Tests::AllocationProbe::ScopedMeasurement probe;
                auto batch = request.TakeCurrentResult(context.request, operation, fixture.registry);
                allocations = probe.Snapshot();
                return batch;
            }();
            REQUIRE(result.HasValue());
            REQUIRE(result.Value().assets.size() == fixture.ids.size());
            for (std::size_t i = 0; i < fixture.ids.size(); ++i) {
                const auto &asset = result.Value().assets[i];
                CHECK(asset.asset == fixture.ids[i]);
                REQUIRE(asset.bytes.size() == payloadBytes);
                CHECK(asset.bytes.front() == i + 1);
                CHECK(asset.bytes.back() == i + 1);
            }
            RequireError(request.TakeResult(), WorldStreamingErrors::CellAssetRequestConsumed);
            return allocations;
        };

        constexpr std::size_t smallPayload = 4096;
        const auto small = measure(smallPayload);
        const auto large = measure(256 * 1024);
        CHECK(small.requestedBytes < smallPayload);
        CHECK(large.requests == small.requests);
        CHECK(large.requestedBytes == small.requestedBytes);
    }

    TEST_CASE("Cell asset batch allocation failure preserves every ready child for retry or cancellation",
              "[unit][world_streaming][asset_request][failure]") {
        RequestFixture fixture;
        Assets::MemoryAssetProvider provider;
        provider.Insert(Asset(4), {4});
        provider.Insert(Asset(5), {5});
        provider.Insert(Asset(6), {6});
        LoadHarness loads{provider, 2};
        auto request = Submit(loads, fixture).Value();
        WaitTerminal(request);
        REQUIRE(request.State() == StreamingCellAssetRequestState::Ready);
        const auto id = AssetRequestContext().request;
        const auto operation = PreparingLoad(Operation());
        const auto failed = [&] {
            Tests::AllocationProbe::ScopedFailure failBatch;
            return request.TakeCurrentResult(id, operation, fixture.registry);
        }();
        RequireError(failed, WorldStreamingErrors::CellAssetRequestCapacityExceeded);
        REQUIRE(request.State() == StreamingCellAssetRequestState::Ready);

        const auto verifyRetry = [&](StreamingCellAssetRequest &owner) {
            const auto retry = owner.TakeCurrentResult(id, operation, fixture.registry);
            REQUIRE(retry.HasValue());
            CHECK(retry.Value().registryRevision == fixture.registry.Revision());
            REQUIRE(retry.Value().assets.size() == fixture.ids.size());
            for (std::size_t i = 0; i < fixture.ids.size(); ++i) {
                CHECK(retry.Value().assets[i].asset == fixture.ids[i]);
                CHECK(retry.Value().assets[i].bytes == std::vector<std::uint8_t>{static_cast<std::uint8_t>(4 + i)});
            }
        };
        SECTION("retry with the same authority") {
            verifyRetry(request);
        }
        SECTION("a second allocation failure still allows ownership transfer and publication") {
            const auto failedAgain = [&] {
                Tests::AllocationProbe::ScopedFailure failBatch;
                return request.TakeResult();
            }();
            RequireError(failedAgain, WorldStreamingErrors::CellAssetRequestCapacityExceeded);
            auto successor = std::move(request);
            RequireError(request.TakeResult(), WorldStreamingErrors::CellAssetRequestLifecycleUnavailable);
            REQUIRE(successor.State() == StreamingCellAssetRequestState::Ready);
            verifyRetry(successor);
            RequireError(successor.TakeResult(), WorldStreamingErrors::CellAssetRequestConsumed);
            return;
        }
        SECTION("registry replaced before retry") {
            RequireError(request.TakeCurrentResult(id, operation, Registry(fixture.ids)), WorldStreamingErrors::CellAssetRequestStale);
        }
        SECTION("cancel before retry") {
            REQUIRE(request.RequestCancel().HasValue());
            RequireError(request.TakeResult(), WorldStreamingErrors::CellAssetRequestCancelled);
        }
        RequireError(request.TakeResult(), WorldStreamingErrors::CellAssetRequestConsumed);
    }

    TEST_CASE("Cell asset request rejects stale bounded and unavailable input transactionally",
              "[unit][world_streaming][asset_request][failure]") {
        RequestFixture fixture;
        Assets::MemoryAssetProvider provider;
        LoadHarness loads{provider, 1};
        auto context = AssetRequestContext();
        context.maximumRequests = 2;
        RequireError(RequestStreamingCellAssets(loads.Service(), fixture.registry, fixture.manifest, fixture.candidate, context),
                     WorldStreamingErrors::CellAssetRequestCapacityExceeded);
        context = AssetRequestContext();
        context.operation = Operation(IdentityFrom<StreamingGeneration>(2));
        RequireError(RequestStreamingCellAssets(loads.Service(), fixture.registry, fixture.manifest, fixture.candidate, context),
                     WorldStreamingErrors::CellAssetRequestStale);
        const std::array changedDependencies{Cell(1)};
        const auto changedManifest = Manifest(changedDependencies);
        context = AssetRequestContext();
        RequireError(RequestStreamingCellAssets(loads.Service(), fixture.registry, changedManifest, fixture.candidate, context),
                     WorldStreamingErrors::CellAssetRequestStale);
        const std::array missing{Asset(4), Asset(5)};
        fixture.registry = Registry(missing);
        context = AssetRequestContext();
        RequireError(RequestStreamingCellAssets(loads.Service(), fixture.registry, fixture.manifest, fixture.candidate, context),
                     WorldStreamingErrors::CellAssetRequestUnavailable);
        context.lifecycle = StreamingCellAssetRequestLifecycle::Closed;
        RequireError(RequestStreamingCellAssets(loads.Service(), fixture.registry, fixture.manifest, fixture.candidate, context),
                     WorldStreamingErrors::CellAssetRequestLifecycleUnavailable);
    }

    TEST_CASE("Cell asset request cancels partial admission when provider capacity rejects a child",
              "[unit][world_streaming][asset_request][capacity][cancellation]") {
        RequestFixture fixture;
        BlockingProvider provider;
        LoadHarness loads{provider, 1, 2};
        auto result = Submit(loads, fixture);
        REQUIRE(result.HasError());
        REQUIRE(result.ErrorValue().code.Value() == "asset.load.queue_full");
    }

    TEST_CASE("Cell asset request preserves provider failure precedence after cancellation",
              "[unit][world_streaming][asset_request][failure][cancellation]") {
        RequestFixture fixture;
        Assets::MemoryAssetProvider provider;
        provider.Insert(Asset(4), {4});
        provider.Insert(Asset(6), {6});
        LoadHarness loads{provider, 1};
        auto request = Submit(loads, fixture).Value();
        WaitTerminal(request);
        REQUIRE(request.State() == StreamingCellAssetRequestState::Failed);
        REQUIRE(request.RequestCancel().HasValue());
        REQUIRE(request.State() == StreamingCellAssetRequestState::Failed);
        const auto result = request.TakeResult();
        REQUIRE(result.HasError());
        REQUIRE(result.ErrorValue().code.Value() != WorldStreamingErrors::CellAssetRequestCancelled.code.Value());
    }

    TEST_CASE("Cell asset drain retains a later provider failure ahead of sibling cancellation",
              "[unit][world_streaming][asset_request][failure][cancellation]") {
        class MixedProvider final : public KnownAssetProvider {
        public:
            Result<std::vector<std::uint8_t>> Load(const Assets::AssetId id, const CancellationToken &) const override {
                if (id == Asset(6))
                    return Result<std::vector<std::uint8_t>>::Success({6});
                const auto code = id == Asset(4) ? ErrorCode{"asset.load.cancelled"} : ErrorCode{"asset.provider.failed"};
                return Result<std::vector<std::uint8_t>>::Failure(
                    Error{code, ErrorDomainId{"horo.asset"}, ErrorSeverity::Warning, "read failed", {}});
            }
        };

        RequestFixture fixture;
        MixedProvider provider;
        JobSystem jobs{JobSystemConfig{1, 8}};
        Assets::AssetLoadService service{jobs, provider};
        auto request =
            RequestStreamingCellAssets(service, fixture.registry, fixture.manifest, fixture.candidate, AssetRequestContext()).Value();
        jobs.Shutdown(ShutdownPolicy::Drain);
        REQUIRE(request.State() == StreamingCellAssetRequestState::Failed);
        const auto result = request.TakeCurrentResult(AssetRequestContext().request, PreparingLoad(Operation()), Registry(fixture.ids));
        REQUIRE(result.HasError());
        REQUIRE(result.ErrorValue().code.Value() == "asset.provider.failed");
        REQUIRE(request.State() == StreamingCellAssetRequestState::Failed);
        RequireError(request.TakeResult(), WorldStreamingErrors::CellAssetRequestConsumed);
    }

    TEST_CASE("Cell asset request propagates cancellation to every child", "[unit][world_streaming][asset_request][cancellation]") {
        RequestFixture fixture;
        BlockingProvider provider;
        LoadHarness loads{provider, 1};
        auto result = Submit(loads, fixture);
        REQUIRE(result.HasValue());
        auto request = std::move(result).Value();
        while (!provider.entered.load())
            std::this_thread::yield();
        REQUIRE(request.RequestCancel().HasValue());
        WaitTerminal(request);
        REQUIRE(request.State() == StreamingCellAssetRequestState::Cancelled);
        REQUIRE(request.TakeResult().HasError());
    }

    TEST_CASE("Cell asset cancellation suppresses already ready bytes and leaves consumed success immutable",
              "[unit][world_streaming][asset_request][direction]") {
        RequestFixture fixture;
        Assets::MemoryAssetProvider provider;
        for (const auto id : fixture.ids)
            provider.Insert(id, {1});
        LoadHarness loads{provider, 1};
        auto request = Submit(loads, fixture).Value();
        WaitTerminal(request);
        REQUIRE(request.State() == StreamingCellAssetRequestState::Ready);
        REQUIRE(request.RequestCancel().HasValue());
        REQUIRE(request.State() == StreamingCellAssetRequestState::Cancelled);
        RequireError(request.TakeResult(), WorldStreamingErrors::CellAssetRequestCancelled);
        RequireError(request.TakeResult(), WorldStreamingErrors::CellAssetRequestConsumed);
        RequireError(request.RequestCancel(), WorldStreamingErrors::CellAssetRequestConsumed);

        auto succeeded = Submit(loads, fixture).Value();
        WaitTerminal(succeeded);
        REQUIRE(succeeded.TakeResult().HasValue());
        RequireError(succeeded.RequestCancel(), WorldStreamingErrors::CellAssetRequestConsumed);
        REQUIRE(succeeded.State() == StreamingCellAssetRequestState::Ready);
    }

    namespace {
        class DelayedProvider final : public KnownAssetProvider {
        public:
            Result<std::vector<std::uint8_t>> Load(Assets::AssetId, const CancellationToken &) const override {
                entered.store(true);
                while (!release.load())
                    std::this_thread::yield();
                completed.store(true);
                return Result<std::vector<std::uint8_t>>::Success({1});
            }

            mutable std::atomic<bool> entered{};
            mutable std::atomic<bool> release{};
            mutable std::atomic<bool> completed{};
        };

        /** @brief Bounds a test handoff between the real I/O worker and owner thread. */
        void WaitForReadSignal(const std::atomic<bool> &signal) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
            while (!signal.load() && std::chrono::steady_clock::now() < deadline)
                std::this_thread::yield();
            REQUIRE(signal.load());
        }

        /** @brief Simulates successive owner frames while actual uncancellable reads drain in the regression. */
        Result<StreamingCellOperation> PollNextFrame(StreamingCellDirectionOwner &owner, const StreamingSchedulerAdmissionLedger &scheduler,
                                                     std::uint64_t &frame) {
            auto budget = StreamingOwnerFrameBudget::Create({scheduler.Owner(), IdentityFrom<StreamingOwnerWorkRevision>(1),
                                                             IdentityFrom<StreamingOwnerFrameId>(++frame), 2000000, 1})
                              .Value();
            return owner.PollRetirement(budget, 0);
        }

        /** @brief Polls the exact retirement owner until the delayed worker's result can be consumed. */
        void DrainAfterRead(StreamingCellDirectionOwner &owner, const StreamingSchedulerAdmissionLedger &scheduler, std::uint64_t &frame) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
            while (!owner.Operation().IsTerminal() && std::chrono::steady_clock::now() < deadline) {
                REQUIRE(PollNextFrame(owner, scheduler, frame).HasValue());
                std::this_thread::yield();
            }
            REQUIRE(owner.Operation().IsTerminal());
        }

        class AssetRetirementParticipant final : public IStreamingCellRetirementParticipant {
        public:
            explicit AssetRetirementParticipant(bool &published) : published_(published) {}

            void Start(StreamingCellAssetRequest request) {
                request_.emplace(std::move(request));
            }

            StreamingCellActivationRequirement Requirement() const noexcept override {
                return {IdentityFrom<StreamingRuntimeServiceId>(1), IdentityFrom<StreamingRuntimeServiceRevision>(1)};
            }

            StreamingCellOperationHandle Operation() const noexcept override {
                return CandidateTestSupport::Operation();
            }

            void RevokeAccess() noexcept override {
                if (request_)
                    static_cast<void>(request_->RequestCancel());
            }

            void BeginRetirement() noexcept override {}

            std::uint64_t MaximumRetirementNanoseconds() const noexcept override {
                return 1000000;
            }

            Result<std::optional<StreamingCellRetirementAcknowledgement>> PollRetirement() override {
                if (!request_)
                    return Result<std::optional<StreamingCellRetirementAcknowledgement>>::Success(
                        StreamingCellRetirementAcknowledgement{Requirement(), Operation()});
                const auto state = request_->State();
                if (state == StreamingCellAssetRequestState::Loading || state == StreamingCellAssetRequestState::Cancelling)
                    return Result<std::optional<StreamingCellRetirementAcknowledgement>>::Success(std::nullopt);
                if (!consumed_) {
                    auto result = request_->TakeResult();
                    published_ = result.HasValue();
                    consumed_ = true;
                }
                return Result<std::optional<StreamingCellRetirementAcknowledgement>>::Success(
                    StreamingCellRetirementAcknowledgement{Requirement(), Operation()});
            }

        private:
            bool &published_;
            std::optional<StreamingCellAssetRequest> request_;
            bool consumed_{};
        };

        struct ReleaseRead final {
            const DelayedProvider &provider;

            ~ReleaseRead() {
                provider.release.store(true);
            }
        };
    }  // namespace

    TEST_CASE("Cell asset publication drains late successes against the current owner exactly once",
              "[unit][world_streaming][asset_request][stale]") {
        using namespace WorldStreamingErrors;
        RequestFixture fixture;
        Assets::AssetRegistry registry;
        fixture.registry = PublishRecords(registry, fixture.ids);
        DelayedProvider provider;
        LoadHarness loads{provider, 1};
        ReleaseRead release{provider};
        auto request = Submit(loads, fixture).Value();
        WaitForReadSignal(provider.entered);
        auto current = PreparingLoad(Operation());
        auto id = AssetRequestContext().request;
        auto snapshot = registry.Snapshot();
        RequireError(request.TakeCurrentResult(id, current, snapshot), CellAssetRequestNotReady);

        SECTION("a new cell generation owns the same operation number") {
            current = PreparingLoad(Operation(IdentityFrom<StreamingGeneration>(2)));
        }
        SECTION("the world epoch changed") {
            auto handle = Operation();
            handle.fence.epoch = IdentityFrom<PartitionEpoch>(2);
            current = PreparingLoad(handle);
        }
        SECTION("the owner replaced the request within one cell load") {
            id = IdentityFrom<StreamingCellAssetRequestId>(4);
        }
        SECTION("a matching handle is already retiring") {
            current = current.Advance(Operation(), StreamingCellOperationTransition::Replace).Value();
        }
        SECTION("the registry republished the same assets") {
            snapshot = PublishRecords(registry, fixture.ids);
            REQUIRE(snapshot.Revision() != fixture.registry.Revision());
        }
        SECTION("a replacement registry reused the same revision") {
            snapshot = Registry(fixture.ids);
            REQUIRE(snapshot.Revision() == fixture.registry.Revision());
        }

        provider.release.store(true);
        WaitTerminal(request);
        REQUIRE(request.State() == StreamingCellAssetRequestState::Ready);
        RequireError(request.TakeCurrentResult(id, current, snapshot), CellAssetRequestStale);
        RequireError(request.TakeResult(), CellAssetRequestConsumed);
    }

    TEST_CASE("Cell asset publication rejects invalid authority without consuming ready bytes",
              "[unit][world_streaming][asset_request][lifecycle]") {
        using namespace WorldStreamingErrors;
        RequestFixture fixture;
        Assets::MemoryAssetProvider provider;
        for (const auto id : fixture.ids)
            provider.Insert(id, {1});
        LoadHarness loads{provider, 1};
        auto request = Submit(loads, fixture).Value();
        WaitTerminal(request);
        const auto current = PreparingLoad(Operation());
        const auto id = AssetRequestContext().request;
        RequireError(request.TakeCurrentResult({}, current, fixture.registry), CellAssetRequestInvalid);
        RequireError(request.TakeCurrentResult(id, current, {}), CellAssetRequestInvalid);
        const auto snapshot = fixture.registry;
        const auto result = request.TakeCurrentResult(id, current, snapshot);
        REQUIRE(result.HasValue());
        REQUIRE(result.Value().assets.size() == fixture.ids.size());
        RequireError(request.TakeCurrentResult(id, current, snapshot), CellAssetRequestConsumed);

        auto cancelled = Submit(loads, fixture).Value();
        WaitTerminal(cancelled);
        REQUIRE(cancelled.RequestCancel().HasValue());
        const auto retiring = current.Advance(Operation(), StreamingCellOperationTransition::Shutdown).Value();
        RequireError(cancelled.TakeCurrentResult(id, retiring, snapshot), CellAssetRequestCancelled);
    }

    TEST_CASE("Direction reversal drains actual uncancellable asset work before releasing scheduler capacity",
              "[unit][world_streaming][asset_request][direction][lifecycle]") {
        RequestFixture fixture;
        DelayedProvider provider;
        LoadHarness loads{provider, 1};
        auto scheduler = RetirementScheduler();
        std::uint64_t frame{};
        const auto operation = StreamingCellOperation::Create(CandidateTestSupport::Operation(), StreamingCellOperationKind::Load).Value();
        std::vector<std::unique_ptr<IStreamingCellRetirementParticipant>> participants;
        bool published{};
        auto adapter = std::make_unique<AssetRetirementParticipant>(published);
        auto &assets = *adapter;
        participants.push_back(std::move(adapter));
        auto owner = StreamingCellDirectionOwner::Create(scheduler,
                                                         {operation, IdentityFrom<StreamingCellDemandRevision>(1),
                                                          StreamingDesiredResidency::Loaded, 1, 5},
                                                         participants)
                         .Value();
        ReleaseRead release{provider};
        REQUIRE(owner.Advance(owner.Operation(), StreamingCellOperationTransition::BeginPreparation).HasValue());
        REQUIRE(scheduler.ReservedCapacityUnits() == 5);
        assets.Start(Submit(loads, fixture).Value());
        WaitForReadSignal(provider.entered);
        REQUIRE(owner
                    .UpdateDemand(operation.Handle(), IdentityFrom<StreamingCellDemandRevision>(1),
                                  IdentityFrom<StreamingCellDemandRevision>(2), StreamingDesiredResidency::Unloaded)
                    .HasValue());
        REQUIRE(PollNextFrame(owner, scheduler, frame).Value().State() == StreamingCellOperationState::Retiring);
        REQUIRE(scheduler.ReservedCapacityUnits() == 5);
        REQUIRE(owner
                    .UpdateDemand(operation.Handle(), IdentityFrom<StreamingCellDemandRevision>(2),
                                  IdentityFrom<StreamingCellDemandRevision>(3), StreamingDesiredResidency::Loaded)
                    .HasValue());
        provider.release.store(true);
        DrainAfterRead(owner, scheduler, frame);
        REQUIRE(owner.TakeTerminalResult().Value().Outcome() == StreamingCellOperationOutcome::Cancelled);
        REQUIRE(scheduler.ReservedCapacityUnits() == 0);
        REQUIRE(owner.RequiresFreshAttempt());
        REQUIRE_FALSE(published);
    }

    namespace {
        /** @brief Two independently prepared destinations refer to the same third cell in one partition. */
        CookedWorldIndexManifest OverlappingManifest() {
            const auto original = Manifest();
            const auto &world = original.Descriptor();
            auto descriptor = WorldPartitionDescriptor::Create(world.Version(), world.Partition(), world.Bounds(), world.Grid(),
                                                               world.Layers(), world.Cells(), {2, 4, 16})
                                  .Value();
            const std::array shared{Cell(2)};
            const std::array cells{CookedWorldCellManifestCandidate{Cell(), 48, 128, 99, Hash(), shared},
                                   CookedWorldCellManifestCandidate{Cell(1), 48, 128, 99, Hash(8), shared},
                                   CookedWorldCellManifestCandidate{Cell(2), 1, 1, 2, Hash(9), {}}};
            auto manifest = CookedWorldIndexManifest::Create(std::move(descriptor), cells, {3, 1, 2, 257, 97});
            REQUIRE(manifest.HasValue());
            return std::move(manifest).Value();
        }

        /** @brief Delay only the departing cell. Its late success must be suppressed when service shutdown cancels it. */
        struct HandoffProvider final : KnownAssetProvider {
            mutable std::atomic<bool> entered{};
            mutable std::atomic<bool> cancelled{};
            mutable std::atomic<unsigned> sharedReads{};

            Result<std::vector<std::uint8_t>> Load(Assets::AssetId id, const CancellationToken &stop) const override {
                if (id == Asset(4)) {
                    entered.store(true);
                    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{10};
                    while (!stop.IsCancellationRequested() && std::chrono::steady_clock::now() < deadline)
                        std::this_thread::yield();
                    cancelled.store(stop.IsCancellationRequested());
                }
                if (id == Asset(6))
                    ++sharedReads;
                return Result<std::vector<std::uint8_t>>::Success({id.Bytes().back()});
            }
        };
    }  // namespace

    TEST_CASE("A destination retains its shared asset while shutdown drains a late departing cell",
              "[unit][world_streaming][asset_request][shutdown][handoff]") {
        const auto manifest = OverlappingManifest();
        const auto registry = Registry(std::array{Asset(4), Asset(5), Asset(6)});
        auto context = Context();
        context.operation.fence.cell = Cell(1);
        const auto payloads = Payloads();
        auto header = Header(payloads);
        header.cell = Cell(1);
        header.artifactHash = Hash(8);
        const auto destination = PrepareStreamingCellCandidate(manifest, context, header);
        REQUIRE(destination.HasValue());
        auto next = AssetRequestContext();
        next.request = IdentityFrom<StreamingCellAssetRequestId>(4);
        next.operation = context.operation;
        const auto retained = [&] {
            HandoffProvider provider;
            LoadHarness loads{provider, 2, 4};
            auto origin = RequestStreamingCellAssets(loads.Service(), registry, manifest, Candidate(manifest), AssetRequestContext());
            REQUIRE(origin.HasValue());
            auto departing = std::move(origin).Value();
            WaitForReadSignal(provider.entered);
            auto submitted = RequestStreamingCellAssets(loads.Service(), registry, manifest, destination.Value(), next);
            REQUIRE(submitted.HasValue());
            auto arriving = std::move(submitted).Value();
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
            while ((arriving.State() == StreamingCellAssetRequestState::Loading || provider.sharedReads.load() < 2) &&
                   std::chrono::steady_clock::now() < deadline)
                std::this_thread::yield();
            REQUIRE(provider.sharedReads.load() == 2);
            REQUIRE(departing.State() == StreamingCellAssetRequestState::Loading);
            auto batch = arriving.TakeCurrentResult(next.request, PreparingLoad(next.operation), registry);
            REQUIRE(batch.HasValue());
            loads.Service().Shutdown();
            loads.Service().Shutdown();
            REQUIRE(provider.cancelled.load());
            CHECK(departing.State() == StreamingCellAssetRequestState::Cancelled);
            const auto late = departing.TakeResult();
            REQUIRE(late.HasError());
            CHECK(late.ErrorValue().code.Value() == "asset.load.cancelled");
            RequireError(departing.TakeResult(), WorldStreamingErrors::CellAssetRequestConsumed);
            const auto retry = RequestStreamingCellAssets(loads.Service(), registry, manifest, destination.Value(), next);
            REQUIRE(retry.HasError());
            CHECK(retry.ErrorValue().code.Value() == "asset.load.shutdown");
            return std::move(batch).Value();
        }();
        CHECK(retained.request == next.request);
        CHECK(retained.operation == next.operation);
        REQUIRE(retained.assets.size() == 2);
        CHECK(retained.assets[0].asset == Asset(5));
        CHECK(retained.assets[0].bytes == std::vector<std::uint8_t>{5});
        CHECK(retained.assets[1].asset == Asset(6));
        CHECK(retained.assets[1].bytes == std::vector<std::uint8_t>{6});
    }

    TEST_CASE("Scheduler shutdown rejects a late asset worker completion and drains the exact load once",
              "[unit][world_streaming][asset_request][shutdown][lifecycle]") {
        using Transition = StreamingCellOperationTransition;
        using namespace WorldStreamingErrors;
        RequestFixture fixture;
        DelayedProvider provider;
        LoadHarness loads{provider, 1};
        auto scheduler = RetirementScheduler();
        std::uint64_t frame{};
        const auto operation = StreamingCellOperation::Create(CandidateTestSupport::Operation(), StreamingCellOperationKind::Load).Value();
        std::vector<std::unique_ptr<IStreamingCellRetirementParticipant>> participants;
        bool published{};
        auto adapter = std::make_unique<AssetRetirementParticipant>(published);
        auto &assets = *adapter;
        participants.push_back(std::move(adapter));
        auto owner = StreamingCellDirectionOwner::Create(scheduler,
                                                         {operation, IdentityFrom<StreamingCellDemandRevision>(1),
                                                          StreamingDesiredResidency::Loaded, 1, 5},
                                                         participants)
                         .Value();
        // Release a blocked provider before tearing down the direction owner or joining the real worker on assertion failure.
        ReleaseRead release{provider};
        const auto preparing = owner.Advance(owner.Operation(), Transition::BeginPreparation);
        REQUIRE(preparing.HasValue());
        assets.Start(Submit(loads, fixture).Value());
        WaitForReadSignal(provider.entered);

        scheduler.BeginShutdown();
        CHECK(scheduler.State() == StreamingSchedulerAdmissionState::Draining);
        RequireError(scheduler.TryAdmit(operation, 1, scheduler.Limits().concurrency.revision), SchedulerLifecycleUnavailable);
        RequireError(owner.Advance(preparing.Value(), Transition::Complete), CellDirectionLifecycleUnavailable);
        REQUIRE(owner.Interrupt(operation.Handle(), Transition::Shutdown).HasValue());
        REQUIRE(owner.Interrupt(operation.Handle(), Transition::Cancel).HasValue());
        const auto pending = PollNextFrame(owner, scheduler, frame);
        REQUIRE(pending.HasValue());
        CHECK(pending.Value().State() == StreamingCellOperationState::Retiring);
        CHECK(scheduler.ReservedCount() == 1);
        CHECK(scheduler.ReservedCapacityUnits() == 5);
        CHECK_FALSE(provider.completed.load());
        RequireError(owner.TakeTerminalResult(), CellDirectionLifecycleUnavailable);

        provider.release.store(true);
        WaitForReadSignal(provider.completed);
        RequireError(owner.Advance(preparing.Value(), Transition::Complete), CellDirectionStale);
        CHECK(scheduler.ReservedCapacityUnits() == 5);
        DrainAfterRead(owner, scheduler, frame);
        const auto terminal = owner.TakeTerminalResult();
        REQUIRE(terminal.HasValue());
        CHECK(terminal.Value().Outcome() == StreamingCellOperationOutcome::Shutdown);
        CHECK_FALSE(published);
        CHECK_FALSE(owner.RequiresFreshAttempt());
        RequireError(owner.TakeTerminalResult(), CellDirectionLifecycleUnavailable);
        RequireError(owner.TakeSucceededParticipants(), CellDirectionLifecycleUnavailable);
        CHECK(scheduler.State() == StreamingSchedulerAdmissionState::Closed);
        CHECK(scheduler.ReservedCount() == 0);
        CHECK(scheduler.ReservedCapacityUnits() == 0);
    }

    TEST_CASE("Packaged cell reads reject missing content before any child admission",
              "[unit][world_streaming][asset_request][package_chunk]") {
        PackageRequestFixture package;
        auto states = package.installedStates;
        states[1].state = WorldPackageChunkState::Downloadable;
        const auto missing = WorldPackageAvailabilitySnapshot::Create(package.assignment, package.revision, states).Value();
        BlockingProvider blocked;
        LoadHarness loads{blocked, 1};
        RequireError(RequestStreamingCellAssets(loads.Service(), package.cell.registry, package.cell.manifest, package.cell.candidate,
                                                AssetRequestContext(), {package.assignment, missing, package.context}),
                     WorldStreamingErrors::PackageChunkContentMissing);
        REQUIRE_FALSE(blocked.entered.load());
    }

    TEST_CASE("Packaged cell reads preserve ordinary request cancellation and shutdown admission",
              "[unit][world_streaming][asset_request][package_chunk]") {
        PackageRequestFixture package;
        Assets::MemoryAssetProvider provider;
        for (const auto id : package.cell.ids)
            provider.Insert(id, {1});
        LoadHarness loads{provider, 1};
        auto context = package.context;
        context.lifecycle = WorldPackageContentLifecycle::Closed;
        RequireError(RequestStreamingCellAssets(loads.Service(), package.cell.registry, package.cell.manifest, package.cell.candidate,
                                                AssetRequestContext(), {package.assignment, package.installed, context}),
                     WorldStreamingErrors::PackageChunkLifecycleUnavailable);
        auto admitted = RequestStreamingCellAssets(loads.Service(), package.cell.registry, package.cell.manifest, package.cell.candidate,
                                                   AssetRequestContext(), {package.assignment, package.installed, package.context});
        REQUIRE(admitted.HasValue());
        auto request = std::move(admitted).Value();
        WaitTerminal(request);
        REQUIRE(request.RequestCancel().HasValue());
        RequireError(request.TakeResult(), WorldStreamingErrors::CellAssetRequestCancelled);
        auto success = RequestStreamingCellAssets(loads.Service(), package.cell.registry, package.cell.manifest, package.cell.candidate,
                                                  AssetRequestContext(), {package.assignment, package.installed, package.context})
                           .Value();
        WaitTerminal(success);
        auto batch = success.TakeCurrentResult(AssetRequestContext().request, PreparingLoad(Operation()), package.cell.registry);
        REQUIRE(batch.HasValue());
        REQUIRE(batch.Value().assets.size() == 3);
    }

    TEST_CASE("Packaged cell reads reject replaced epochs and exact artifact metadata",
              "[unit][world_streaming][asset_request][package_chunk]") {
        PackageRequestFixture package;
        Assets::MemoryAssetProvider provider;
        LoadHarness loads{provider, 1};
        auto foreignBinding = package.binding;
        foreignBinding.epoch = IdentityFrom<PartitionEpoch>(2);
        const auto foreign =
            WorldPackageChunkAssignment::Create(package.cell.manifest, package.plan, foreignBinding, Hash(20), {3, 2, 3, 8}).Value();
        const auto foreignSnapshot = WorldPackageAvailabilitySnapshot::Create(foreign, package.revision, package.installedStates).Value();
        RequireError(RequestStreamingCellAssets(loads.Service(), package.cell.registry, package.cell.manifest, package.cell.candidate,
                                                AssetRequestContext(),
                                                {foreign,
                                                 foreignSnapshot,
                                                 {foreignBinding, package.revision, WorldPackageContentLifecycle::Active}}),
                     WorldStreamingErrors::PackageChunkStale);
        const auto &descriptor = package.cell.manifest.Descriptor();
        auto cloned = WorldPartitionDescriptor::Create(descriptor.Version(), descriptor.Partition(), descriptor.Bounds(), descriptor.Grid(),
                                                       descriptor.Layers(), descriptor.Cells(), {2, 4, 16})
                          .Value();
        std::vector<CookedWorldCellManifestCandidate> changedCells;
        for (std::size_t index{}; index < package.cell.manifest.Cells().size(); ++index) {
            const auto &cell = package.cell.manifest.Cells()[index];
            changedCells.push_back({cell.cell, cell.uncompressedSize, cell.compressedSize, cell.payloadCrc32,
                                    index == 0 ? Hash(30) : cell.artifactHash, package.cell.manifest.HardDependencies(index)});
        }
        const auto changedManifest = CookedWorldIndexManifest::Create(std::move(cloned), changedCells, {4, 4, 4, 256, 256}).Value();
        const auto changed =
            WorldPackageChunkAssignment::Create(changedManifest, package.plan, package.binding, Hash(20), {3, 2, 3, 8}).Value();
        const auto changedSnapshot = WorldPackageAvailabilitySnapshot::Create(changed, package.revision, package.installedStates).Value();
        RequireError(RequestStreamingCellAssets(loads.Service(), package.cell.registry, package.cell.manifest, package.cell.candidate,
                                                AssetRequestContext(), {changed, changedSnapshot, package.context}),
                     WorldStreamingErrors::PackageChunkStale);
    }
}  // namespace Horo::WorldStreaming
