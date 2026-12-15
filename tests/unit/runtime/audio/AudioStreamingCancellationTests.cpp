#include "AllocationProbe.h"
#include "AudioStreamingTestFixture.h"
#include "Horo/Audio/AudioExtensionLifetime.h"

namespace Horo::Audio::StreamingTests {
    TEST_CASE("Package cancellation closes first port admission during stop and shutdown retry", "[unit][audio][streaming][stop]") {
        JobSystem jobs({.workerCount = 1});
        PackageFixture fixture;
        auto service = Service(jobs, fixture);
        const auto first = service->Admit(Request()).Value();
        const auto second = service->Admit(Request(2)).Value();
        SECTION("An explicitly stopped stream cannot acquire its first callback") {
            REQUIRE(service->Stop(second).HasValue());
            const auto closed = service->RenderPort(second);
            REQUIRE(closed.HasError());
            CHECK(closed.ErrorValue().code.Value() == AudioErrors::VoiceAdmissionClosed.code.Value());
            CHECK(service->RetainedRenderPort(first).HasValue());
        }
        SECTION("A partial shutdown cannot admit a late retirement pin") {
            auto pin = service->RetainedRenderPort(first);
            REQUIRE(pin.HasValue());
            REQUIRE(service->Shutdown().HasError());
            const auto closed = service->RetainedRenderPort(second);
            REQUIRE(closed.HasError());
            CHECK(closed.ErrorValue().code.Value() == AudioErrors::VoiceAdmissionClosed.code.Value());
        }
        REQUIRE(service->Shutdown().HasValue());
        CHECK(service->Snapshot().activeStreams == 0);
    }

    TEST_CASE("Package cancellation interrupts unpublished replacements without retiring their owners",
              "[unit][audio][streaming][stop][reload]") {
        JobSystem jobs({.workerCount = 1});
        PackageFixture fixture;
        auto service = Service(jobs, fixture);
        const auto previous = service->Admit(Request()).Value();
        REQUIRE(PumpUntil(*service, previous, 4));
        auto next = std::make_shared<PackageFixture>();
        next->holdFirstDecode.store(true);
        const auto candidate = service->StageReplacement(previous, {BorrowedCallbackContext{next.get()}, &Open, next}, Request()).Value();
        REQUIRE(Until([&] {
            service->Pump();
            return next->firstDecodeEntered.load();
        }));
        SECTION("Stop during decode") {
            REQUIRE(service->Stop(previous).HasValue());
        }
        SECTION("Detached retirement and reuse") {
            REQUIRE(service->Retire(previous).HasValue());
            const auto reused = service->Admit(Request()).Value();
            CHECK(reused.slot == previous.slot);
            CHECK(reused.generation != previous.generation);
            CHECK_FALSE(service->Snapshot(reused).Value().stopped);
        }
        REQUIRE(service->Snapshot(candidate).Value().stopped);
        REQUIRE(Until([&] {
            return next->privateCancellationObserved.load();
        }));
        CHECK_FALSE(next->privateCancellationTimedOut.load());
        CHECK(service->CommitReplacement(previous, candidate).HasError());
        CHECK(next->releases.load() == 0);
        REQUIRE(service->Retire(candidate).HasValue());
        CHECK(next->releases.load() == 1);
    }

    TEST_CASE("A failed predecessor cannot strand replacement work on the last decoder lane", "[unit][audio][streaming][reload]") {
        JobSystem jobs({.workerCount = 1});
        PackageFixture fixture;
        fixture.decodeFailure = true;
        auto service = Service(jobs, fixture, {3, 1, 1U << 20U});
        const auto previous = service->Admit(Request()).Value();
        auto next = std::make_shared<PackageFixture>();
        next->holdOpen.store(true);
        const auto candidate = service->StageReplacement(previous, {BorrowedCallbackContext{next.get()}, &Open, next}, Request()).Value();
        REQUIRE(PumpUntilFailure(*service, previous));
        CHECK(service->CommitReplacement(previous, candidate).HasError());
        REQUIRE(service->Snapshot(candidate).Value().stopped);
        CHECK_FALSE(next->opening.load());
        CHECK(service->Snapshot().activeStreams == 2);
        fixture.decodeFailure = false;
        const auto independent = service->Admit(Request(2)).Value();
        REQUIRE(PumpUntil(*service, independent, 4));
        REQUIRE(service->Retire(independent).HasValue());
        REQUIRE(service->Retire(candidate).HasValue());
        REQUIRE(service->Retire(previous).HasValue());
    }

