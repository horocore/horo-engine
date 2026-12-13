# Explicit package composition: input-only assembly or declared native presentation development profile.
if(NOT ANDROID)
    message(FATAL_ERROR "Android package qualification requires the declared NDK toolchain preset")
endif()
set(HORO_ANDROID_QUALIFICATION_RENDERER "none" CACHE STRING "Explicit Android qualification renderer")
option(HORO_ANDROID_QUALIFICATION_OPENXR_DISCOVERY "Run the installed APK's cold OpenXR diagnostic on Activity resume" OFF)
option(HORO_ANDROID_QUALIFICATION_OPENXR_SESSION "Also run a reversible Vulkan/OpenXR session test using the installed APK" OFF)
option(HORO_ANDROID_QUALIFICATION_OPENXR_RENDERER_SESSION "Also qualify a session on the runtime-selected Vulkan renderer" OFF)
option(HORO_ANDROID_QUALIFICATION_OPENXR_INPUT "Also qualify authored OpenXR action preparation and canonical neutral Input" OFF)
option(HORO_ANDROID_QUALIFICATION_OPENXR_FRAME "Also qualify one actual stereo projection clear" OFF)
if(NOT HORO_ANDROID_QUALIFICATION_RENDERER STREQUAL "none" AND
   NOT HORO_ANDROID_QUALIFICATION_RENDERER STREQUAL "vulkan-android")
    message(FATAL_ERROR "Android qualification requires the explicit none or vulkan-android profile")
endif()
if(HORO_ANDROID_QUALIFICATION_OPENXR_DISCOVERY AND NOT HORO_ANDROID_QUALIFICATION_RENDERER STREQUAL "none")
    message(FATAL_ERROR "Android OpenXR diagnostics require their explicit renderer-free qualification profile")
endif()
if(HORO_ANDROID_QUALIFICATION_OPENXR_SESSION AND NOT HORO_ANDROID_QUALIFICATION_OPENXR_DISCOVERY)
    message(FATAL_ERROR "The standalone OpenXR session test requires the bundled OpenXR qualification profile")
endif()
if(HORO_ANDROID_QUALIFICATION_OPENXR_RENDERER_SESSION AND NOT HORO_ANDROID_QUALIFICATION_OPENXR_SESSION)
    message(FATAL_ERROR "The renderer-owned OpenXR test requires the standalone session diagnostic profile")
endif()
if(HORO_ANDROID_QUALIFICATION_OPENXR_INPUT AND NOT HORO_ANDROID_QUALIFICATION_OPENXR_RENDERER_SESSION)
    message(FATAL_ERROR "The OpenXR Input test requires the renderer-owned session qualification profile")
endif()
if(HORO_ANDROID_QUALIFICATION_OPENXR_FRAME AND NOT HORO_ANDROID_QUALIFICATION_OPENXR_INPUT)
    message(FATAL_ERROR "The OpenXR frame test requires the authored action Input qualification profile")
endif()
if(NOT DEFINED ENV{HORO_GAME_ACTIVITY_ROOT})
    message(FATAL_ERROR "Android preflight: extract the verified pinned GameActivity AAR before configure")
endif()
set(_horo_activity "$ENV{HORO_GAME_ACTIVITY_ROOT}/prefab/modules/game-activity_static")
set(_horo_activity_library "${_horo_activity}/libs/android.${ANDROID_ABI}/libgame-activity_static.a")
if(NOT EXISTS "${_horo_activity_library}")
    message(FATAL_ERROR "Android preflight: verified GameActivity native dependency is missing for ${ANDROID_ABI}")
