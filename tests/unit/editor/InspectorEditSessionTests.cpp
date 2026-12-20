#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/screens/workspace/panels/inspector/edits/InspectorEditSession.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <variant>

namespace {
    using Horo::SceneSource::SceneObjectId;

    [[nodiscard]] Horo::Editor::SceneObject MakeCameraObject(const SceneObjectId id) {
        Horo::Editor::SceneObject object{
            .id = id,
            .name = "Camera",
            .kind = Horo::Editor::SceneObjectKind::Camera,
        };
        object.components.camera = Horo::Runtime::CameraComponent{};
        return object;
    }

    [[nodiscard]] Horo::Editor::SceneObject MakeLightObject(const SceneObjectId id) {
        Horo::Editor::SceneObject object{
            .id = id,
            .name = "Light",
            .kind = Horo::Editor::SceneObjectKind::Light,
        };
        object.components.light = Horo::Runtime::LightComponent{.kind = Horo::Runtime::LightKind::Point};
        return object;
    }
}  // namespace

TEST_CASE("Inspector edit session reduces name edits without ImGui", "[unit][editor]") {
    using namespace Horo::Editor;
    InspectorEditSession session;
    const SceneObject object = MakeCameraObject(SceneObjectId{11});
    REQUIRE(std::holds_alternative<std::monostate>(session.BeginObject(object, DocumentRevision{3})));

    session.Draft().name = "Gameplay Camera";
    const auto action = session.ApplyNameEdit(InspectorNameEdit{.committed = true}, object, true);
    const auto *rename = std::get_if<InspectorActions::RenameObject>(&action);
    REQUIRE(rename != nullptr);
    REQUIRE(rename->object == object.id);
    REQUIRE(rename->name == "Gameplay Camera");

    session.Draft().name.clear();
    REQUIRE(std::holds_alternative<std::monostate>(session.ApplyNameEdit(InspectorNameEdit{.committed = true}, object, true)));
    static_cast<void>(session.ApplyNameEdit(InspectorNameEdit{.cancelled = true}, object, true));
    REQUIRE((session.Draft().name == object.name));
}

TEST_CASE("Inspector edit session owns transform preview lifecycle", "[unit][editor]") {
    using namespace Horo::Editor;
    InspectorEditSession session;
    const SceneObject object = MakeCameraObject(SceneObjectId{21});
    static_cast<void>(session.BeginObject(object, DocumentRevision{1}));

    session.Draft().position[0] = 4.0F;
    const auto previewAction = session.ApplyTransformEdit(
        InspectorTransformEdit{
            .changed = true,
            .changedAxes = {.position = {true, false, false}},
        },
        true);
    const auto *preview = std::get_if<InspectorActions::PreviewTransform>(&previewAction);
    REQUIRE(preview != nullptr);
    REQUIRE((session.HasTransformPreview()));
    REQUIRE(preview->updates.size() == 1);
    REQUIRE(preview->updates.front().object == object.id);
    REQUIRE(preview->updates.front().localTransform.translation.x == 4.0F);

    const auto cancelAction = session.ApplyTransformEdit(InspectorTransformEdit{.cancelRequested = true}, true);
    const auto *cancelled = std::get_if<InspectorActions::CancelTransformPreview>(&cancelAction);
    REQUIRE(cancelled != nullptr);
    REQUIRE(cancelled->object == object.id);
    REQUIRE((!session.HasTransformPreview()));
    REQUIRE((session.Draft().position[0] == object.localTransform.translation.x));

    session.Draft().position[1] = 6.0F;
    const auto commitAction = session.ApplyTransformEdit(
        InspectorTransformEdit{
            .changed = true,
            .committed = true,
            .changedAxes = {.position = {false, true, false}},
        },
        true);
    const auto *committed = std::get_if<InspectorActions::CommitTransform>(&commitAction);
    REQUIRE(committed != nullptr);
    REQUIRE(committed->updates.size() == 1);
    REQUIRE(committed->updates.front().localTransform.translation.y == 6.0F);

    SceneObject committedObject = object;
    committedObject.localTransform.translation.y = 6.0F;
    static_cast<void>(session.BeginObject(committedObject, DocumentRevision{2}));
    const auto resetAction = session.ApplyTransformEdit(InspectorTransformEdit{.resetRequested = true}, true);
    const auto *reset = std::get_if<InspectorActions::CommitTransform>(&resetAction);
    REQUIRE(reset != nullptr);
    REQUIRE(reset->updates.size() == 1);
    REQUIRE(reset->updates.front().localTransform.translation == Horo::Math::Vec3{});
    REQUIRE(reset->updates.front().localTransform.rotation == object.localTransform.rotation);
    REQUIRE((reset->updates.front().localTransform.scale == Horo::Math::Vec3{1.0F, 1.0F, 1.0F}));
}

