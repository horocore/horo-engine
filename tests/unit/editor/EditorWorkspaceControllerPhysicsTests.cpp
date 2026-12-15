#include "Horo/Editor/PhysicsInspector.h"
#include "Horo/Editor/SceneTransactionContext.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"
#include "editor/core/document/SceneDocument.h"
#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/core/workspace/ColliderViewportRequest.h"
#include "editor/core/workspace/PhysicsInspectorRequest.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/screen/EditorWorkspaceDependencies.h"

#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <utility>
#include <vector>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;

    /** @brief Explicit test owner/project identities, never production fallback bindings. */
    Assets::AssetId Identity(const std::uint8_t value) {
        std::array<std::uint8_t, 16> bytes{};
        bytes.back() = value;
        return Assets::AssetId::FromBytes(bytes);
    }

    /** @brief Capture the actual controller projection fence for one complete body/collider creation. */
    EditorWorkspaceViewCommandData Creation(const EditorWorkspaceViewModel &view) {
        const auto id = view.objects.front().id;
        Runtime::RigidBodyComponent body{.id = {1}, .body = {10}};
        Runtime::ColliderComponent collider{.id = {2},
                                            .collider = {20},
                                            .body = {{id.value}, {10}},
                                            .collisionProfile = Physics::CollisionProfileId::FromBytes(Identity(2).Bytes()),
                                            .materials = {{Physics::PhysicsMaterialSlotId::FromValue(1), Identity(3)}}};
        EditorWorkspaceViewCommandData command;
        command.command = EditorWorkspaceViewCommand::UpdatePhysicsComponents;
        command.objectPayload = id;
        command.physicsPayload = PhysicsInspectorCommand{{view.PhysicsContext(), view.physicsSelectionRevision, {body, {collider}, {}}}};
        return command;
    }

    /** @brief Select through the real selection authority instead of mutating its view model. */
    void Select(EditorWorkspaceController &controller, const SceneObjectId object) {
        EditorWorkspaceViewCommandData command;
        command.command = EditorWorkspaceViewCommand::SelectObject;
        command.objectPayload = object;
        controller.ProcessCommand(command);
    }

    /** @brief Select collider targets using the controller's current document and selection fences. */
    void SelectColliders(EditorWorkspaceController &controller, std::vector<ColliderEditTarget> targets) {
        const auto &view = controller.ViewModel();
        const EditorWorkspaceViewCommandData
            selection{.command = EditorWorkspaceViewCommand::SelectPhysicsColliders,
                      .colliderPayload = std::make_shared<const ColliderViewportRequest>(
                          ColliderViewportRequest{view.PhysicsContext(), view.colliderSelectionRevision, std::move(targets), {}})};
        controller.ProcessCommand(selection);
    }

    /** @brief Author a real two-child compound through the existing Inspector command path. */
    void CreateCompound(EditorWorkspaceController &controller) {
        Select(controller, controller.ViewModel().objects.front().id);
        auto creation = Creation(controller.ViewModel());
        auto &colliders = creation.physicsPayload.Request()->values.colliders;
        auto second = colliders.front();
        second.id = {3};
        second.collider = {21};
        second.localPose.translation.x = 2;
        colliders.push_back(second);
        controller.ProcessCommand(creation);
        REQUIRE(controller.ViewModel().physicsEditError.empty());
        REQUIRE(controller.ViewModel().viewportColliders.size() == 2);
    }
}  // namespace

TEST_CASE("Physics Inspector controller commits once through canonical history and events", "[unit][editor][physics][inspector]") {
    Runtime::RuntimeSceneService runtime;
    EditorWorkspaceController controller{"test-project", runtime, {}, {.world = {.documentSessionOwner = Identity(1)}}};
    REQUIRE(controller.ViewModel().objects.size() == 1);
    Select(controller, controller.ViewModel().objects.front().id);
    auto command = Creation(controller.ViewModel());
    std::size_t events = 0;
    auto subscription = controller.DataBus().Subscribe<SceneDocumentChangedEvent>([&](const auto &) {
        ++events;
    });
    controller.ProcessCommand(command);
    CHECK(controller.ViewModel().physicsEditError.empty());
    CHECK(controller.ViewModel().objects.front().components.rigidBody.has_value());
    CHECK(controller.ViewModel().canUndo);
    CHECK(events == 1);
    controller.ProcessCommand(command);
    CHECK_FALSE(controller.ViewModel().physicsEditError.empty());
    CHECK(events == 1);
    EditorWorkspaceViewCommandData replay;
    replay.command = EditorWorkspaceViewCommand::UndoScene;
    controller.ProcessCommand(replay);
    CHECK_FALSE(controller.ViewModel().objects.front().components.rigidBody.has_value());
    CHECK(events == 2);
    replay.command = EditorWorkspaceViewCommand::RedoScene;
    controller.ProcessCommand(replay);
    CHECK(controller.ViewModel().objects.front().components.rigidBody.has_value());
    CHECK(events == 3);
}

