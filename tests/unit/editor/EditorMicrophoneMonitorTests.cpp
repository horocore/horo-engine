#include "EditorMicrophoneMonitor.h"
#include "Horo/Audio/AudioErrors.h"
#include "Horo/Foundation/JobSystem.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <thread>

namespace Horo::Editor {
    namespace {
        using namespace Audio;
        using Phase = EditorMicrophoneMonitorPhase;
        using Clock = std::chrono::steady_clock;

        /** @brief Drives the ordinary control loop while the SDL dummy driver owns the callback. */
        void AdvanceUntil(EditorMicrophoneMonitor &monitor, const Phase phase, const bool authorized) {
            const auto deadline = Clock::now() + std::chrono::seconds(3);
            while (monitor.Phase() != phase && Clock::now() < deadline) {
                const auto result = monitor.Pump(authorized);
                INFO((result.HasError() ? result.ErrorValue().message : ""));
                REQUIRE(result.HasValue());
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            REQUIRE(monitor.Phase() == phase);
        }

        TEST_CASE("The editor opens one native monitor route and withdraws it on lost consent", "[audio][editor][monitor][sdl3]") {
            const auto owner = AudioRuntimeId::Create(67).Value();
            auto discovered = EditorMicrophoneMonitor::Discover(owner);
            REQUIRE(discovered.HasValue());
            auto monitor = std::move(discovered).Value();
            const auto inputs = monitor->Inputs();
            const auto outputs = monitor->Outputs();
            const auto input = std::ranges::find_if(inputs, [](const auto &device) {
                return device.preferredFormat.has_value();
            });
            const auto pinned = std::ranges::find(outputs, AudioDeviceClass::Physical, &AudioDiscoveredDevice::deviceClass);
            const auto migrating = std::ranges::find(outputs, AudioDeviceClass::Virtual, &AudioDiscoveredDevice::deviceClass);
            REQUIRE(input != inputs.end());
            REQUIRE(pinned != outputs.end());
            REQUIRE(migrating != outputs.end());
            auto jobs = std::make_shared<JobSystem>(JobSystemConfig{.workerCount = 1});
            const auto unconfirmed = monitor->Start(input->id, pinned->id, false, jobs);
            REQUIRE(unconfirmed.HasError());
            CHECK(unconfirmed.ErrorValue().code.Value() == AudioErrors::CapturePermissionDenied.code.Value());
            CHECK(monitor->Start(input->id, migrating->id, true, jobs).HasError());
            REQUIRE(monitor->Phase() == Phase::Ready);
            const auto started = monitor->Start(input->id, pinned->id, true, jobs);
            INFO((started.HasError() ? started.ErrorValue().message : ""));
            REQUIRE(started.HasValue());
            REQUIRE(monitor->Phase() == Phase::Opening);
            SECTION("revocation during output startup prevents capture admission") {}
            SECTION("revocation after activation retires live capture") {
                AdvanceUntil(*monitor, Phase::Listening, true);
                REQUIRE(monitor->Pump(true).HasValue());
            }
            const auto revoked = monitor->Pump(false);
            REQUIRE(revoked.HasError());
            CHECK(revoked.ErrorValue().code.Value() == AudioErrors::CapturePermissionDenied.code.Value());
            REQUIRE(monitor->Phase() == Phase::Closing);
            AdvanceUntil(*monitor, Phase::Closed, false);
        }

        /** @brief Drives Settings commands until the corresponding native lifecycle is visible. */
        void AdvanceControlsUntil(EditorMicrophoneMonitorControls &controls, const EditorMicrophoneMonitorStatus status,
                                  const bool focused) {
            const auto deadline = Clock::now() + std::chrono::seconds(3);
            while (controls.MonitorStatus() != status && Clock::now() < deadline) {
                controls.Advance(focused, true);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            REQUIRE(controls.MonitorStatus() == status);
        }

        TEST_CASE("Settings stop and denial retire pending listening before a fresh selection", "[audio][editor][monitor][cancel]") {
            using enum EditorMicrophoneMonitorStatus;
            EditorMicrophoneMonitorControls controls{[] {
                return true;
            }};
            controls.Scan();
            controls.Advance(true, true);
            REQUIRE(controls.MonitorStatus() == Ready);
            controls.StartListening(0, 0, true);
            REQUIRE(controls.MonitorStatus() == Starting);
            auto terminal = Idle;
            SECTION("cancel before native startup") {
                controls.StopListening();
            }
            SECTION("cancel while the device is opening") {
                controls.Advance(true, true);
                REQUIRE(controls.MonitorStatus() == Starting);
                controls.StopListening();
            }
            SECTION("cancel active listening") {
                AdvanceControlsUntil(controls, Listening, true);
                controls.StopListening();
            }
            SECTION("authorization ends during listening") {
                AdvanceControlsUntil(controls, Listening, true);
                controls.Advance(true, false);
                terminal = PermissionDenied;
            }
            REQUIRE(controls.MonitorStatus() == Stopping);
            CHECK(controls.OccupiesInput());
            controls.StopListening();
            controls.Scan();
            controls.StartListening(0, 0, true);
            CHECK(controls.MonitorStatus() == Stopping);
            AdvanceControlsUntil(controls, terminal, true);
            CHECK_FALSE(controls.OccupiesInput());
            CHECK(controls.InputOptions().empty());
            CHECK(controls.OutputOptions().empty());
            controls.StartListening(0, 0, true);
            CHECK(controls.MonitorStatus() == terminal);

            controls.Scan();
            controls.Advance(true, true);
            REQUIRE(controls.MonitorStatus() == Ready);
            controls.StartListening(0, 0, true);
            AdvanceControlsUntil(controls, Listening, true);
            controls.StopListening();
            AdvanceControlsUntil(controls, Idle, true);
        }

        TEST_CASE("Settings reserves local listening only for a confirmed device pair", "[audio][editor][monitor][settings]") {
            using enum EditorMicrophoneMonitorStatus;
            bool available = false;
            EditorMicrophoneMonitorControls controls{[&available] {
                return available;
            }};
            controls.Scan();
            CHECK(controls.MonitorStatus() == Idle);
            available = true;
            controls.Scan();
            CHECK(controls.OccupiesInput());
            controls.Advance(true, true);
            REQUIRE(controls.MonitorStatus() == Ready);
            REQUIRE_FALSE(controls.InputOptions().empty());
            REQUIRE(controls.OutputOptions().size() == 1);
            CHECK(controls.OutputOptions().front().discoveryIndex != 0);
            controls.StartListening(0, 0, false);
            CHECK_FALSE(controls.OccupiesInput());
            available = false;
            controls.StartListening(0, 0, true);
            CHECK(controls.MonitorStatus() == Ready);
            available = true;
            controls.StartListening(0, 0, true);
            REQUIRE(controls.OccupiesInput());
            SECTION("leaving before control processes start withdraws the intent") {}
            SECTION("leaving during listening retires the native route") {
                AdvanceControlsUntil(controls, Listening, true);
            }
            AdvanceControlsUntil(controls, Idle, false);
            CHECK_FALSE(controls.OccupiesInput());
            CHECK(controls.OutputOptions().empty());
        }
    }  // namespace
}  // namespace Horo::Editor
