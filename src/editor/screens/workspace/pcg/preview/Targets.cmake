add_library(HoroEditorPCGPreviewSandboxInternal STATIC
    editor/screens/workspace/pcg/preview/PCGPreviewSandbox.cpp)
target_compile_features(HoroEditorPCGPreviewSandboxInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorPCGPreviewSandboxInternal PUBLIC HoroEngine::PCG)

set(_horo_pcg_preview_sandbox_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-pcg-preview-sandbox")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/../PCGPreviewWorkspace.h"
    "${_horo_pcg_preview_sandbox_headers}/editor/screens/workspace/pcg/PCGPreviewWorkspace.h")
target_include_directories(HoroEditorPCGPreviewSandboxInternal
    INTERFACE "$<BUILD_INTERFACE:${_horo_pcg_preview_sandbox_headers}>")
horo_configure_target_header_boundary(HoroEditorPCGPreviewSandboxInternal)

add_library(HoroEditorPCGPreviewPresentationInternal STATIC
    editor/screens/workspace/pcg/preview/PCGPreviewView.cpp)
target_compile_features(HoroEditorPCGPreviewPresentationInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorPCGPreviewPresentationInternal PRIVATE
    HoroEngine::EditorPCGDocumentSessions HoroEngine::EditorDesignSystem
    HoroEngine::EditorLocalization HoroEngine::EditorTheme HoroThirdParty::ImGui)

set(_horo_pcg_preview_presentation_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-pcg-preview-presentation")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/PCGPreviewView.h"
    "${_horo_pcg_preview_presentation_headers}/editor/screens/workspace/pcg/preview/PCGPreviewView.h")
target_include_directories(HoroEditorPCGPreviewPresentationInternal
    INTERFACE "$<BUILD_INTERFACE:${_horo_pcg_preview_presentation_headers}>")
horo_configure_target_header_boundary(HoroEditorPCGPreviewPresentationInternal)
