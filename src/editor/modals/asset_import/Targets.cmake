add_library(HoroEditorAssetImportModal STATIC
    editor/modals/asset_import/AssetImportModal.cpp
    editor/modals/asset_import/AssetImportModalLifecycle.cpp
    editor/modals/asset_import/AssetImportModalActions.cpp
    editor/modals/asset_import/AssetImportSourcePreview.cpp
    editor/modals/asset_import/AssetImportModalPresentation.cpp
    editor/modals/asset_import/AssetImportModalPresentationDetails.cpp)
add_library(HoroEngine::EditorAssetImportModal ALIAS HoroEditorAssetImportModal)
target_compile_features(HoroEditorAssetImportModal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorAssetImportModal
    PUBLIC HoroEngine::AssetImportOperations HoroEngine::EditorModalHost HoroEngine::Foundation
    PRIVATE HoroEngine::AssetSourcePublication HoroEngine::EditorDesignSystem HoroEditorGuiLiveApi
        HoroEditorMenuPlatformInternal HoroThirdParty::ImGui)
