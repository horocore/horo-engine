add_library(HoroUiSceneContracts STATIC runtime/ui/UiIdentity.cpp runtime/ui/UiErrors.cpp
        runtime/ui/UiDocumentSerializationErrors.cpp runtime/ui/UiTextErrors.cpp runtime/ui/UiTextLayoutErrors.cpp)
add_library(HoroEngine::UiSceneContracts ALIAS HoroUiSceneContracts)
set_target_properties(HoroUiSceneContracts PROPERTIES EXPORT_NAME UiSceneContracts)
target_compile_features(HoroUiSceneContracts PUBLIC cxx_std_20)
target_link_libraries(HoroUiSceneContracts PUBLIC HoroEngine::FoundationCore HoroEngine::AssetIdentity)
