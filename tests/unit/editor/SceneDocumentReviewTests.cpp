#include "Horo/Editor/SceneDocumentTransaction.h"
#include "editor/core/document/SceneDocument.h"

#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace {
    TEST_CASE("Reviewed Scene replacements publish once through canonical history", "[unit][editor][scene-review]") {
        using namespace Horo;
        using namespace Horo::Editor;
        const SceneTransactionSession session{Assets::AssetId::FromBytes({1}), 1};
        const SceneSource::SceneObjectSnapshot first{.id = {1}, .name = "First"};
        const SceneSource::SceneObjectSnapshot second{.id = {2}, .name = "Second"};
        const SceneSource::SceneObjectSnapshot created{.id = {3}, .name = "Added"};
        auto owner = SceneDocumentTransactions::Create(session, {first, second}).Value();
        auto current = [&] {
            const auto snapshot = owner.Snapshot().Value();
            return SceneTransactionContext{snapshot.session, snapshot.revision, snapshot.state, true, {}};
        };
        const auto opening = current();
        auto renamed = first;
        renamed.name = "Renamed";
        const auto fingerprint = [](const auto &object) {
            return FingerprintSceneObjectContent(object, MaximumSceneObjectFingerprintBytes).Value();
        };
        const std::vector<SceneObjectReplacement> changes{
            {.object = first.id, .priorContent = fingerprint(first), .desired = renamed},
            {.object = second.id, .priorContent = fingerprint(second)},
            {.object = created.id, .desired = created},
        };
        auto result = owner.PreviewReplacements(opening, changes);
        REQUIRE(result.HasValue());
        auto preview = std::move(result).Value();
        REQUIRE(preview.Changes().size() == 3);
        CHECK(preview.Changes()[0].desired->name == "Renamed");
        CHECK_FALSE(preview.Changes()[1].desired);
        CHECK(preview.Changes()[2].desired->name == "Added");
        CHECK(current().revision == opening.revision);
        CHECK_FALSE(owner.IsDirty().Value());
        CHECK(owner.Replay(opening, false).HasError());

        SECTION("one approval and one undo cover creation, rename, and removal") {
            const auto applied = owner.ApplyReviewedReplacements(opening, std::move(preview));
            REQUIRE(applied.HasValue());
            CHECK(applied.Value().committed);
            CHECK(applied.Value().revision == opening.revision + 1);
            const auto after = owner.Snapshot().Value();
            REQUIRE(after.objects.size() == 2);
            CHECK(after.objects[0].name == "Renamed");
            CHECK(after.objects[1].name == "Added");
            CHECK(after.dirty);
            CHECK(owner.ApplyReviewedReplacements(current(), std::move(preview)).HasError());
            REQUIRE(owner.Replay(current(), false).HasValue());
            const auto undone = owner.Snapshot().Value();
            REQUIRE(undone.objects.size() == 2);
            CHECK(undone.objects[0].name == "First");
            CHECK(undone.objects[1].name == "Second");
            CHECK_FALSE(owner.IsDirty().Value());
            CHECK(owner.Replay(current(), false).HasError());
            REQUIRE(owner.Replay(current(), true).HasValue());
            const auto redone = owner.Snapshot().Value();
            REQUIRE(redone.objects.size() == 2);
            CHECK(redone.objects[0].name == "Renamed");
            CHECK(redone.objects[1].name == "Added");
        }
        SECTION("a transferred proposal cannot retain mutable aliases into the pending review") {
            auto submitted = changes;
            submitted.front().desired->name = "Reviewed name long enough to own a separate text buffer";
            const auto expected = submitted.front().desired->name;
            // Keep only addresses, never touch a potentially retired allocation after the transfer.
            const auto operations = reinterpret_cast<std::uintptr_t>(submitted.data());
            const auto name = reinterpret_cast<std::uintptr_t>(submitted.front().desired->name.data());
            auto detached = owner.PreviewReplacements(opening, std::move(submitted));
            REQUIRE(detached.HasValue());
            const auto visible = detached.Value().Changes();
            REQUIRE(visible.size() == changes.size());
            REQUIRE(visible.front().desired);
            CHECK(reinterpret_cast<std::uintptr_t>(visible.data()) != operations);
            CHECK(reinterpret_cast<std::uintptr_t>(visible.front().desired->name.data()) != name);
            CHECK(visible.front().desired->name == expected);
            REQUIRE(owner.ApplyReviewedReplacements(opening, std::move(detached).Value()).HasValue());
            const auto applied = owner.Snapshot().Value();
            REQUIRE(applied.objects.size() == 2);
            CHECK(applied.objects.front().name == expected);
        }
        SECTION("approval may be denied") {
            auto declined = opening;
            declined.canEdit = false;
            CHECK(owner.ApplyReviewedReplacements(declined, std::move(preview)).HasError());
            CHECK_FALSE(owner.IsDirty().Value());
        }
        SECTION("a different owner with the same session values cannot use the review") {
            auto other = SceneDocumentTransactions::Create(session, {first, second}).Value();
            CHECK(other.ApplyReviewedReplacements(opening, std::move(preview)).HasError());
            CHECK_FALSE(other.IsDirty().Value());
        }
        SECTION("intervening publication invalidates the whole review") {
            REQUIRE(owner.Execute(opening, std::span{changes}.first(1)).HasValue());
            CHECK(owner.ApplyReviewedReplacements(current(), std::move(preview)).HasError());
            CHECK(owner.Snapshot().Value().objects.size() == 2);
        }
        SECTION("conflicting batches fail before review") {
            auto duplicate = changes;
            duplicate.push_back(changes.front());
            CHECK(owner.PreviewReplacements(opening, std::move(duplicate)).HasError());
            CHECK_FALSE(owner.IsDirty().Value());
        }
        SECTION("a cancelled proposal cannot be applied with fresh approval") {
            CancellationSource proposal;
            auto proposed = opening;
            proposed.cancellation = proposal.Token();
            auto pending = owner.PreviewReplacements(proposed, changes);
            REQUIRE(pending.HasValue());
            proposal.RequestCancellation();
            CHECK(owner.ApplyReviewedReplacements(opening, std::move(pending).Value()).HasError());
            CHECK_FALSE(owner.IsDirty().Value());
        }
        SECTION("no-ops do not appear in the review or create history") {
            auto unchanged =
                owner.PreviewReplacements(opening, {{.object = first.id, .priorContent = fingerprint(first), .desired = first}});
            REQUIRE(unchanged.HasValue());
            CHECK(unchanged.Value().Changes().empty());
            auto applied = owner.ApplyReviewedReplacements(opening, std::move(unchanged).Value());
            REQUIRE(applied.HasValue());
            CHECK_FALSE(applied.Value().committed);
            CHECK(owner.Replay(opening, false).HasError());
        }
    }

    TEST_CASE("Reviewed Scene batches respect locks on the destination hierarchy", "[unit][editor][scene-review]") {
        using namespace Horo;
        using namespace Horo::Editor;
        const SceneSource::SceneObjectSnapshot root{.id = {1}, .name = "Root", .editorState = {.locked = true}};
        const SceneSource::SceneObjectSnapshot group{.id = {2}, .parent = root.id, .name = "Group"};
        const SceneSource::SceneObjectSnapshot prop{.id = {3}, .name = "Prop"};
        const SceneSource::SceneObjectSnapshot other{.id = {4}, .name = "Other"};
        auto owner = SceneDocumentTransactions::Create({Assets::AssetId::FromBytes({1}), 1}, {root, group, prop, other}).Value();
        const auto base = owner.Snapshot().Value();
        const SceneTransactionContext context{base.session, base.revision, base.state, true, {}};
        const auto fingerprint = [](const auto &object) {
            return FingerprintSceneObjectContent(object, MaximumSceneObjectFingerprintBytes).Value();
        };
        auto renamed = other;
        renamed.name = "Renamed";
        std::vector<SceneObjectReplacement> changes{{.object = other.id, .priorContent = fingerprint(other), .desired = renamed}};
        SECTION("creating a child of a locked parent") {
            const SceneSource::SceneObjectSnapshot child{.id = {5}, .parent = root.id, .name = "Child"};
            changes.push_back({.object = child.id, .desired = child});
        }
        SECTION("moving an unlocked object under a group with an inherited lock") {
            auto moved = prop;
            moved.parent = group.id;
            changes.push_back({.object = prop.id, .priorContent = fingerprint(prop), .desired = moved});
        }

        CHECK(owner.PreviewReplacements(context, changes).HasError());
        CHECK(owner.Execute(context, changes).HasError());
        const auto after = owner.Snapshot().Value();
        CHECK(after.revision == base.revision);
        CHECK(after.state == base.state);
        REQUIRE(after.objects.size() == base.objects.size());
        CHECK_FALSE(after.objects[2].parent);
        CHECK(after.objects[3].name == other.name);
        CHECK_FALSE(after.dirty);
        CHECK(owner.Replay(context, false).HasError());
    }

    TEST_CASE("Reviewed Scene creation reserves snapshot capacity for existing child scenes", "[unit][editor][scene-review]") {
        using namespace Horo;
        using namespace Horo::Editor;
        SceneDocument document;
        EditorHistory history;
        const SceneSource::SceneChildReference child{{1}, Assets::AssetId::FromBytes({2})};
        const SceneSource::SceneObjectSnapshot first{.id = {1}, .name = "First"};
        const SceneSource::SceneObjectSnapshot added{.id = {2}, .name = "Added"};
        REQUIRE(document.LoadSaved({first}, {}, {child}).HasValue());
        auto bound = SceneDocumentTransactions::Bind(document, history, {Assets::AssetId::FromBytes({1}), 1});
        REQUIRE(bound.HasValue());
        auto owner = std::move(bound).Value();
        SceneTransactionLimits limits{.maximumSnapshotObjects = 2};
        const auto opening = owner.Snapshot(limits);
        REQUIRE(opening.HasValue());
        const auto &base = opening.Value();
        const SceneTransactionContext context{base.session, base.revision, base.state, true, {}};
        const std::vector<SceneObjectReplacement> changes{{.object = added.id, .desired = added}};
        const auto rejected = owner.PreviewReplacements(context, changes, limits);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == SceneTransactionError(SceneTransactionFailure::Capacity).code.Value());
        CHECK(owner.Execute(context, changes, limits).HasError());
        CHECK(document.Revision().value == base.revision);
        CHECK_FALSE(document.IsDirty());
        CHECK_FALSE(history.CanUndo());

        limits.maximumSnapshotObjects = 3;
        auto preview = owner.PreviewReplacements(context, changes, limits);
        REQUIRE(preview.HasValue());
        REQUIRE(owner.ApplyReviewedReplacements(context, std::move(preview).Value()).HasValue());
        const auto committed = owner.Snapshot(limits);
        REQUIRE(committed.HasValue());
        CHECK(committed.Value().objects.size() == 2);
        CHECK(committed.Value().childScenes == base.childScenes);
        CHECK(history.CanUndo());
    }

    TEST_CASE("Scene replacement review derives impact from effective edits", "[unit][editor][scene-review]") {
        using namespace Horo;
        using namespace Horo::Editor;
        const SceneSource::SceneObjectSnapshot camera{.id = {1}, .name = "Camera", .components = {.camera = Runtime::CameraComponent{}}};
        const SceneSource::SceneObjectSnapshot prop{.id = {2}, .name = "Prop"};
        const SceneSource::SceneObjectSnapshot unchanged{.id = {3}, .name = "Unchanged"};
        const SceneSource::SceneObjectSnapshot created{.id = {4}, .name = "Added"};
        auto owner = SceneDocumentTransactions::Create({Assets::AssetId::FromBytes({1}), 1}, {camera, prop, unchanged}).Value();
        const auto base = owner.Snapshot().Value();
        const SceneTransactionContext context{base.session, base.revision, base.state, true, {}};
        const auto fingerprint = [](const auto &object) {
            return FingerprintSceneObjectContent(object, MaximumSceneObjectFingerprintBytes).Value();
        };
        auto moved = prop;
        moved.localTransform.translation.x = 2.0F;
        const auto reviewed =
            owner.PreviewReplacements(context, {
                                                   {.object = camera.id, .priorContent = fingerprint(camera)},
                                                   {.object = prop.id, .priorContent = fingerprint(prop), .desired = moved},
                                                   {.object = unchanged.id, .priorContent = fingerprint(unchanged), .desired = unchanged},
                                                   {.object = created.id, .desired = created},
                                               });
        REQUIRE(reviewed.HasValue());
        const auto &preview = reviewed.Value();
        REQUIRE(preview.Changes().size() == 3);
        const auto impact = preview.Impact();
        CHECK(impact.createdObjects == 1);
        CHECK(impact.updatedObjects == 1);
        CHECK(impact.removedObjects == 1);
        CHECK(impact.changesWorldTransforms);
        CHECK(impact.changesCameras);
        CHECK(owner.Snapshot().Value().revision == base.revision);
        CHECK_FALSE(owner.IsDirty().Value());
        CHECK(owner.Replay(context, false).HasError());
    }
}  // namespace
