include_guard(GLOBAL)

add_library(HoroEditorPlayStateInternal INTERFACE)
target_compile_features(HoroEditorPlayStateInternal INTERFACE cxx_std_20)

set(_horo_play_state_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-play-state")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/EditorPlayState.h" "${_horo_play_state_headers}/EditorPlayState.h")
target_include_directories(HoroEditorPlayStateInternal INTERFACE "$<BUILD_INTERFACE:${_horo_play_state_headers}>")
