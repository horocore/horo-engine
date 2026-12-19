#include "../../support/OwnedTestDirectory.h"
#include "Horo/Application/PlayPreviewSession.h"
#include "Horo/Platform/ExternalProcessContract.h"
#include "Horo/Platform/PlatformErrors.h"

#include <array>
#include <atomic>
#include <chrono>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <thread>

namespace Horo::Application {
    namespace {
        using namespace std::chrono_literals;
        using Clock = PlayPreviewSession::Clock;

        /** @brief Distinct process start, admission and terminal signals. No subprocess or wall time controls readiness. */
        struct PreviewOwner : IPlayPreviewHost, IExternalProcessRunner {
            Tests::OwnedTestDirectory directory{"preview session"};
            std::filesystem::path root{std::filesystem::canonical(directory.Path())};
            PlayTopologyProfile profile{.id = 1,
                                        .name = "Session",
                                        .kind = PlayTopologyKind::Dedicated,
                                        .serverCount = 1,
                                        .clientCount = 2,
                                        .map = "scenes/main.horo",
                                        .transport = Network::NetworkTransportProviderId::Create(17).Value(),
                                        .port = 7777};
            PlayTopologyCatalog project{.profiles = {profile}};
            PlayTopologyUserSettings user{};
            PlayTopologyCapabilities caps{.generation = 4,
                                          .enabled = true,
                                          .preview = true,
                                          .roles = Network::NetworkProjectRoleSet::Client | Network::NetworkProjectRoleSet::DedicatedServer,
                                          .transports = {profile.transport},
                                          .maps = {profile.map}};
            PlayTopologyPlan plan{PreflightPlayTopology(project, user, 1, caps).Value()};
            PlayPreviewRun run{4, 1};
            std::array<PlayPreviewAdmission, 3> readiness{};
            std::array<std::atomic_bool, 3> entered{};
            std::atomic_int active{};
            std::atomic_int crash{-1};
            std::atomic_bool malformed{};
            int reject{-1};
            bool throwOnLaunch{};
            bool refuseLaunch{};
            std::optional<Error> crashFailure;
            bool revokeDuringPrepare{};
            std::size_t revokeOnAdmission{entered.size()};

            auto Lease(PlayPreviewRun identity) {
                return PlayPreviewWorkspace::Acquire(plan, project, user, caps, root, identity);
            }

            auto Start(Clock::time_point deadline = Clock::now() + 30s) {
                return PlayPreviewSession::Start(Lease(run).Value(), project, user, caps, *this, *this, deadline);
            }

            Result<PlayPreviewCommand> Prepare(const PlayPreviewWorkspace &workspace, std::size_t index) override {
                if (static_cast<int>(index) == reject)
                    return Result<PlayPreviewCommand>::Failure(MakeError(PlayTopologyErrors::Unsupported));
                if (revokeDuringPrepare && index == 2)
                    ++project.revision;
                return Result<PlayPreviewCommand>::Success(
                    {(root / "mock").string(), {std::to_string(index), workspace.Children()[index].working.string(), "one argument"}});
            }

            PlayPreviewAdmission Admission(PlayPreviewRun identity, std::size_t index) noexcept override {
                if (identity != run || index >= entered.size())
                    return PlayPreviewAdmission::Rejected;
                if (index == revokeOnAdmission)
                    ++caps.generation;
                return entered[index].load() ? readiness[index] : PlayPreviewAdmission::Pending;
            }

            Result<ExternalProcessResult> Run(const ExternalProcessRequest &request, const CancellationToken &token) override {
                if (refuseLaunch)
                    return Result<ExternalProcessResult>::Failure(MakeError(PlatformErrors::ProcessLaunchFailed));
                if (throwOnLaunch) {
                    entered[0].store(true);
                    throw std::runtime_error("tree termination unconfirmed");
                }
                const auto index = static_cast<std::size_t>(request.arguments.at(0).at(0) - '0');
                if (request.arguments.size() != 3 || request.arguments.at(1) != request.workingDirectory.string() ||
                    request.arguments.at(2) != "one argument" || request.environment.base != ProcessEnvironmentBase::Replace)
                    malformed.store(true);
                request.onOutput({ProcessOutputStream::StandardOutput, "ready"});
                request.onOutput({ProcessOutputStream::StandardError, "private text"});
                ++active;
                entered.at(index).store(true);
                while (!token.IsCancellationRequested() && crash.load() != static_cast<int>(index))
                    std::this_thread::yield();
                --active;
                if (crashFailure && crash.load() == static_cast<int>(index))
                    return Result<ExternalProcessResult>::Failure(*crashFailure);
                return Result<ExternalProcessResult>::Success({.exitCode = 17});
            }

