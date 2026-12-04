# Compile the real portable renderer core for the explicitly selected Android development profile.
# The portable renderer targets are shared with the desktop and isolated builds.
include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/HoroCoreSourceSets.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/HoroRendererCoreDependencies.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/HoroJsonDependency.cmake")

function(horo_add_android_foundation_core)
    horo_populate_json()
    set(source_root "${PROJECT_SOURCE_DIR}/src")

    set(core_sources ${HORO_FOUNDATION_CORE_SOURCES})
    # The package qualification already compiles the UTF-8 collector helper.
    list(REMOVE_ITEM core_sources "foundation/text/Utf8.cpp")
    list(TRANSFORM core_sources PREPEND "${source_root}/")
    target_sources(HoroFoundationCore PRIVATE ${core_sources})
    target_compile_definitions(HoroFoundationCore PUBLIC HORO_ENABLE_TELEMETRY=0)

    set(host_sources ${HORO_FOUNDATION_HOST_SOURCES})
    list(TRANSFORM host_sources PREPEND "${source_root}/")
    add_library(HoroFoundation STATIC ${host_sources})
    add_library(HoroEngine::Foundation ALIAS HoroFoundation)
    target_link_libraries(HoroFoundation PUBLIC HoroEngine::FoundationCore)
    foreach(target IN ITEMS HoroFoundationCore HoroFoundation)
        target_include_directories(${target} PRIVATE
            "$<TARGET_PROPERTY:nlohmann_json::nlohmann_json,INTERFACE_INCLUDE_DIRECTORIES>")
    endforeach()
endfunction()

function(horo_add_android_renderer_core)
    horo_add_android_foundation_core()
    horo_populate_renderer_vulkan_headers()
    set(source_root "${PROJECT_SOURCE_DIR}/src")

    include("${source_root}/cmake/FoundationJsonTargets.cmake")
    include("${source_root}/runtime/accessibility/VisualTargets.cmake")
    include("${source_root}/runtime/vfx/simulation/Targets.cmake")
    include("${source_root}/runtime/renderer/api/Targets.cmake")

    # Only this existing owner's lifecycle contract is used by the qualification host.
    include("${source_root}/platform/PlatformErrorTargets.cmake")
    add_library(HoroPlatform STATIC
        "${source_root}/platform/android/AndroidLifecycle.cpp"
        "${source_root}/platform/android/AndroidLifecycleAdapter.cpp")
    add_library(HoroEngine::Platform ALIAS HoroPlatform)
    target_link_libraries(HoroPlatform PUBLIC HoroEngine::Foundation PRIVATE HoroEngine::PlatformErrors)

    target_compile_features(HoroPlatform PUBLIC cxx_std_20)
endfunction()