TEST_CASE("Physics Inspector rejects an expired selection even if the same object is selected again",
          "[unit][editor][physics][inspector]") {
    Runtime::RuntimeSceneService runtime;
    EditorWorkspaceController controller{"test-project", runtime, {}, {.world = {.documentSessionOwner = Identity(1)}}};
    const auto first = controller.ViewModel().objects.front().id;
    Select(controller, first);
    auto stale = Creation(controller.ViewModel());
    EditorWorkspaceViewCommandData clear;
    clear.command = EditorWorkspaceViewCommand::SelectObject;
    clear.objectSelection = ObjectSelectionRequest{};
    controller.ProcessCommand(clear);
    Select(controller, first);
    CHECK(controller.ViewModel().documentRevision.value == stale.physicsPayload.Request()->context.revision);
    controller.ProcessCommand(stale);
    CHECK_FALSE(controller.ViewModel().physicsEditError.empty());
    CHECK_FALSE(controller.ViewModel().objects.front().components.rigidBody.has_value());
}

TEST_CASE("Copied Physics inspector commands retain independent drafts and moved-from commands cannot commit",
          "[unit][editor][physics][inspector]") {
    Runtime::RuntimeSceneService runtime;
    EditorWorkspaceController controller{"test-project", runtime, {}, {.world = {.documentSessionOwner = Identity(1)}}};
    Select(controller, controller.ViewModel().objects.front().id);
    const auto original = Creation(controller.ViewModel());
    auto copied = original;
    copied.physicsPayload.Request()->values.colliders.front().localPose.translation.x = 2.0F;
    CHECK(original.physicsPayload.Request()->values.colliders.front().localPose.translation.x == 0.0F);

    auto assigned = original;
    assigned = copied;
    copied.physicsPayload.Request()->values.colliders.front().localPose.translation.x = 3.0F;
    const auto ready = std::move(assigned);
    CHECK_FALSE(assigned.physicsPayload.Request());
    const auto revision = controller.ViewModel().documentRevision;
    controller.ProcessCommand(assigned);
    CHECK(controller.ViewModel().documentRevision == revision);
    CHECK_FALSE(controller.ViewModel().objects.front().components.rigidBody);

    controller.ProcessCommand(ready);
    const auto &published = controller.ViewModel().objects.front().components.colliders;
    REQUIRE(published.size() == 1);
    CHECK(published.front().localPose.translation.x == 2.0F);
}

TEST_CASE("Physics Inspector requires the explicit host document opening identity", "[unit][editor][physics][inspector]") {
    Runtime::RuntimeSceneService runtime;
    EditorWorkspaceController controller{"test-project", runtime, {}};
    Select(controller, controller.ViewModel().objects.front().id);
    controller.ProcessCommand(Creation(controller.ViewModel()));
    CHECK_FALSE(controller.ViewModel().physicsEditError.empty());
    CHECK_FALSE(controller.ViewModel().objects.front().components.rigidBody.has_value());
}

