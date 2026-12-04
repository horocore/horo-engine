add_library(HoroEditorViewportCameraInternal STATIC editor/core/project_model/EditorViewportCamera.cpp)
target_compile_features(HoroEditorViewportCameraInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorViewportCameraInternal PUBLIC HoroEngine::FoundationCore HoroEngine::SceneCameraContract)

set(_horo_viewport_camera_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-viewport-camera")
foreach(header IN ITEMS EditorViewportAxisView.h EditorViewportCamera.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}"
        "${_horo_viewport_camera_headers}/editor/core/project_model/${header}")
endforeach()
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/core/workspace/EditorViewportNavigationTypes.h"
    "${_horo_viewport_camera_headers}/editor/core/workspace/EditorViewportNavigationTypes.h")
target_include_directories(HoroEditorViewportCameraInternal INTERFACE "$<BUILD_INTERFACE:${_horo_viewport_camera_headers}>")
