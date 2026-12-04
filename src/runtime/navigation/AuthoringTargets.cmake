include_guard(DIRECTORY)
include("${CMAKE_CURRENT_LIST_DIR}/SceneModelTargets.cmake")

add_library(HoroNavigationAuthoringModel STATIC
        ${CMAKE_CURRENT_LIST_DIR}/api/NavigationDataSerialization.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NavigationDataSerializationDecode.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NavigationDataSerializationMigration.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NavigationDefinition.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NavigationDefinitionSerialization.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NavigationDefinitionDecode.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NavigationSettingsErrors.cpp
)
add_library(HoroEngine::NavigationAuthoringModel ALIAS HoroNavigationAuthoringModel)
set_target_properties(HoroNavigationAuthoringModel PROPERTIES EXPORT_NAME NavigationAuthoringModel POSITION_INDEPENDENT_CODE ON)
target_compile_features(HoroNavigationAuthoringModel PUBLIC cxx_std_20)
target_link_libraries(HoroNavigationAuthoringModel PUBLIC HoroEngine::Foundation HoroEngine::NavigationSceneModel)
