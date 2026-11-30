cmake_minimum_required(VERSION 3.25)
project(HoroEditorCoreSdkConsumer LANGUAGES CXX)

find_package(HoroEditorCore ${HORO_TEST_SDK_VERSION} EXACT CONFIG REQUIRED
    PATHS "${HORO_TEST_SDK_PREFIX}" NO_DEFAULT_PATH)

add_executable(HoroExternalSceneEdit SceneEdit.cpp)
target_link_libraries(HoroExternalSceneEdit PRIVATE
    HoroEditorCore::NavigationSettingsWorkflow HoroEditorCore::ScenePrefabProjection
    HoroEditorCore::AnimationDocument HoroEditorCore::PCGSceneBake HoroEditorCore::MixerDocument)
if(MSVC)
    target_compile_options(HoroExternalSceneEdit PRIVATE /utf-8)
endif()

enable_testing()
add_test(NAME HoroExternalSceneEdit COMMAND HoroExternalSceneEdit)
