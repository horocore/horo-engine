add_library(HoroAISceneModel STATIC
    "${CMAKE_CURRENT_LIST_DIR}/api/AISceneModel.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/AIErrors.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/AICanonicalErrors.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/AISceneErrors.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/AIIdentity.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/EnvironmentQueryErrors.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/PerceptionSenseErrors.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/PerceptionErrors.cpp"
)
add_library(HoroEngine::AISceneModel ALIAS HoroAISceneModel)
set_target_properties(HoroAISceneModel PROPERTIES EXPORT_NAME AISceneModel POSITION_INDEPENDENT_CODE ON)
target_compile_features(HoroAISceneModel PUBLIC cxx_std_20)
target_link_libraries(HoroAISceneModel PUBLIC HoroEngine::Foundation)
