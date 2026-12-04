add_library(HoroEditorLanguageResultInternal STATIC
    editor/language/LanguageResult.cpp
    editor/language/ScriptModuleSourceBinding.cpp)
target_compile_features(HoroEditorLanguageResultInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorLanguageResultInternal PUBLIC HoroEngine::EditorSourceInteraction)
set(_horo_language_result_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-language-result")
foreach(header LanguageResult.h ScriptModuleSourceBinding.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/language/${header}"
        "${_horo_language_result_headers}/editor/language/${header}")
endforeach()
target_include_directories(HoroEditorLanguageResultInternal PUBLIC "$<BUILD_INTERFACE:${_horo_language_result_headers}>")
