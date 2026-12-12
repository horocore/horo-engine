include("${CMAKE_CURRENT_LIST_DIR}/GlyphResourcesTargets.cmake")

# Full runtime UI retains the original link entry point and adds shaped text.
add_library(HoroRuntimeUi STATIC
    runtime/ui/text/UiTextLayout.cpp
    runtime/ui/text/UiTextLayoutOutput.cpp
    runtime/ui/text/UiTextLayoutPlanning.cpp
    runtime/ui/text/UiTextLayoutPublication.cpp
    runtime/ui/text/UiTextLayoutShaped.cpp
    runtime/ui/text/UiTextLayoutTypes.cpp
    runtime/ui/text/UiTextShaping.cpp
    runtime/ui/text/UiTextShape.cpp
    runtime/ui/text/UiTextShaper.cpp
    runtime/ui/text/UiTextSourceAnalysis.cpp
    runtime/ui/text/UiTextUnicode.cpp
)
add_library(HoroEngine::RuntimeUi ALIAS HoroRuntimeUi)
target_compile_features(HoroRuntimeUi PUBLIC cxx_std_20)
target_link_libraries(HoroRuntimeUi PUBLIC HoroEngine::RuntimeUiCore HoroEngine::UiGlyphResources
    PRIVATE utf8proc harfbuzz HoroThirdParty::Unicode)

set(_horo_ui_text_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/ui-text")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/../UiCpuWorkProbe.h" "${_horo_ui_text_headers}/UiCpuWorkProbe.h")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/../UiTextBreaks.h" "${_horo_ui_text_headers}/UiTextBreaks.h")
target_include_directories(HoroRuntimeUi PRIVATE "${_horo_ui_text_headers}")
