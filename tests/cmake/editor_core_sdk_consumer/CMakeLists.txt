cmake_minimum_required(VERSION 3.25)
project(HoroEditorCoreSdkConsumer LANGUAGES CXX)

find_package(HoroEditorCore ${HORO_TEST_SDK_VERSION} EXACT CONFIG REQUIRED
    PATHS "${HORO_TEST_SDK_PREFIX}" NO_DEFAULT_PATH)

add_executable(HoroExternalSceneEdit SceneEdit.cpp)
target_link_libraries(HoroExternalSceneEdit PRIVATE
    HoroEditorCore::NavigationSettingsWorkflow HoroEditorCore::ScenePrefabProjection
    HoroEditorCore::AnimationDocument HoroEditorCore::PCGSceneBake HoroEditorCore::MixerDocument
    HoroEditorCore::ScenePrimitiveValues)
if(MSVC)
    target_compile_options(HoroExternalSceneEdit PRIVATE /utf-8)
endif()

enable_testing()
add_test(NAME HoroExternalSceneEdit COMMAND HoroExternalSceneEdit)

add_executable(HoroExternalSourceSnapshot SourceSnapshot.cpp)
target_link_libraries(HoroExternalSourceSnapshot PRIVATE HoroEditorCore::SourceSnapshots)
add_test(NAME HoroExternalSourceSnapshot COMMAND HoroExternalSourceSnapshot)

add_executable(HoroExternalSourceInteraction SourceInteraction.cpp)
target_link_libraries(HoroExternalSourceInteraction PRIVATE HoroEditorCore::SourceInteraction)
add_test(NAME HoroExternalSourceInteraction COMMAND HoroExternalSourceInteraction)

add_executable(HoroExternalRecoveryRecord RecoveryRecord.cpp)
target_link_libraries(HoroExternalRecoveryRecord PRIVATE HoroEditorCore::DocumentRecoveryRecord)
add_test(NAME HoroExternalRecoveryRecord COMMAND HoroExternalRecoveryRecord)
