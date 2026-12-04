# Non-installed development GUI; public RuntimeConsole remains independent of ImGui/editor.
set(HORO_EDITOR_RUNTIME_CONSOLE_HEADERS "${CMAKE_CURRENT_BINARY_DIR}/editor_runtime_console_headers")
file(MAKE_DIRECTORY "${HORO_EDITOR_RUNTIME_CONSOLE_HEADERS}")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/development/console/RuntimeConsoleView.h"
    "${HORO_EDITOR_RUNTIME_CONSOLE_HEADERS}/RuntimeConsoleView.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/development/console/RuntimeConsoleRecordList.h"
    "${HORO_EDITOR_RUNTIME_CONSOLE_HEADERS}/RuntimeConsoleRecordList.h")
add_library(HoroEditorRuntimeConsoleViewInternal STATIC
    editor/development/console/RuntimeConsoleView.cpp
    editor/development/console/RuntimeOverlayPanels.cpp
    editor/development/console/RuntimeOverlayPanelDrawing.cpp
    editor/development/console/RuntimeConsoleRecordList.cpp)
target_compile_features(HoroEditorRuntimeConsoleViewInternal PUBLIC cxx_std_20)
target_include_directories(HoroEditorRuntimeConsoleViewInternal PUBLIC "${HORO_EDITOR_RUNTIME_CONSOLE_HEADERS}"
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/editor/development/console")
target_link_libraries(HoroEditorRuntimeConsoleViewInternal PUBLIC
    HoroEngine::EditorDesignSystem HoroEngine::EditorLocalization HoroEngine::RuntimeConsoleUi)
target_link_libraries(HoroEditorRuntimeConsoleViewInternal PRIVATE HoroRuntimeConsoleSceneInternal HoroNetworkConsoleInspectionInternal)
