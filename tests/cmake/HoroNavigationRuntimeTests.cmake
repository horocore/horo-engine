add_executable(HoroNavigationAuthoringModelTests unit/runtime/navigation/NavigationDefinitionTests.cpp)
target_link_libraries(HoroNavigationAuthoringModelTests PRIVATE HoroEngine::NavigationAuthoringModel)
add_dependencies(HoroNavigationAuthoringModelTests HoroNavigationAuthoringModelPublicHeaderConsumer)
horo_register_catch_test(HoroNavigationAuthoringModelTests LABELS "unit;navigation;headless;ci-navigation;sonar-coverage")

add_executable(HoroNavigationApiTests
        support/navigation/DeterministicNavigationProvider.cpp
        unit/runtime/navigation/NavMeshDataTests.cpp
        unit/runtime/navigation/NavigationAreaRegistryTests.cpp
        unit/runtime/navigation/NavigationAgentProfileTests.cpp
        unit/runtime/navigation/NavigationBakeInputTests.cpp
        unit/runtime/navigation/NavigationBakeScopeTests.cpp
        unit/runtime/navigation/NavigationBakeEmptyInputTests.cpp
        unit/runtime/navigation/NavigationTileDependenciesTests.cpp
        unit/runtime/navigation/NavigationCapabilitiesTests.cpp
        unit/runtime/navigation/NavigationIdentityTests.cpp
        unit/runtime/navigation/NavigationLinkValidationTests.cpp
        unit/runtime/navigation/NavigationLinkValidationGenerationTests.cpp
        unit/runtime/navigation/NavigationOutcomesTests.cpp
        unit/runtime/navigation/NavigationProjectProfileTests.cpp
        unit/runtime/navigation/NavigationProviderTests.cpp
        unit/runtime/navigation/NavigationSourceGeometryTests.cpp
        unit/runtime/navigation/NavigationDataSerializationTests.cpp
)
target_compile_features(HoroNavigationApiTests PRIVATE cxx_std_20)
target_include_directories(HoroNavigationApiTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroNavigationApiTests PRIVATE HoroEngine::NavigationApi HoroEngine::NavigationNull)
horo_register_catch_test(HoroNavigationApiTests LABELS "unit;navigation;headless")

add_executable(HoroNavigationBakeJobsTests
        unit/runtime/navigation/NavigationBakeJobsTests.cpp
        unit/runtime/navigation/NavigationBakeValidationJobsTests.cpp
)
target_link_libraries(HoroNavigationBakeJobsTests PRIVATE HoroEngine::NavigationBakeJobs HoroEngine::NavigationApi)
horo_register_catch_test(HoroNavigationBakeJobsTests LABELS "unit;navigation;headless;cook;ci-navigation")

add_executable(HoroNavigationRuntimeTests
        support/AllocationProbe.cpp
        unit/runtime/navigation/NavigationCrowdOverloadTests.cpp
        unit/runtime/navigation/NavigationCrowdRelevanceTests.cpp
        unit/runtime/navigation/NavigationCrowdSnapshotTests.cpp
        unit/runtime/navigation/NavigationDynamicRegistryTests.cpp
        unit/runtime/navigation/NavigationObstacleOverlayTests.cpp
        unit/runtime/navigation/NavigationAgentRegistryTests.cpp
        unit/runtime/navigation/NavigationMovementTests.cpp
        unit/runtime/navigation/NavigationVelocityPipelineTests.cpp
        unit/runtime/navigation/NavigationPathPolicyTests.cpp
        unit/runtime/navigation/NavigationFoundationQualificationTests.cpp
        unit/runtime/navigation/NavigationCoordinatorTests.cpp
        unit/runtime/navigation/NavigationCoordinatorOwnerBudgetTests.cpp
        unit/runtime/navigation/NavigationRuntimeQueuesTests.cpp
        unit/runtime/navigation/NavigationRuntimeRebuildJobsTests.cpp
        unit/runtime/navigation/NavigationWorldLifecycleTests.cpp
)
target_compile_features(HoroNavigationRuntimeTests PRIVATE cxx_std_20)
target_include_directories(HoroNavigationRuntimeTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroNavigationRuntimeTests PRIVATE HoroEngine::NavigationRuntime HoroEngine::NavigationCrowdDeterministic)
horo_register_catch_test(HoroNavigationRuntimeTests LABELS "unit;navigation;headless;lifecycle")

# Expose only the private contracts used by these two white-box tests.
set(navigation_test_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/navigation-runtime")
foreach(header IN ITEMS NavigationTraversalReservations.h NavigationBoundedQueue.h)
    horo_forward_build_header("${PROJECT_SOURCE_DIR}/src/runtime/navigation/runtime/${header}"
        "${navigation_test_headers}/${header}")
endforeach()

add_executable(HoroNavigationTraversalReservationsTests unit/runtime/navigation/NavigationTraversalReservationsTests.cpp)
target_include_directories(HoroNavigationTraversalReservationsTests PRIVATE
        "${navigation_test_headers}"
        "${CMAKE_CURRENT_SOURCE_DIR}/support")
target_link_libraries(HoroNavigationTraversalReservationsTests PRIVATE HoroEngine::NavigationRuntime)
horo_register_catch_test(HoroNavigationTraversalReservationsTests LABELS "unit;navigation;headless;lifecycle")

# Dedicated non-installed white-box test boundary for the private transport primitive.
add_executable(HoroNavigationTransportReservationTests unit/runtime/navigation/NavigationTransportReservationTests.cpp)
target_include_directories(HoroNavigationTransportReservationTests PRIVATE
        "${navigation_test_headers}"
        "${CMAKE_CURRENT_SOURCE_DIR}/support")
target_link_libraries(HoroNavigationTransportReservationTests PRIVATE HoroEngine::NavigationRuntime)
horo_register_catch_test(HoroNavigationTransportReservationTests LABELS "unit;navigation;headless;concurrency;ci-windows")

add_executable(HoroNavigationCoordinatorPublicConsumer support/NavigationCoordinatorPublicConsumer.cpp)
target_link_libraries(HoroNavigationCoordinatorPublicConsumer PRIVATE HoroEngine::NavigationRuntime HoroEngine::NavigationCrowdDeterministic)
add_test(NAME HoroNavigationCoordinatorPublicConsumer COMMAND HoroNavigationCoordinatorPublicConsumer)
