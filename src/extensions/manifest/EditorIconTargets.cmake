add_library(HoroExtensionEditorIcons STATIC extensions/manifest/EditorSvgIcon.cpp)
add_library(HoroEngine::ExtensionEditorIcons ALIAS HoroExtensionEditorIcons)
target_compile_features(HoroExtensionEditorIcons PUBLIC cxx_std_20)
target_link_libraries(HoroExtensionEditorIcons
    PUBLIC HoroEngine::Foundation
    PRIVATE HoroEngine::ExtensionSchema lunasvg::lunasvg)
