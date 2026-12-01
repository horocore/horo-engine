#include "Horo/Foundation/JobSystem.h"
#include "OwnedTestDirectory.h"
#include "editor/core/document/SceneFileInspection.h"
#include "editor/core/document/SceneFileWatchService.h"

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string_view>
#include <thread>
#include <utility>

using namespace Horo;
using namespace Horo::Editor;

namespace {
    using namespace std::chrono_literals;

    /** @brief Publishes raw fixture bytes and closes the file before the worker reads it. */
    void WriteSceneBytes(const std::filesystem::path &scene, const std::string_view bytes) {
        std::ofstream output(scene, std::ios::binary | std::ios::trunc);
        REQUIRE(output.is_open());
        output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        output.close();
        REQUIRE(output.good());
    }

    /** @brief Waits for the accepted inspection to reach a terminal state. */
    void WaitForWatchIdle(const SceneFileWatchService &watcher) {
        const auto deadline = std::chrono::steady_clock::now() + 5s;
        while (watcher.HasPendingInspection() && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(1ms);
        }
        REQUIRE_FALSE(watcher.HasPendingInspection());
    }

    /** @brief Consumes the single result after Request can safely be used again. */
    [[nodiscard]] SceneFileWatchUpdate WaitForWatchUpdate(SceneFileWatchService &watcher) {
        WaitForWatchIdle(watcher);
        auto updates = watcher.DrainUpdates();
        REQUIRE(updates.size() == 1);
        return std::move(updates.front());
    }
}  // namespace

TEST_CASE("Scene File Watch Inspects Exact Bytes Without Decoding Scene", "[unit][editor][persistence][watch]") {
    Tests::OwnedTestDirectory project("horo-scene-watch-bytes");
    const auto scene = project.Path() / "inspect space.horo";
    WriteSceneBytes(scene, "abc");

    JobSystem jobs(JobSystemConfig{.workerCount = 1, .maxQueuedJobs = 8});
    SceneFileWatchService watcher(jobs);
    auto requested = watcher.Request(project.Path(), scene);
    REQUIRE(requested.HasValue());

    const auto first = WaitForWatchUpdate(watcher);
    CHECK(first.generation == requested.Value());
    REQUIRE(first.fingerprint.has_value());
    CHECK_FALSE(first.error.has_value());
    CHECK(first.fingerprint->exists);
    CHECK(first.fingerprint->byteSize == 3);
    CHECK(first.fingerprint->checksum == "sha256:ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    WriteSceneBytes(scene, "def");
    requested = watcher.Request(project.Path(), scene);
    REQUIRE(requested.HasValue());

    const auto second = WaitForWatchUpdate(watcher);
    CHECK(second.generation == requested.Value());
    REQUIRE(second.fingerprint.has_value());
    CHECK_FALSE(second.error.has_value());
    CHECK(second.fingerprint->byteSize == first.fingerprint->byteSize);
    CHECK(second.fingerprint->checksum != first.fingerprint->checksum);
}

TEST_CASE("Scene File Watch Reset Discards Completed Stale Generation", "[unit][editor][persistence][watch]") {
    Tests::OwnedTestDirectory project("horo-scene-watch-generation");
    const auto scene = project.Path() / "main.horo";
    WriteSceneBytes(scene, "original");

    JobSystem jobs(JobSystemConfig{.workerCount = 1, .maxQueuedJobs = 8});
    SceneFileWatchService watcher(jobs);
    const auto staleGeneration = watcher.Request(project.Path(), scene);
    REQUIRE(staleGeneration.HasValue());
    WaitForWatchIdle(watcher);

    watcher.Reset();
    REQUIRE(watcher.DrainUpdates().empty());

    WriteSceneBytes(scene, "replacement");
    const auto currentGeneration = watcher.Request(project.Path(), scene);
    REQUIRE(currentGeneration.HasValue());
    CHECK(currentGeneration.Value() > staleGeneration.Value());

    const auto update = WaitForWatchUpdate(watcher);
    CHECK(update.generation == currentGeneration.Value());
    REQUIRE(update.fingerprint.has_value());
    CHECK(*update.fingerprint == FingerprintSceneBytes("replacement"));
}

TEST_CASE("Scene File Inspection Preserves Path And Read Diagnostics", "[unit][editor][persistence][watch]") {
    Tests::OwnedTestDirectory project("horo-scene-inspection");
    const auto scene = project.Path() / "missing.horo";
    const auto missing = InspectProjectSceneFingerprint(project.Path(), scene);
    REQUIRE(missing.HasValue());
    CHECK_FALSE(missing.Value().exists);

    const auto escaped = InspectProjectSceneFingerprint(project.Path(), project.Path() / ".." / "outside.horo");
    REQUIRE(escaped.HasError());
    CHECK(escaped.ErrorValue().code.Value() == "scene_persistence.path_invalid");

    WriteSceneBytes(scene, "");
    const auto empty = InspectProjectSceneFingerprint(project.Path(), scene);
    REQUIRE(empty.HasError());
    CHECK(empty.ErrorValue().code.Value() == "scene_persistence.read_failed");
}
