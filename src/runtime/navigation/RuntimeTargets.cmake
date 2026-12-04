include("${CMAKE_CURRENT_LIST_DIR}/ApiTargets.cmake")

add_library(HoroNavigationBakeJobs STATIC ${CMAKE_CURRENT_LIST_DIR}/runtime/NavigationBakeJobs.cpp)
add_library(HoroEngine::NavigationBakeJobs ALIAS HoroNavigationBakeJobs)
target_compile_features(HoroNavigationBakeJobs PUBLIC cxx_std_20)
target_link_libraries(HoroNavigationBakeJobs PUBLIC HoroEngine::Foundation HoroEngine::NavigationAuthoringModel
    PRIVATE HoroEngine::NavigationApi)

add_library(HoroNavigationRuntime STATIC
        ${CMAKE_CURRENT_LIST_DIR}/runtime/NavigationCrowdBatch.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/NavigationCrowdDiagnostics.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/NavigationCrowdOverload.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/NavigationCrowdRelevance.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/NavigationCrowdSnapshot.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/NavigationCrowdSnapshotGather.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/NavigationCrowdSnapshotPartition.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/NavigationDynamicRegistry.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/NavigationDynamicRegistryCommit.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/NavigationDynamicRegistrySnapshot.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/NavigationObstacleOverlay.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/NavigationAgentRegistry.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/NavigationTraversalReservations.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/NavigationTraversalCatalog.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/NavigationMovement.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/NavigationMovementUpdate.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/NavigationVelocityPipeline.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/NavigationPathPolicy.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/NavigationCoordinator.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/NavigationCoordinatorState.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/NavigationRuntimeQueues.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/NavigationRuntimeRebuildJobs.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/NavigationRuntimeTileRebuild.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/NavigationWorldLifecycle.cpp
)
add_library(HoroEngine::NavigationRuntime ALIAS HoroNavigationRuntime)
target_compile_features(HoroNavigationRuntime PUBLIC cxx_std_20)
target_link_libraries(HoroNavigationRuntime PUBLIC HoroEngine::NavigationApi HoroEngine::NavigationBakeJobs)
