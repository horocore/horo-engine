cmake_minimum_required(VERSION 3.28)
find_package(Git REQUIRED)

# Isolate Git's checkout policy from the developer's configuration.
set(ENV{GIT_CONFIG_COUNT} 1)
set(ENV{GIT_CONFIG_KEY_0} core.autocrlf)
set(ENV{GIT_CONFIG_VALUE_0} "${AUTOCRLF}")
set(root "${CMAKE_CURRENT_BINARY_DIR}/zep-test-${ENDING}-${AUTOCRLF}")
set(source "${root}/source with space ü")
set(patch_path "${root}/cmake/patches/zep/horo-viewport.patch")
file(MAKE_DIRECTORY "${source}" "${root}/cmake/patches/zep")
file(COPY "${CMAKE_CURRENT_LIST_DIR}/../../cmake/ApplyZepViewportPatch.cmake" DESTINATION "${root}/cmake")
execute_process(COMMAND "${GIT_EXECUTABLE}" init -q "${source}" COMMAND_ERROR_IS_FATAL ANY)

set(original "\nint viewport = 0;\n// tail\n")
if(AUTOCRLF)
    string(REPLACE "\n" "\r\n" original "${original}")
endif()
file(WRITE "${source}/viewport.cpp" "${original}")
set(patch [=[--- a/viewport.cpp
+++ b/viewport.cpp
@@ -1,3 +1,4 @@

 int viewport = 0;
+// bridge @literal@ ${literal} \n
 // tail]=])
file(CONFIGURE OUTPUT "${patch_path}" CONTENT "@patch@" @ONLY NEWLINE_STYLE ${ENDING})
file(SHA256 "${patch_path}" original_hash)
set(apply "${CMAKE_COMMAND}" "-Dzep_SOURCE_DIR=${source}" -P "${root}/cmake/ApplyZepViewportPatch.cmake")
foreach(attempt RANGE 1 2)
    execute_process(COMMAND ${apply} WORKING_DIRECTORY "${root}" COMMAND_ERROR_IS_FATAL ANY)
endforeach()
file(SHA256 "${patch_path}" after_hash)
file(SHA256 "${root}/generated/zep/horo-viewport.patch" generated_hash)
string(SHA256 expected_hash "${patch}\n")
file(READ "${source}/viewport.cpp" patched)
string(FIND "${patched}" [=[// bridge @literal@ ${literal} \n]=] bridge)
if(NOT original_hash STREQUAL after_hash OR NOT expected_hash STREQUAL generated_hash OR bridge EQUAL -1)
    message(FATAL_ERROR "Zep patch changed checkout bytes, generated noncanonical content or lost literals")
endif()

file(WRITE "${source}/viewport.cpp" "incompatible source\n")
execute_process(COMMAND ${apply} WORKING_DIRECTORY "${root}" RESULT_VARIABLE status ERROR_VARIABLE diagnostic)
file(READ "${source}/viewport.cpp" rejected)
if(status EQUAL 0 OR NOT diagnostic MATCHES "viewport.cpp" OR NOT rejected STREQUAL "incompatible source\n")
    message(FATAL_ERROR "Expected a diagnostic naming the incompatible source and no changes to it")
endif()
