#include "Horo/Application/PlayTopology.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>

using namespace Horo;
using namespace Horo::Application;

namespace {
    PlayTopologyProfile Profile(const PlayTopologyKind kind = PlayTopologyKind::Listen, const std::uint64_t id = 1) {
        PlayTopologyProfile profile{.id = id, .name = "Preview", .kind = kind, .map = "assets/scenes/main.horo"};
        if (kind != PlayTopologyKind::Standalone) {
            profile.serverCount = 1;
            profile.clientCount = 2;
            profile.transport = Network::NetworkTransportProviderId::Create(17).Value();
            profile.port = 7777;
        }
        return profile;
    }

    PlayTopologyCapabilities Capabilities() {
        return {.generation = 4,
                .enabled = true,
                .preview = true,
                .roles = Network::NetworkProjectRoleSet::Standalone | Network::NetworkProjectRoleSet::Client |
                         Network::NetworkProjectRoleSet::ListenServer | Network::NetworkProjectRoleSet::DedicatedServer,
                .transports = {Network::NetworkTransportProviderId::Create(17).Value()},
                .simulationPresets = {21},
                .maps = {"assets/scenes/main.horo"}};
    }

    struct Directory final {
        Directory()
            : root(std::filesystem::temp_directory_path() /
                   ("horo-play-topology-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))) {
            std::filesystem::create_directories(root);
        }

        ~Directory() {
            std::error_code error;
            std::filesystem::remove_all(root, error);
        }

        std::filesystem::path root;
    };