            template <typename Predicate> bool Wait(Predicate done) const {
                const auto deadline = Clock::now() + 5s;
                while (!done() && Clock::now() < deadline)
                    std::this_thread::yield();
                return done();
            }
        };
    }  // namespace

    TEST_CASE_METHOD(PreviewOwner, "A preview preflights every child before any start and releases refused workspaces",
                     "[network][preview_session]") {
        SECTION("last target missing") {
            reject = 2;
            CHECK(Start().HasError());
        }
        SECTION("authority replaced in prepare") {
            revokeDuringPrepare = true;
            CHECK(Start().HasError());
            --project.revision;
        }
        SECTION("deadline elapsed") {
            CHECK(Start(Clock::now() - 1s).HasError());
        }
        SECTION("disabled owner") {
            auto lease = Lease(run).Value();
            caps.enabled = false;
            CHECK(PlayPreviewSession::Start(std::move(lease), project, user, caps, *this, *this, Clock::now() + 1s).HasError());
            caps.enabled = true;
        }
        CHECK_FALSE(entered[0].load());
        auto next = Lease({4, 2});
        REQUIRE(next.HasValue());
        CHECK(next.Value()->Release({4, 2}).HasValue());
    }

    TEST_CASE_METHOD(PreviewOwner, "Preview readiness comes from the admitted owner and stops are scoped to one invocation",
                     "[network][preview_session]") {
        auto session = Start().Value();
        REQUIRE(Wait([&] {
            return entered[0].load();
        }));
        const auto host = session->Pump(project, user, caps);
        CHECK(host.phase == PlayPreviewPhase::StartingHost);
        CHECK(host.participants[0].outputLines == 1);
        CHECK(host.participants[0].errorLines == 1);
        CHECK_FALSE(host.participants[1].launched);
        CHECK(session->Stop({4, 2}).HasError());
        CHECK(Lease({4, 2}).HasError());
        readiness[0] = PlayPreviewAdmission::Ready;
        REQUIRE(session->Pump(project, user, caps).phase == PlayPreviewPhase::StartingClients);
        REQUIRE(Wait([&] {
            return entered[1] && entered[2];
        }));
        readiness.fill(PlayPreviewAdmission::Ready);
        const auto running = session->Pump(project, user, caps);
        CHECK(running.phase == PlayPreviewPhase::Running);
        CHECK(active == 3);
        CHECK_FALSE(malformed.load());
        SECTION("owner stop") {
            const auto stopped = session->Stop(run).Value();
            CHECK(stopped.phase == PlayPreviewPhase::Stopped);
            CHECK(stopped.end == PlayPreviewEnd::Stop);
            CHECK(session->Stop(run).Value().phase == PlayPreviewPhase::Stopped);
            CHECK(session->Pump(project, user, caps).phase == PlayPreviewPhase::Stopped);
        }
        SECTION("host shutdown") {
            session.reset();
        }
        SECTION("grant revoked") {
            readiness[1] = PlayPreviewAdmission::Pending;
            CHECK(session->Pump(project, user, caps).end == PlayPreviewEnd::Refused);
        }
        SECTION("generation replaced") {
            ++caps.generation;
            CHECK(session->Pump(project, user, caps).end == PlayPreviewEnd::Stale);
            --caps.generation;
        }
        SECTION("one child exits before the next owner pump") {
            crash.store(2);
            REQUIRE(Wait([&] {
                return active == 0;
            }));
            const auto failed = session->Pump(project, user, caps);
            CHECK(failed.phase == PlayPreviewPhase::Failed);
            CHECK(failed.end == PlayPreviewEnd::ChildExited);
            for (std::size_t i = 0; i < failed.count; ++i) {
                CHECK(failed.participants[i].finished);
                CHECK_FALSE(failed.participants[i].admitted);
            }
        }
        CHECK(active == 0);
        auto next = Lease({4, 2});
        REQUIRE(next.HasValue());
        CHECK(next.Value()->Release({4, 2}).HasValue());
    }

    TEST_CASE_METHOD(PreviewOwner, "A refused preview participant rolls back every pending sibling", "[network][preview_session]") {
        auto session = Start().Value();
        REQUIRE(Wait([&] {
            return entered[0].load();
        }));
        readiness[0] = PlayPreviewAdmission::Ready;
        (void)session->Pump(project, user, caps);
        REQUIRE(Wait([&] {
            return entered[1] && entered[2];
        }));
        readiness[2] = PlayPreviewAdmission::Rejected;
        const auto failed = session->Pump(project, user, caps);
        CHECK(failed.phase == PlayPreviewPhase::Failed);
        CHECK(failed.end == PlayPreviewEnd::Refused);
        CHECK(active == 0);
    }

