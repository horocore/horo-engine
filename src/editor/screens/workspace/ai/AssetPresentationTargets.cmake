add_library(HoroEditorAiAssetPresentationInternal STATIC editor/screens/workspace/ai/AiAssetPresentation.cpp)
target_compile_features(HoroEditorAiAssetPresentationInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorAiAssetPresentationInternal PRIVATE
    HoroEngine::AISceneModel HoroEngine::WorkspaceCommandContracts HoroEngine::EditorIcons)

set(_horo_ai_asset_presentation_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-ai-asset-presentation")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/AiAssetPresentation.h"
    "${_horo_ai_asset_presentation_headers}/editor/screens/workspace/ai/AiAssetPresentation.h")
target_include_directories(HoroEditorAiAssetPresentationInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_ai_asset_presentation_headers}>")