TEST_CASE("Collider viewport edits use the real Inspector transaction owner and one undo event", "[unit][editor][physics][collider]") {
    Runtime::RuntimeSceneService runtime;
    EditorWorkspaceController controller{"test-project", runtime, {}, {.world = {.documentSessionOwner = Identity(1)}}};
    CreateCompound(controller);
    const auto &view = controller.ViewModel();
    SelectColliders(controller, {view.viewportColliders[0].target, view.viewportColliders[1].target});
    REQUIRE(controller.ViewModel().selectedColliders.size() == 2);
    const auto before = controller.ViewModel().documentRevision;
    auto draft = controller.ViewModel().viewportColliders.front().localTransform;
    draft.translation.x = 1;
    const auto edits = EvaluateColliderGroupTransform(controller.ViewModel().viewportColliders, draft, false);
    REQUIRE(edits.HasValue());
    const EditorWorkspaceViewCommandData commit{.command = EditorWorkspaceViewCommand::CommitPhysicsColliders,
                                                .colliderPayload = std::make_shared<const ColliderViewportRequest>(
                                                    ColliderViewportRequest{view.PhysicsContext(), view.colliderSelectionRevision,
                                                                            view.selectedColliders, edits.Value()})};
    std::size_t events = 0;
    auto subscription = controller.DataBus().Subscribe<SceneDocumentChangedEvent>([&](const auto &) {
        ++events;
    });
    controller.ProcessCommand(commit);
    REQUIRE(controller.ViewModel().physicsEditError.empty());
    CHECK(controller.ViewModel().documentRevision.value == before.value + 1);
    CHECK(events == 1);
    const auto &colliders = controller.ViewModel().objects.front().components.colliders;
    CHECK(Math::NearlyEqual(colliders[0].localPose.translation.x, 1));
    CHECK(Math::NearlyEqual(colliders[1].localPose.translation.x, 3));
    CHECK(colliders[0].generation == 2);
    CHECK(colliders[1].generation == 2);
    controller.ProcessCommand(commit);
    CHECK_FALSE(controller.ViewModel().physicsEditError.empty());
    CHECK(events == 1);
    EditorWorkspaceViewCommandData replay;
    replay.command = EditorWorkspaceViewCommand::UndoScene;
    controller.ProcessCommand(replay);
    CHECK(events == 2);
    CHECK(controller.ViewModel().objects.front().components.colliders[0].localPose.translation.x == 0);
    CHECK(controller.ViewModel().objects.front().components.colliders[1].localPose.translation.x == 2);
}

TEST_CASE("Navigation updates ignore attached collider gestures", "[unit][editor][physics][collider]") {
    Runtime::RuntimeSceneService runtime;
    EditorWorkspaceController controller{"test-project", runtime, {}, {.world = {.documentSessionOwner = Identity(1)}}};
    CreateCompound(controller);
    const auto &view = controller.ViewModel();
    const auto target = view.viewportColliders.front().target;
    SelectColliders(controller, {target});
    REQUIRE(view.selectedColliders.size() == 1);
    REQUIRE(view.physicsEditError.empty());

    auto transform = view.viewportColliders.front().localTransform;
    transform.translation.x = 1;
    const EditorWorkspaceViewCommandData
        navigation{.command = EditorWorkspaceViewCommand::UpdateNavigationComponents,
                   .colliderPayload = std::make_shared<const ColliderViewportRequest>(
                       ColliderViewportRequest{view.PhysicsContext(), view.colliderSelectionRevision, {target}, {{target, 1, transform}}})};
    const auto revision = view.documentRevision;
    controller.ProcessCommand(navigation);

    CHECK(view.physicsEditError.empty());
    CHECK(view.documentRevision == revision);
    CHECK(view.objects.front().components.colliders.front().localPose.translation.x == 0);
}

TEST_CASE("Collider viewport selection and permission fences reject detached stale gestures", "[unit][editor][physics][collider]") {
    Runtime::RuntimeSceneService runtime;
    EditorWorkspaceController controller{"test-project", runtime, {}, {.world = {.documentSessionOwner = Identity(1)}}};
    const auto id = controller.ViewModel().objects.front().id;
    Select(controller, id);
    controller.ProcessCommand(Creation(controller.ViewModel()));
    REQUIRE(controller.ViewModel().physicsEditError.empty());
    const auto &view = controller.ViewModel();
    const auto target = view.viewportColliders.front().target;
    SelectColliders(controller, {target});
    auto transform = controller.ViewModel().viewportColliders.front().localTransform;
    transform.translation.x = 1;
    ColliderViewportRequest commitRequest{view.PhysicsContext(), view.colliderSelectionRevision, {target}, {{target, 1, transform}}};
    const auto revision = view.documentRevision;
    SECTION("new child selection invalidates an earlier gesture") {
        SelectColliders(controller, {target});
    }
    SECTION("changing scene selection cancels child mode") {
        Select(controller, id);
    }
    SECTION("a forged edit cannot target an unselected child") {
        commitRequest.edits.front().target.component = {999};
    }
    SECTION("permission is explicit") {
        commitRequest.context.canEdit = false;
    }
    SECTION("cancel wins") {
        CancellationSource cancellation;
        cancellation.RequestCancellation();
        commitRequest.context.cancellation = cancellation.Token();
    }
    const EditorWorkspaceViewCommandData commit{.command = EditorWorkspaceViewCommand::CommitPhysicsColliders,
                                                .colliderPayload =
                                                    std::make_shared<const ColliderViewportRequest>(std::move(commitRequest))};
    controller.ProcessCommand(commit);
    CHECK_FALSE(view.physicsEditError.empty());
    CHECK(view.documentRevision == revision);
    CHECK(view.objects.front().components.colliders.front().localPose.translation.x == 0);
}
