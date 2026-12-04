include(HoroDependencyDirection)

add_library(HoroEditorGamePanelPresentationInternal STATIC
    editor/screens/workspace/panels/game/GamePanelView.cpp)
target_compile_features(HoroEditorGamePanelPresentationInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorGamePanelPresentationInternal
    PUBLIC HoroEditorGameViewportPresentationInternal HoroEditorGameInspectionInternal
    PRIVATE HoroEngine::EditorDesignSystem)

set(_horo_game_panel_header editor/screens/workspace/panels/game/GamePanelView.h)
set(_horo_game_panel_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-game-panel")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${_horo_game_panel_header}"
    "${_horo_game_panel_headers}/${_horo_game_panel_header}")
target_include_directories(HoroEditorGamePanelPresentationInternal PUBLIC "$<BUILD_INTERFACE:${_horo_game_panel_headers}>")

horo_verify_isolated_links(HoroEditorGamePanelPresentationInternal
    HoroEditorGameViewportPresentationInternal HoroEditorGameInspectionInternal HoroEditorPlayStateInternal
    HoroAIInspectionTypes HoroAI HoroAISceneModel HoroSceneIdentity HoroFoundation HoroAssetIdentity
    HoroEditorLocalization HoroEditorDesignSystem HoroEditorUiLayout HoroEditorTheme HoroEditorIcons
    HoroEditorControlMetadataInternal HoroEditorGuiLiveApi HoroUiAccessibilityTypes
    HoroInputPresentation HoroFoundationJsonInternal HoroThirdPartyImGui nlohmann_json)
