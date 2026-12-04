add_library(HoroEditorPlayTopologyModalInternal STATIC
    editor/modals/play_topology/PlayTopologyModal.cpp)
target_compile_features(HoroEditorPlayTopologyModalInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorPlayTopologyModalInternal
    PUBLIC HoroEditorGuiContext HoroEngine::EditorModalHost HoroEngine::PlayTopologyApplication
    PRIVATE HoroEditorGuiLiveApi HoroEngine::EditorDesignSystem)

set(_horo_play_topology_modal_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-play-topology-modal")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/PlayTopologyModal.h"
    "${_horo_play_topology_modal_headers}/editor/modals/play_topology/PlayTopologyModal.h")
target_include_directories(HoroEditorPlayTopologyModalInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_play_topology_modal_headers}>")
