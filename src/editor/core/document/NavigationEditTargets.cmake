include("${CMAKE_CURRENT_LIST_DIR}/SceneTransactionContractTargets.cmake")
include("${PROJECT_SOURCE_DIR}/src/runtime/navigation/AuthoringTargets.cmake")

add_library(HoroEditorNavigationDocument STATIC editor/core/navigation/NavigationDefinitionDocument.cpp)
add_library(HoroEngine::EditorNavigationDocument ALIAS HoroEditorNavigationDocument)
target_compile_features(HoroEditorNavigationDocument PUBLIC cxx_std_20)
target_link_libraries(HoroEditorNavigationDocument PUBLIC HoroEngine::NavigationAuthoringModel HoroEngine::AssetIdentity)

add_library(HoroEditorSceneObjectEditorStateInternal STATIC editor/core/document/SceneObjectEditorState.cpp)
target_compile_features(HoroEditorSceneObjectEditorStateInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSceneObjectEditorStateInternal
        PUBLIC HoroEngine::SceneIdentity HoroEngine::SceneAuthoring
        PRIVATE HoroEngine::SceneSourceModel)
set(_horo_scene_editor_state_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-scene-object-state")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/SceneObjectEditorState.h"
    "${_horo_scene_editor_state_headers}/editor/core/document/SceneObjectEditorState.h")
target_include_directories(HoroEditorSceneObjectEditorStateInternal PUBLIC "$<BUILD_INTERFACE:${_horo_scene_editor_state_headers}>")

add_library(HoroEditorSceneEditPreparation STATIC
        editor/core/document/InspectorBehaviorBinding.cpp
        editor/core/document/SceneObjectFingerprint.cpp)
add_library(HoroEngine::EditorSceneEditPreparation ALIAS HoroEditorSceneEditPreparation)
target_compile_features(HoroEditorSceneEditPreparation PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSceneEditPreparation
        PUBLIC HoroEngine::SceneSourceModel HoroEngine::GameplayAuthoringModel HoroEngine::Foundation
            HoroEngine::EditorSceneTransactionContracts HoroEditorSceneObjectEditorStateInternal
        PRIVATE HoroEngine::SceneSource)

add_library(HoroEditorNavigationEditPreparation STATIC
        editor/core/document/NavigationInspector.cpp
        editor/core/document/SceneNavigationValidation.cpp)
add_library(HoroEngine::EditorNavigationEditPreparation ALIAS HoroEditorNavigationEditPreparation)
target_compile_features(HoroEditorNavigationEditPreparation PUBLIC cxx_std_20)
target_link_libraries(HoroEditorNavigationEditPreparation
        PUBLIC HoroEngine::EditorSceneEditPreparation HoroEngine::EditorNavigationDocument
        PRIVATE HoroEngine::SceneAuthoring)
set(_horo_navigation_edit_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-navigation-edit")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/core/document/SceneNavigationValidation.h"
    "${_horo_navigation_edit_headers}/editor/core/document/SceneNavigationValidation.h")
target_include_directories(HoroEditorNavigationEditPreparation PUBLIC "$<BUILD_INTERFACE:${_horo_navigation_edit_headers}>")
