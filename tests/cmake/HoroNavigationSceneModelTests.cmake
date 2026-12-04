add_executable(HoroNavigationSceneModelTests
        unit/runtime/navigation/NavigationAreaRegistryTests.cpp
        unit/runtime/navigation/NavigationAgentProfileTests.cpp
        unit/runtime/navigation/NavigationIdentityTests.cpp
        unit/runtime/navigation/NavigationSourceGeometryTests.cpp)
target_compile_features(HoroNavigationSceneModelTests PRIVATE cxx_std_20)
target_include_directories(HoroNavigationSceneModelTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/support")
target_link_libraries(HoroNavigationSceneModelTests PRIVATE HoroEngine::NavigationSceneModel)
add_dependencies(HoroNavigationSceneModelTests HoroNavigationSceneModelPublicHeaderConsumer)
horo_register_catch_test(HoroNavigationSceneModelTests LABELS "unit;navigation;headless;ci-navigation;sonar-coverage")
