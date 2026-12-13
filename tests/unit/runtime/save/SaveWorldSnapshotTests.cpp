#include "AllocationProbe.h"
#include "Horo/Runtime/Save/SaveWorldSnapshot.h"
#include "SaveCaptureSnapshotTestUtils.h"

#include <array>
#include <future>

namespace Horo::Runtime {
    namespace {
        using namespace CaptureTestSupport;
        constexpr SaveWorldSnapshotLimits Limits{2, 4, 12, 1};
        constexpr SaveWorldGeneration First{{41}, 7, 12};
        constexpr SaveWorldGeneration Next{{42}, 7, 13};
        constexpr std::array Initial{std::byte{1}, std::byte{2}};
        constexpr std::array Pages{SaveWorldPage{0, Initial}, SaveWorldPage{1, Initial}};

        TEST_CASE("Detached world encoding survives publication and owner shutdown", "[unit][save][capture][world]") {
            CanonicalStateParticipantRegistry registry;
            const auto record = Test::Id<SaveRecordId>(22);
            Register(registry, Descriptor("world.capture", {record}), std::make_shared<int>());
            const auto participants = registry.Snapshot().Value();
            auto source = Provenance(participants);
            std::future<bool> encoded;
            std::promise<void> resume;
            std::promise<void> started;
            {
                auto world = SaveWorldSnapshot::Create(Limits).Value();
                auto bytes = Initial;
                REQUIRE(world.Publish(First, std::array{SaveWorldPage{0, bytes}, Pages[1]}).HasValue());
                bytes.fill(std::byte{9});
                auto builder = RuntimeSaveCaptureBuilder::Create(source, participants).Value();
                REQUIRE(builder.AddImmutableRecord(CaptureRecord("world.capture", record), world.Pin(source).Value()).HasValue());
                auto startedRead = started.get_future();
                encoded = std::async(std::launch::async, [snapshot = builder.Seal().Value(), ready = resume.get_future(),
                                                          signal = std::move(started)]() mutable {
                    const auto &payload = snapshot.Records().front();
                    const auto before = payload.Segment(0).front();
                    signal.set_value();
                    ready.wait();
                    return before == Initial.front() && payload.Segment(1).back() == Initial.back() && payload.ByteLength() == 4;
                });
                startedRead.get();
                REQUIRE(world.Publish(Next, std::array{SaveWorldPage{0, bytes}, SaveWorldPage{1, bytes}}).HasValue());
                RequireError(world.Pin(source), SaveErrors::GenerationStale);
                source.epoch = Next.epoch;
                source.sceneRevision = Next.sceneRevision;
                RequireError(world.Pin(source), SaveErrors::CaptureBudgetExceeded);
            }
            resume.set_value();
            REQUIRE(encoded.get());
        }

        TEST_CASE("World capture budgets recover when the last cancelled or failed pin drops", "[unit][save][capture][world]") {
            RequireError(SaveWorldSnapshot::Create({2, 4, 11, 1}), SaveErrors::CaptureBudgetExceeded);
            auto world = SaveWorldSnapshot::Create(Limits).Value();
            auto source = Provenance(CanonicalStateParticipantRegistry{}.Snapshot().Value());
            RequireError(world.Publish(First, {}), SaveErrors::CaptureIncomplete);
            REQUIRE(world.Publish(First, Pages).HasValue());
            {
                const auto lease = world.Pin(source).Value();
                CHECK(world.Pin(source).Value() == lease);
                RequireError(world.Publish(First, {}), SaveErrors::GenerationStale);
                RequireError(world.Publish({{42}, 8, 13}, {}), SaveErrors::GenerationStale);
                RequireError(world.Publish(Next, std::array{Pages[1], Pages[1]}), SaveErrors::CaptureRecordInvalid);
                const std::array grown{std::byte{3}, std::byte{4}, std::byte{5}};
                RequireError(world.Publish(Next, std::array{SaveWorldPage{0, grown}}), SaveErrors::CaptureBudgetExceeded);
                CHECK(world.Pin(source).Value() == lease);
                REQUIRE(world.Publish(Next, std::array{SaveWorldPage{0, grown}, SaveWorldPage{1, {}}}).HasValue());
                source.epoch = Next.epoch;
                RequireError(world.Pin(source), SaveErrors::GenerationStale);
                source.sceneRevision = Next.sceneRevision;
                RequireError(world.Pin(source), SaveErrors::CaptureBudgetExceeded);
            }
            const auto next = world.Pin(source).Value();
            CHECK(next->ByteLength() == 3);
            CHECK(next->Segment(1).empty());
            CHECK(next->Segment(2).empty());
        }

        TEST_CASE("Rejected or abandoned captures release their world pin", "[unit][save][capture][world]") {
            CanonicalStateParticipantRegistry registry;
            const auto record = Test::Id<SaveRecordId>(22);
            Register(registry, Descriptor("world.capture", {record}), std::make_shared<int>());
            const auto participants = registry.Snapshot().Value();
            auto source = Provenance(participants);
            auto world = SaveWorldSnapshot::Create(Limits).Value();
            REQUIRE(world.Publish(First, Pages).HasValue());
            const auto capture = CaptureRecord("world.capture", record);
            {
                auto rejected = RuntimeSaveCaptureBuilder::Create(source, participants, {.maximumSegments = 1}).Value();
                RequireError(rejected.AddImmutableRecord(capture, world.Pin(source).Value()), SaveErrors::CaptureBudgetExceeded);
                auto cancelled = RuntimeSaveCaptureBuilder::Create(source, participants).Value();
                REQUIRE(cancelled.AddImmutableRecord(capture, world.Pin(source).Value()).HasValue());
                REQUIRE(world.Publish(Next, {}).HasValue());
                source.epoch = Next.epoch;
                source.sceneRevision = Next.sceneRevision;
                RequireError(world.Pin(source), SaveErrors::CaptureBudgetExceeded);
            }
            REQUIRE(world.Pin(source).HasValue());
        }

        TEST_CASE("World safe-point pin shares unchanged pages without copying large records", "[unit][save][capture][world]") {
            constexpr std::size_t size = 2 * 1024 * 1024;
            auto world = SaveWorldSnapshot::Create({2, size + 2, 4 * (size + 2), 2}).Value();
            const std::vector<std::byte> large(size, std::byte{5});
            REQUIRE(world.Publish(First, std::array{Pages[0], SaveWorldPage{1, large}}).HasValue());
            auto source = Provenance(CanonicalStateParticipantRegistry{}.Snapshot().Value());
            const auto old = world.Pin(source).Value();
            REQUIRE(world.Publish(Next, std::array{SaveWorldPage{0, {}}}).HasValue());
            source.epoch = Next.epoch;
            source.sceneRevision = Next.sceneRevision;
            Tests::AllocationProbe::ScopedMeasurement measurement;
            const auto next = world.Pin(source).Value();
            const auto cost = measurement.Snapshot();
            CHECK(cost.requestedBytes < 1024);
            CHECK(next->Segment(1).data() == old->Segment(1).data());
            CHECK(next->Segment(0).empty());
            CHECK(old->Segment(0).size() == 2);
        }
    }  // namespace
}  // namespace Horo::Runtime
