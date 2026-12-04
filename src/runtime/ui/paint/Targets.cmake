add_library(HoroUiPaintResources STATIC
    runtime/ui/paint/UiCanvasSpace.cpp
    runtime/ui/paint/UiImageResource.cpp
    runtime/ui/paint/UiImageResourceErrors.cpp
    runtime/ui/paint/UiLogicalGeometry.cpp
    runtime/ui/paint/UiPaintSnapshot.cpp
    runtime/ui/paint/UiRenderGeometry.cpp
    runtime/ui/paint/UiRenderGeometryInternal.cpp
    runtime/ui/paint/UiVisualIndicators.cpp
    runtime/ui/paint/UiVisualState.cpp)
add_library(HoroEngine::UiPaintResources ALIAS HoroUiPaintResources)
set_target_properties(HoroUiPaintResources PROPERTIES EXPORT_NAME UiPaintResources)
target_compile_features(HoroUiPaintResources PUBLIC cxx_std_20)
target_link_libraries(HoroUiPaintResources PUBLIC HoroEngine::UiSceneContracts)

add_library(HoroUiPaintStorageInternal INTERFACE)
set(_horo_paint_storage_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/ui-paint-storage")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/UiPaintSnapshotStorage.h"
    "${_horo_paint_storage_headers}/UiPaintSnapshotStorage.h")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/../UiCpuWorkProbe.h"
    "${_horo_paint_storage_headers}/UiCpuWorkProbe.h")
target_include_directories(HoroUiPaintStorageInternal INTERFACE "${_horo_paint_storage_headers}")
target_include_directories(HoroUiPaintResources PRIVATE
    $<TARGET_PROPERTY:HoroUiPaintStorageInternal,INTERFACE_INCLUDE_DIRECTORIES>)
