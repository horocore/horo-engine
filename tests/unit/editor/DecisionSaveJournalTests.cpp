#include "Horo/Editor/ProjectMutation.h"
#include "Horo/Assets/AssetSourcePublication.h"
#include "Horo/Foundation/Platform.h"
#include "OwnedTestDirectory.h"
#include "editor/screens/workspace/ai/decisions/DecisionSaveJournal.h"
#include "editor/screens/workspace/ai/decisions/graph/DecisionGraphLayoutStorage.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <span>
#include <string_view>

namespace Horo::Editor {
    namespace {
        /** @brief A persisted pair as observed after the writer stops. */
        enum class SavedPair {
            GraphOnly,
            Complete,
            ForeignLayout
        };

        /** @brief Publishes one file while the fixture holds the same lease as the production writer. */
        void Publish(const std::filesystem::path &root, const std::filesystem::path &path, const Assets::AssetSourceIdentity &previous,
                     const std::span<const std::byte> bytes, const ExclusiveFileLock &lease, DurableFileSystem &files) {
            const auto result = Assets::PublishAssetSource(root, path, previous, bytes, lease, files);
            REQUIRE(result.HasValue());
            REQUIRE(result.Value().status == Assets::AssetSourcePublicationStatus::Durable);
        }

        /** @brief Gives a binary capsule fixture a stable view of its literal bytes. */
        std::span<const std::byte> Bytes(const std::string_view text) {
            return std::as_bytes(std::span{text});
        }
    }  // namespace

    TEST_CASE("Decision save journal reconciles only the exact written pair", "[unit][editor][decision-graph][recovery]") {
        const auto pair = GENERATE(SavedPair::GraphOnly, SavedPair::Complete, SavedPair::ForeignLayout);
        const bool emptySource = GENERATE(false, true);
        CAPTURE(pair, emptySource);
        const Tests::OwnedTestDirectory directory("decision-save-journal");
        const auto root = std::filesystem::canonical(directory.Path());
        const DecisionSaveJournalKey key{Assets::AssetId::FromBytes({1}), "decision.horo", root / "decision.horo"};
        const auto layout = DecisionLayoutPath(key.sourcePath);
        const auto beforeGraph = Bytes(emptySource ? "" : "graph before");
        const auto afterGraph = Bytes("graph after");
        const auto beforeLayout = Bytes("layout before");
        const auto afterLayout = Bytes("layout after");
        const auto foreignLayout = Bytes("external layout");
        NativeDurableFileSystem files;
        const ProjectMutationCoordinator mutations(files);
        REQUIRE(files.WriteDurable(key.sourcePath, beforeGraph).HasValue());
        REQUIRE(files.WriteDurable(layout, beforeLayout).HasValue());
        const auto oldGraph = Assets::CaptureAssetSource(root, key.sourcePath, 128);
        const auto oldLayout = Assets::CaptureAssetSource(root, layout, 128);
        REQUIRE(oldGraph.HasValue());
        REQUIRE(oldLayout.HasValue());

        const auto projectLease = mutations.TryAcquire({root, ProjectMutationOwner::Save, "decision-journal-test"});
        REQUIRE(projectLease.HasValue());
        {
            const auto graphLock = Assets::AssetSourcePublicationLockPath(root, key.sourcePath);
            const auto layoutLock = Assets::AssetSourcePublicationLockPath(root, layout);
            REQUIRE(graphLock.HasValue());
            REQUIRE(layoutLock.HasValue());
            const auto graphLease = files.TryAcquireExclusive(graphLock.Value(), "decision-journal-test");
            const auto layoutLease = files.TryAcquireExclusive(layoutLock.Value(), "decision-journal-test");
            REQUIRE(graphLease.HasValue());
            REQUIRE(layoutLease.HasValue());
            REQUIRE(
                PrepareDecisionSaveJournal(root, key, beforeGraph, afterGraph, oldLayout.Value().identity, afterLayout, files).HasValue());
            Publish(root, key.sourcePath, oldGraph.Value().identity, afterGraph, graphLease.Value(), files);
            if (pair != SavedPair::GraphOnly) {
                Publish(root, layout, oldLayout.Value().identity, pair == SavedPair::Complete ? afterLayout : foreignLayout,
                        layoutLease.Value(), files);
            }
        }

        CHECK(AdmitDecisionSaveJournal(root, key.asset).HasError());
        const auto recovered = RecoverDecisionSaveJournal(root, key, files);
        const auto graphOnDisk = Assets::CaptureAssetSource(root, key.sourcePath, 128);
        const auto layoutOnDisk = Assets::CaptureAssetSource(root, layout, 128);
        const auto journal = ReadDecisionSaveJournalIdentity(root, key.asset);
        REQUIRE(graphOnDisk.HasValue());
        REQUIRE(layoutOnDisk.HasValue());
        REQUIRE(journal.HasValue());
        if (pair == SavedPair::ForeignLayout) {
            REQUIRE(recovered.HasError());
            CHECK(recovered.ErrorValue().code.Value() == Assets::AssetSourceErrors::Conflict.code.Value());
            CHECK(std::ranges::equal(graphOnDisk.Value().bytes, afterGraph));
            CHECK(std::ranges::equal(layoutOnDisk.Value().bytes, foreignLayout));
            CHECK(journal.Value().has_value());
            return;
        }

        REQUIRE(recovered.HasValue());
        CHECK_FALSE(journal.Value().has_value());
        CHECK(graphOnDisk.Value().identity.exists);
        CHECK(std::ranges::equal(graphOnDisk.Value().bytes, pair == SavedPair::GraphOnly ? beforeGraph : afterGraph));
        CHECK(std::ranges::equal(layoutOnDisk.Value().bytes, pair == SavedPair::GraphOnly ? beforeLayout : afterLayout));
    }
}  // namespace Horo::Editor
