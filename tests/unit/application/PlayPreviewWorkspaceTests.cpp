#include "../../support/OwnedTestDirectory.h"
#include "Horo/Application/PlayPreviewWorkspace.h"

#include <fstream>
#include <set>

namespace Horo::Application {
    namespace {
        struct PreviewFixture {
            Tests::OwnedTestDirectory directory{"preview-workspace"};
            std::filesystem::path root{std::filesystem::canonical(directory.Path())};
            PlayTopologyProfile profile{.id = 1,
                                        .name = "Preview",
                                        .kind = PlayTopologyKind::Dedicated,
                                        .serverCount = 1,
                                        .clientCount = 8,
                                        .map = "scenes/main.horo",
                                        .transport = Network::NetworkTransportProviderId::Create(17).Value(),
                                        .port = 7777};
            PlayTopologyCatalog project{.profiles = {profile}};
            PlayTopologyUserSettings user{.overrides = {{1, 8000}}};
            PlayTopologyCapabilities capabilities{.generation = 4,
                                                  .enabled = true,
                                                  .preview = true,
                                                  .roles = Network::NetworkProjectRoleSet::Standalone |
                                                           Network::NetworkProjectRoleSet::Client |
                                                           Network::NetworkProjectRoleSet::DedicatedServer,
                                                  .transports = {profile.transport},
                                                  .simulationPresets = {},
                                                  .maps = {profile.map}};
            PlayTopologyPlan plan{PreflightPlayTopology(project, user, profile.id, capabilities).Value()};

            auto Acquire(PlayPreviewRun run) const {
                return PlayPreviewWorkspace::Acquire(plan, project, user, capabilities, root, run);
            }

            void Replan(std::uint64_t generation, std::uint16_t port) {
                capabilities.generation = generation;
                ++user.revision;
                user.overrides.front().port = port;
                plan = PreflightPlayTopology(project, user, profile.id, capabilities).Value();
            }
        };

        void WriteEvidence(const std::filesystem::path &path) {
            std::ofstream file(path);
            file << "preserve";
            file.close();
            REQUIRE(file.good());
        }
    }  // namespace

    TEST_CASE_METHOD(PreviewFixture, "Only fresh admitted plans can create a preview workspace", "[network][play_topology][workspace]") {
        PlayPreviewRun run{4, 1};
        SECTION("disabled owner") {
            capabilities.enabled = false;
        }
        SECTION("owner stopping") {
            capabilities.stopping = true;
        }
        SECTION("stale profile") {
            ++project.revision;
        }
        SECTION("stale machine override") {
            ++user.revision;
        }
        SECTION("other generation") {
            ++run.generation;
        }
        SECTION("missing invocation") {
            run.id = 0;
        }
        SECTION("tampered participant") {
            ++plan.participants[1].port;
        }
        SECTION("noncanonical scratch") {
            root = root / "unused" / "..";
        }
        REQUIRE(Acquire(run).HasError());
        CHECK(std::filesystem::is_empty(directory.Path()));
    }

    TEST_CASE_METHOD(PreviewFixture, "Every preview participant receives independent writable roots and retained diagnostics",
                     "[network][play_topology][workspace]") {
        auto lease = Acquire({4, 1}).Value();
        REQUIRE(lease->Children().size() == 9);
        CHECK(lease->Plan().profile.port == 8000);
        std::set<std::filesystem::path> paths;
        for (const auto &child : lease->Children()) {
            for (const auto *path : {&child.working, &child.settings, &child.cache, &child.saves, &child.diagnostics}) {
                CHECK(std::filesystem::is_directory(*path));
                CHECK(paths.insert(*path).second);
            }
        }
        const auto first = lease->Children().front();
        const auto last = lease->Children().back();
        WriteEvidence(first.diagnostics / "log");
        WriteEvidence(last.saves / "slot");
        WriteEvidence(last.saves / "backup");
        REQUIRE(lease->Release(lease->Run()).HasValue());
        CHECK(lease->Children().empty());
        CHECK_FALSE(std::filesystem::exists(first.working));
        CHECK_FALSE(std::filesystem::exists(first.settings));
        CHECK_FALSE(std::filesystem::exists(first.saves));
        CHECK_FALSE(std::filesystem::exists(last.cache));
        CHECK(std::filesystem::file_size(first.diagnostics / "log") == 8);
        CHECK(std::filesystem::file_size(last.saves / "slot") == 8);
        CHECK(std::filesystem::file_size(last.saves / "backup") == 8);
        CHECK(Acquire({4, 1}).HasError());
        auto next = Acquire({4, 2}).Value();
        CHECK(next->Children().front().working != first.working);
        CHECK(next->Release(next->Run()).HasValue());
    }

