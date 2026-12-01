add_library(HoroEditorSaveLoadManagerModalInternal STATIC
    editor/modals/save_load/SaveLoadManagerModal.cpp)
target_compile_features(HoroEditorSaveLoadManagerModalInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSaveLoadManagerModalInternal
    PUBLIC HoroEngine::EditorModalHost
    PRIVATE HoroEditorGuiContext HoroEditorPlaySaveBindingInternal HoroEngine::EditorDesignSystem
        HoroEditorGuiLiveApi HoroEngine::EditorLocalization HoroEngine::SaveApi)

set(_horo_save_load_manager_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-save-load-manager")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/SaveLoadManagerModalFactory.h"
    "${_horo_save_load_manager_headers}/editor/modals/save_load/SaveLoadManagerModalFactory.h")
target_include_directories(HoroEditorSaveLoadManagerModalInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_save_load_manager_headers}>")
