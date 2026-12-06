# Deliberate non-installed native composition boundary. Only explicit host
# adapters see native types; XRApi/XRRuntime remain backend-neutral.
add_library(HoroXROpenXRHostInterface INTERFACE)
target_include_directories(HoroXROpenXRHostInterface INTERFACE
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/host>")
target_link_libraries(HoroXROpenXRHostInterface INTERFACE
    HoroEngine::XRRuntime HoroEngine::XRInputBindings HoroEngine::Platform HoroOpenXRHeaders)
target_compile_features(HoroXROpenXRHostInterface INTERFACE cxx_std_20)

if(HORO_BUILD_XR_META_QUEST)
    add_library(HoroXRMetaQuestInternal OBJECT ${CMAKE_CURRENT_LIST_DIR}/modules/meta_quest/MetaQuestPassthrough.cpp)
    target_link_libraries(HoroXRMetaQuestInternal PRIVATE HoroXROpenXRHostInterface)
endif()

add_library(HoroXROpenXR STATIC ${CMAKE_CURRENT_LIST_DIR}/OpenXRNativeSession.cpp ${CMAKE_CURRENT_LIST_DIR}/OpenXRNativePreparation.cpp
    ${CMAKE_CURRENT_LIST_DIR}/OpenXRNativeRetirement.cpp
    ${CMAKE_CURRENT_LIST_DIR}/OpenXRNativeCensus.cpp
    ${CMAKE_CURRENT_LIST_DIR}/OpenXRLightEstimation.cpp
    ${CMAKE_CURRENT_LIST_DIR}/OpenXRSpatialAnchors.cpp
    ${CMAKE_CURRENT_LIST_DIR}/OpenXRSpatialAnchorStore.cpp
    ${CMAKE_CURRENT_LIST_DIR}/OpenXRPlaneSnapshot.cpp
    ${CMAKE_CURRENT_LIST_DIR}/OpenXRPlaneCapture.cpp
    ${CMAKE_CURRENT_LIST_DIR}/OpenXRHandTracking.cpp
    ${CMAKE_CURRENT_LIST_DIR}/OpenXRActionBindings.cpp
    ${CMAKE_CURRENT_LIST_DIR}/OpenXRActionSampling.cpp
    ${CMAKE_CURRENT_LIST_DIR}/OpenXRActionPreparation.cpp
    ${CMAKE_CURRENT_LIST_DIR}/OpenXRHaptics.cpp
    ${CMAKE_CURRENT_LIST_DIR}/OpenXRTrackingActions.cpp
    ${CMAKE_CURRENT_LIST_DIR}/OpenXRTrackingSpaces.cpp
    ${CMAKE_CURRENT_LIST_DIR}/OpenXRPoseSampling.cpp ${CMAKE_CURRENT_LIST_DIR}/OpenXRReferencePoseSampling.cpp
    ${CMAKE_CURRENT_LIST_DIR}/OpenXRPlatformTime.cpp
    ${CMAKE_CURRENT_LIST_DIR}/OpenXRSwapchain.cpp ${CMAKE_CURRENT_LIST_DIR}/OpenXRFrameCompositor.cpp
    ${CMAKE_CURRENT_LIST_DIR}/OpenXRFrameTelemetry.cpp
    ${CMAKE_CURRENT_LIST_DIR}/OpenXRSessionEvents.cpp)
if(ANDROID)
    target_sources(HoroXROpenXR PRIVATE ${CMAKE_CURRENT_LIST_DIR}/OpenXRAndroidDiscovery.cpp)
endif()
if(TARGET HoroXRMetaQuestInternal)
    target_link_libraries(HoroXROpenXR PRIVATE HoroXRMetaQuestInternal)
else()
    target_sources(HoroXROpenXR PRIVATE ${CMAKE_CURRENT_LIST_DIR}/OpenXRPassthroughUnavailable.cpp)
endif()
add_library(HoroEngine::XROpenXR ALIAS HoroXROpenXR)
target_link_libraries(HoroXROpenXR PRIVATE HoroXROpenXRHostInterface)
target_compile_features(HoroXROpenXR PRIVATE cxx_std_20)
