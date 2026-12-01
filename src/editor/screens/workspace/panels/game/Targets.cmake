add_library(HoroEditorGameViewportPresentationInternal STATIC
    editor/screens/workspace/panels/game/GameViewportPresentation.cpp)
target_compile_features(HoroEditorGameViewportPresentationInternal PUBLIC cxx_std_20)

set(_horo_game_viewport_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-game-viewport")
foreach(_header IN ITEMS
        editor/gameplay/host/EditorPlayState.h
        editor/screens/workspace/panels/game/GameViewportPresentation.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${_header}" "${_horo_game_viewport_headers}/${_header}")
endforeach()
target_include_directories(HoroEditorGameViewportPresentationInternal PUBLIC "$<BUILD_INTERFACE:${_horo_game_viewport_headers}>")
