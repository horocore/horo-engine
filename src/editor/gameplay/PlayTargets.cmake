add_library(HoroEditorPlaySaveRetirementInternal STATIC editor/gameplay/EditorPlaySaveRetirement.cpp)
target_compile_features(HoroEditorPlaySaveRetirementInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorPlaySaveRetirementInternal
    PUBLIC HoroEditorPlaySceneHostInternal HoroEditorPlaySaveBindingInternal
    PRIVATE HoroEditorProjectGameplayRegistryInternal)

add_library(HoroEditorPlaySessionInternal STATIC
    editor/gameplay/EditorPlaySessionController.cpp
    editor/gameplay/EditorPlaySessionControllerFixed.cpp
    editor/gameplay/EditorPlayModulePrograms.cpp
    editor/gameplay/EditorPlaySessionControllerModuleScripts.cpp
    editor/gameplay/EditorPlayModuleRecovery.cpp)
target_compile_features(HoroEditorPlaySessionInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorPlaySessionInternal
    PUBLIC HoroEditorPlaySaveRetirementInternal HoroEditorPlayXrHostInterface HoroScriptModuleHostInternal
        HoroEngine::VisualAccessibility HoroEngine::NetworkDebuggerApplication HoroEngine::EditorSceneRuntimeConversion HoroEngine::GameplayRuntime
    PRIVATE HoroEditorProjectGameplayRegistryInternal HoroEditorSceneGameplayInspectionInternal HoroEngine::ExtensionSchema
        HoroEngine::GameplayAccessibility HoroEngine::SceneSource)

set(_horo_play_session_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-play-session")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/EditorPlaySessionController.h"
    "${_horo_play_session_headers}/editor/gameplay/EditorPlaySessionController.h")
target_include_directories(HoroEditorPlaySessionInternal INTERFACE "${_horo_play_session_headers}")
