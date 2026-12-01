# Shared by the full engine and the isolated Editor Core build.

include(editor/core/workspace/ContractTargets.cmake)
include(editor/core/document/InfrastructureTargets.cmake)
include(editor/core/navigation/SettingsWorkflowTargets.cmake)
include(editor/core/prefab/hierarchy/Targets.cmake)

include(editor/core/animation/Targets.cmake)
include(editor/core/audio/Targets.cmake)
include(editor/core/pcg/Targets.cmake)
include(editor/screens/workspace/pcg/ModelTargets.cmake)

include(editor/core/document/Targets.cmake)
include(editor/core/document/ComparisonValueTargets.cmake)
include(editor/core/document/FileWatchTargets.cmake)

add_library(HoroEditorScenePersistence STATIC
    editor/core/document/SceneDocumentComparison.cpp
    editor/core/document/SceneDocumentPersistence.cpp
    editor/core/document/SceneDocumentPersistenceScene.cpp)
add_library(HoroEngine::EditorScenePersistence ALIAS HoroEditorScenePersistence)
target_compile_features(HoroEditorScenePersistence PUBLIC cxx_std_20)
target_link_libraries(HoroEditorScenePersistence
    PUBLIC HoroEngine::EditorSceneDocument HoroEngine::EditorDocumentRecovery HoroEngine::AssetSourcePublication
        HoroEngine::WorkspaceCommandContracts HoroEditorSceneComparisonValuesInternal HoroEditorSceneFileWatchInternal
    PRIVATE HoroEngine::ProjectMutationGuard HoroEngine::ScenePrimitiveCatalog HoroSceneSourceCodecInternal
        nlohmann_json::nlohmann_json)
set(_horo_scene_persistence_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-scene-persistence")
foreach(header SceneDocumentComparison.h SceneDocumentPersistence.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/core/document/${header}"
        "${_horo_scene_persistence_headers}/editor/core/document/${header}")
endforeach()
target_include_directories(HoroEditorScenePersistence PUBLIC "$<BUILD_INTERFACE:${_horo_scene_persistence_headers}>")

include(editor/core/source_document/Targets.cmake)
include(editor/core/proposals/Targets.cmake)
