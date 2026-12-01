include(HoroDependencyDirection)

add_library(HoroEditorFoliagePalettePresentationInternal STATIC
    editor/screens/workspace/terrain/foliage/FoliagePaletteView.cpp)
target_compile_features(HoroEditorFoliagePalettePresentationInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorFoliagePalettePresentationInternal
    PUBLIC HoroEngine::EditorLocalization HoroThirdParty::ImGui
    PRIVATE HoroEditorTerrainBrushesInternal HoroEditorGuiContext HoroEngine::EditorDesignSystem HoroEngine::EditorTheme)

set(_horo_foliage_palette_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-foliage-palette")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/foliage/FoliagePaletteView.h"
    "${_horo_foliage_palette_headers}/editor/screens/workspace/terrain/foliage/FoliagePaletteView.h")
target_include_directories(HoroEditorFoliagePalettePresentationInternal INTERFACE "$<BUILD_INTERFACE:${_horo_foliage_palette_headers}>")

horo_verify_isolated_links(HoroEditorFoliagePalettePresentationInternal
    HoroEditorTerrainBrushesInternal HoroTerrainAuthoring HoroTerrainImport HoroTerrainApi
    HoroEditorGuiContext HoroEditorDesignSystem HoroEditorUiLayout HoroEditorTheme HoroEditorIcons
    HoroEditorControlMetadataInternal HoroEditorGuiLiveApi HoroEditorLocalization HoroInputPresentation
    HoroUiAccessibilityTypes HoroFoundation HoroFoundationJsonInternal HoroAssetIdentity HoroThirdPartyImGui nlohmann_json)

add_library(HoroEditorTerrainAssetCreationModalInternal STATIC
    editor/screens/workspace/terrain/assets/TerrainAssetCreationModal.cpp)
target_compile_features(HoroEditorTerrainAssetCreationModalInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorTerrainAssetCreationModalInternal
    PUBLIC HoroEngine::EditorModalHost HoroEngine::TerrainApi HoroEngine::AssetIdentity HoroEngine::Foundation
    PRIVATE HoroEditorGuiContext HoroEngine::EditorDesignSystem HoroEngine::EditorLocalization
        HoroEngine::EditorTheme HoroEngine::EditorUiLayout)

set(_horo_terrain_asset_creation_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-terrain-asset-creation")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/assets/TerrainAssetCreationModal.h"
    "${_horo_terrain_asset_creation_headers}/editor/screens/workspace/terrain/assets/TerrainAssetCreationModal.h")
target_include_directories(HoroEditorTerrainAssetCreationModalInternal INTERFACE "$<BUILD_INTERFACE:${_horo_terrain_asset_creation_headers}>")

horo_verify_isolated_links(HoroEditorTerrainAssetCreationModalInternal
    HoroTerrainApi HoroEditorModalHost HoroEditorDataBus HoroEditorServiceErrorsInternal
    HoroEditorGuiContext HoroEditorDesignSystem HoroEditorUiLayout HoroEditorTheme HoroEditorIcons
    HoroEditorControlMetadataInternal HoroEditorGuiLiveApi HoroEditorLocalization HoroInput HoroInputPresentation
    HoroUiAccessibilityTypes HoroFoundation HoroFoundationJsonInternal HoroAssetIdentity HoroThirdPartyImGui nlohmann_json)
