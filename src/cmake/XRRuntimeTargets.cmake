add_library(HoroXRCoreApi STATIC
    runtime/xr/api/XRCapabilities.cpp
    runtime/xr/api/XRContract.cpp
    runtime/xr/api/XRErrors.cpp
    runtime/xr/api/XRIdentity.cpp
    runtime/xr/api/XRLoaderPreflight.cpp
    runtime/xr/api/XRSpacePose.cpp
    runtime/xr/api/XRHandTracking.cpp
    runtime/xr/api/XRInteraction.cpp
    runtime/xr/api/XRPlaneTracking.cpp
    runtime/xr/api/XRSpatialHitTest.cpp
    runtime/xr/api/XRTrackingSnapshot.cpp)
add_library(HoroEngine::XRCoreApi ALIAS HoroXRCoreApi)
target_compile_features(HoroXRCoreApi PUBLIC cxx_std_20)
target_link_libraries(HoroXRCoreApi PUBLIC HoroEngine::Foundation)

add_library(HoroXRViewPlan STATIC runtime/xr/api/XRViewRenderPlan.cpp)
add_library(HoroEngine::XRViewPlan ALIAS HoroXRViewPlan)
target_compile_features(HoroXRViewPlan PUBLIC cxx_std_20)
target_link_libraries(HoroXRViewPlan PUBLIC HoroEngine::XRCoreApi HoroEngine::RenderSurface)

add_library(HoroXRRuntime STATIC
    runtime/xr/runtime/XRProjectSettings.cpp
    runtime/xr/runtime/XRFeatureNegotiation.cpp
    runtime/xr/runtime/XRFakeRuntime.cpp
    runtime/xr/runtime/XRFakeRuntimeHostComposition.cpp
    runtime/xr/runtime/XRFrameLifecycle.cpp
    runtime/xr/runtime/XRReprojection.cpp
    runtime/xr/runtime/XRSessionErrors.cpp
    runtime/xr/runtime/XRSessionLifecycle.cpp
    runtime/xr/runtime/XRSpatialAnchors.cpp
    runtime/xr/runtime/XRSessionHostControl.cpp
    runtime/xr/runtime/XRTrackingPublication.cpp)
add_library(HoroEngine::XRRuntime ALIAS HoroXRRuntime)
target_compile_features(HoroXRRuntime PUBLIC cxx_std_20)
target_link_libraries(HoroXRRuntime PUBLIC HoroEngine::XRCoreApi HoroEngine::XRViewPlan)

# The private host owns publication; staged contracts expose no native types.
set(_horo_xr_runtime_host_headers "${CMAKE_CURRENT_BINARY_DIR}/xr_runtime_host_headers")
foreach(header IN ITEMS XRTrackingPublication.h XRSessionHostControl.h XRFakeRuntimeHostComposition.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/runtime/xr/runtime/host/${header}"
        "${_horo_xr_runtime_host_headers}/${header}")
endforeach()
add_library(HoroXRRuntimeHostInterface INTERFACE)
target_include_directories(HoroXRRuntimeHostInterface INTERFACE "${_horo_xr_runtime_host_headers}")
target_link_libraries(HoroXRRuntimeHostInterface INTERFACE HoroEngine::XRRuntime)
target_compile_features(HoroXRRuntimeHostInterface INTERFACE cxx_std_20)
