add_library(HoroEditorPrefabDocumentCommandsInternal INTERFACE)
target_link_libraries(HoroEditorPrefabDocumentCommandsInternal INTERFACE
    HoroEngine::AssetIdentity HoroEngine::WorkspaceCommandContracts HoroEngine::Prefab HoroEngine::FoundationCore)

set(_horo_prefab_document_command_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/prefab-document-commands")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/document/PrefabDocumentCommands.h"
    "${_horo_prefab_document_command_headers}/editor/screens/workspace/prefab/document/PrefabDocumentCommands.h")
target_include_directories(HoroEditorPrefabDocumentCommandsInternal
    INTERFACE "$<BUILD_INTERFACE:${_horo_prefab_document_command_headers}>")

add_library(HoroPrefabDocumentSessionInternal STATIC
    editor/screens/workspace/prefab/document/PrefabDocumentSession.cpp
    editor/screens/workspace/prefab/document/PrefabDocumentPersistence.cpp
    editor/screens/workspace/prefab/document/PrefabDocumentStage.cpp
    editor/screens/workspace/prefab/document/PrefabDocumentLayers.cpp)
target_compile_features(HoroPrefabDocumentSessionInternal PUBLIC cxx_std_20)
target_link_libraries(HoroPrefabDocumentSessionInternal
    PUBLIC HoroEditorPrefabDocumentCommandsInternal HoroEditorPlaySceneCompositionInternal
        HoroEngine::AssetSourcePublication HoroEngine::EditorDocumentRecovery
        HoroEngine::EditorSemanticHistory HoroEngine::PrefabAuthoring HoroEditorPrefabReviewContractsInternal HoroEngine::RuntimeScene
    PRIVATE HoroEditorPlaySceneHostInternal HoroEngine::EditorSourceDocuments HoroEngine::WorkspaceCommandContracts
        HoroEngine::ProjectMutationGuard HoroEngine::PrefabSceneExpansion HoroEngine::SceneRuntimeConversion)

set(_horo_prefab_document_headers "${CMAKE_CURRENT_BINARY_DIR}/prefab_document_internal")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/document/PrefabDocumentSession.h"
    "${_horo_prefab_document_headers}/editor/screens/workspace/prefab/document/PrefabDocumentSession.h")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/document/PrefabDocumentPresentation.h"
    "${_horo_prefab_document_headers}/editor/screens/workspace/prefab/document/PrefabDocumentPresentation.h")
target_include_directories(HoroPrefabDocumentSessionInternal INTERFACE "$<BUILD_INTERFACE:${_horo_prefab_document_headers}>")

add_library(HoroEditorPrefabCreationInternal STATIC
    editor/screens/workspace/prefab/assets/PrefabCreation.cpp
    editor/screens/workspace/prefab/assets/PrefabCreationPublication.cpp)
target_compile_features(HoroEditorPrefabCreationInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorPrefabCreationInternal
    PUBLIC HoroEditorPrefabCreationIntentInternal HoroEngine::AssetSourcePublication HoroEngine::EditorSceneDocument
        HoroEngine::GameplayRuntime HoroEngine::PrefabAuthoring
    PRIVATE HoroEngine::PrefabProjectSettings HoroEngine::ProjectMutationGuard HoroEngine::RuntimeScene
        HoroEngine::SceneRuntimeConversion HoroEngine::SceneSource nlohmann_json::nlohmann_json)

set(_horo_prefab_creation_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-prefab-creation")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/assets/PrefabCreation.h"
    "${_horo_prefab_creation_headers}/editor/screens/workspace/prefab/assets/PrefabCreation.h")
target_include_directories(HoroEditorPrefabCreationInternal INTERFACE "${_horo_prefab_creation_headers}")

add_library(HoroEditorPrefabAssetPreviewInternal STATIC editor/screens/workspace/prefab/assets/PrefabAssetPreview.cpp)
target_compile_features(HoroEditorPrefabAssetPreviewInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorPrefabAssetPreviewInternal
    PUBLIC HoroEngine::Assets HoroEngine::PrefabAuthoring HoroEditorPrefabSourceCapture
    PRIVATE HoroEngine::PrimitiveMesh HoroEngine::SceneRuntimeConversion)

set(_horo_prefab_preview_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-prefab-preview")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/assets/PrefabAssetPreview.h"
    "${_horo_prefab_preview_headers}/editor/screens/workspace/prefab/assets/PrefabAssetPreview.h")
target_include_directories(HoroEditorPrefabAssetPreviewInternal INTERFACE "${_horo_prefab_preview_headers}")

add_library(HoroEditorPrefabApplyInternal STATIC editor/screens/workspace/prefab/assets/PrefabApplyTransaction.cpp)
target_compile_features(HoroEditorPrefabApplyInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorPrefabApplyInternal
    PUBLIC HoroEngine::AssetSourceTypes HoroEngine::EditorSceneDocument HoroPrefabDocumentSessionInternal
        HoroEditorPrefabSourceCapture HoroEditorPrefabReviewContractsInternal
    PRIVATE HoroEngine::AssetSourcePublication HoroEngine::ProjectMutationGuard)

set(_horo_prefab_apply_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-prefab-apply")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/assets/PrefabApplyTransaction.h"
    "${_horo_prefab_apply_headers}/editor/screens/workspace/prefab/assets/PrefabApplyTransaction.h")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/assets/PrefabApplyRecovery.h"
    "${_horo_prefab_apply_headers}/editor/screens/workspace/prefab/assets/PrefabApplyRecovery.h")
target_include_directories(HoroEditorPrefabApplyInternal INTERFACE "${_horo_prefab_apply_headers}")
