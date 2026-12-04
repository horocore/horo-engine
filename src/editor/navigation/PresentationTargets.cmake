add_library(HoroEditorNavigationBakePresentationInternal STATIC
    "${CMAKE_CURRENT_LIST_DIR}/NavigationTab.cpp" "${CMAKE_CURRENT_LIST_DIR}/NavigationBakeCancelModal.cpp")
target_compile_features(HoroEditorNavigationBakePresentationInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorNavigationBakePresentationInternal
    PUBLIC HoroEngine::EditorWorkspacePanelContract HoroEngine::EditorNavigationBakeWorkspace HoroEngine::EditorModalHost
    PRIVATE HoroEditorGuiContext HoroEditorPresentationContracts HoroEngine::EditorDesignSystem HoroEngine::EditorLocalization)

set(_horo_navigation_bake_view_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-navigation-bake")
foreach(header IN ITEMS NavigationTab.h NavigationBakeCancelModal.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}"
        "${_horo_navigation_bake_view_headers}/editor/navigation/${header}")
endforeach()
target_include_directories(HoroEditorNavigationBakePresentationInternal
    INTERFACE "$<BUILD_INTERFACE:${_horo_navigation_bake_view_headers}>")
horo_configure_target_header_boundary(HoroEditorNavigationBakePresentationInternal NO_PRIVATE_SOURCE_ROOT)
