add_library(HoroNavigationRecastDetour STATIC)
add_library(HoroEngine::NavigationRecastDetour ALIAS HoroNavigationRecastDetour)
target_compile_features(HoroNavigationRecastDetour PUBLIC cxx_std_20)
target_link_libraries(HoroNavigationRecastDetour PUBLIC HoroEngine::NavigationApi)
if(HORO_BUILD_NAVIGATION_RECAST_DETOUR)
    target_sources(HoroNavigationRecastDetour PRIVATE
            ${CMAKE_CURRENT_LIST_DIR}/backends/recast_detour/RecastDetourAuthoredTraversal.cpp
            ${CMAKE_CURRENT_LIST_DIR}/backends/recast_detour/RecastDetourProvider.cpp
            ${CMAKE_CURRENT_LIST_DIR}/backends/recast_detour/RecastDetourCookedTileJoin.cpp
            ${CMAKE_CURRENT_LIST_DIR}/backends/recast_detour/RecastDetourProviderEndpoint.cpp
            ${CMAKE_CURRENT_LIST_DIR}/backends/recast_detour/RecastDetourProviderInternal.h
            ${CMAKE_CURRENT_LIST_DIR}/backends/recast_detour/RecastDetourProviderQueries.cpp
            ${CMAKE_CURRENT_LIST_DIR}/backends/recast_detour/RecastDetourProviderQueriesInternal.h
            ${CMAKE_CURRENT_LIST_DIR}/backends/recast_detour/RecastDetourProviderPath.cpp
            ${CMAKE_CURRENT_LIST_DIR}/backends/recast_detour/RecastDetourProviderSpatialQueries.cpp
            ${CMAKE_CURRENT_LIST_DIR}/backends/recast_detour/RecastDetourProviderSpatialQueryResults.cpp
            ${CMAKE_CURRENT_LIST_DIR}/backends/recast_detour/RecastDetourMeshBuilder.cpp
            ${CMAKE_CURRENT_LIST_DIR}/backends/recast_detour/RecastDetourMeshBuilderInternal.h
            ${CMAKE_CURRENT_LIST_DIR}/backends/recast_detour/RecastDetourMeshBuilderPreparation.cpp
            ${CMAKE_CURRENT_LIST_DIR}/backends/recast_detour/RecastDetourMeshBuilderPipeline.cpp
            ${CMAKE_CURRENT_LIST_DIR}/backends/recast_detour/RecastDetourMeshBuilderTranslation.cpp
            ${CMAKE_CURRENT_LIST_DIR}/backends/recast_detour/RecastDetourProviderValidation.h
    )
    target_compile_definitions(HoroNavigationRecastDetour PRIVATE DT_POLYREF64 RC_DISABLE_ASSERTS)
    target_include_directories(HoroNavigationRecastDetour PRIVATE
            ${HORO_RECAST_NAVIGATION_SOURCE_DIR}/Detour/Include
            ${HORO_RECAST_NAVIGATION_SOURCE_DIR}/Recast/Include
    )
    target_link_libraries(HoroNavigationRecastDetour PRIVATE HoroThirdPartyDetour HoroThirdPartyRecast)
else()
    target_sources(HoroNavigationRecastDetour PRIVATE
            ${CMAKE_CURRENT_LIST_DIR}/backends/recast_detour/RecastDetourProviderOmitted.cpp
    )
endif()

add_library(HoroNavigationCrowdDetour STATIC)
add_library(HoroEngine::NavigationCrowdDetour ALIAS HoroNavigationCrowdDetour)
target_compile_features(HoroNavigationCrowdDetour PUBLIC cxx_std_20)
target_link_libraries(HoroNavigationCrowdDetour PUBLIC HoroEngine::NavigationRuntime)
if(HORO_BUILD_NAVIGATION_RECAST_DETOUR)
    target_sources(HoroNavigationCrowdDetour PRIVATE
            ${CMAKE_CURRENT_LIST_DIR}/backends/recast_detour/RecastDetourCrowdProvider.cpp
    )
    target_compile_definitions(HoroNavigationCrowdDetour PRIVATE DT_POLYREF64 RC_DISABLE_ASSERTS)
    target_include_directories(HoroNavigationCrowdDetour PRIVATE
            ${HORO_RECAST_NAVIGATION_SOURCE_DIR}/DetourCrowd/Include
            ${HORO_RECAST_NAVIGATION_SOURCE_DIR}/Detour/Include
    )
    target_link_libraries(HoroNavigationCrowdDetour PRIVATE HoroThirdPartyDetourCrowd HoroNavigationCrowdGeometryInternal)
else()
    target_sources(HoroNavigationCrowdDetour PRIVATE
            ${CMAKE_CURRENT_LIST_DIR}/backends/recast_detour/RecastDetourCrowdOmitted.cpp
    )
endif()
