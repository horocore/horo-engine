include_guard(DIRECTORY)

add_library(HoroNavigationSceneModel STATIC
        ${CMAKE_CURRENT_LIST_DIR}/api/NavigationAreas.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NavigationAgentProfiles.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NavigationDynamicErrors.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NavigationErrors.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NavigationErrorsScene.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NavigationIdentity.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NavigationSourceGeometry.cpp)
add_library(HoroEngine::NavigationSceneModel ALIAS HoroNavigationSceneModel)
set_target_properties(HoroNavigationSceneModel PROPERTIES EXPORT_NAME NavigationSceneModel POSITION_INDEPENDENT_CODE ON)
target_compile_features(HoroNavigationSceneModel PUBLIC cxx_std_20)
target_link_libraries(HoroNavigationSceneModel PUBLIC HoroEngine::Foundation)
horo_verify_isolated_links(HoroNavigationSceneModel HoroFoundation)