TEST_CASE("Inspector edit session validates Camera edits and selection reconciliation", "[unit][editor]") {
    using namespace Horo::Editor;
    InspectorEditSession session;
    const SceneObject first = MakeCameraObject(SceneObjectId{31});
    const SceneObject second = MakeCameraObject(SceneObjectId{32});
    static_cast<void>(session.BeginObject(first, DocumentRevision{1}));

    session.Draft().camera->nearPlane = 0.5F;
    const auto cameraAction = session.ApplyCameraEdit(InspectorCameraEdit{.committed = true}, first, true);
    const auto *camera = std::get_if<InspectorActions::UpdateCamera>(&cameraAction);
    REQUIRE(camera != nullptr);
    REQUIRE(camera->value);
    REQUIRE(camera->value->nearPlane == 0.5F);

    session.Draft().camera->enabled = false;
    const auto disableAction = session.ApplyCameraEdit(InspectorCameraEdit{.committed = true}, first, true);
    const auto *disabled = std::get_if<InspectorActions::UpdateCamera>(&disableAction);
    REQUIRE(disabled != nullptr);
    REQUIRE(disabled->value);
    CHECK_FALSE(disabled->value->enabled);
    CHECK(camera->value->enabled);

    session.Draft().camera->farPlane = 0.25F;
    REQUIRE((!session.IsCameraValid()));
    REQUIRE(std::holds_alternative<std::monostate>(session.ApplyCameraEdit(InspectorCameraEdit{.committed = true}, first, true)));

    session.Draft().position[0] = 2.0F;
    static_cast<void>(session.ApplyTransformEdit(
        InspectorTransformEdit{
            .changed = true,
            .changedAxes = {.position = {true, false, false}},
        },
        true));
    const auto selectionChange = session.BeginObject(second, DocumentRevision{1});
    const auto *cancelled = std::get_if<InspectorActions::CancelTransformPreview>(&selectionChange);
    REQUIRE(cancelled != nullptr);
    REQUIRE_FALSE(cancelled->object.has_value());
    REQUIRE((session.Draft().object == second.id));
    REQUIRE((session.IsCameraValid()));
}

TEST_CASE("Inspector edit session validates typed Light edits", "[unit][editor]") {
    using namespace Horo::Editor;
    InspectorEditSession session;
    const SceneObject first = MakeLightObject(SceneObjectId{35});
    const SceneObject second = MakeLightObject(SceneObjectId{36});
    static_cast<void>(session.BeginObject(first, DocumentRevision{1}));

    session.Draft().light->kind = Horo::Runtime::LightKind::Spot;
    session.Draft().light->intensity = 4.0F;
    session.Draft().light->range = 25.0F;
    session.Draft().light->innerConeRadians = 0.25F;
    session.Draft().light->outerConeRadians = 0.75F;
    const auto previewAction = session.ApplyLightEdit(InspectorLightEdit{.changed = true}, first, true);
    const auto *preview = std::get_if<InspectorActions::PreviewLight>(&previewAction);
    REQUIRE(preview != nullptr);
    REQUIRE(preview->object == first.id);
    REQUIRE(preview->value == session.Draft().light);
    REQUIRE((session.HasLightPreview()));

    const auto commitAction = session.ApplyLightEdit(InspectorLightEdit{.committed = true}, first, true);
    const auto *committed = std::get_if<InspectorActions::UpdateLight>(&commitAction);
    REQUIRE(committed != nullptr);
    REQUIRE(committed->value == session.Draft().light);
    REQUIRE((!session.HasLightPreview()));

    session.Draft().light->intensity = -1.0F;
    REQUIRE((!session.IsLightValid()));
    REQUIRE(std::holds_alternative<std::monostate>(session.ApplyLightEdit(InspectorLightEdit{.committed = true}, first, true)));

    const std::array objects{first, second};
    const std::array selected{first.id, second.id};
    static_cast<void>(session.BeginSelection(objects, selected, first.id, DocumentRevision{2}));
    REQUIRE((!session.Draft().light.has_value()));
    REQUIRE((!session.IsLightValid()));
}

