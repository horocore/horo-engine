#include "Horo/Foundation/JobSystem.h"
#include "Horo/VirtualTexture/PageProviderSlot.h"
#include "PageProviderFixture.h"

#include <algorithm>
#include <mutex>
#include <new>

namespace Horo::VirtualTexture::Tests {
    namespace {
        enum class Fault {
            None,
            Corrupt,
            Allocation,
            Cancel
        };

        struct ReadStep final {
            Assets::AssetId asset;
            Fault fault{};
        };

        /** @brief Records only bounded read identities. Replay uses a fresh publication and verifies every request in order. */
        struct ReadTrace final {
            std::array<ReadStep, 16> steps{};
            std::size_t count{};
        };

        class ScriptedPublication final : public Assets::IAssetProvider {
        public:
            explicit ScriptedPublication(const Assets::IAssetProvider &source, const ReadTrace *script = nullptr)
                : source_(source), script_(script) {}

            Result<bool> Exists(Assets::AssetId id, const CancellationToken &stop) const override {
                return source_.Exists(id, stop);
            }

            Result<std::vector<std::uint8_t>> Load(Assets::AssetId id, const CancellationToken &stop) const override {
                using Return = Result<std::vector<std::uint8_t>>;
                std::scoped_lock lock{mutex_};
                const auto index = trace.count;
                if (index >= trace.steps.size() || (script_ && script_->count > trace.steps.size()))
                    return Return::Failure(MakeError(ImportErrors::Capacity));
                if (script_ && (index >= script_->count || script_->steps[index].asset != id))
                    return Return::Failure(MakeError(ImportErrors::Stale));
                const auto step = script_ ? script_->steps[index] : ReadStep{id};
                trace.steps[trace.count++] = step;
                if (step.fault == Fault::Allocation)
                    throw std::bad_alloc{};
                auto result = source_.Load(id, stop);
                if (result.HasError())
                    return result;
                if (step.fault == Fault::Cancel)
                    cancellation.RequestCancellation();
                auto bytes = std::move(result).Value();
                if (step.fault == Fault::Corrupt && !bytes.empty())
                    bytes.back() ^= 1;
                return Return::Success(std::move(bytes));
            }

            mutable CancellationSource cancellation;
            mutable ReadTrace trace;  // Inspected after the synchronous preparation returns.

        private:
            const Assets::IAssetProvider &source_;
            const ReadTrace *script_;
            mutable std::mutex mutex_;
        };
    }  // namespace

    TEST_CASE("Captured publication reads replay failures at every envelope without replacing the active texture",
              "[vtx][provider][replay]") {
        ProviderFixture fixture;
        Assets::MemoryAssetProvider source;
        fixture.Publish(source);
        const auto selection = fixture.Selection();
        PageProviderSlot slot{selection.asset, fixture.limits, 2 * selection.maximumGenerationBytes};
        ScriptedPublication capture{source};
        auto first = slot.Begin(selection).Value();
        REQUIRE(first.Prepare(capture).HasValue());
        const auto original = slot.Commit(std::move(first), selection).Value();
        REQUIRE(capture.trace.count == fixture.generation->packs.size() + 1);
        fixture.request.generation = original;
        auto delayed = slot.Current()->BeginRead(fixture.request).Value();
        REQUIRE(slot.Current()->BeginRead(fixture.request).HasError());

        Assets::MemoryAssetProvider fresh;
        fixture.Publish(fresh);
        for (std::size_t index = 0; index < capture.trace.count; ++index) {
            constexpr std::array faults{std::pair{Fault::Allocation, &ImportErrors::Capacity},
                                        std::pair{Fault::Corrupt, &ImportErrors::Stale}, std::pair{Fault::Cancel, &ExtractionCancelled}};
            for (const auto &[fault, reason] : faults) {
                CAPTURE(index, fault);
                auto script = capture.trace;
                script.steps[index].fault = fault;
                ScriptedPublication replay{fresh, &script};
                auto candidate = slot.Begin(selection, replay.cancellation.Token()).Value();
                const auto prepared = candidate.Prepare(replay);
                REQUIRE(prepared.HasError());
                CHECK(prepared.ErrorValue().code.Value() == reason->code.Value());
                CHECK(replay.trace.count == index + 1);
                CHECK(slot.Commit(std::move(candidate), selection).HasError());
                CHECK(slot.Current()->Identity() == original);
            }
        }
        ScriptedPublication retry{fresh, &capture.trace};
        auto replacement = slot.Begin(selection).Value();
        REQUIRE(replacement.Prepare(retry).HasValue());
        CHECK(retry.trace.count == capture.trace.count);
        REQUIRE(slot.Commit(std::move(replacement), selection).HasValue());
        CHECK(slot.Current()->Identity() != original);
        CHECK(slot.Begin(selection).HasError());
        CHECK(delayed.Complete().HasError());
        CHECK(slot.Begin(selection).HasValue());
    }

