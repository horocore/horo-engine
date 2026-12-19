# Run separately for each native adapter. See vfx-gpu-simulation-qualification.md.
cmake_minimum_required(VERSION 3.25)
if(NOT IS_ABSOLUTE "${SMOKE}" OR NOT EXISTS "${SMOKE}" OR IS_DIRECTORY "${SMOKE}")
    message(FATAL_ERROR "SMOKE must be the absolute path to the native Vulkan or Metal smoke executable")
endif()

# Keep previous adapter runs intact, including partial evidence from an unavailable device.
string(RANDOM LENGTH 12 suffix)
set(report "${CMAKE_CURRENT_BINARY_DIR}/vfx-gpu-${suffix}")
file(MAKE_DIRECTORY "${report}")
file(SHA256 "${SMOKE}" digest)
cmake_host_system_information(RESULT system QUERY OS_NAME OS_RELEASE OS_VERSION OS_PLATFORM)
function(record_build)
    set(root "${CMAKE_CURRENT_LIST_DIR}/../..")
    execute_process(COMMAND git rev-parse --verify HEAD WORKING_DIRECTORY "${root}"
                    RESULT_VARIABLE result OUTPUT_VARIABLE revision OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(NOT result STREQUAL "0")
        set(revision unknown)
    else()
        execute_process(COMMAND git diff --quiet HEAD -- WORKING_DIRECTORY "${root}" RESULT_VARIABLE changes)
        if(NOT changes STREQUAL "0")
            string(APPEND revision "-modified")
        endif()
    endif()
    file(WRITE "${report}/host.txt" "system=${system}\nexecutableSHA256=${digest}\n"
         "sourceRevision=${revision}\nconfiguration=${CONFIGURATION}\nbackend=${BACKEND}\n")
endfunction()

record_build()
message(STATUS "Native GPU evidence: ${report}")

function(run_case name timeout)
    execute_process(COMMAND "${SMOKE}" "[vfx-${name}]" --reporter console --reporter "JUnit::out=${name}.xml"
                    WORKING_DIRECTORY "${report}" TIMEOUT "${timeout}"
                    RESULT_VARIABLE result OUTPUT_VARIABLE log ERROR_VARIABLE errors)
    file(WRITE "${report}/${name}.log" "${log}\n${errors}")
    message(STATUS "${log}\n${errors}")
    set(junit "")
    if(EXISTS "${report}/${name}.xml")
        file(READ "${report}/${name}.xml" junit LIMIT 4096)
    endif()
    if("${log}\n${errors}" MATCHES "Validation Error|VUID-")
        message(SEND_ERROR "${name}: Vulkan validation failed")
    elseif(result STREQUAL "4" OR junit MATCHES [=[skipped="[1-9]]=])
        message(SEND_ERROR "${name}: native evidence unavailable (skipped)")
    elseif(NOT result STREQUAL "0" OR NOT junit MATCHES "<testcase ")
        message(SEND_ERROR "${name}: native test failed or no JUnit report was produced (result ${result})")
    elseif(log MATCHES "physicalGpu=no" OR (BACKEND STREQUAL "Vulkan" AND NOT log MATCHES "physicalGpu=yes"))
        message(SEND_ERROR "${name}: no integrated or discrete Vulkan GPU confirmed")
    elseif(name STREQUAL "budget" AND NOT log MATCHES "VFX budgetPolicy=1 .*particles=65536 .*samples=64 .*p95Ms=")
        message(SEND_ERROR "Missing native timing record for the high-count workload")
    endif()
endfunction()

run_case(parity 90)
run_case(budget 120)

# Preserve both cases even after SEND_ERROR, including logs from a skipped or timed-out run.
get_filename_component(directory "${report}" NAME)
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar cf "${report}.zip" --format=zip "${directory}"
                COMMAND_ERROR_IS_FATAL ANY)
message(STATUS "VFX GPU report archive: ${report}.zip")
