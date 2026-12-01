add_library(HoroEditorTerrainBrushesInternal STATIC
    editor/screens/workspace/terrain/TerrainBrushGeometry.cpp
    editor/screens/workspace/terrain/brushes/FoliagePaintProducer.cpp
    editor/screens/workspace/terrain/brushes/TerrainPaintProducer.cpp
    editor/screens/workspace/terrain/brushes/TerrainSculptProducer.cpp
    editor/screens/workspace/terrain/foliage/FoliagePaletteModel.cpp
    editor/screens/workspace/terrain/foliage/FoliageSelectionModel.cpp
)
target_compile_features(HoroEditorTerrainBrushesInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorTerrainBrushesInternal PUBLIC HoroEngine::TerrainAuthoring)

set(_horo_editor_terrain_brush_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-terrain-brushes")
foreach(header IN ITEMS brushes/FoliagePaintProducer.h brushes/TerrainPaintProducer.h brushes/TerrainSculptProducer.h
        foliage/FoliagePaletteModel.h foliage/FoliageSelectionModel.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}"
        "${_horo_editor_terrain_brush_headers}/editor/screens/workspace/terrain/${header}")
endforeach()
target_include_directories(HoroEditorTerrainBrushesInternal INTERFACE "$<BUILD_INTERFACE:${_horo_editor_terrain_brush_headers}>")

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
target_link_libraries(HoroEditorTerrainAssetFormatInternal PUBLIC HoroEngine::Assets HoroEngine::TerrainImport)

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
        HoroEngine::Assets HoroEngine::WorkspaceCommandContracts
    PRIVATE HoroEngine::EditorSourceDocuments HoroEngine::ProjectMutationGuard HoroEngine::Foundation)

set(_horo_editor_terrain_document_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-terrain-document")
foreach(header IN ITEMS TerrainToolSelection.h TerrainWorkspaceTypes.h document/TerrainDocumentHost.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}"
        "${_horo_editor_terrain_document_headers}/editor/screens/workspace/terrain/${header}")
endforeach()
target_include_directories(HoroEditorTerrainDocumentHostInternal
    INTERFACE "$<BUILD_INTERFACE:${_horo_editor_terrain_document_headers}>")

if(HORO_BUILD_EDITOR_GUI)
    add_library(HoroEditorTerrainViewportToolInternal STATIC
        editor/screens/workspace/terrain/viewport/TerrainViewportTool.cpp
        editor/screens/workspace/terrain/viewport/TerrainViewportToolControls.cpp
        editor/screens/workspace/terrain/viewport/TerrainViewportToolGesture.cpp)
    target_compile_features(HoroEditorTerrainViewportToolInternal PUBLIC cxx_std_20)
    target_link_libraries(HoroEditorTerrainViewportToolInternal
        PUBLIC HoroEditorTerrainDocumentHostInternal HoroEditorTerrainViewportGeometryInternal HoroEditorGuiContext HoroThirdParty::ImGui
        PRIVATE HoroEditorViewportProjectionInternal HoroEngine::TerrainAuthoringApplication
            HoroEngine::EditorDesignSystem HoroEngine::EditorLocalization HoroEngine::EditorTheme HoroEngine::EditorUiLayout)

    set(_horo_editor_terrain_tool_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-terrain-viewport-tool")
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/viewport/TerrainViewportTool.h"
        "${_horo_editor_terrain_tool_headers}/editor/screens/workspace/terrain/viewport/TerrainViewportTool.h")
    target_include_directories(HoroEditorTerrainViewportToolInternal INTERFACE "$<BUILD_INTERFACE:${_horo_editor_terrain_tool_headers}>")
endif()