TEST_CASE("Inspector Light preview cancels and restores its authored draft", "[unit][editor]") {
    using namespace Horo::Editor;
    InspectorEditSession session;
    const SceneObject first = MakeLightObject(SceneObjectId{37});
    const SceneObject second = MakeLightObject(SceneObjectId{38});
    static_cast<void>(session.BeginObject(first, DocumentRevision{1}));

    session.Draft().light->intensity = 9.0F;
    const auto cancelledWithoutPreview = session.ApplyLightEdit(InspectorLightEdit{.cancelRequested = true}, first, false);
    REQUIRE(std::holds_alternative<std::monostate>(cancelledWithoutPreview));
    REQUIRE((session.Draft().light == first.components.light));

    session.Draft().light->intensity = 8.0F;
    REQUIRE(
        std::holds_alternative<InspectorActions::PreviewLight>(session.ApplyLightEdit(InspectorLightEdit{.changed = true}, first, true)));
    const auto cancelAction = session.ApplyLightEdit(InspectorLightEdit{.cancelRequested = true}, first, true);
    const auto *cancelled = std::get_if<InspectorActions::CancelLightPreview>(&cancelAction);
    REQUIRE(cancelled != nullptr);
    REQUIRE(cancelled->object == first.id);
    REQUIRE((session.Draft().light == first.components.light));
    REQUIRE((!session.HasLightPreview()));

    session.Draft().light->range = 42.0F;
    static_cast<void>(session.ApplyLightEdit(InspectorLightEdit{.changed = true}, first, true));
    const auto selectionChange = session.BeginObject(second, DocumentRevision{1});
    const auto *invalidated = std::get_if<InspectorActions::CancelLightPreview>(&selectionChange);
    REQUIRE(invalidated != nullptr);
    REQUIRE_FALSE(invalidated->object.has_value());
    REQUIRE((session.Draft().object == second.id));
    REQUIRE((!session.HasLightPreview()));
}

TEST_CASE("Inspector edit session projects mixed axes and batches selected transforms", "[unit][editor]") {
    using namespace Horo::Editor;
    InspectorEditSession session;
    SceneObject first = MakeCameraObject(SceneObjectId{41});
    first.localTransform.translation = {1.0F, 2.0F, 3.0F};
    first.localTransform.scale = {1.0F, 2.0F, 1.0F};
    SceneObject second = MakeCameraObject(SceneObjectId{42});
    second.localTransform.translation = {4.0F, 2.0F, 3.0F};
    second.localTransform.scale = {1.0F, 3.0F, 1.0F};
    const std::array objects{first, second};
    const std::array selected{first.id, second.id};

    REQUIRE(std::holds_alternative<std::monostate>(session.BeginSelection(objects, selected, first.id, DocumentRevision{5})));
    REQUIRE((session.Draft().selectedObjectCount == 2));
    REQUIRE((session.Draft().mixed.position == std::array{true, false, false}));
    REQUIRE((session.Draft().mixed.scale == std::array{false, true, false}));
    REQUIRE((!session.Draft().camera.has_value()));

    session.Draft().position[0] = 8.0F;
    session.Draft().position[1] = 9.0F;
    session.Draft().scale[1] = 2.5F;
    const auto previewAction = session.ApplyTransformEdit(
        InspectorTransformEdit{
            .changed = true,
            .changedAxes =
                {
                    .position = {true, true, false},
                    .scale = {false, true, false},
                },
        },
        true);
    const auto *preview = std::get_if<InspectorActions::PreviewTransform>(&previewAction);
    REQUIRE(preview != nullptr);
    REQUIRE(preview->updates.size() == 2);
    REQUIRE((preview->updates[0].localTransform.translation == Horo::Math::Vec3{8.0F, 9.0F, 3.0F}));
    REQUIRE((preview->updates[1].localTransform.translation == Horo::Math::Vec3{11.0F, 9.0F, 3.0F}));
    REQUIRE((preview->updates[0].localTransform.scale == Horo::Math::Vec3{1.0F, 2.5F, 1.0F}));
    REQUIRE((preview->updates[1].localTransform.scale == Horo::Math::Vec3{1.0F, 3.5F, 1.0F}));
    REQUIRE((!session.Draft().mixed.position[0]));

    const auto commitAction = session.ApplyTransformEdit(InspectorTransformEdit{.committed = true}, true);
    const auto *committed = std::get_if<InspectorActions::CommitTransform>(&commitAction);
    REQUIRE(committed != nullptr);
    REQUIRE(committed->updates == preview->updates);
    REQUIRE((!session.HasTransformPreview()));
}

