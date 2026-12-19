# Opt-in only. Native device measurements must not run as part of a normal build.
function(horo_add_vfx_gpu_qualification backend smoke)
    add_custom_target(Horo${backend}VfxGpuQualification
        COMMAND "${CMAKE_COMMAND}" "-DSMOKE=$<TARGET_FILE:${smoke}>" "-DCONFIGURATION=$<CONFIG>"
                "-DBACKEND=${backend}" -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/RunVfxGpuQualification.cmake"
        DEPENDS ${smoke}
        WORKING_DIRECTORY "${PROJECT_BINARY_DIR}"
        USES_TERMINAL VERBATIM)
endfunction()
