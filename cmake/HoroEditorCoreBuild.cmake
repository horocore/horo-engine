include(HoroEditorSceneDocumentBoundary)
include(HoroEditorCoreSdkTests)

horo_add_isolated_sources(
    cmake/AuthoringCommonTargets.cmake
    cmake/SequenceTargets.cmake
    cmake/SceneAuthoringTargets.cmake
    runtime/animation/GraphCodecTargets.cmake
    audio/AuthoringModelTargets.cmake
    runtime/pcg/CoreTargets.cmake
    runtime/pcg/SceneAdapterTargets.cmake
    scene/source/PrefabProjectionTargets.cmake
    editor/core/Targets.cmake)
horo_configure_editor_core_build()
horo_add_isolated_tests(cmake/HoroEditorCoreTests.cmake)
horo_add_editor_core_sdk_consumer_test()
