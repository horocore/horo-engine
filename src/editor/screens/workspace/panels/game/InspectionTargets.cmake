include(HoroDependencyDirection)

add_library(HoroEditorGameInspectionInternal STATIC
    editor/screens/workspace/panels/game/GameAgentInspection.cpp)
target_compile_features(HoroEditorGameInspectionInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorGameInspectionInternal
    PUBLIC HoroEngine::AIInspectionTypes HoroEngine::EditorLocalization HoroEngine::AssetIdentity
    PRIVATE HoroEngine::EditorDesignSystem HoroEditorLabelWrapInternal)

set(_horo_game_inspection_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-game-inspection")
foreach(_header IN ITEMS
        editor/gameplay/EditorPlayInspection.h
        editor/screens/workspace/panels/game/GameAgentInspection.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${_header}"
        "${_horo_game_inspection_headers}/${_header}")
endforeach()
target_include_directories(HoroEditorGameInspectionInternal PUBLIC "$<BUILD_INTERFACE:${_horo_game_inspection_headers}>")

horo_verify_isolated_links(HoroEditorGameInspectionInternal HoroEditorLabelWrapInternal
    HoroAIInspectionTypes HoroAI HoroAISceneModel HoroSceneIdentity HoroFoundation HoroAssetIdentity
    HoroEditorLocalization HoroEditorDesignSystem HoroEditorUiLayout HoroEditorTheme HoroEditorIcons
    HoroEditorControlMetadataInternal HoroEditorGuiLiveApi HoroUiAccessibilityTypes
    HoroInputPresentation HoroFoundationJsonInternal HoroThirdPartyImGui nlohmann_json)