TEST_CASE("Inspector multi-selection preview cancels on selection change", "[unit][editor]") {
    using namespace Horo::Editor;
    InspectorEditSession session;
    const SceneObject first = MakeCameraObject(SceneObjectId{51});
    const SceneObject second = MakeCameraObject(SceneObjectId{52});
    const std::array objects{first, second};
    const std::array selected{first.id, second.id};
    static_cast<void>(session.BeginSelection(objects, selected, first.id, DocumentRevision{1}));
    session.Draft().scale[2] = 2.0F;
    static_cast<void>(session.ApplyTransformEdit(
        InspectorTransformEdit{
            .changed = true,
            .changedAxes = {.scale = {false, false, true}},
        },
        true));

    const std::array nextSelection{second.id};
    const auto changed = session.BeginSelection(objects, nextSelection, second.id, DocumentRevision{1});
    REQUIRE(std::holds_alternative<InspectorActions::CancelTransformPreview>(changed));
    REQUIRE((session.Draft().selectedObjectCount == 1));
    REQUIRE((session.Draft().object == second.id));
    REQUIRE((!session.HasTransformPreview()));
}

TEST_CASE("Inspector transform previews cannot cross scene openings that reuse selection and revision", "[unit][editor][inspector]") {
    using namespace Horo::Editor;
    InspectorEditSession session;
    std::array objects{MakeCameraObject(SceneObjectId{51}), MakeCameraObject(SceneObjectId{52})};
    objects[1].localTransform.translation.x = 3.0F;
    const std::array selected{objects[0].id, objects[1].id};
    const SceneTransactionSession original{Horo::Assets::AssetId::Parse("12345678-1234-4234-8234-123456789abc").Value(), 7};
    const auto begin = [&](const SceneTransactionSession &opening) {
        return session.BeginSelection(objects, selected, selected.front(), DocumentRevision{1}, opening);
    };
    REQUIRE(std::holds_alternative<std::monostate>(begin(original)));
    session.Draft().position[0] = 4.0F;
    const auto preview = session.ApplyTransformEdit({.changed = true, .changedAxes = {.position = {true, false, false}}}, true);
    REQUIRE(std::holds_alternative<InspectorActions::PreviewTransform>(preview));
    REQUIRE(std::holds_alternative<std::monostate>(begin(original)));
    CHECK(session.HasTransformPreview());
    CHECK(session.Draft().position[0] == 4.0F);

    auto replacement = original;
    SECTION("Reopening the same scene") {
        ++replacement.generation;
    }
    SECTION("Another scene with the same generation") {
        replacement.owner = Horo::Assets::AssetId::Parse("22345678-1234-4234-8234-123456789abc").Value();
    }
    objects[0].localTransform.translation = {10, 2, 1};
    objects[1].localTransform.translation = {15, 2, 3};
    REQUIRE(std::holds_alternative<InspectorActions::CancelTransformPreview>(begin(replacement)));
    CHECK_FALSE(session.HasTransformPreview());
    CHECK(session.Draft().position[0] == 10.0F);
    CHECK(session.Draft().mixed.position[0]);
    CHECK(std::holds_alternative<std::monostate>(session.ApplyTransformEdit({.committed = true}, true)));

    session.Draft().position[0] = 12.0F;
    const auto next =
        session.ApplyTransformEdit({.changed = true, .committed = true, .changedAxes = {.position = {true, false, false}}}, true);
    const auto *commit = std::get_if<InspectorActions::CommitTransform>(&next);
    REQUIRE(commit);
    REQUIRE(commit->updates.size() == 2);
    CHECK(commit->updates[0].localTransform.translation == Horo::Math::Vec3{12, 2, 1});
    CHECK(commit->updates[1].localTransform.translation == Horo::Math::Vec3{17, 2, 3});
}

