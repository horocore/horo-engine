include(HoroEditorSceneDocumentBoundary)
include(HoroEditorCoreSdkTests)

set(editor_core_test_sources)
if(BUILD_TESTING)
    list(APPEND editor_core_test_sources
        cmake/PlatformFileApiPathTarget.cmake
        platform/code_query/Targets.cmake
        platform/file_storage/Targets.cmake)
endif()

horo_add_isolated_sources(
    cmake/AuthoringCommonTargets.cmake
    cmake/SequenceTargets.cmake
    cmake/SceneAuthoringTargets.cmake
    runtime/animation/ModelTargets.cmake
    runtime/animation/GraphCodecTargets.cmake
    audio/AuthoringModelTargets.cmake
    runtime/pcg/CoreTargets.cmake
    runtime/pcg/SceneAdapterTargets.cmake
    scene/source/PrefabProjectionTargets.cmake
    editor/core/Targets.cmake
    ${editor_core_test_sources})
horo_configure_editor_core_build()
horo_add_isolated_tests(cmake/HoroEditorCoreTests.cmake)
horo_add_editor_core_sdk_consumer_test()
