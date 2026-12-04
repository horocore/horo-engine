include(editor/gameplay/host/PlayStateTargets.cmake)

add_library(HoroEditorGameViewportPresentationInternal STATIC
    editor/screens/workspace/panels/game/GameViewportPresentation.cpp)
target_compile_features(HoroEditorGameViewportPresentationInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorGameViewportPresentationInternal PUBLIC HoroEditorPlayStateInternal)

set(_horo_game_viewport_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-game-viewport")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/GameViewportPresentation.h"
    "${_horo_game_viewport_headers}/editor/screens/workspace/panels/game/GameViewportPresentation.h")
target_include_directories(HoroEditorGameViewportPresentationInternal PUBLIC "$<BUILD_INTERFACE:${_horo_game_viewport_headers}>")
