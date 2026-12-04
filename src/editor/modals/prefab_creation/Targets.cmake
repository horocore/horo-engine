add_library(HoroEditorPrefabCreationModalInternal STATIC editor/modals/prefab_creation/PrefabCreationModal.cpp)
target_compile_features(HoroEditorPrefabCreationModalInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorPrefabCreationModalInternal
    PUBLIC HoroEditorPrefabCreationIntentInternal HoroEngine::EditorModalHost HoroEditorGuiContext
    PRIVATE HoroEngine::EditorDesignSystem)

set(_horo_prefab_modal_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-prefab-creation-modal")
set(_horo_prefab_modal_header editor/modals/prefab_creation/PrefabCreationModal.h)
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${_horo_prefab_modal_header}"
    "${_horo_prefab_modal_headers}/${_horo_prefab_modal_header}")
target_include_directories(HoroEditorPrefabCreationModalInternal INTERFACE "$<BUILD_INTERFACE:${_horo_prefab_modal_headers}>")
