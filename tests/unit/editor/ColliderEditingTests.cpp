#include "ColliderEditingTestSupport.h"
#include "Horo/Editor/SceneDocumentTransaction.h"
#include "Horo/Scene/SceneSource.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <limits>
#include <thread>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;

    using namespace Horo::Editor::ColliderEditingTestSupport;

    /** @brief Capture the actual canonical transaction fence, including replacement generation. */
    SceneTransactionContext Fence(const SceneTransactionSnapshot &snapshot) {
        return {snapshot.session, snapshot.revision, snapshot.state, true, {}};
    }

    /** @brief Encode canonical persistence bytes to prove rejected edits/undo preserve unrelated content. */
    std::string Bytes(const SceneTransactionSnapshot &snapshot) {
        return SceneSource::EncodeSceneSource({snapshot.objects, snapshot.prefabInstances});
    }
}  // namespace

TEST_CASE("Collider group gesture snaps from baseline and commits one canonical history item", "[unit][editor][physics][collider]") {
    auto created = SceneDocumentTransactions::Create({Asset(1), 1}, Root());
    REQUIRE(created.HasValue());
    auto owner = std::move(created).Value();
    const auto before = owner.Snapshot().Value();
    const auto children = ProjectPhysicsColliders(before.objects).Value();
    auto draft = children.front().localTransform;
    draft.translation = {0.26F, 0, 0};
    const auto edits = EvaluateColliderGroupTransform(children, draft, true);
    REQUIRE(edits.HasValue());
    REQUIRE(edits.Value().size() == 2);
    CHECK(Math::NearlyEqual(edits.Value()[0].transform.translation.x, 0.3F));
    CHECK(Math::NearlyEqual(edits.Value()[1].transform.translation.x, 2.3F));
    const auto prepared = PrepareColliderTransformEdits(before, edits.Value());
    REQUIRE(prepared.HasValue());
    REQUIRE(prepared.Value().size() == 2);
    REQUIRE(owner.Execute(Fence(before), prepared.Value()).HasValue());
    const auto after = owner.Snapshot().Value();
    CHECK(after.revision == before.revision + 1);
    CHECK(after.objects.back().localTransform == before.objects.back().localTransform);
    CHECK(after.objects.back().components.colliders.front().generation == 2);
    CHECK(after.objects.back().components.colliders.front().materials == before.objects.back().components.colliders.front().materials);
    CHECK(after.objects.back().components.colliders.front().body == before.objects.back().components.colliders.front().body);
    REQUIRE(owner.Replay(Fence(after), false).HasValue());
    CHECK(Bytes(owner.Snapshot().Value()) == Bytes(before));
    REQUIRE(owner.Replay(Fence(owner.Snapshot().Value()), true).HasValue());
    CHECK(Bytes(owner.Snapshot().Value()) == Bytes(after));
    CHECK(owner.Execute(Fence(before), prepared.Value()).HasError());
}

TEST_CASE("Collider atomic preparation rejects invalid stale cancelled reload and shutdown inputs", "[unit][editor][physics][collider]") {
    auto created = SceneDocumentTransactions::Create({Asset(1), 1}, Root());
    REQUIRE(created.HasValue());
    auto owner = std::move(created).Value();
    const auto before = owner.Snapshot().Value();
    const auto children = ProjectPhysicsColliders(before.objects).Value();
    auto draft = children.front().localTransform;
    draft.translation.x = 1;
    auto edits = EvaluateColliderGroupTransform(children, draft, false).Value();
    SECTION("duplicate identity") {
        edits.push_back(edits.front());
    }
    SECTION("missing child") {
        edits.back().target.component = {999};
    }
    SECTION("stale generation") {
        ++edits.back().generation;
    }
    SECTION("nonfinite pose") {
        edits.back().transform.translation.x = std::numeric_limits<float>::quiet_NaN();
    }
    SECTION("invalid dimensions") {
        edits.back().transform.scale.x = 0;
    }
    SECTION("bounded capacity") {
        auto limits = SceneTransactionLimits{};
        limits.maximumPreparedBytes = 1;
        CHECK(PrepareColliderTransformEdits(before, edits, limits).HasError());
        CHECK(Bytes(owner.Snapshot().Value()) == Bytes(before));
        return;
    }
    CHECK(PrepareColliderTransformEdits(before, edits).HasError());
    CHECK(Bytes(owner.Snapshot().Value()) == Bytes(before));
}

TEST_CASE("Collider transactions reject cancelled replaced foreign-thread and closed owners", "[unit][editor][physics][collider]") {
    auto created = SceneDocumentTransactions::Create({Asset(1), 1}, Root());
    REQUIRE(created.HasValue());
    auto owner = std::move(created).Value();
    const auto before = owner.Snapshot().Value();
    const auto children = ProjectPhysicsColliders(before.objects).Value();
    auto draft = children.front().localTransform;
    draft.translation.x = 1;
    auto edits = EvaluateColliderGroupTransform(children, draft, false).Value();
    SECTION("cancelled commit") {
        const auto changes = PrepareColliderTransformEdits(before, edits).Value();
        CancellationSource cancellation;
        cancellation.RequestCancellation();
        auto fence = Fence(before);
        fence.cancellation = cancellation.Token();
        CHECK(owner.Execute(fence, changes).HasError());
        CHECK(Bytes(owner.Snapshot().Value()) == Bytes(before));
        return;
    }
    SECTION("foreign replacement session") {
        const auto changes = PrepareColliderTransformEdits(before, edits).Value();
        auto fence = Fence(before);
        ++fence.session.generation;
        CHECK(owner.Execute(fence, changes).HasError());
        CHECK(Bytes(owner.Snapshot().Value()) == Bytes(before));
        return;
    }
    SECTION("wrong thread and shutdown") {
        const auto changes = PrepareColliderTransformEdits(before, edits).Value();
        bool rejected = false;
        std::thread other([&] {
            rejected = owner.Execute(Fence(before), changes).HasError();
        });
        other.join();
        CHECK(rejected);
        owner.Shutdown();
        CHECK(owner.Execute(Fence(before), changes).HasError());
        return;
    }
}