    TEST_CASE_METHOD(PreviewFixture, "Listener exclusion spans generations until the exact terminal handoff",
                     "[network][play_topology][workspace]") {
        auto first = Acquire({4, 1}).Value();
        Replan(5, 8000);
        CHECK(first->Release({5, 1}).HasError());
        CHECK(first->Release({4, 2}).HasError());
        CHECK(Acquire({5, 1}).HasError());
        Replan(5, 7777);
        auto other = Acquire({5, 2}).Value();
        CHECK(other->Children().front().settings != first->Children().front().settings);
        REQUIRE(first->Release({4, 1}).HasValue());
        Replan(5, 8000);
        auto next = Acquire({5, 1}).Value();
        CHECK(first->Release({4, 1}).HasError());
        CHECK(first->Release({5, 1}).HasError());
        CHECK(Acquire({5, 3}).HasError());
        CHECK(other->Release({5, 2}).HasValue());
        CHECK(next->Release({5, 1}).HasValue());
    }

    TEST_CASE_METHOD(PreviewFixture, "An abandoned preview cannot be mistaken for an exited server",
                     "[network][play_topology][workspace]") {
        auto lease = Acquire({4, 1}).Value();
        const auto child = lease->Children().front();
        WriteEvidence(child.diagnostics / "crash");
        lease.reset();
        Replan(5, 8000);
        CHECK(Acquire({5, 2}).HasError());
        CHECK(std::filesystem::exists(child.working));
        CHECK(std::filesystem::file_size(child.diagnostics / "crash") == 8);
        Replan(5, 8001);
        auto replacement = Acquire({5, 2}).Value();
        CHECK(replacement->Release(replacement->Run()).HasValue());
    }

    TEST_CASE_METHOD(PreviewFixture, "Standalone runs use fresh identities without claiming a listener",
                     "[network][play_topology][workspace]") {
        project.profiles.front() = {.id = 1, .name = "Standalone", .map = profile.map, .transport = {}};
        user.overrides.clear();
        plan = PreflightPlayTopology(project, user, 1, capabilities).Value();
        auto first = Acquire({4, 1}).Value();
        auto second = Acquire({4, 2}).Value();
        REQUIRE(first->Children().size() == 1);
        CHECK(first->Children()[0].working != second->Children()[0].working);
        CHECK(Acquire({4, 1}).HasError());
        CHECK(first->Release(first->Run()).HasValue());
        CHECK(second->Release(second->Run()).HasValue());
    }

    TEST_CASE_METHOD(PreviewFixture, "Workspace release refuses a changed port marker", "[network][play_topology][workspace]") {
        auto lease = Acquire({4, 1}).Value();
        const auto marker = root / "horo-preview" / "port-8000.owner";
        WriteEvidence(marker);
        CHECK(lease->Release(lease->Run()).HasError());
        CHECK(std::filesystem::file_size(marker) == 8);
        CHECK(std::filesystem::exists(lease->Children().front().settings));
    }

#if !defined(_WIN32)
    TEST_CASE_METHOD(PreviewFixture, "Redirects cannot grant or retarget preview cleanup", "[network][play_topology][workspace]") {
        Tests::OwnedTestDirectory outside{"preview-outside"};
        const auto target = outside.Path() / "empty";
        REQUIRE(std::filesystem::create_directory(target));
        SECTION("workspace parent is redirected") {
            std::filesystem::create_directory_symlink(target, root / "horo-preview");
            REQUIRE(Acquire({4, 1}).HasError());
            CHECK(std::filesystem::is_empty(target));
        }
        SECTION("child replaces cache with a symlink before exiting") {
            auto lease = Acquire({4, 1}).Value();
            const auto cache = lease->Children().front().cache;
            REQUIRE(std::filesystem::remove(cache));
            std::filesystem::create_directory_symlink(target, cache);
            REQUIRE(lease->Release(lease->Run()).HasValue());
            CHECK(std::filesystem::is_symlink(cache));
            CHECK(std::filesystem::is_directory(target));
        }
    }
#endif
}  // namespace Horo::Application
