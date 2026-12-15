cmake_minimum_required(VERSION 3.25)
string(RANDOM LENGTH 12 suffix)
set(root "${CMAKE_CURRENT_BINARY_DIR}/sequence-replay-${suffix}")
file(MAKE_DIRECTORY "${root}/project" "${root}/package")
execute_process(COMMAND "${AUTHOR}" "${root}/package/assets.horo" WORKING_DIRECTORY "${root}/project"
                OUTPUT_VARIABLE preview COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${PLAYER}" WORKING_DIRECTORY "${root}/package"
                OUTPUT_VARIABLE playback COMMAND_ERROR_IS_FATAL ANY)
if(preview STREQUAL "" OR NOT preview STREQUAL playback)
    message(FATAL_ERROR "Preview and mounted scene diverged in ${root}")
endif()
message(STATUS "Matched preview and runtime playback in ${root}")
