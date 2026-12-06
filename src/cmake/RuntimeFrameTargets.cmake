# Shared scheduler and lifecycle owners used by desktop and the Android qualification host.
set(_horo_runtime_frame_root "${CMAKE_CURRENT_LIST_DIR}/..")
# Non-installed, owner-scoped presentation baseline qualification; no repository-wide includes.
add_library(HoroRuntimeFrameInternal INTERFACE)
target_include_directories(HoroRuntimeFrameInternal INTERFACE
        $<BUILD_INTERFACE:${_horo_runtime_frame_root}/runtime/frame/internal>)
target_link_libraries(HoroRuntimeFrameInternal INTERFACE HoroEngine::Foundation)

add_library(HoroRuntimeFrame STATIC
        "${_horo_runtime_frame_root}/runtime/frame/FrameScheduler.cpp"
        "${_horo_runtime_frame_root}/runtime/frame/FrameSchedulerDispatch.cpp"
        "${_horo_runtime_frame_root}/runtime/frame/RuntimeDispatchEvidence.cpp"
        "${_horo_runtime_frame_root}/runtime/frame/RuntimeSimulationLeases.cpp"
        "${_horo_runtime_frame_root}/runtime/frame/RuntimeSimulationControl.cpp"
        "${_horo_runtime_frame_root}/runtime/frame/RuntimeSimulationCutoff.cpp"
        "${_horo_runtime_frame_root}/runtime/frame/RuntimeSimulationAccumulator.cpp"
        "${_horo_runtime_frame_root}/runtime/lifecycle/RuntimeLifecycle.cpp"
        "${_horo_runtime_frame_root}/runtime/lifecycle/RuntimeHost.cpp"
        "${_horo_runtime_frame_root}/runtime/lifecycle/RuntimeErrors.cpp"
)
add_library(HoroEngine::RuntimeFrame ALIAS HoroRuntimeFrame)
target_compile_features(HoroRuntimeFrame PUBLIC cxx_std_20)
target_link_libraries(HoroRuntimeFrame PUBLIC HoroEngine::Foundation)
target_include_directories(HoroRuntimeFrame PRIVATE
        $<TARGET_PROPERTY:HoroRationalDurationInternal,INTERFACE_INCLUDE_DIRECTORIES>)
add_dependencies(HoroRuntimeFrame HoroRationalDurationInternal)
unset(_horo_runtime_frame_root)
