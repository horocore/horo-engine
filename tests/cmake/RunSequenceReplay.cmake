cmake_minimum_required(VERSION 3.25)
string(RANDOM LENGTH 12 suffix)
set(root "${CMAKE_CURRENT_BINARY_DIR}/sequence-replay-${suffix}")
file(MAKE_DIRECTORY "${root}/project" "${root}/package")
execute_process(COMMAND "${AUTHOR}" "${root}/package/assets.horo" WORKING_DIRECTORY "${root}/project"
                OUTPUT_VARIABLE preview COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${PLAYER}" WORKING_DIRECTORY "${root}/package"
                OUTPUT_VARIABLE playback COMMAND_ERROR_IS_FATAL ANY)
# Retain both bounded sample streams in JUnit even with the default 1 KiB passing-test limit.
message(STATUS "CTEST_FULL_OUTPUT")
message(STATUS "Sequence replay on ${CMAKE_HOST_SYSTEM_NAME} (headless-null), parent frame / child frame / translation X / intensity / camera X")
message(STATUS "Author preview\n${preview}")
message(STATUS "Mounted playback\n${playback}")
string(REGEX MATCHALL "[^\r\n]+" samples "${preview}")
list(LENGTH samples sample_count)
# Twenty-one frames in each direction and five discontinuous seeks.
if(NOT sample_count EQUAL 47)
    message(FATAL_ERROR "Expected 47 preview samples, received ${sample_count} in ${root}")
endif()
if(NOT preview STREQUAL playback)
    message(FATAL_ERROR "Preview and mounted scene diverged in ${root}")
endif()
message(STATUS "Matched preview and runtime playback in ${root}")