endif()
# Compile the exact shared collector and UTF-8 scalar helper used by ordinary Input.
# This reduced qualification profile exports no SDK and does not instantiate the full engine graph.
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/HoroTargetBoundaries.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/HoroDependencyDirection.cmake")
add_library(HoroFoundationCore STATIC "${CMAKE_CURRENT_SOURCE_DIR}/src/foundation/text/Utf8.cpp")
add_library(HoroEngine::FoundationCore ALIAS HoroFoundationCore)
include("${CMAKE_CURRENT_SOURCE_DIR}/src/cmake/InputPresentationTargets.cmake")
add_library(HoroInput STATIC "${CMAKE_CURRENT_SOURCE_DIR}/src/runtime/input/RawInputCollector.cpp")
add_library(HoroEngine::Input ALIAS HoroInput)
target_link_libraries(HoroInput PUBLIC HoroEngine::FoundationCore HoroEngine::InputPresentation)
add_library(HoroAndroidInputIntegration STATIC "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/android/AndroidInput.cpp")
target_link_libraries(HoroAndroidInputIntegration PUBLIC HoroInput)
foreach(target HoroFoundationCore HoroInput HoroAndroidInputIntegration)
    target_compile_features(${target} PUBLIC cxx_std_20)
endforeach()
if(HORO_ANDROID_QUALIFICATION_RENDERER STREQUAL "vulkan-android")
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/HoroAndroidRendererCore.cmake")
    horo_add_android_renderer_core()
    set(HORO_BUILD_RENDER_VULKAN_ANDROID ON)
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/HoroAndroidPresentationTargets.cmake")
    horo_add_android_presentation_targets()
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/apps/android-package-qualification"
        "${CMAKE_CURRENT_BINARY_DIR}/android-qualification-composition")
elseif(HORO_ANDROID_QUALIFICATION_OPENXR_DISCOVERY)
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/HoroAndroidRendererCore.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/HoroMinizDependency.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/HoroOpenXRDependency.cmake")
    include(GNUInstallDirs)
    if(HORO_ANDROID_QUALIFICATION_OPENXR_SESSION)
        horo_add_android_renderer_core()
        if(HORO_ANDROID_QUALIFICATION_OPENXR_INPUT)
            include("${CMAKE_CURRENT_SOURCE_DIR}/src/cmake/InputActionSources.cmake")
            target_sources(HoroInput PRIVATE ${HORO_INPUT_ACTION_SOURCES})
            target_link_libraries(HoroInput PRIVATE nlohmann_json::nlohmann_json)
        endif()
    else()
        horo_add_android_foundation_core()
        include("${CMAKE_CURRENT_SOURCE_DIR}/src/platform/PlatformErrorTargets.cmake")
    endif()
    horo_add_miniz_dependency()
    horo_add_openxr_headers_dependency()
    include("${CMAKE_CURRENT_SOURCE_DIR}/src/platform/DynamicLibraryTargets.cmake")
    if(HORO_ANDROID_QUALIFICATION_OPENXR_SESSION)
        target_link_libraries(HoroPlatform PUBLIC HoroEngine::PlatformDynamicLibrary)
        include("${CMAKE_CURRENT_SOURCE_DIR}/src/cmake/XRRuntimeTargets.cmake")
        include("${CMAKE_CURRENT_SOURCE_DIR}/src/runtime/xr/input/Targets.cmake")
        include("${CMAKE_CURRENT_SOURCE_DIR}/src/runtime/xr/openxr/Targets.cmake")
        if(HORO_ANDROID_QUALIFICATION_OPENXR_RENDERER_SESSION)
            include("${CMAKE_CURRENT_SOURCE_DIR}/src/runtime/renderer/BackendContractTargets.cmake")
            include("${CMAKE_CURRENT_SOURCE_DIR}/src/runtime/renderer/modules/vulkan/Targets.cmake")
            list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_LIST_DIR}")
            include(HoroRenderBuildProfile)
            horo_add_harfbuzz_dependency()
            add_subdirectory(src android-qualification-projection-renderer)
        endif()
        include("${CMAKE_CURRENT_SOURCE_DIR}/src/runtime/xr/openxr/vulkan/Enable2Targets.cmake")
    endif()