    TEST_CASE("Replayed replacement fences a delayed worker before decode and delivery", "[vtx][provider][replay]") {
        ProviderFixture fixture;
        Assets::MemoryAssetProvider source;
        fixture.Publish(source);
        const auto selection = fixture.Selection();
        PageProviderSlot slot{selection.asset, fixture.limits, 2 * selection.maximumGenerationBytes};
        ScriptedPublication capture{source};
        auto first = slot.Begin(selection).Value();
        REQUIRE(first.Prepare(capture).HasValue());
        fixture.request.generation = slot.Commit(std::move(first), selection).Value();

        // A zero-worker queue fixes the exact point of replacement without sleeps or native fences.
        JobSystem jobs{{.workerCount = 0, .maxQueuedJobs = 1}};
        auto delayed = slot.Current()->ReadAsync(jobs, fixture.request).Value();
        REQUIRE(delayed.Snapshot()->state == JobState::Queued);
        ScriptedPublication replay{source, &capture.trace};
        auto next = slot.Begin(selection).Value();
        REQUIRE(next.Prepare(replay).HasValue());
        REQUIRE(replay.trace.count == capture.trace.count);
        const auto current = slot.Commit(std::move(next), selection).Value();
        REQUIRE(current != fixture.request.generation);
        REQUIRE(slot.Begin(selection).HasError());
        SECTION("owner observes replacement before worker dispatch") {}
        SECTION("worker observes replacement before owner delivery") {
            jobs.Shutdown(ShutdownPolicy::Drain);
            REQUIRE(delayed.Snapshot()->terminalResult);
        }
        const auto stale = delayed.Poll(*slot.Current(), fixture.request);
        REQUIRE(stale.HasError());
        CHECK(stale.ErrorValue().code.Value() == ImportErrors::Stale.code.Value());
        CHECK_FALSE(delayed.Snapshot());
        CHECK(slot.Begin(selection).HasValue());
        fixture.request.generation = current;
        CHECK(slot.Current()->BeginRead(fixture.request).Value().Complete().HasValue());
        slot.Shutdown();
        CHECK(slot.Drained());
    }

    TEST_CASE("Publication replay rejects unexpected, truncated and oversized scripts before reading", "[vtx][provider][replay]") {
        ProviderFixture fixture;
        Assets::MemoryAssetProvider source;
        fixture.Publish(source);
        ReadTrace script;
        SECTION("missing first read") {}
        SECTION("unexpected artifact") {
            script.steps[script.count++].asset = fixture.generation->packs.front().id;
        }
        SECTION("excessive length") {
            script.count = script.steps.size() + 1;
        }
        ScriptedPublication replay{source, &script};
        const auto result = PageProvider::Open(replay, fixture.Selection(), fixture.limits);
        REQUIRE(result.HasError());
        const auto &reason = script.count > script.steps.size() ? ImportErrors::Capacity : ImportErrors::Stale;
        CHECK(ErrorChainContains(result.ErrorValue(), reason.domain, reason.code));
        CHECK(replay.trace.count == 0);
    }

