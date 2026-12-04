add_library(HoroUiGlyphResources STATIC
    runtime/ui/text/UiFontFace.cpp
    runtime/ui/text/UiTextScale.cpp
    runtime/ui/text/UiGlyphAtlas.cpp
    runtime/ui/text/UiGlyphAtlasFrameLease.cpp
    runtime/ui/text/UiGlyphAtlasStorage.cpp
    runtime/ui/text/UiGlyphAtlasValidation.cpp)
add_library(HoroEngine::UiGlyphResources ALIAS HoroUiGlyphResources)
set_target_properties(HoroUiGlyphResources PROPERTIES EXPORT_NAME UiGlyphResources)
target_compile_features(HoroUiGlyphResources PUBLIC cxx_std_20)
target_link_libraries(HoroUiGlyphResources PUBLIC HoroEngine::UiSceneContracts PRIVATE harfbuzz)