TEST_CASE("Inspector multi-selection refreshes when only the primary object changes", "[unit][editor]") {
    using namespace Horo::Editor;
    InspectorEditSession session;
    SceneObject first = MakeCameraObject(SceneObjectId{61});
    first.localTransform.translation.x = 1.0F;
    SceneObject second = MakeCameraObject(SceneObjectId{62});
    second.localTransform.translation.x = 4.0F;
    const std::array objects{first, second};
    const std::array selected{first.id, second.id};

    static_cast<void>(session.BeginSelection(objects, selected, first.id, DocumentRevision{1}));
    REQUIRE((session.Draft().object == first.id));
    REQUIRE((session.Draft().position[0] == 1.0F));

    session.Draft().position[0] = 3.0F;
    static_cast<void>(session.ApplyTransformEdit(
        InspectorTransformEdit{
            .changed = true,
            .changedAxes = {.position = {true, false, false}},
        },
        true));
    const auto primaryChanged = session.BeginSelection(objects, selected, second.id, DocumentRevision{1});

    REQUIRE(std::holds_alternative<InspectorActions::CancelTransformPreview>(primaryChanged));
    REQUIRE((session.Draft().object == second.id));
    REQUIRE((session.Draft().position[0] == 4.0F));
    REQUIRE((!session.HasTransformPreview()));
}

TEST_CASE("Inspector no-op transform commit does not leak edited axes into the next interaction", "[unit][editor]") {
    using namespace Horo::Editor;
    InspectorEditSession session;
    const SceneObject object = MakeCameraObject(SceneObjectId{71});
    static_cast<void>(session.BeginObject(object, DocumentRevision{1}));

    session.Draft().position[0] = 2.0F;
    static_cast<void>(session.ApplyTransformEdit(
        InspectorTransformEdit{
            .changed = true,
            .changedAxes = {.position = {true, false, false}},
        },
        true));
    session.Draft().position[0] = object.localTransform.translation.x;
    const auto noOpCommit = session.ApplyTransformEdit(InspectorTransformEdit{.committed = true}, true);
    REQUIRE(std::holds_alternative<InspectorActions::CancelTransformPreview>(noOpCommit));
    REQUIRE((!session.HasTransformPreview()));

    REQUIRE(std::holds_alternative<std::monostate>(session.ApplyTransformEdit(InspectorTransformEdit{.committed = true}, true)));
}

TEST_CASE("Inspector transform edits preserve untouched rotations and drop unchanged batch entries", "[unit][editor]") {
    using namespace Horo::Editor;
    SceneObject object = MakeCameraObject(SceneObjectId{75});
    object.localTransform.rotation = Horo::Math::Quaternion::FromEulerRadians({0.31F, -0.47F, 0.83F});
    InspectorEditSession session;
    static_cast<void>(session.BeginObject(object, DocumentRevision{1}));

    session.Draft().position[0] = 3.0F;
    const auto previewAction = session.ApplyTransformEdit(
        InspectorTransformEdit{
            .changed = true,
            .changedAxes = {.position = {true, false, false}},
        },
        true);
    const auto *preview = std::get_if<InspectorActions::PreviewTransform>(&previewAction);
    REQUIRE(preview != nullptr);
    REQUIRE(preview->updates.size() == 1);
    REQUIRE(preview->updates.front().localTransform.rotation == object.localTransform.rotation);

    session.Draft().position[0] = object.localTransform.translation.x;
    const auto cancelled = session.ApplyTransformEdit(
        InspectorTransformEdit{
            .changed = true,
            .changedAxes = {.position = {true, false, false}},
        },
        true);
    REQUIRE(std::holds_alternative<InspectorActions::CancelTransformPreview>(cancelled));
    REQUIRE((!session.HasTransformPreview()));
}

