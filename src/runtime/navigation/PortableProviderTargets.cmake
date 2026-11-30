add_library(HoroNavigationNull STATIC
        ${CMAKE_CURRENT_LIST_DIR}/backends/null/NullProvider.cpp
)
add_library(HoroEngine::NavigationNull ALIAS HoroNavigationNull)
target_compile_features(HoroNavigationNull PUBLIC cxx_std_20)
target_link_libraries(HoroNavigationNull PUBLIC HoroEngine::NavigationApi)

add_library(HoroNavigationCrowdGeometryInternal STATIC
        ${CMAKE_CURRENT_LIST_DIR}/backends/crowd_geometry/NavigationCrowdGeometry.cpp)
target_compile_features(HoroNavigationCrowdGeometryInternal PUBLIC cxx_std_20)
target_include_directories(HoroNavigationCrowdGeometryInternal PUBLIC
        ${CMAKE_CURRENT_LIST_DIR}/backends/crowd_geometry)
target_link_libraries(HoroNavigationCrowdGeometryInternal PUBLIC HoroEngine::NavigationRuntime)

add_library(HoroNavigationCrowdDeterministic STATIC
        ${CMAKE_CURRENT_LIST_DIR}/backends/deterministic/DeterministicCrowdProvider.cpp)
add_library(HoroEngine::NavigationCrowdDeterministic ALIAS HoroNavigationCrowdDeterministic)
target_compile_features(HoroNavigationCrowdDeterministic PUBLIC cxx_std_20)
target_link_libraries(HoroNavigationCrowdDeterministic PUBLIC HoroEngine::NavigationRuntime PRIVATE HoroNavigationCrowdGeometryInternal)
