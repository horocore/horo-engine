include(editor/screens/workspace/panels/viewport/CoreTargets.cmake)

if(HORO_BUILD_EDITOR_GUI)
    add_library(HoroEditorTransformGizmoGeometryInternal STATIC
        editor/screens/workspace/panels/viewport/gizmo/TransformGizmoGeometry.cpp)
    target_compile_features(HoroEditorTransformGizmoGeometryInternal PUBLIC cxx_std_20)
    target_link_libraries(HoroEditorTransformGizmoGeometryInternal
        PUBLIC HoroEditorTransformGizmoMathInternal HoroEditorViewportProjectionInternal HoroThirdParty::ImGui
        PRIVATE HoroEngine::EditorDesignSystem)
    set(_horo_gizmo_geometry_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-gizmo-geometry")
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/gizmo/TransformGizmoGeometry.h"
        "${_horo_gizmo_geometry_headers}/editor/screens/workspace/panels/viewport/gizmo/TransformGizmoGeometry.h")
    target_include_directories(HoroEditorTransformGizmoGeometryInternal INTERFACE "${_horo_gizmo_geometry_headers}")
endif()
