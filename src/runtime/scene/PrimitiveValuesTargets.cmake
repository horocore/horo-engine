add_library(HoroScenePrimitiveValues STATIC
    runtime/scene/primitive/PrimitiveMeshDescriptor.cpp
    runtime/scene/primitive/PrimitiveMeshErrors.cpp)
add_library(HoroEngine::ScenePrimitiveValues ALIAS HoroScenePrimitiveValues)
target_compile_features(HoroScenePrimitiveValues PUBLIC cxx_std_20)
target_link_libraries(HoroScenePrimitiveValues PUBLIC HoroEngine::FoundationCore)
set_target_properties(HoroScenePrimitiveValues PROPERTIES
    EXPORT_NAME ScenePrimitiveValues POSITION_INDEPENDENT_CODE ON)
