add_library(HoroEditorViewportPlayCaptionsInternal STATIC
    editor/screens/workspace/panels/viewport/ViewportPlayCaptions.cpp)
target_compile_features(HoroEditorViewportPlayCaptionsInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorViewportPlayCaptionsInternal PRIVATE
    HoroEngine::RuntimeUiCore HoroEngine::EditorTheme HoroEngine::EditorLocalization HoroThirdParty::ImGui)

set(_horo_viewport_caption_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-viewport-captions")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/ViewportPlayCaptions.h"
    "${_horo_viewport_caption_headers}/editor/screens/workspace/panels/viewport/ViewportPlayCaptions.h")
target_include_directories(HoroEditorViewportPlayCaptionsInternal
    INTERFACE "$<BUILD_INTERFACE:${_horo_viewport_caption_headers}>")
horo_configure_target_header_boundary(HoroEditorViewportPlayCaptionsInternal)
