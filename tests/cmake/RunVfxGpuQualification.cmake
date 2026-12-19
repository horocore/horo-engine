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
file(WRITE "${report}/host.txt" "system=${system}\nexecutableSHA256=${digest}\n")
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
    elseif(name STREQUAL "budget" AND NOT log MATCHES "VFX budgetPolicy=1 .*particles=65536 .*samples=64 .*p95Ms=")
        message(SEND_ERROR "Missing native timing record for the high-count workload")
    endif()
endfunction()

run_case(parity 90)
run_case(budget 120)