    TEST_CASE_METHOD(PreviewOwner, "Preview admission cannot dispatch or publish readiness after the owner generation changes",
                     "[network][preview_session][authority]") {
        auto session = Start().Value();
        REQUIRE(Wait([&] {
            return entered[0].load();
        }));
        readiness[0] = PlayPreviewAdmission::Ready;
        SECTION("listener admission revokes authority before clients are dispatched") {
            revokeOnAdmission = 0;
        }
        SECTION("final client admission revokes authority before Running is published") {
            REQUIRE(session->Pump(project, user, caps).phase == PlayPreviewPhase::StartingClients);
            REQUIRE(Wait([&] {
                return entered[1] && entered[2];
            }));
            readiness.fill(PlayPreviewAdmission::Ready);
            revokeOnAdmission = 2;
        }
        const auto failed = session->Pump(project, user, caps);
        CHECK(failed.phase == PlayPreviewPhase::Failed);
        CHECK(failed.end == PlayPreviewEnd::Stale);
        CHECK(active == 0);
        for (std::size_t i = 0; i < failed.count; ++i) {
            const bool dispatched = i <= revokeOnAdmission;
            CHECK(failed.participants[i].launched == dispatched);
            CHECK(failed.participants[i].finished == dispatched);
            CHECK_FALSE(failed.participants[i].admitted);
        }
        CHECK(session->Pump(project, user, caps).end == PlayPreviewEnd::Stale);
        --caps.generation;
        auto replacement = Lease({4, 2});
        REQUIRE(replacement.HasValue());
        CHECK(replacement.Value()->Release({4, 2}).HasValue());
    }

    TEST_CASE_METHOD(PreviewOwner, "A typed launch refusal before startup releases the unused listener",
                     "[network][preview_session][retirement]") {
        refuseLaunch = true;
        auto session = Start().Value();
        REQUIRE(Wait([&] {
            return session->Pump(project, user, caps).phase == PlayPreviewPhase::Failed;
        }));
        CHECK(session->Stop(run).Value().end == PlayPreviewEnd::LaunchFailed);
        auto next = Lease({4, 2});
        REQUIRE(next.HasValue());
        CHECK(next.Value()->Release({4, 2}).HasValue());
    }

    TEST_CASE_METHOD(PreviewOwner, "An uncertain client process tree quarantines the listener after sibling cancellation",
                     "[network][preview_session][retirement]") {
        SECTION("process I/O failed after dispatch") {
            crashFailure = MakeError(PlatformErrors::ProcessIoFailed);
        }
        SECTION("another runner domain reuses the platform launch code") {
            crashFailure = MakeError(PlatformErrors::ProcessLaunchFailed);
            crashFailure->domain = ErrorDomainId{"test.runner"};
        }
        auto lease = Lease(run).Value();
        const auto client = lease->Children()[2];
        const auto evidence = client.diagnostics / "crash";
        std::ofstream(evidence) << "preserve";
        auto session = PlayPreviewSession::Start(std::move(lease), project, user, caps, *this, *this, Clock::now() + 30s).Value();
        readiness.fill(PlayPreviewAdmission::Ready);
        REQUIRE(Wait([&] {
            return session->Pump(project, user, caps).phase == PlayPreviewPhase::Running;
        }));
        crash.store(2);
        REQUIRE(Wait([&] {
            return active == 0;
        }));
        const auto terminal = session->Pump(project, user, caps);
        CHECK(terminal.phase == PlayPreviewPhase::Failed);
        CHECK(terminal.end == PlayPreviewEnd::CleanupFailed);
        CHECK(terminal.participants[2].errorLines == 1);
        CHECK(session->Stop(run).Value().end == PlayPreviewEnd::CleanupFailed);
        session.reset();
        CHECK(std::filesystem::file_size(evidence) == 8);
        CHECK(std::filesystem::is_directory(client.cache));
        CHECK(Lease({4, 2}).HasError());
    }

    TEST_CASE_METHOD(PreviewOwner, "A foreign runner exception cannot attest process tree termination", "[network][preview_session]") {
        throwOnLaunch = true;
        auto session = Start().Value();
        REQUIRE(Wait([&] {
            return entered[0].load();
        }));
        const auto terminal = session->Stop(run).Value();
        CHECK(terminal.phase == PlayPreviewPhase::Failed);
        CHECK(terminal.end == PlayPreviewEnd::CleanupFailed);
        CHECK(Lease({4, 2}).HasError());
    }
}  // namespace Horo::Application
