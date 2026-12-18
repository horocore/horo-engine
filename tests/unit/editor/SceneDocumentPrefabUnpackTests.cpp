#include "Horo/Editor/SceneDocumentTransaction.h"
#include "SceneDocumentTestSupport.h"

namespace {
    using namespace Horo::Editor::SceneDocumentTestSupport;

    TEST_CASE("Unpacking validates the whole replacement before consuming identities or history", "[unit][editor][prefab]") {
        using namespace Horo;
        using namespace Horo::Editor;
        SceneDocument document;
        EditorHistory history;
        const ScenePrefabInstance original{Prefab::PrefabInstanceId::Create(8).Value(), PrefabAsset()};
        REQUIRE(document.LoadSaved({}, {original}).HasValue());
        auto port = SceneDocumentTransactions::Bind(document, history, {Assets::AssetId::FromBytes({1}), 1}).Value();
        const auto base = port.Snapshot().Value();
        const SceneTransactionContext context{base.session, base.revision, base.state, true, {}};
        const SceneObjectSnapshot root{.id = document.NextObjectId(), .name = "Root"};
        SceneObjectSnapshot child{.id = {root.id.value + 1}, .parent = root.id, .name = "Child"};
        SECTION("exact final capacity excludes the removed placement") {
            REQUIRE(port.UnpackPrefab(context, original, {root, child}, {.maximumChanges = 2, .maximumSnapshotObjects = 2}).HasValue());
            CHECK(document.PrefabInstances().empty());
            CHECK(document.Objects().size() == 2);
            CHECK(history.CanUndo());
        }
        SECTION("rejected replacements are atomic") {
            SECTION("missing child parent") {
                child.parent.reset();
                CHECK(port.UnpackPrefab(context, original, {root, child}).HasError());
            }
            SECTION("identity collision") {
                child.id = root.id;
                CHECK(port.UnpackPrefab(context, original, {root, child}).HasError());
            }
            SECTION("over capacity") {
                CHECK(port.UnpackPrefab(context, original, {root, child}, {.maximumChanges = 1}).HasError());
            }
            SECTION("mismatched source") {
                auto stale = original;
                stale.sourcePrefab = PrefabAsset(42);
                CHECK(port.UnpackPrefab(context, stale, {root}).HasError());
            }
            CHECK(document.NextObjectId() == root.id);
            CHECK(document.Objects().empty());
            REQUIRE(document.PrefabInstances().size() == 1);
            CHECK(document.PrefabInstances().front() == original);
            CHECK(document.Revision().value == base.revision);
            CHECK_FALSE(history.CanUndo());
        }
    }
}  // namespace
