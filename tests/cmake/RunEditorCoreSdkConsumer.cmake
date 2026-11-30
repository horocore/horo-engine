cmake_minimum_required(VERSION 3.25)

# Each run uses a fresh fixture owned by the existing build directory.
file(REAL_PATH "${HORO_TEST_ENGINE_BUILD}" engine_build)
if(NOT EXISTS "${engine_build}/CMakeCache.txt" OR NOT IS_DIRECTORY "${HORO_TEST_FIXTURE}")
    message(FATAL_ERROR "Editor Core SDK test requires an engine build and the external consumer fixture")
endif()
string(RANDOM LENGTH 12 ALPHABET 0123456789abcdef run_id)
set(work "${engine_build}/editor-core-sdk-consumer-${run_id}")
if(EXISTS "${work}")
    message(FATAL_ERROR "Editor Core SDK fixture already exists: ${work}")
endif()
file(MAKE_DIRECTORY "${work}")
file(REAL_PATH "${work}" resolved_work)
if(NOT resolved_work STREQUAL work)
    message(FATAL_ERROR "Editor Core SDK fixture resolves outside its expected path: ${work}")
endif()

set(configuration)
if(HORO_TEST_CONFIG)
    list(APPEND configuration --config "${HORO_TEST_CONFIG}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${engine_build}" --target HoroEditorCore ${configuration}
    COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CMAKE_COMMAND}" --install "${engine_build}" --component HoroEditorCoreSdk
    --prefix "${work}/stage" ${configuration} COMMAND_ERROR_IS_FATAL ANY)
file(RENAME "${work}/stage" "${work}/relocated-sdk")
file(COPY "${HORO_TEST_FIXTURE}/" DESTINATION "${work}/consumer")

file(REAL_PATH "${HORO_TEST_FIXTURE}/../../.." engine_source)
file(GLOB_RECURSE configs "${work}/relocated-sdk/*.cmake")
foreach(config IN LISTS configs)
    file(READ "${config}" contents)
    foreach(forbidden "${engine_build}" "${engine_source}")
        string(FIND "${contents}" "${forbidden}" source_path)
        if(NOT source_path EQUAL -1)
            message(FATAL_ERROR "Editor Core SDK file embeds an engine checkout path: ${config}")
        endif()
    endforeach()
endforeach()

set(generator_arguments)
if(HORO_TEST_GENERATOR_PLATFORM)
    list(APPEND generator_arguments -A "${HORO_TEST_GENERATOR_PLATFORM}")
endif()
if(HORO_TEST_GENERATOR_TOOLSET)
    list(APPEND generator_arguments -T "${HORO_TEST_GENERATOR_TOOLSET}")
endif()
set(configure_consumer "${CMAKE_COMMAND}" -S "${work}/consumer"
    -G "${HORO_TEST_GENERATOR}" ${generator_arguments}
    "-DCMAKE_MAKE_PROGRAM=${HORO_TEST_MAKE_PROGRAM}"
    "-DCMAKE_CXX_COMPILER=${HORO_TEST_COMPILER}"
    "-DCMAKE_OSX_SYSROOT=${HORO_TEST_OSX_SYSROOT}"
    "-DCMAKE_OSX_DEPLOYMENT_TARGET=${HORO_TEST_OSX_DEPLOYMENT_TARGET}"
    "-DCMAKE_OSX_ARCHITECTURES=${HORO_TEST_OSX_ARCHITECTURES}"
    "-DHORO_TEST_SDK_PREFIX=${work}/relocated-sdk"
    "-DHORO_TEST_SDK_VERSION=${HORO_TEST_SDK_VERSION}")
execute_process(COMMAND ${configure_consumer} -B "${work}/build"
    "-DCMAKE_BUILD_TYPE=${HORO_TEST_CONFIG}" "-DCMAKE_CONFIGURATION_TYPES=${HORO_TEST_CONFIG}"
    COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${work}/build" ${configuration} COMMAND_ERROR_IS_FATAL ANY)
set(test_configuration)
if(HORO_TEST_CONFIG)
    list(APPEND test_configuration -C "${HORO_TEST_CONFIG}")
endif()
execute_process(COMMAND "${CMAKE_CTEST_COMMAND}" --test-dir "${work}/build" ${test_configuration}
    --no-tests=error --output-on-failure COMMAND_ERROR_IS_FATAL ANY)

set(other_config Release)
string(TOUPPER "${HORO_TEST_CONFIG}" installed_config)
if(installed_config STREQUAL "RELEASE")
    set(other_config Debug)
endif()
execute_process(COMMAND ${configure_consumer} -B "${work}/incompatible-build"
    "-DCMAKE_BUILD_TYPE=${other_config}" "-DCMAKE_CONFIGURATION_TYPES=${other_config}"
    RESULT_VARIABLE incompatible_result OUTPUT_VARIABLE incompatible_output ERROR_VARIABLE incompatible_error)
if(incompatible_result EQUAL 0 OR NOT incompatible_error MATCHES "This Horo Editor Core package provides")
    message(FATAL_ERROR "Editor Core SDK did not reject the incompatible configuration:\n${incompatible_output}\n${incompatible_error}")
endif()

file(REMOVE_RECURSE "${resolved_work}")
