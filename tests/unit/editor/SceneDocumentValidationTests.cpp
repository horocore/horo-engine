#include "editor/core/document/SceneDocumentValidation.h"

#include "Horo/Runtime/Scene/SceneComponents.h"

#include <catch2/catch_test_macros.hpp>
#include <string>

TEST_CASE("Scene authoring validates detached object names and camera values", "[unit][editor][headless]") {
    using namespace Horo::Editor;
    using namespace Horo::Runtime;

    CHECK_FALSE(IsValidSceneObjectName(""));
    CHECK(IsValidSceneObjectName(std::string(MaximumSceneObjectNameBytes, 'a')));
    CHECK_FALSE(IsValidSceneObjectName(std::string(MaximumSceneObjectNameBytes + 1U, 'a')));

    CameraComponent camera;
    CHECK(IsValidCameraComponent(camera));
    camera.farPlane = camera.nearPlane;
    CHECK_FALSE(IsValidCameraComponent(camera));
}

TEST_CASE("Scene authoring validates detached audio values", "[unit][editor][headless]") {
    using namespace Horo::Editor;
    using namespace Horo::Runtime;

    AudioSourceComponent source;
    CHECK(IsValidAudioSourceComponent(source));
    source.playback.gain = -1.0F;
    CHECK_FALSE(IsValidAudioSourceComponent(source));

    AudioListenerComponent listener;
    CHECK(IsValidAudioListenerComponent(listener));
    listener.weight = 0.0F;
    CHECK_FALSE(IsValidAudioListenerComponent(listener));
}
