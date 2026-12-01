include(editor/core/document/RevisionTargets.cmake)
include(editor/core/document/NavigationEditTargets.cmake)
include(editor/core/document/ValidationTargets.cmake)
include(editor/core/document/SnapshotTargets.cmake)

# Owns authoritative authored edits and history independently of World/Play composition.
add_library(HoroEditorSceneDocument STATIC
        editor/core/document/SceneDocument.cpp
        editor/core/document/SceneDocumentTransaction.cpp
        editor/core/document/SceneDocumentTransactionCapture.cpp
        editor/core/document/SceneDocumentCommands.cpp
        editor/core/document/SceneDocumentObjectCommands.cpp
        editor/core/document/SceneDocumentHistoryCommands.cpp
        editor/core/document/SceneDocumentPrefabValueCommands.cpp
        editor/core/document/PrefabApplyPreparation.cpp
        editor/core/project_model/EditorModelErrors.cpp
)
add_library(HoroEngine::EditorSceneDocument ALIAS HoroEditorSceneDocument)
target_compile_features(HoroEditorSceneDocument PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSceneDocument
    PUBLIC HoroEngine::EditorSceneEditPreparation HoroEngine::PrefabAuthoring
        HoroEditorScenePresentationValuesInternal HoroEditorSceneDocumentSnapshotInternal
    PRIVATE HoroEngine::EditorNavigationEditPreparation HoroEngine::SceneSource HoroEngine::ScenePrimitiveCatalog
        HoroEditorSceneDocumentValidationInternal)
set(_horo_scene_document_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-scene-document")
foreach(header document/SceneDocument.h document/PrefabApplyPreparation.h document/PrefabOverrideScope.h project_model/EditorModelErrors.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/core/${header}" "${_horo_scene_document_headers}/editor/core/${header}")
endforeach()
target_include_directories(HoroEditorSceneDocument PUBLIC "$<BUILD_INTERFACE:${_horo_scene_document_headers}>")
