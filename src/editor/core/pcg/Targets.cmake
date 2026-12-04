include(editor/core/pcg/DocumentTargets.cmake)

add_library(HoroPCGSceneBake STATIC editor/core/pcg/PCGSceneBake.cpp)
add_library(HoroEngine::PCGSceneBake ALIAS HoroPCGSceneBake)
set_target_properties(HoroPCGSceneBake PROPERTIES EXPORT_NAME PCGSceneBake)
target_compile_features(HoroPCGSceneBake PUBLIC cxx_std_20)
target_link_libraries(HoroPCGSceneBake PUBLIC
    HoroEngine::PCGSceneAdapter HoroEngine::EditorPCGDocument HoroEngine::EditorSceneDocument)
