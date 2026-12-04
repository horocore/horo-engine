#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/panels/inspector/add_component/AddComponentMenu.h"

#include <catch2/catch_test_macros.hpp>
#include <filesystem>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
}  // namespace

TEST_CASE("Registry actions retain canonical commands and detached Physics ownership", "[editor][component-registry]") {
    SceneObject object{.id = {7}, .name = "Box"};
    PhysicsInspectorSession physics;
    physics.Begin(object, {}, 1);
    EditorWorkspaceViewCommandData command;
    ApplyAddComponentAction(ComponentType::Camera, object, "/project", physics, command);
    CHECK(command.command == EditorWorkspaceViewCommand::AddComponentToObject);
    CHECK(command.objectPayload == object.id);
    CHECK(command.componentTypePayload == ComponentType::Camera);
    CHECK_FALSE(object.components.camera.has_value());
    command = {};
    ApplyAddComponentAction(AddPhysicsComponent::TriggerCollider, object, "/project", physics, command);
    CHECK(command.command == EditorWorkspaceViewCommand::None);
    REQUIRE(physics.Draft().body.has_value());
    REQUIRE(physics.Draft().colliders.size() == 1);
    CHECK(physics.Draft().colliders.front().value.sensor);
    CHECK(object.components.colliders.empty());
    CHECK_FALSE(object.components.rigidBody.has_value());
    CHECK(physics.Request().HasError());
    ApplyAddComponentAction(AddComponentWorkflow::CreateScript, object, "/projects/My Game", physics, command);
    CHECK(command.command == EditorWorkspaceViewCommand::CreateLuaBehavior);
    REQUIRE(command.stringPayload);
    CHECK(std::filesystem::path{*command.stringPayload} == std::filesystem::path{"/projects/My Game/Assets/Scripts"});
}
