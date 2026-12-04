include(editor/screens/workspace/terrain/BrushTargets.cmake)

add_library(HoroEditorTerrainViewportGeometryInternal STATIC
    editor/screens/workspace/terrain/viewport/TerrainViewportPicking.cpp
    editor/screens/workspace/terrain/viewport/TerrainViewportProjection.cpp
)
target_compile_features(HoroEditorTerrainViewportGeometryInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorTerrainViewportGeometryInternal
    PUBLIC HoroEditorTerrainBrushesInternal HoroEditorViewportCameraInternal
    PRIVATE HoroEditorViewportProjectionInternal)

set(_horo_editor_terrain_geometry_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-terrain-viewport-geometry")
foreach(header IN ITEMS TerrainViewportPicking.h TerrainViewportProjection.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/viewport/${header}"
        "${_horo_editor_terrain_geometry_headers}/editor/screens/workspace/terrain/viewport/${header}")
endforeach()
target_include_directories(HoroEditorTerrainViewportGeometryInternal
    INTERFACE "$<BUILD_INTERFACE:${_horo_editor_terrain_geometry_headers}>")

add_library(HoroEditorTerrainAssetFormatInternal STATIC editor/screens/workspace/terrain/assets/TerrainAssetFormat.cpp)
target_compile_features(HoroEditorTerrainAssetFormatInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorTerrainAssetFormatInternal PUBLIC HoroEngine::AssetImportMetadata HoroEngine::TerrainImport)

set(_horo_editor_terrain_asset_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-terrain-asset-format")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/assets/TerrainAssetFormat.h"
    "${_horo_editor_terrain_asset_headers}/editor/screens/workspace/terrain/assets/TerrainAssetFormat.h")
target_include_directories(HoroEditorTerrainAssetFormatInternal INTERFACE "$<BUILD_INTERFACE:${_horo_editor_terrain_asset_headers}>")

add_library(HoroEditorTerrainDocumentHostInternal STATIC
    editor/screens/workspace/terrain/document/TerrainDocumentHost.cpp
    editor/screens/workspace/terrain/document/TerrainDocumentResources.cpp
    editor/screens/workspace/terrain/document/TerrainDocumentPublication.cpp
    editor/screens/workspace/terrain/document/TerrainDocumentTools.cpp
)
target_compile_features(HoroEditorTerrainDocumentHostInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorTerrainDocumentHostInternal
    PUBLIC HoroEditorTerrainBrushesInternal HoroEditorTerrainAssetFormatInternal HoroEngine::AssetSourcePublication
        HoroEngine::WorkspaceCommandContracts
    PRIVATE HoroEngine::AssetCatalog HoroEngine::EditorSourceDocuments HoroEngine::ProjectMutationGuard HoroEngine::Foundation)

set(_horo_editor_terrain_document_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-terrain-document")
foreach(header IN ITEMS TerrainToolSelection.h TerrainWorkspaceTypes.h document/TerrainDocumentHost.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}"
        "${_horo_editor_terrain_document_headers}/editor/screens/workspace/terrain/${header}")
endforeach()
target_include_directories(HoroEditorTerrainDocumentHostInternal
    INTERFACE "$<BUILD_INTERFACE:${_horo_editor_terrain_document_headers}>")

if(HORO_BUILD_EDITOR_GUI)
    include(editor/screens/workspace/terrain/viewport/CookControlsTargets.cmake)
    add_library(HoroEditorTerrainViewportToolInternal STATIC
        editor/screens/workspace/terrain/viewport/TerrainViewportTool.cpp
        editor/screens/workspace/terrain/viewport/TerrainViewportToolControls.cpp
        editor/screens/workspace/terrain/viewport/TerrainViewportToolGesture.cpp)
    target_compile_features(HoroEditorTerrainViewportToolInternal PUBLIC cxx_std_20)
    target_link_libraries(HoroEditorTerrainViewportToolInternal
        PUBLIC HoroEditorTerrainDocumentHostInternal HoroEditorTerrainViewportGeometryInternal HoroEditorGuiContext
            HoroEditorTerrainViewportCookControlsInternal HoroThirdParty::ImGui
        PRIVATE HoroEditorViewportProjectionInternal
            HoroEngine::EditorDesignSystem HoroEngine::EditorLocalization HoroEngine::EditorTheme HoroEngine::EditorUiLayout)

    set(_horo_editor_terrain_tool_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-terrain-viewport-tool")
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/viewport/TerrainViewportTool.h"
        "${_horo_editor_terrain_tool_headers}/editor/screens/workspace/terrain/viewport/TerrainViewportTool.h")
    target_include_directories(HoroEditorTerrainViewportToolInternal INTERFACE "$<BUILD_INTERFACE:${_horo_editor_terrain_tool_headers}>")
endif()
