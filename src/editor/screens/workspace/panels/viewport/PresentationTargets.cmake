add_library(HoroEditorViewportPresentationInternal STATIC
    editor/screens/workspace/panels/viewport/ViewportAssetDropInteraction.cpp
    editor/screens/workspace/panels/viewport/ViewportOverlay.cpp
    editor/screens/workspace/panels/viewport/ViewportSceneReview.cpp
    editor/screens/workspace/panels/viewport/ViewportSurfacePresentation.cpp)
target_compile_features(HoroEditorViewportPresentationInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorViewportPresentationInternal
    PUBLIC HoroEditorAssetDropPolicyInternal HoroEditorTransformGizmoMathInternal HoroEditorViewportCameraInternal
        HoroEngine::FoundationCore HoroThirdParty::ImGui
    PRIVATE HoroEditorViewportSurfaceInternal HoroEditorLabelWrapInternal HoroEngine::EditorDesignSystem
        HoroEngine::EditorTheme HoroEngine::EditorLocalization)

set(_horo_viewport_presentation_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-viewport-presentation")
foreach(header IN ITEMS ViewportAssetDropInteraction.h ViewportOverlay.h ViewportSceneReview.h ViewportSceneReviewDecision.h
        ViewportSurfacePresentation.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}"
        "${_horo_viewport_presentation_headers}/editor/screens/workspace/panels/viewport/${header}")
endforeach()
target_include_directories(HoroEditorViewportPresentationInternal
    INTERFACE "$<BUILD_INTERFACE:${_horo_viewport_presentation_headers}>")