TEST_CASE("Inspector component drafts restore on Escape without emitting a command", "[unit][editor]") {
    using namespace Horo::Editor;
    SceneObject object = MakeCameraObject(SceneObjectId{76});
    object.components.triggerVolume = Horo::Runtime::TriggerVolumeComponent{};
    object.components.audioSource = Horo::Runtime::AudioSourceComponent{};
    InspectorEditSession session;
    static_cast<void>(session.BeginObject(object, DocumentRevision{1}));

    const float originalNearPlane = session.Draft().camera->nearPlane;
    session.Draft().camera->nearPlane = 0.5F;
    REQUIRE(std::holds_alternative<std::monostate>(session.ApplyCameraEdit(InspectorCameraEdit{.cancelRequested = true}, object, true)));
    REQUIRE((session.Draft().camera->nearPlane == originalNearPlane));

    const auto originalShape = session.Draft().triggerVolume->shape;
    session.Draft().triggerVolume->shape = Horo::Runtime::ColliderShapeType::Sphere;
    REQUIRE(std::holds_alternative<std::monostate>(
        session.ApplyTriggerVolumeEdit(InspectorTriggerVolumeEdit{.cancelRequested = true}, object, true)));
    REQUIRE((session.Draft().triggerVolume->shape == originalShape));

    const float originalGain = session.Draft().audioSource->playback.gain;
    session.Draft().audioSource->playback.gain = 2.0F;
    REQUIRE(std::holds_alternative<std::monostate>(
        session.ApplyAudioSourceEdit(InspectorAudioSourceEdit{.cancelRequested = true}, object, true)));
    REQUIRE((session.Draft().audioSource->playback.gain == originalGain));
}

TEST_CASE("Inspector edit session validates typed TriggerVolume and AudioSource edits", "[unit][editor]") {
    using namespace Horo::Editor;
    SceneObject object = MakeCameraObject(SceneObjectId{81});
    object.components.triggerVolume = Horo::Runtime::TriggerVolumeComponent{};
    object.components.audioSource = Horo::Runtime::AudioSourceComponent{};
    InspectorEditSession session;
    static_cast<void>(session.BeginObject(object, DocumentRevision{1}));

    session.Draft().triggerVolume->shape = Horo::Runtime::ColliderShapeType::Sphere;
    const auto triggerAction = session.ApplyTriggerVolumeEdit(InspectorTriggerVolumeEdit{.committed = true}, object, true);
    const auto *trigger = std::get_if<InspectorActions::UpdateTriggerVolume>(&triggerAction);
    REQUIRE(trigger != nullptr);
    REQUIRE(trigger->value);
    REQUIRE(trigger->value->shape == Horo::Runtime::ColliderShapeType::Sphere);

    session.Draft().audioSource->playback.gain = 2.0F;
    const auto audioAction = session.ApplyAudioSourceEdit(InspectorAudioSourceEdit{.committed = true}, object, true);
    const auto *audio = std::get_if<InspectorActions::UpdateAudioSource>(&audioAction);
    REQUIRE(audio != nullptr);
    REQUIRE(audio->value);
    REQUIRE(audio->value->playback.gain == 2.0F);

    session.Draft().audioSource->playback.gain = -1.0F;
    REQUIRE((!session.IsAudioSourceValid()));
    REQUIRE(
        std::holds_alternative<std::monostate>(session.ApplyAudioSourceEdit(InspectorAudioSourceEdit{.committed = true}, object, true)));

    session.Draft().audioSource->playback.gain = 1.0F;
    session.Draft().audioSource->sound =
        Horo::Audio::AudioSoundReference{.kind = Horo::Audio::AudioSoundReferenceKind::Clip, .target = Horo::Audio::AudioSoundId{}};
    REQUIRE((!session.IsAudioSourceValid()));
    REQUIRE(
        std::holds_alternative<std::monostate>(session.ApplyAudioSourceEdit(InspectorAudioSourceEdit{.committed = true}, object, true)));
}
