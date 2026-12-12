#include "../../support/OwnedTestDirectory.h"
#include "Horo/Application/PlayPreviewSession.h"
#include "Horo/Platform/ExternalProcess.h"

#include <thread>

namespace Horo::Application {
    namespace {
        namespace fs = std::filesystem;
        using namespace std::chrono_literals;
        using Clock = PlayPreviewSession::Clock;

        /** @brief Fixture admission is private to the run and participant. Stdout carries no readiness authority. */
        struct NativePreviewHost final : IPlayPreviewHost {
            static constexpr PlayPreviewRun Run{4, 17};
            std::array<fs::path, 3> evidence;

            Result<PlayPreviewCommand> Prepare(const PlayPreviewWorkspace &workspace, std::size_t index) override {
                if (workspace.Run() != Run || index >= evidence.size())
                    return Result<PlayPreviewCommand>::Failure(MakeError(PlayTopologyErrors::Invalid));
                const auto &child = workspace.Children()[index];
                const auto marker =
                    "ready \xc3\xa7 & " + std::to_string(Run.generation) + "-" + std::to_string(Run.id) + "-" + std::to_string(index);
                evidence[index] = child.working / std::u8string{marker.begin(), marker.end()};
                const auto diagnostics = child.diagnostics.u8string();
                return Result<PlayPreviewCommand>::Success(
                    {HORO_PREVIEW_TEST_CHILD, {marker, std::string{diagnostics.begin(), diagnostics.end()}}});
            }

            PlayPreviewAdmission Admission(PlayPreviewRun run, std::size_t index) noexcept override {
                if (run != Run || index >= evidence.size())
                    return PlayPreviewAdmission::Rejected;
                std::error_code error;
                return fs::is_directory(evidence[index], error) ? PlayPreviewAdmission::Ready : PlayPreviewAdmission::Pending;
            }
        };
    }  // namespace

    TEST_CASE("Native preview drains a server and two clients on stop or participant exit", "[network][play_topology][process]") {
        Tests::OwnedTestDirectory directory{"preview child"};
        const auto root = fs::canonical(directory.Path());
        const PlayTopologyProfile profile{.id = 1,
                                          .name = "Preview",
                                          .kind = PlayTopologyKind::Dedicated,
                                          .serverCount = 1,
                                          .clientCount = 2,
                                          .map = "scenes/main.horo",
                                          .transport = Network::NetworkTransportProviderId::Create(17).Value(),
                                          .port = 7777};
        const PlayTopologyCatalog project{.profiles = {profile}};
        const PlayTopologyUserSettings user{};
        NativePreviewHost host;
        NativeExternalProcessRunner runner;
        const PlayTopologyCapabilities capabilities{.generation = host.Run.generation,
                                                    .enabled = true,
                                                    .preview = true,
                                                    .roles = Network::NetworkProjectRoleSet::Client |
                                                             Network::NetworkProjectRoleSet::DedicatedServer,
                                                    .transports = {profile.transport},
                                                    .simulationPresets = {},
                                                    .maps = {profile.map}};
        const auto plan = PreflightPlayTopology(project, user, profile.id, capabilities);
        REQUIRE(plan.HasValue());
        auto lease = PlayPreviewWorkspace::Acquire(plan.Value(), project, user, capabilities, root, host.Run);
        REQUIRE(lease.HasValue());
        const auto children = lease.Value()->Children();
        const std::vector<PlayPreviewChild> destinations{children.begin(), children.end()};
        const auto deadline = Clock::now() + 10s;
        auto started = PlayPreviewSession::Start(std::move(lease).Value(), project, user, capabilities, host, runner, deadline);
        REQUIRE(started.HasValue());
        auto &session = *started.Value();
        auto poll = [&](PlayPreviewPhase target) {
            const auto until = Clock::now() + 10s;
            auto snapshot = session.Pump(project, user, capabilities);
            while (snapshot.phase != target && snapshot.phase != PlayPreviewPhase::Failed && Clock::now() < until) {
                std::this_thread::sleep_for(5ms);
                snapshot = session.Pump(project, user, capabilities);
            }
            return snapshot;
        };
        auto snapshot = poll(PlayPreviewPhase::Running);
        REQUIRE(snapshot.phase == PlayPreviewPhase::Running);
        REQUIRE(snapshot.run == host.Run);
        REQUIRE(snapshot.count == 3);
        REQUIRE(destinations.size() == snapshot.count);
        for (std::size_t i = 0; i < snapshot.count; ++i) {
            const auto &row = snapshot.participants[i];
            REQUIRE(row.role == (i == 0 ? Network::NetworkProjectRole::DedicatedServer : Network::NetworkProjectRole::Client));
            REQUIRE(row.admitted);
            REQUIRE_FALSE(row.finished);
            const auto &child = destinations[i];
            for (const auto &path : {child.working, child.settings, child.cache, child.saves, child.diagnostics})
                REQUIRE(fs::is_directory(path / host.evidence[i].filename()));
        }

        SECTION("Explicit stop joins all native workers") {
            const auto stopped = session.Stop(host.Run);
            REQUIRE(stopped.HasValue());
            snapshot = stopped.Value();
            REQUIRE(snapshot.phase == PlayPreviewPhase::Stopped);
            REQUIRE(snapshot.end == PlayPreviewEnd::Stop);
        }
        SECTION("A clean client exit still rolls back the server and other client") {
            REQUIRE(fs::create_directory(destinations.back().working / "exit-request"));
            snapshot = poll(PlayPreviewPhase::Failed);
            REQUIRE(snapshot.phase == PlayPreviewPhase::Failed);
            REQUIRE(snapshot.end == PlayPreviewEnd::ChildExited);
        }
        for (std::size_t i = 0; i < snapshot.count; ++i) {
            const auto &row = snapshot.participants[i];
            REQUIRE(row.launched);
            REQUIRE(row.finished);
            REQUIRE_FALSE(row.admitted);
            REQUIRE(row.outputLines == 1);
            REQUIRE(row.errorLines == 1);
        }
        constexpr PlayPreviewRun replacement{host.Run.generation, host.Run.id + 1};
        auto next = PlayPreviewWorkspace::Acquire(plan.Value(), project, user, capabilities, root, replacement);
        REQUIRE(next.HasValue());
        REQUIRE(next.Value()->Release(replacement).HasValue());
    }
}  // namespace Horo::Application
