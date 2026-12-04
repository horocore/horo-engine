set(_horo_viewport_panel "editor/screens/workspace/panels/viewport")
add_library(HoroEditorViewportInteractionInternal STATIC
    "${_horo_viewport_panel}/gizmo/ColliderGizmoController.cpp"
    "${_horo_viewport_panel}/interaction/ViewportInteractionController.cpp")
target_compile_features(HoroEditorViewportInteractionInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorViewportInteractionInternal
    PUBLIC HoroEditorTransformGizmoControllerInternal HoroEditorViewportCaptureInternal HoroEditorViewportNavigationInternal
        HoroEngine::EditorColliderPresentation HoroEngine::EditorSceneTransactionContracts
    PRIVATE HoroEditorViewportProjectionInternal HoroEngine::EditorTheme HoroEngine::EditorLocalization HoroEngine::FoundationCore)

set(_horo_viewport_interaction_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-viewport-interaction")
foreach(_header IN ITEMS
        editor/core/workspace/ColliderViewportRequest.h
        "${_horo_viewport_panel}/gizmo/ColliderGizmoController.h"
        "${_horo_viewport_panel}/interaction/ViewportInteractionController.h")
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${_header}"
        "${_horo_viewport_interaction_headers}/${_header}")
endforeach()
target_include_directories(HoroEditorViewportInteractionInternal
    PUBLIC "$<BUILD_INTERFACE:${_horo_viewport_interaction_headers}>")
