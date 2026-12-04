add_library(HoroEditorAssetViewportPlacementInternal STATIC editor/screens/workspace/assets/AssetViewportPlacement.cpp)
target_compile_features(HoroEditorAssetViewportPlacementInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorAssetViewportPlacementInternal
    PUBLIC HoroEditorViewportSnapshotInternal
    PRIVATE HoroEditorViewportProjectionInternal)
set(_horo_asset_viewport_placement_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-asset-viewport-placement")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/AssetViewportPlacement.h"
    "${_horo_asset_viewport_placement_headers}/editor/screens/workspace/assets/AssetViewportPlacement.h")
target_include_directories(HoroEditorAssetViewportPlacementInternal
    PUBLIC "$<BUILD_INTERFACE:${_horo_asset_viewport_placement_headers}>")