    TEST_CASE("Texture provider churn retires every held page under an exact two-generation budget", "[vtx][provider][churn]") {
        ProviderFixture fixture;
        constexpr std::size_t edge = 1024;
        constexpr std::size_t page = 64;
        constexpr std::size_t across = edge / page;
        constexpr std::size_t pages = across * across;
        constexpr std::size_t slots = 4;
        fixture.limits.maximumOutstanding = slots;
        fixture.profile.maxDimension = edge;
        fixture.profile.maxSourceBytes = edge * edge;
        fixture.profile.maxPages = pages;
        fixture.source.width = fixture.source.height = edge;
        fixture.source.settings.mips = MipPolicy::BaseOnly;
        fixture.options.maximumRawBytes = edge * edge;
        fixture.options.maximumArtifactBytes = 2 * edge * edge;
        fixture.options.pagesPerPack = 32;
        std::vector<std::byte> pixels(edge * edge);
        fixture.source.pixels = pixels;
        std::array<Assets::MemoryAssetProvider, 2> publications;
        std::array<PageOpenRequest, 2> selections;
        for (std::size_t variant = 0; variant < publications.size(); ++variant) {
            for (std::size_t i = 0; i < pixels.size(); ++i) {
                const auto index = i / edge / page * across + (i % edge) / page;
                pixels[i] = static_cast<std::byte>(index ^ variant);
            }
            const auto revision = ++fixture.source.sourceRevision;
            fixture.generation = CookPageGeneration(fixture.source, revision, fixture.profile, fixture.options, fixture.cache).Value();
            REQUIRE(fixture.generation->pages.size() == pages);
            REQUIRE(fixture.generation->packs.size() == 8);
            fixture.Publish(publications[variant]);
            selections[variant] = fixture.Selection();
        }

        PageProviderSlot slot{fixture.source.asset, fixture.limits,
                              selections[0].maximumGenerationBytes + selections[1].maximumGenerationBytes};
        std::optional<PageReadHandle> retired;
        std::optional<PageReadResult> old;
        std::uint64_t operation{};
        for (std::size_t epoch = 0; epoch < 8; ++epoch) {
            const auto variant = epoch % publications.size();
            const auto &selection = selections[variant];
            ScriptedPublication trace{publications[variant]};
            auto candidate = slot.Begin(selection).Value();
            REQUIRE(candidate.Prepare(trace).HasValue());
            const auto identity = slot.Commit(std::move(candidate), selection).Value();
            REQUIRE(trace.trace.count == 9);
            const auto active = slot.Current();
            if (retired) {
                REQUIRE(slot.Begin(selection).HasError());
                REQUIRE(retired->Complete().HasError());
                REQUIRE_FALSE(active->Matches(old->Request(), *old));
            }
            for (std::size_t batch = 0; batch < pages; batch += slots) {
                std::array<std::optional<PageReadHandle>, slots> reads;
                std::array<PageReadRequest, slots> requests;
                for (std::size_t i = 0; i < slots; ++i) {
                    // A stride coprime to 256 traverses each page once in a discontinuous order.
                    const auto index = ((batch + i) * 113 + epoch) % pages;
                    const PageCoordinate coordinate{0, static_cast<std::uint32_t>(index % across),
                                                    static_cast<std::uint32_t>(index / across)};
                    requests[i] = {identity, coordinate, ++operation, page * page};
                    reads[i] = active->BeginRead(requests[i]).Value();
                }
                auto overflow = requests.front();
                overflow.operation = ++operation;
                const auto denied = active->BeginRead(overflow);
                REQUIRE(denied.HasError());
                REQUIRE(denied.ErrorValue().code.Value() == PageReadErrors::Busy.code.Value());
                for (std::size_t i = slots; i-- > 0;) {
                    auto result = reads[i]->Complete().Value();
                    REQUIRE(active->Matches(requests[i], result));
                    const auto coordinate = requests[i].page;
                    const auto value = static_cast<std::byte>((coordinate.y * across + coordinate.x) ^ variant);
                    REQUIRE(std::ranges::all_of(result.bytes, [value](std::byte pixel) {
                        return pixel == value;
                    }));
                    old = std::move(result);
                }
            }
            REQUIRE(trace.trace.count == 9);
            retired = active->BeginRead({identity, {}, ++operation, page * page}).Value();
        }
        slot.Shutdown();
        CHECK_FALSE(slot.Drained());
        CHECK(retired->Complete().HasError());
        CHECK(slot.Drained());
    }
}  // namespace Horo::VirtualTexture::Tests