    TEST_CASE("Worker failure interrupts an active replacement but retains its lease until retirement",
              "[unit][audio][streaming][reload]") {
        JobSystem jobs({.workerCount = 2});
        PackageFixture fixture;
        fixture.holdOpen.store(true);
        fixture.decodeFailure = true;
        auto service = Service(jobs, fixture, {2, 2, 1U << 20U});
        const auto previous = service->Admit(Request()).Value();
        auto next = std::make_shared<PackageFixture>();
        next->holdFirstDecode.store(true);
        const auto candidate = service->StageReplacement(previous, {BorrowedCallbackContext{next.get()}, &Open, next}, Request()).Value();
        service->Pump();
        REQUIRE(Until([&] {
            return next->firstDecodeEntered.load();
        }));
        fixture.holdOpen.store(false);
        REQUIRE(PumpUntilFailure(*service, previous));
        REQUIRE(service->Snapshot(candidate).Value().stopped);
        REQUIRE(Until([&] {
            return next->privateCancellationObserved.load();
        }));
        CHECK(next->releases.load() == 0);
        REQUIRE(service->Retire(candidate).HasValue());
        CHECK(next->releases.load() == 1);
        REQUIRE(service->Retire(previous).HasValue());
    }

    TEST_CASE("Package cancellation preserves the published successor and its own staged update", "[unit][audio][streaming][reload]") {
        JobSystem jobs({.workerCount = 1});
        PackageFixture fixture;
        auto service = Service(jobs, fixture, {4, 1, 1U << 20U});
        const auto previous = service->Admit(Request()).Value();
        auto next = std::make_shared<PackageFixture>();
        const AudioStreamPackageSource source{BorrowedCallbackContext{next.get()}, &Open, next};
        const auto winner = service->StageReplacement(previous, source, Request()).Value();
        REQUIRE(PumpUntil(*service, winner, 4));
        REQUIRE(service->CommitReplacement(previous, winner).HasValue());
        const auto independent = service->StageReplacement(winner, source, Request()).Value();
        const auto abandoned = service->StageReplacement(previous, source, Request()).Value();
        REQUIRE(service->Stop(previous).HasValue());
        CHECK(service->Snapshot(abandoned).Value().stopped);
        CHECK_FALSE(service->Snapshot(winner).Value().stopped);
        CHECK_FALSE(service->Snapshot(independent).Value().stopped);
        REQUIRE(PumpUntil(*service, independent, 4));
        REQUIRE(service->CommitReplacement(winner, independent).HasValue());
        REQUIRE(service->RetainedRenderPort(winner).HasValue());
        REQUIRE(service->RetainedRenderPort(independent).HasValue());
    }

    TEST_CASE("Streaming service cancellation joins package open and releases worker ownership", "[unit][audio][streaming]") {
        JobSystem jobs({.workerCount = 1});
        PackageFixture fixture;
        fixture.holdOpen.store(true);
        auto service = Service(jobs, fixture);
        auto admitted = service->Admit(Request());
        REQUIRE(admitted.HasValue());
        service->Pump();
        REQUIRE(Until([&] {
            return fixture.opening.load();
        }));
        REQUIRE(service->Stop(admitted.Value()).HasValue());
        REQUIRE(service->Retire(admitted.Value()).HasValue());
        CHECK(fixture.opens.load() == 0);
        CHECK(fixture.releases.load() == 0);
    }

    TEST_CASE("Streaming cancellation discards and releases a decoder returned by a late open", "[unit][audio][streaming]") {
        JobSystem jobs({.workerCount = 1});
        PackageFixture fixture;
        fixture.holdOpen.store(true);
        fixture.ignoreCancellation.store(true);
        fixture.openAfterCancellation = true;
        auto service = Service(jobs, fixture);
        const auto handle = service->Admit(Request()).Value();
        service->Pump();
        REQUIRE(Until([&] {
            return fixture.opening.load();
        }));
        CHECK(service->Stop(handle).HasValue());
        fixture.holdOpen.store(false);
        REQUIRE(service->Retire(handle).HasValue());
        CHECK(fixture.opens.load() == 1);
        CHECK(fixture.releases.load() == 1);
        CHECK(fixture.decodes.load() == 0);
    }

    TEST_CASE("Streaming stop cancels a published decoder blocked on its private flag", "[unit][audio][streaming]") {
        JobSystem jobs({.workerCount = 1});
        PackageFixture fixture;
        fixture.holdFirstDecode.store(true);
        auto service = Service(jobs, fixture);
        const auto handle = service->Admit(Request()).Value();
        auto port = std::move(service->RenderPort(handle)).Value();
        service->Pump();
        REQUIRE(Until([&fixture] {
            return fixture.firstDecodeEntered.load();
        }));
        REQUIRE(service->Stop(handle).HasValue());
        CallbackBlock output;
        CHECK(output.Render(port, 4).silentFrames == 4);
        REQUIRE(Until([&fixture] {
            return fixture.privateCancellationObserved.load();
        }));
        REQUIRE(service->Retire(handle).HasValue());
        CHECK_FALSE(fixture.privateCancellationTimedOut.load());
        CHECK(fixture.decodes.load() == 1);
        CHECK(fixture.releases.load() == 1);
    }

