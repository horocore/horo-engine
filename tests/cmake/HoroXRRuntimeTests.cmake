add_executable(HoroXRCoreTests
    support/AllocationProbe.cpp
    unit/runtime/xr/XRApiContractTests.cpp
    unit/runtime/xr/XRLoaderPreflightTests.cpp
    unit/runtime/xr/XRSpacePoseTests.cpp
    unit/runtime/xr/XRHandTrackingTests.cpp
    unit/runtime/xr/XRTrackingSnapshotTests.cpp)
target_include_directories(HoroXRCoreTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(HoroXRCoreTests PRIVATE HoroEngine::XRCoreApi)
horo_register_catch_test(HoroXRCoreTests LABELS "unit;xr;headless")
target_sources(HoroXRCoreApiPublicHeaderConsumer PRIVATE public_headers/XRHandTrackingConsumer.cpp)
add_dependencies(HoroXRCoreTests HoroXRCoreApiPublicHeaderConsumer)

add_executable(HoroXRRuntimeTests
    support/AllocationProbe.cpp
    unit/runtime/xr/XRProjectSettingsTests.cpp
    unit/runtime/xr/XRFeatureNegotiationTests.cpp
    unit/runtime/xr/XRFakeRuntimeTests.cpp
    unit/runtime/xr/XRFakeRuntimeHostCompositionTests.cpp
    unit/runtime/xr/XRFakeRuntimeSuppliedStepTests.cpp
    unit/runtime/xr/XRFrameLifecycleTests.cpp
    unit/runtime/xr/XRSessionLifecycleTests.cpp
    unit/runtime/xr/XRSpatialAnchorsTests.cpp
    unit/runtime/xr/XRTrackingPublicationTests.cpp)
target_include_directories(HoroXRRuntimeTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(HoroXRRuntimeTests PRIVATE HoroEngine::XRRuntime HoroXRRuntimeHostInterface)
horo_register_catch_test(HoroXRRuntimeTests LABELS "unit;xr;headless;lifecycle")

add_library(HoroXRFakeRuntimeHostCompositionConsumer OBJECT public_headers/XRFakeRuntimeHostCompositionConsumer.cpp)
target_compile_features(HoroXRFakeRuntimeHostCompositionConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroXRFakeRuntimeHostCompositionConsumer PRIVATE HoroXRRuntimeHostInterface)
add_dependencies(HoroXRRuntimeTests HoroXRViewPlanPublicHeaderConsumer HoroXRRuntimePublicHeaderConsumer
    HoroXRFakeRuntimeHostCompositionConsumer)
