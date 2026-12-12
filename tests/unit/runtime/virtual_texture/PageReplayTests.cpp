#include "Horo/VirtualTexture/PageProviderSlot.h"
#include "PageProviderFixture.h"

#include <mutex>
#include <new>

namespace Horo::VirtualTexture::Tests {
    namespace {
        enum class Fault { None, Corrupt, Allocation, Cancel };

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
                                        std::pair{Fault::Corrupt, &ImportErrors::Stale},
                                        std::pair{Fault::Cancel, &ExtractionCancelled}};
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

    TEST_CASE("Publication replay rejects unexpected, truncated and oversized scripts before reading",
              "[vtx][provider][replay]") {
        ProviderFixture fixture;
        Assets::MemoryAssetProvider source;
        fixture.Publish(source);
        ReadTrace script;
        SECTION("missing first read") {}
        SECTION("unexpected artifact") { script.steps[script.count++].asset = fixture.generation->packs.front().id; }
        SECTION("excessive length") { script.count = script.steps.size() + 1; }
        ScriptedPublication replay{source, &script};
        const auto result = PageProvider::Open(replay, fixture.Selection(), fixture.limits);
        REQUIRE(result.HasError());
        const auto &reason = script.count > script.steps.size() ? ImportErrors::Capacity : ImportErrors::Stale;
        CHECK(ErrorChainContains(result.ErrorValue(), reason.domain, reason.code));
        CHECK(replay.trace.count == 0);
    }
}  // namespace Horo::VirtualTexture::Tests