    std::string Read(const std::filesystem::path &path) {
        std::ifstream file(path, std::ios::binary);
        return {std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
    }

    void Write(const std::filesystem::path &path, const std::string &text) {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << text;
        REQUIRE(file.good());
    }
}  // namespace

TEST_CASE("Play topology admits each complete bounded preview without changing project defaults", "[network][play_topology]") {
    for (auto kind : {PlayTopologyKind::Standalone, PlayTopologyKind::Listen, PlayTopologyKind::Dedicated}) {
        const PlayTopologyCatalog catalog{.profiles = {Profile(kind)}};
        PlayTopologyUserSettings user;
        if (kind != PlayTopologyKind::Standalone)
            user.overrides.push_back({1, 8000});
        const auto admitted = PreflightPlayTopology(catalog, user, 1, Capabilities());
        REQUIRE(admitted.HasValue());
        const auto &plan = admitted.Value();
        CHECK(plan.participantCount == (kind == PlayTopologyKind::Standalone ? 1 : 3));
        CHECK(plan.participants[0].role == (kind == PlayTopologyKind::Standalone ? Network::NetworkProjectRole::Standalone
                                            : kind == PlayTopologyKind::Listen   ? Network::NetworkProjectRole::ListenServer
                                                                                 : Network::NetworkProjectRole::DedicatedServer));
        for (std::size_t i = 1; i < plan.participantCount; ++i) {
            CHECK(plan.participants[i].role == Network::NetworkProjectRole::Client);
            CHECK(plan.participants[i].port == 8000);
        }
        CHECK(catalog.profiles[0].port == (kind == PlayTopologyKind::Standalone ? 0 : 7777));
        CHECK(ValidatePlayTopologyPlan(plan, catalog, user, Capabilities()).HasValue());
    }
}

TEST_CASE("Play topology validates finite counts and portable scene identity", "[network][play_topology]") {
    auto profile = Profile();
    for (const auto *map : {"/tmp/main.horo", "C:/main.horo", "../main.horo", "assets/../main.horo", "assets//main.horo",
                            "assets\\main.horo", "main.txt", "./main.horo"}) {
        profile.map = map;
        CHECK(ValidatePlayTopology(profile).HasError());
    }
    profile = Profile();
    profile.clientCount = 7;
    CHECK(ValidatePlayTopology(profile).HasValue());
    profile.clientCount = 8;
    CHECK(ValidatePlayTopology(profile).HasError());
    profile.kind = PlayTopologyKind::Dedicated;
    CHECK(ValidatePlayTopology(profile).HasValue());
    profile.clientCount = 9;
    CHECK(ValidatePlayTopology(profile).HasError());
    profile = Profile(PlayTopologyKind::Standalone);
    profile.port = 7777;
    CHECK(ValidatePlayTopology(profile).HasError());
    profile = Profile();
    profile.transport = {};
    CHECK(ValidatePlayTopology(profile).HasError());
    profile = Profile();
    profile.name = std::string(97, 'x');
    CHECK(ValidatePlayTopology(profile).HasError());
    profile.name = std::string(1, static_cast<char>(0xff));
    CHECK(ValidatePlayTopology(profile).HasError());
}

TEST_CASE("Play topology preflight denies disabled release shutdown and unsupported inputs", "[network][play_topology]") {
    PlayTopologyCatalog catalog{.profiles = {Profile()}};
    catalog.profiles[0].simulationPreset = 21;
    const auto check = [&](const PlayTopologyCapabilities &capabilities) {
        CHECK(PreflightPlayTopology(catalog, {}, 1, capabilities).HasError());
    };
    auto caps = Capabilities();
    caps.enabled = false;
    check(caps);
    caps = Capabilities();
    caps.preview = false;
    check(caps);
    caps = Capabilities();
    caps.stopping = true;
    check(caps);
    caps = Capabilities();
    caps.generation = 0;
    check(caps);
    caps = Capabilities();
    caps.roles = Network::NetworkProjectRoleSet::ListenServer;
    check(caps);
    caps = Capabilities();
    caps.maps.clear();
    check(caps);
    caps = Capabilities();
    caps.transports.clear();
    check(caps);
    caps = Capabilities();
    caps.simulationPresets.clear();
    check(caps);
    CHECK(PreflightPlayTopology(catalog, {}, 2, Capabilities()).HasError());
    catalog.profiles.push_back(Profile());
    CHECK(PreflightPlayTopology(catalog, {}, 1, Capabilities()).HasError());
}

TEST_CASE("Play topology launch fence rejects changed snapshots and fabricated participant intent", "[network][play_topology]") {
    PlayTopologyCatalog catalog{.profiles = {Profile()}};
    PlayTopologyUserSettings user;
    auto caps = Capabilities();
    const auto admitted = PreflightPlayTopology(catalog, user, 1, caps);
    REQUIRE(admitted.HasValue());
    const auto plan = admitted.Value();
    ++catalog.revision;
    CHECK(ValidatePlayTopologyPlan(plan, catalog, user, caps).HasError());
    --catalog.revision;
    ++user.revision;
    CHECK(ValidatePlayTopologyPlan(plan, catalog, user, caps).HasError());
    --user.revision;
    ++caps.generation;
    CHECK(ValidatePlayTopologyPlan(plan, catalog, user, caps).HasError());
    --caps.generation;
    caps.transports.clear();
    CHECK(ValidatePlayTopologyPlan(plan, catalog, user, caps).HasError());
    caps = Capabilities();
    catalog.profiles[0].port = 8000;
    CHECK(ValidatePlayTopologyPlan(plan, catalog, user, caps).HasError());
    catalog.profiles[0].port = 7777;
    auto forged = plan;
    forged.participants[1].role = Network::NetworkProjectRole::DedicatedServer;
    CHECK(ValidatePlayTopologyPlan(forged, catalog, user, caps).HasError());
    forged = plan;
    forged.participantCount = 100;
    CHECK(ValidatePlayTopologyPlan(forged, catalog, user, caps).HasError());
}

TEST_CASE("Play topology codec is deterministic closed bounded and separate from machine state", "[network][play_topology]") {
    PlayTopologyCatalog catalog{.profiles = {Profile(PlayTopologyKind::Dedicated, 2), Profile(PlayTopologyKind::Standalone, 1)}};
    auto encoded = SerializePlayTopologies(catalog);
    REQUIRE(encoded.HasValue());
    std::ranges::reverse(catalog.profiles);
    CHECK(SerializePlayTopologies(catalog).Value() == encoded.Value());
    auto parsed = ParsePlayTopologies(encoded.Value());
    REQUIRE(parsed.HasValue());
    CHECK(parsed.Value() == catalog);
    const PlayTopologyUserSettings user{.overrides = {{2, 8000}, {1, 7000}}};
    auto overrides = SerializePlayTopologyOverrides(user);
    REQUIRE(overrides.HasValue());
    CHECK(ParsePlayTopologyOverrides(overrides.Value()).HasValue());
    CHECK(ParsePlayTopologies(overrides.Value()).HasError());
    CHECK(ParsePlayTopologyOverrides(encoded.Value()).HasError());
    CHECK(encoded.Value().find("credential") == std::string::npos);
    CHECK(encoded.Value().find("8000") == std::string::npos);
    CHECK(ParsePlayTopologies(std::string(65537, ' ')).HasError());
    CHECK(ParsePlayTopologies(R"({"version":1,"version":1,"revision":1,"profiles":[]})").HasError());
    const auto json = nlohmann::ordered_json::parse(encoded.Value());
    for (const auto *field : {"password", "token", "absolutePath"}) {
        auto invalid = json;
        invalid["profiles"][0][field] = "secret";
        CHECK(ParsePlayTopologies(invalid.dump()).HasError());
    }
    auto invalid = json;
    invalid["version"] = 2;
    CHECK(ParsePlayTopologies(invalid.dump()).HasError());
    invalid = json;
    invalid["profiles"][0]["clients"] = -1;
    CHECK(ParsePlayTopologies(invalid.dump()).HasError());
    invalid = json;
    invalid["profiles"][1]["port"] = 65536;
    CHECK(ParsePlayTopologies(invalid.dump()).HasError());
    invalid = json;
    invalid["profiles"].push_back(invalid["profiles"][0]);
    CHECK(ParsePlayTopologies(invalid.dump()).HasError());
    catalog.profiles.clear();
    for (std::uint64_t id = 1; id <= 16; ++id)
        catalog.profiles.push_back(Profile(PlayTopologyKind::Standalone, id));
    CHECK(SerializePlayTopologies(catalog).HasValue());
    catalog.profiles.push_back(Profile(PlayTopologyKind::Standalone, 17));
    CHECK(SerializePlayTopologies(catalog).HasError());
}

TEST_CASE("Play topology store persists independent revisions and rejects stale writers", "[network][play_topology][storage]") {
    Directory directory;
    NativeDurableFileSystem files;
    const auto project = directory.root / "config" / "play.json";
    const auto user = directory.root / ".horo" / "local" / "play.json";
    PlayTopologyStore store(files, project, user);
    REQUIRE(store.Reload().HasValue());
    REQUIRE(store.SaveProfile(1, Profile()).HasValue());
    const auto original = Read(project);
    auto saved = store.SaveOverride(1, {1, 8000});
    REQUIRE(saved.HasValue());
    CHECK(Read(project) == original);
    CHECK(store.Project().revision == 2);
    CHECK(store.User().revision == 2);
    PlayTopologyStore restarted(files, project, user);
    REQUIRE(restarted.Reload().HasValue());
    CHECK(restarted.Project() == store.Project());
    CHECK(restarted.User() == store.User());
    auto changed = Profile();
    changed.name = "Changed";
    REQUIRE(restarted.SaveProfile(2, changed).HasValue());
    CHECK(store.SaveProfile(2, Profile()).HasError());
    CHECK(Read(project).find("Changed") != std::string::npos);
    REQUIRE(store.Reload().HasValue());
    CHECK(store.SaveProfile(2, Profile()).HasError());
    REQUIRE(store.SaveOverride(2, {1, 0}).HasValue());
    CHECK(store.User().overrides.empty());
    const auto priorProject = store.Project();
    const auto priorUser = store.User();
    Write(user, "{}");
    CHECK(store.Reload().HasError());
    CHECK(store.Project() == priorProject);
    CHECK(store.User() == priorUser);
    CHECK(store.SaveOverride(3, {1, 8100}).HasError());
    CHECK(Read(user) == "{}");
}

TEST_CASE("Play topology rejects unsafe storage and invalid drafts before publication", "[network][play_topology][storage]") {
    Directory directory;
    NativeDurableFileSystem files;
    const auto project = directory.root / "project.json";
    const auto user = directory.root / "user.json";
    PlayTopologyStore store(files, project, user);
    CHECK(store.SaveProfile(1, Profile()).HasError());
    REQUIRE(store.Reload().HasValue());
    auto invalid = Profile();
    invalid.map = "/private/main.horo";
    CHECK(store.SaveProfile(1, invalid).HasError());
    CHECK_FALSE(std::filesystem::exists(project));
    CHECK(store.SaveOverride(1, {1, 7000}).HasError());
    CHECK_FALSE(std::filesystem::exists(user));
    std::filesystem::create_directory(project);
    CHECK(store.Reload().HasError());
    PlayTopologyStore aliased(files, user, user);
    CHECK(aliased.Reload().HasError());
}

TEST_CASE("Play topology can clear an obsolete machine override after switching to standalone", "[network][play_topology][storage]") {
    Directory directory;
    NativeDurableFileSystem files;
    PlayTopologyStore store(files, directory.root / "project.json", directory.root / "user.json");
    REQUIRE(store.Reload().HasValue());
    REQUIRE(store.SaveProfile(1, Profile()).HasValue());
    REQUIRE(store.SaveOverride(1, {1, 8000}).HasValue());
    REQUIRE(store.SaveProfile(2, Profile(PlayTopologyKind::Standalone)).HasValue());
    CHECK(PreflightPlayTopology(store.Project(), store.User(), 1, Capabilities()).HasError());
    CHECK(store.SaveOverride(2, {1, 8100}).HasError());
    REQUIRE(store.SaveOverride(2, {1, 0}).HasValue());
    CHECK(PreflightPlayTopology(store.Project(), store.User(), 1, Capabilities()).HasValue());
}

TEST_CASE("Custom preview presets use closed deterministic documents independent of machine overrides", "[network][play_topology]") {
    const std::string document =
        R"({"version":2,"revision":7,"profiles":[],"presets":[{"id":21,"latencyTicks":5,"jitterTicks":1,"lossPerTenThousand":300,"duplicatePerTenThousand":10,"reorderPerTenThousand":4,"bandwidthBytesPerTick":1024}]})";
    auto project = ParsePlayTopologies(document);
    REQUIRE(project.HasValue());
    const auto encoded = SerializePlayTopologies(project.Value());
    REQUIRE(encoded.HasValue());
    CHECK(nlohmann::json::parse(encoded.Value()) == nlohmann::json::parse(document));
    CHECK(ParsePlayTopologyOverrides(document).HasError());
    const auto invalid = [&](auto edit) {
        auto root = nlohmann::json::parse(document);
        edit(root);
        CHECK(ParsePlayTopologies(root.dump()).HasError());
    };
    invalid([](auto &root) {
        root["version"] = 1;
    });
    invalid([](auto &root) {
        root["presets"][0]["id"] = 0;
    });
    invalid([](auto &root) {
        root["presets"][0]["seed"] = 42;
    });
    invalid([](auto &root) {
        root["presets"][0]["latencyTicks"] = UINT32_MAX;
    });
    invalid([](auto &root) {
        root["presets"][0]["lossPerTenThousand"] = 10'001;
    });
    invalid([](auto &root) {
        root["presets"][0]["jitterTicks"] = -1;
    });
    invalid([](auto &root) {
        root["presets"][0]["reorderPerTenThousand"] = 1.5;
    });
    invalid([](auto &root) {
        root["presets"][0]["bandwidthBytesPerTick"] = UINT64_MAX;
    });
    invalid([](auto &root) {
        root["presets"].push_back(root["presets"].front());
    });
}

TEST_CASE("Custom preview presets require owner authorization and exact launch-time values", "[network][play_topology]") {
    PlayTopologyCatalog project{.profiles = {Profile()}};
    project.profiles.front().simulationPreset = 21;
    project.presets = {{.id = 21, .latencyTicks = 5}};
    PlayTopologyUserSettings user;
    auto caps = Capabilities();
    CHECK(PreflightPlayTopology(project, user, 1, caps).HasError());
    caps.customConditions = true;
    const auto plan = PreflightPlayTopology(project, user, 1, caps);
    REQUIRE(plan.HasValue());
    CHECK(plan.Value().conditions == project.presets.front());
    user.presets = {{.id = 21, .lossPerTenThousand = 10'000}};
    CHECK(ValidatePlayTopologyPlan(plan.Value(), project, user, caps).HasError());
    const auto local = PreflightPlayTopology(project, user, 1, caps);
    REQUIRE(local.HasValue());
    CHECK(local.Value().conditions == user.presets.front());
    auto modified = local.Value();
    modified.conditions->lossPerTenThousand = 0;
    CHECK(ValidatePlayTopologyPlan(modified, project, user, caps).HasError());
    caps.simulationPresets.clear();
    CHECK(PreflightPlayTopology(project, user, 1, caps).HasError());
    caps.simulationPresets = {21};
    caps.preview = false;
    CHECK(PreflightPlayTopology(project, user, 1, caps).HasError());
}

TEST_CASE("Preset writes preserve profile and port edits and reject stale application snapshots", "[network][play_topology][storage]") {
    Directory directory;
    NativeDurableFileSystem files;
    const auto project = directory.root / "project.json";
    const auto user = directory.root / "user.json";
    PlayTopologyStore store(files, project, user);
    PlayTopologyStore stale(files, project, user);
    const PlayConditionPreset local{.id = 21, .reorderPerTenThousand = 450};
    CHECK(store.SaveUserPresets(1, {local}).HasError());
    REQUIRE(store.Reload().HasValue());
    REQUIRE(stale.Reload().HasValue());
    REQUIRE(store.SaveProjectPresets(1, {{.id = 22}, {.id = 21, .bandwidthBytesPerTick = 512}}).HasValue());
    CHECK(stale.SaveProjectPresets(1, {}).HasError());
    REQUIRE(store.SaveProfile(2, Profile()).HasValue());
    const auto portable = Read(project);
    REQUIRE(store.SaveUserPresets(1, {local}).HasValue());
    CHECK(stale.SaveUserPresets(1, {}).HasError());
    REQUIRE(store.SaveOverride(2, {1, 9090}).HasValue());
    const auto machine = Read(user);
    CHECK(store.SaveUserPresets(3, {local, local}).HasError());
    CHECK(store.SaveProjectPresets(3, std::vector<PlayConditionPreset>(17)).HasError());
    CHECK(Read(user) == machine);
    CHECK(Read(project) == portable);
    REQUIRE(stale.Reload().HasValue());
    CHECK(stale.Project() == store.Project());
    CHECK(stale.User() == store.User());
    CHECK(stale.Project().presets.front().id == 21);
    CHECK(stale.User().presets.front() == local);
    REQUIRE(store.SaveUserPresets(3, {}).HasValue());
    CHECK(nlohmann::json::parse(Read(user))["version"] == 1);
    CHECK(Read(project) == portable);
}

TEST_CASE("A machine preset cannot outlive the selected project publication during an edit", "[network][play_topology][storage]") {
    Directory directory;
    NativeDurableFileSystem files;
    const auto project = directory.root / "project.json";
    const auto user = directory.root / "user.json";
    PlayTopologyStore writer(files, project, user);
    PlayTopologyStore editor(files, project, user);
    auto profile = Profile();
    profile.simulationPreset = 21;
    REQUIRE(writer.Reload().HasValue());
    REQUIRE(writer.SaveProfile(1, profile).HasValue());
    REQUIRE(editor.Reload().HasValue());
    profile.simulationPreset = 42;
    REQUIRE(writer.SaveProfile(2, profile).HasValue());
    const auto saved = editor.SaveUserPresets(1, {{.id = 21, .jitterTicks = 5}});
    REQUIRE(saved.HasError());
    CHECK(saved.ErrorValue().code.Value() == PlayTopologyErrors::Stale.code.Value());
    CHECK_FALSE(std::filesystem::exists(user));
    CHECK(editor.User().revision == 1);
    REQUIRE(editor.Reload().HasValue());
    CHECK(editor.SaveUserPresets(1, {{.id = 42, .jitterTicks = 5}}).HasValue());
}

TEST_CASE("Condition timelines are portable, bounded and require separate launch permission", "[network][play_topology][timeline]") {
    using enum PlayConditionAction;
    PlayTopologyCatalog project{.profiles = {Profile()}};
    project.profiles.front().simulationPreset = 21;
    project.presets = {{.id = 21, .timeline = {{1, Blackout}, {2, Restore}, {3, Disconnect}, {5, Restart}}}, {.id = 22}};
    PlayTopologyUserSettings user;
    auto caps = Capabilities();
    caps.customConditions = true;
    CHECK(PreflightPlayTopology(project, user, 1, caps).HasError());
    caps.conditionTimeline = true;
    auto plan = PreflightPlayTopology(project, user, 1, caps);
    REQUIRE(plan.HasValue());
    auto altered = plan.Value();
    altered.conditions->timeline[1].action = Clear;
    CHECK(ValidatePlayTopologyPlan(altered, project, user, caps).HasError());
    const auto encoded = SerializePlayTopologies(project);
    REQUIRE(encoded.HasValue());
    const auto root = nlohmann::json::parse(encoded.Value());
    CHECK(root.at("version") == 3);
    const auto parsed = ParsePlayTopologies(encoded.Value());
    REQUIRE(parsed.HasValue());
    CHECK(parsed.Value() == project);
    user.presets = project.presets;
    const auto local = SerializePlayTopologyOverrides(user);
    REQUIRE(local.HasValue());
    CHECK(ParsePlayTopologyOverrides(local.Value()).Value() == user);

    SECTION("wire fields and action vocabulary are closed") {
        auto wrong = root;
        wrong["version"] = 2;
        CHECK(ParsePlayTopologies(wrong.dump()).HasError());
        for (const auto &field : {"seed", "connection", "revision"}) {
            wrong = root;
            wrong["presets"][0]["timeline"][0][field] = 4;
            CHECK(ParsePlayTopologies(wrong.dump()).HasError());
        }
        wrong = root;
        wrong["presets"][0]["timeline"][0]["action"] = 255;
        CHECK(ParsePlayTopologies(wrong.dump()).HasError());
        wrong = root;
        wrong["presets"][0]["timeline"][0]["tick"] = -1;
        CHECK(ParsePlayTopologies(wrong.dump()).HasError());
    }
    SECTION("rejected transitions do not persist or preflight") {
        auto &steps = project.presets.front().timeline;
        const auto invalid = [&](std::vector<PlayConditionStep> proposal) {
            steps = std::move(proposal);
            CHECK(SerializePlayTopologies(project).HasError());
            CHECK(PreflightPlayTopology(project, {}, 1, caps).HasError());
        };
        invalid({{0, Clear}});
        invalid({{2, Clear}, {2, Blackout}});
        invalid({{2, Blackout}, {1, Restore}});
        invalid({{1, Count}});
        invalid({{1, Resume}});
        invalid({{1, Stall}, {2, Stall}});
        invalid({{1, Disconnect}, {2, Disconnect}});
        invalid({{1, Stall}, {2, Restart}});
        steps.clear();
        for (std::size_t tick = 1; tick <= MaximumPlayConditionSteps; ++tick)
            steps.push_back({tick, Clear});
        CHECK(SerializePlayTopologies(project).HasValue());
        steps.push_back({MaximumPlayConditionSteps + 1, Restart});
        CHECK(SerializePlayTopologies(project).HasError());
    }
}

TEST_CASE("Condition storage never consumes the other document as a staging file or lock", "[network][play_topology][storage][alias]") {
    NativeDurableFileSystem files;
    const PlayConditionPreset preset{.id = 21, .timeline = {{2, PlayConditionAction::Blackout}, {8, PlayConditionAction::Restore}}};
    for (const auto *suffix : {".next", ".lock"}) {
        for (const bool saveProject : {true, false}) {
            CAPTURE(suffix, saveProject);
            Directory directory;
            const auto destination = directory.root / "conditions.json";
            auto other = destination;
            other += suffix;
            const auto original = saveProject
                                      ? SerializePlayTopologyOverrides({.revision = 2, .overrides = {}, .presets = {preset}}).Value()
                                      : SerializePlayTopologies({.revision = 2, .profiles = {}, .presets = {preset}}).Value();
            Write(other, original);
            PlayTopologyStore store(files, saveProject ? destination : other, saveProject ? other : destination);
            REQUIRE(store.Reload().HasValue());
            const auto checkStorage = [](const auto &result) {
                REQUIRE(result.HasError());
                CHECK(result.ErrorValue().code.Value() == PlayTopologyErrors::Storage.code.Value());
            };
            if (saveProject)
                checkStorage(store.SaveProjectPresets(1, {preset}));
            else
                checkStorage(store.SaveUserPresets(1, {preset}));
            CHECK(store.Project().revision == (saveProject ? 1 : 2));
            CHECK(store.User().revision == (saveProject ? 2 : 1));
            CHECK(Read(other) == original);
            CHECK_FALSE(std::filesystem::exists(destination));
        }
    }
}

TEST_CASE("Condition publication rejects linked scratch files introduced after loading", "[network][play_topology][storage][alias]") {
    NativeDurableFileSystem files;
    for (const auto *suffix : {".next", ".lock"}) {
        CAPTURE(suffix);
        Directory directory;
        const auto project = directory.root / "project.json";
        const auto user = directory.root / "user.json";
        PlayTopologyStore store(files, project, user);
        REQUIRE(store.Reload().HasValue());
        REQUIRE(store.SaveUserPresets(1, {{.id = 21, .timeline = {{3, PlayConditionAction::Blackout}}}}).HasValue());
        const auto original = Read(user);
        auto scratch = project;
        scratch += suffix;
        std::error_code error;
        std::filesystem::remove(scratch, error);
        REQUIRE_FALSE(error);
        std::filesystem::create_hard_link(user, scratch, error);
        if (error)
            SKIP("Test volume does not support hard links");
        CHECK(store.SaveProjectPresets(1, {{.id = 21}}).HasError());
        CHECK(Read(user) == original);
        CHECK_FALSE(std::filesystem::exists(project));
    }
}
