add_library(HoroEditorAssetDropPolicyInternal STATIC editor/screens/workspace/assets/AssetSceneDrop.cpp)
target_compile_features(HoroEditorAssetDropPolicyInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorAssetDropPolicyInternal PUBLIC
    HoroEngine::AssetIdentity HoroEngine::Foundation HoroEngine::SceneIdentity HoroEditorDocumentRevisionInternal)
set(_horo_asset_drop_policy_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-asset-drop-policy")
foreach(_header IN ITEMS AssetSceneDrop.h AssetSceneDropFence.h AssetSceneDropRequest.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${_header}"
        "${_horo_asset_drop_policy_headers}/editor/screens/workspace/assets/${_header}")
endforeach()
target_include_directories(HoroEditorAssetDropPolicyInternal PUBLIC "${_horo_asset_drop_policy_headers}")
