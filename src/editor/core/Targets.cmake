# Shared by the full engine and the isolated Editor Core build.

include(editor/core/workspace/ContractTargets.cmake)
include(editor/core/navigation/SettingsWorkflowTargets.cmake)
include(editor/core/prefab/hierarchy/Targets.cmake)

add_library(HoroEditorSemanticHistory INTERFACE)
add_library(HoroEngine::EditorSemanticHistory ALIAS HoroEditorSemanticHistory)
target_compile_features(HoroEditorSemanticHistory INTERFACE cxx_std_20)
include(editor/core/animation/Targets.cmake)
include(editor/core/audio/Targets.cmake)
include(editor/core/pcg/Targets.cmake)

add_library(HoroProjectMutationGuard STATIC editor/core/project_model/ProjectMutation.cpp)
add_library(HoroEngine::ProjectMutationGuard ALIAS HoroProjectMutationGuard)
target_compile_features(HoroProjectMutationGuard PUBLIC cxx_std_20)
target_link_libraries(HoroProjectMutationGuard PUBLIC HoroEngine::Foundation)

add_library(HoroEditorNavigationDocument STATIC editor/core/navigation/NavigationDefinitionDocument.cpp)
add_library(HoroEngine::EditorNavigationDocument ALIAS HoroEditorNavigationDocument)
target_compile_features(HoroEditorNavigationDocument PUBLIC cxx_std_20)
target_link_libraries(HoroEditorNavigationDocument PUBLIC HoroEngine::NavigationAuthoringModel HoroEngine::AssetIdentity)

add_library(HoroEditorDocumentRevisionInternal INTERFACE)
set(_horo_document_revision_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-document-revision")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/core/document/EditorDocumentRevision.h"
    "${_horo_document_revision_headers}/editor/core/document/EditorDocumentRevision.h")
target_include_directories(HoroEditorDocumentRevisionInternal INTERFACE "$<BUILD_INTERFACE:${_horo_document_revision_headers}>")

add_library(HoroEditorSceneEditPreparation STATIC
        editor/core/document/InspectorBehaviorBinding.cpp
        editor/core/document/SceneObjectFingerprint.cpp
        editor/core/document/SceneObjectEditorState.cpp
        editor/core/document/SceneDocumentTransactionErrors.cpp)
add_library(HoroEngine::EditorSceneEditPreparation ALIAS HoroEditorSceneEditPreparation)
target_compile_features(HoroEditorSceneEditPreparation PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSceneEditPreparation
        PUBLIC HoroEngine::SceneSourceModel HoroEngine::GameplayAuthoringModel HoroEngine::Foundation
        PRIVATE HoroEngine::SceneSource)
set(_horo_scene_edit_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-scene-edit")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/core/document/SceneObjectEditorState.h"
    "${_horo_scene_edit_headers}/editor/core/document/SceneObjectEditorState.h")
target_include_directories(HoroEditorSceneEditPreparation PUBLIC "$<BUILD_INTERFACE:${_horo_scene_edit_headers}>")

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
        HoroEditorScenePresentationValuesInternal HoroEditorDocumentRevisionInternal
    PRIVATE HoroEngine::EditorNavigationEditPreparation HoroEngine::SceneSource HoroEngine::ScenePrimitiveCatalog)
set(_horo_scene_document_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-scene-document")
foreach(header document/SceneDocument.h document/PrefabApplyPreparation.h document/PrefabOverrideScope.h project_model/EditorModelErrors.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/core/${header}" "${_horo_scene_document_headers}/editor/core/${header}")
endforeach()
target_include_directories(HoroEditorSceneDocument PUBLIC "$<BUILD_INTERFACE:${_horo_scene_document_headers}>")

add_library(HoroEditorDocumentRecovery STATIC editor/core/document/DocumentRecoveryService.cpp)
add_library(HoroEngine::EditorDocumentRecovery ALIAS HoroEditorDocumentRecovery)
target_compile_features(HoroEditorDocumentRecovery PUBLIC cxx_std_20)
target_link_libraries(HoroEditorDocumentRecovery
    PUBLIC HoroEngine::AssetSourcePublication HoroEngine::WorkspaceCommandContracts
    PRIVATE HoroEngine::ProjectMutationGuard)

add_library(HoroEditorScenePersistence STATIC
    editor/core/document/SceneDocumentComparison.cpp
    editor/core/document/SceneDocumentPersistence.cpp
    editor/core/document/SceneDocumentPersistenceScene.cpp
    editor/core/document/SceneFileWatchService.cpp)
add_library(HoroEngine::EditorScenePersistence ALIAS HoroEditorScenePersistence)
target_compile_features(HoroEditorScenePersistence PUBLIC cxx_std_20)
target_link_libraries(HoroEditorScenePersistence
    PUBLIC HoroEngine::EditorSceneDocument HoroEngine::EditorDocumentRecovery HoroEngine::AssetSourcePublication
        HoroEngine::WorkspaceCommandContracts
    PRIVATE HoroEngine::ProjectMutationGuard HoroEngine::ScenePrimitiveCatalog HoroSceneSourceCodecInternal
        nlohmann_json::nlohmann_json)
set(_horo_scene_persistence_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-scene-persistence")
foreach(header SceneDocumentComparison.h SceneDocumentPersistence.h SceneFileWatchService.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/core/document/${header}"
        "${_horo_scene_persistence_headers}/editor/core/document/${header}")
endforeach()
target_include_directories(HoroEditorScenePersistence PUBLIC "$<BUILD_INTERFACE:${_horo_scene_persistence_headers}>")

add_library(HoroEditorSourceDocuments STATIC
    editor/core/source_document/services/SourceFileOpenService.cpp
    editor/core/source_document/services/SourceEditingCommands.cpp
    editor/core/source_document/services/SourceLanguageSession.cpp
    editor/core/source_document/SourceDocumentService.cpp
    editor/core/source_document/SourceDocumentChanges.cpp
    editor/core/source_document/SourceDocumentBatchDisk.cpp
    editor/core/source_document/SourceDocumentSave.cpp
    editor/core/source_document/SourceDocumentSnapshot.cpp
    editor/core/source_document/SourceDocumentText.cpp
    editor/core/sequence/SequenceDocument.cpp)
add_library(HoroEngine::EditorSourceDocuments ALIAS HoroEditorSourceDocuments)
target_compile_features(HoroEditorSourceDocuments PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSourceDocuments
    PUBLIC HoroEngine::WorkspaceCommandContracts HoroEngine::EditorSequenceTimelineModel)

add_library(HoroEditorChangeProposals STATIC
    editor/core/proposals/ProposedChangeSet.cpp
    editor/core/proposals/ProposedChangeSetCodec.cpp
    editor/core/proposals/ProposedUnifiedPatch.cpp
    editor/core/proposals/WorkspaceEditPlan.cpp
    editor/core/proposals/ReviewDecisions.cpp)
add_library(HoroEngine::EditorChangeProposals ALIAS HoroEditorChangeProposals)
target_compile_features(HoroEditorChangeProposals PUBLIC cxx_std_20)
target_link_libraries(HoroEditorChangeProposals PUBLIC HoroEngine::EditorSourceDocuments
    PRIVATE nlohmann_json::nlohmann_json)