    TEST_CASE("Streaming concurrent late open and stop cannot strand a private decoder cancellation", "[unit][audio][streaming]") {
        JobSystem jobs({.workerCount = 1});
        for (std::uint32_t iteration = 0; iteration < 32; ++iteration) {
            PackageFixture fixture;
            fixture.holdOpen.store(true);
            fixture.ignoreCancellation.store(true);
            fixture.openAfterCancellation = true;
            fixture.holdFirstDecode.store(true);
            auto service = Service(jobs, fixture);
            const auto handle = service->Admit(Request()).Value();
            service->Pump();
            REQUIRE(Until([&fixture] {
                return fixture.opening.load();
            }));
            std::atomic<bool> race{};
            std::jthread opener([&fixture, &race] {
                while (!race.load())
                    std::this_thread::yield();
                fixture.holdOpen.store(false);
            });
            race.store(true);
            REQUIRE(service->Stop(handle).HasValue());
            opener.join();
            REQUIRE(service->Retire(handle).HasValue());
            CHECK_FALSE(fixture.privateCancellationTimedOut.load());
            CHECK(fixture.releases.load() == 1);
            CHECK((fixture.decodes.load() == 0 || fixture.privateCancellationObserved.load()));
        }
    }

    TEST_CASE("Streaming shutdown timeout retains storage and closes new admission until retry", "[unit][audio][streaming]") {
        JobSystem jobs({.workerCount = 1});
        PackageFixture fixture;
        fixture.holdOpen.store(true);
        fixture.ignoreCancellation.store(true);
        auto lifetime = AudioExtensionLifetime::Create(9, std::make_shared<int>(17)).Value();
        auto created =
            AudioStreamingService::Create(jobs, {BorrowedCallbackContext{&fixture}, &Open, lifetime.Pin(9).Value()}, {2, 1, 1U << 20U, 1});
        REQUIRE(created.HasValue());
        auto service = std::move(created).Value();
        const auto handle = service->Admit(Request()).Value();
        service->Pump();
        REQUIRE(Until([&] {
            return fixture.opening.load();
        }));
        const auto first = service->Shutdown();
        CHECK(first.HasError());
        CHECK(lifetime.TryUnload(9) == AudioExtensionUnload::InUse);
        CHECK(service->Snapshot(handle).HasValue());
        CHECK(service->Admit(Request(2)).HasError());
        fixture.holdOpen.store(false);
        REQUIRE(Until([&] {
            return service->Shutdown().HasValue();
        }));
        CHECK(service->Snapshot(handle).HasError());
        CHECK(service->Shutdown().HasValue());
        CHECK(lifetime.TryUnload(9) == AudioExtensionUnload::Retired);
    }

    TEST_CASE("Streaming starvation recovers and cancellation interrupts an active decoder before release", "[unit][audio][streaming]") {
        JobSystem jobs({.workerCount = 1});
        PackageFixture fixture;
        fixture.holdOpen.store(true);
        fixture.holdFinalDecode.store(true);
        auto service = Service(jobs, fixture);
        const auto handle = service->Admit(Request()).Value();
        auto port = std::move(service->RenderPort(handle)).Value();
        service->Pump();
        REQUIRE(Until([&] {
            return fixture.opening.load();
        }));
        CallbackBlock output;
        CHECK(output.Render(port, 4).silentFrames == 4);
        fixture.holdOpen.store(false);
        REQUIRE(PumpUntil(*service, handle, 4));
        CHECK(output.Render(port, 4).availableFrames == 4);
        CHECK(output.left[0] == 1.0F);
        CHECK(output.right[3] == 4.0F);
        REQUIRE(PumpUntil(*service, handle, 2));
        REQUIRE(Until([&] {
            service->Pump();
            return fixture.finalDecodeEntered.load();
        }));
        CHECK(fixture.releases.load() == 0);
        REQUIRE(service->Stop(handle).HasValue());
        CHECK(output.Render(port, 4).silentFrames == 4);
        REQUIRE(service->Retire(handle).HasValue());
        CHECK(fixture.releases.load() == 1);
    }

}  // namespace Horo::Audio::StreamingTests
