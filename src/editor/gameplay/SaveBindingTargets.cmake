add_library(HoroEditorPlaySaveBindingInternal INTERFACE)
target_compile_features(HoroEditorPlaySaveBindingInternal INTERFACE cxx_std_20)
target_link_libraries(HoroEditorPlaySaveBindingInternal INTERFACE HoroEngine::SaveManagerProjection)

set(_horo_play_save_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-play-save-binding")
foreach(header IN ITEMS EditorPlayRuntimeBinding.h EditorPlaySaveSession.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}" "${_horo_play_save_headers}/${header}")
endforeach()
target_include_directories(HoroEditorPlaySaveBindingInternal INTERFACE "$<BUILD_INTERFACE:${_horo_play_save_headers}>")
