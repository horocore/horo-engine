add_library(HoroXRCoreApi STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../runtime/xr/api/XRCapabilities.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../runtime/xr/api/XRContract.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../runtime/xr/api/XRErrors.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../runtime/xr/api/XRIdentity.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../runtime/xr/api/XRLoaderPreflight.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../runtime/xr/api/XRSpacePose.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../runtime/xr/api/XRHandTracking.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../runtime/xr/api/XRInteraction.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../runtime/xr/api/XRPlaneTracking.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../runtime/xr/api/XRSpatialHitTest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../runtime/xr/api/XRTrackingSnapshot.cpp)
add_library(HoroEngine::XRCoreApi ALIAS HoroXRCoreApi)
target_compile_features(HoroXRCoreApi PUBLIC cxx_std_20)
target_link_libraries(HoroXRCoreApi PUBLIC HoroEngine::Foundation)

add_library(HoroXRViewPlan STATIC ${CMAKE_CURRENT_LIST_DIR}/../runtime/xr/api/XRViewRenderPlan.cpp)
add_library(HoroEngine::XRViewPlan ALIAS HoroXRViewPlan)
target_compile_features(HoroXRViewPlan PUBLIC cxx_std_20)
target_link_libraries(HoroXRViewPlan PUBLIC HoroEngine::XRCoreApi HoroEngine::RenderSurface)

add_library(HoroXRRuntime STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../runtime/xr/runtime/XRProjectSettings.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../runtime/xr/runtime/XRFeatureNegotiation.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../runtime/xr/runtime/XRFakeRuntime.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../runtime/xr/runtime/XRFakeRuntimeHostComposition.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../runtime/xr/runtime/XRFrameLifecycle.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../runtime/xr/runtime/XRReprojection.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../runtime/xr/runtime/XRSessionErrors.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../runtime/xr/runtime/XRSessionLifecycle.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../runtime/xr/runtime/XRSpatialAnchors.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../runtime/xr/runtime/XRSessionHostControl.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../runtime/xr/runtime/XRTrackingPublication.cpp)
add_library(HoroEngine::XRRuntime ALIAS HoroXRRuntime)
target_compile_features(HoroXRRuntime PUBLIC cxx_std_20)
target_link_libraries(HoroXRRuntime PUBLIC HoroEngine::XRCoreApi HoroEngine::XRViewPlan)

# The private host owns publication; staged contracts expose no native types.
set(_horo_xr_runtime_host_headers "${CMAKE_CURRENT_BINARY_DIR}/xr_runtime_host_headers")
foreach(header IN ITEMS XRTrackingPublication.h XRSessionHostControl.h XRFakeRuntimeHostComposition.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/../runtime/xr/runtime/host/${header}"
        "${_horo_xr_runtime_host_headers}/${header}")
endforeach()
add_library(HoroXRRuntimeHostInterface INTERFACE)
target_include_directories(HoroXRRuntimeHostInterface INTERFACE "${_horo_xr_runtime_host_headers}")
target_link_libraries(HoroXRRuntimeHostInterface INTERFACE HoroEngine::XRRuntime)
target_compile_features(HoroXRRuntimeHostInterface INTERFACE cxx_std_20)
