add_library(HoroEditorInputMappingPresentationInternal STATIC
    editor/screens/workspace/panels/input_mapping/InputMappingView.cpp
    editor/screens/workspace/panels/input_mapping/InputMappingPresentation.cpp
    editor/screens/workspace/panels/input_mapping/InputMappingAccessibility.cpp
    editor/screens/workspace/panels/input_mapping/InputGyroscopeEditor.cpp)
target_compile_features(HoroEditorInputMappingPresentationInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorInputMappingPresentationInternal
    PUBLIC HoroEngine::Input HoroEngine::EditorLocalization HoroEditorGuiContext HoroEngine::EditorModalHost
    PRIVATE HoroEngine::EditorDesignSystem HoroEditorNumberParsingInternal)

set(_horo_input_mapping_dir editor/screens/workspace/panels/input_mapping)
set(_horo_input_mapping_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-input-mapping")
foreach(header IN ITEMS GyroscopeBindingEditRequest.h InputGyroscopeEditor.h InputMappingAccessibility.h InputMappingIdentity.h
        InputMappingPresentation.h InputMappingView.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}"
        "${_horo_input_mapping_headers}/${_horo_input_mapping_dir}/${header}")
endforeach()
target_include_directories(HoroEditorInputMappingPresentationInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_input_mapping_headers}>")

include(HoroDependencyDirection)
horo_verify_isolated_links(HoroEditorInputMappingPresentationInternal
    HoroInput HoroInputPresentation HoroEditorLocalization HoroEditorGuiContext HoroEditorModalHost HoroEditorDataBus
    HoroEditorServiceErrorsInternal HoroFoundation HoroEditorDesignSystem HoroEditorGuiLiveApi HoroEditorControlMetadataInternal
    HoroEditorUiLayout HoroEditorTheme HoroEditorIcons HoroUiAccessibilityTypes HoroEditorNumberParsingInternal
    HoroFoundationJsonInternal HoroThirdPartyImGui nlohmann_json)