endif()
add_library(HoroAndroidPackageQualification SHARED
    "${CMAKE_CURRENT_SOURCE_DIR}/apps/android-package-qualification/NativeEntry.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/android/AndroidGameActivityInput.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/android/AndroidGameActivityJni.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/android/AndroidGameActivityEvents.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/android/AndroidGameActivitySensors.cpp")
target_compile_features(HoroAndroidPackageQualification PRIVATE cxx_std_20)
target_include_directories(HoroAndroidPackageQualification PRIVATE "${_horo_activity}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/android")
target_link_libraries(HoroAndroidPackageQualification PRIVATE HoroAndroidInputIntegration
    "-Wl,--whole-archive" "${_horo_activity_library}" "-Wl,--no-whole-archive" android log)
if(HORO_ANDROID_QUALIFICATION_OPENXR_DISCOVERY)
    set(_horo_openxr_lock "${CMAKE_CURRENT_SOURCE_DIR}/android/openxr-loader-lock.json")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_horo_openxr_lock}")
    file(READ "${_horo_openxr_lock}" _horo_openxr_json)
    string(JSON _horo_openxr_digest GET "${_horo_openxr_json}" abiSha256 "${ANDROID_ABI}")
    string(LENGTH "${_horo_openxr_digest}" _horo_openxr_digest_size)
    if(NOT _horo_openxr_digest_size EQUAL 64 OR _horo_openxr_digest MATCHES "[^0-9a-f]")
        message(FATAL_ERROR "Android OpenXR loader requires one canonical SHA-256 pin for ${ANDROID_ABI}")
    endif()
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/openxr-qualification/OpenXRLoaderPin.h" CONTENT
        "#pragma once\n#include <string_view>\nnamespace Horo::AndroidQualification {\ninline constexpr std::string_view OpenXRLoaderPin = \"sha256:${_horo_openxr_digest}\";\ninline constexpr char OpenXRLoaderAbi[] = \"${ANDROID_ABI}\";\n}\n")
    target_sources(HoroAndroidPackageQualification PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/apps/android-package-qualification/OpenXRDiagnosticHost.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/android/AndroidApkOpenXRLoader.cpp")
    target_include_directories(HoroAndroidPackageQualification PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/runtime/xr/openxr/host"
        "${CMAKE_CURRENT_BINARY_DIR}/openxr-qualification")
    target_compile_definitions(HoroAndroidPackageQualification PRIVATE HORO_ANDROID_QUALIFICATION_OPENXR_DISCOVERY=1)
    target_link_libraries(HoroAndroidPackageQualification PRIVATE
        HoroEngine::PlatformDynamicLibrary HoroEngine::PlatformErrors HoroOpenXRHeaders miniz dl)
    if(HORO_ANDROID_QUALIFICATION_OPENXR_SESSION)
        target_sources(HoroAndroidPackageQualification PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/apps/android-package-qualification/OpenXRSessionProbe.cpp")
        target_compile_definitions(HoroAndroidPackageQualification PRIVATE HORO_ANDROID_QUALIFICATION_OPENXR_SESSION=1)
        target_link_libraries(HoroAndroidPackageQualification PRIVATE HoroXROpenXRVulkanEnable2 HoroEngine::XROpenXR vulkan)
        if(HORO_ANDROID_QUALIFICATION_OPENXR_RENDERER_SESSION)
            target_sources(HoroAndroidPackageQualification PRIVATE
                "${CMAKE_CURRENT_SOURCE_DIR}/apps/android-package-qualification/OpenXRRendererSessionProbe.cpp")
            target_compile_definitions(HoroAndroidPackageQualification PRIVATE HORO_ANDROID_QUALIFICATION_OPENXR_RENDERER_SESSION=1)
            target_link_libraries(HoroAndroidPackageQualification PRIVATE HoroXROpenXRRendererVulkanBinding HoroEngine::RenderVulkan)
            target_link_libraries(HoroAndroidPackageQualification PRIVATE HoroXROpenXRVulkan HoroXROpenXRVulkanHostInterface
                HoroEngine::RenderFrontend)
            if(HORO_ANDROID_QUALIFICATION_OPENXR_INPUT)
                target_sources(HoroAndroidPackageQualification PRIVATE
                    "${CMAKE_CURRENT_SOURCE_DIR}/apps/android-package-qualification/OpenXRQualificationInput.cpp")
                target_compile_definitions(HoroAndroidPackageQualification PRIVATE HORO_ANDROID_QUALIFICATION_OPENXR_INPUT=1)
                target_link_libraries(HoroAndroidPackageQualification PRIVATE HoroEngine::XRInputBindings HoroXRRuntimeHostInterface)
                if(HORO_ANDROID_QUALIFICATION_OPENXR_FRAME)
                    target_sources(HoroAndroidPackageQualification PRIVATE
                        "${CMAKE_CURRENT_SOURCE_DIR}/apps/android-package-qualification/OpenXRQualificationFrame.cpp"
                        "${CMAKE_CURRENT_SOURCE_DIR}/apps/android-package-qualification/OpenXRQualificationFrameClear.cpp"
                        "${CMAKE_CURRENT_SOURCE_DIR}/apps/android-package-qualification/OpenXRQualificationFrameInput.cpp")
                    target_compile_definitions(HoroAndroidPackageQualification PRIVATE HORO_ANDROID_QUALIFICATION_OPENXR_FRAME=1)
                    target_link_libraries(HoroAndroidPackageQualification PRIVATE HoroRenderGraphTemplateInterface HoroEngine::RuntimeFrame)
                endif()
            endif()
        endif()
    else()
        target_sources(HoroAndroidPackageQualification PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/src/runtime/xr/openxr/OpenXRAndroidDiscovery.cpp")
    endif()
endif()
if(HORO_ANDROID_QUALIFICATION_RENDERER STREQUAL "vulkan-android")
    target_sources(HoroAndroidPackageQualification PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/apps/android-package-qualification/QualificationHost.cpp")
    target_compile_definitions(HoroAndroidPackageQualification PRIVATE HORO_ANDROID_QUALIFICATION_VULKAN=1)
    target_link_libraries(HoroAndroidPackageQualification PRIVATE HoroPlatformAndroidWindow
        HoroRenderVulkanAndroidHostInterface HoroRenderVulkanAndroid HoroRenderBackendRegistry
        HoroAndroidPresentationAdmissionInternal)
endif()
# Header ownership is staged once, after the entire selected target graph exists.
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/HoroPublicHeaderOwnership.cmake")
# Every source-built object in the packaged library needs deterministic source/debug paths.
horo_collect_linked_targets(qualification_dependencies HoroAndroidPackageQualification)
foreach(target IN LISTS qualification_dependencies)
    get_target_property(imported ${target} IMPORTED)
    get_target_property(kind ${target} TYPE)
    if(imported OR NOT kind MATCHES "^(STATIC|SHARED|OBJECT)_LIBRARY$")
        continue()
    endif()
    set_target_properties(${target} PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_compile_options(${target} PRIVATE
        "-ffile-prefix-map=${CMAKE_CURRENT_SOURCE_DIR}=horo-source"
        "-ffile-prefix-map=${CMAKE_CURRENT_BINARY_DIR}=horo-build"
        "-fdebug-prefix-map=$ENV{HORO_GAME_ACTIVITY_ROOT}=game-activity"
        "-fdebug-prefix-map=$ENV{ANDROID_NDK_ROOT}=android-ndk"
        "-fdebug-compilation-dir=horo-build")
endforeach()
target_link_options(HoroAndroidPackageQualification PRIVATE
    "-Wl,--build-id=sha1" "-Wl,-z,max-page-size=16384" "-Wl,--no-undefined"
    "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/apps/android-package-qualification/exports.map")
set_property(TARGET HoroAndroidPackageQualification APPEND PROPERTY LINK_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/apps/android-package-qualification/exports.map")
set_target_properties(HoroAndroidPackageQualification PROPERTIES OUTPUT_NAME horo-package-qualification)
