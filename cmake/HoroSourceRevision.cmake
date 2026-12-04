include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/HoroHeaderPreparation.cmake")

function(horo_read_source_revision output source_root)
    set(revision unknown)
    # A regular checkout has a directory, and a linked checkout has a gitfile.
    # An exported source tree may live inside an unrelated checkout.
    if(EXISTS "${source_root}/.git")
        execute_process(
            COMMAND git rev-parse --short=12 HEAD
            WORKING_DIRECTORY "${source_root}"
            RESULT_VARIABLE result
            OUTPUT_VARIABLE candidate
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET)
        if(result STREQUAL "0" AND candidate MATCHES "^[0-9a-f]+$")
            set(revision "${candidate}")
        endif()
    endif()
    set(${output} "${revision}" PARENT_SCOPE)
endfunction()

function(horo_write_source_revision_header output)
    file(CONFIGURE OUTPUT "${output}"
        CONTENT "#pragma once\n#define HORO_SOURCE_REVISION \"@HORO_SOURCE_REVISION@\"\n" @ONLY)
endfunction()

function(horo_configure_source_revision)
    set(header "${HORO_GENERATED_DIR}/GeneratedSourceRevision.h")
    horo_register_preparable_compile_product("${header}" git-revision)
    set(stamp "${HORO_GENERATED_DIR}/SourceRevision.stamp")
    set(depfile "${HORO_GENERATED_DIR}/SourceRevision.d")
    set(sdk "${HORO_EXTENSION_SDK_PACKAGE_DIR}/share/horo/extension-sdk")
    set(dependency_script "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../scripts/source_revision_dependencies.py")
    set(refresh_script "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/RefreshSourceRevision.cmake")
    horo_write_source_revision_header("${header}")
    set(arguments)
    foreach(variable IN ITEMS HORO_ENGINE_VERSION HORO_EXTENSION_SDK_VERSION
            HORO_EXTENSION_ABI_MAJOR_VERSION HORO_EXTENSION_ABI_PUBLISHED_MINOR
            HORO_EXTENSION_ABI_MIN_HOST_MINOR HORO_EXTENSION_ABI_MAX_HOST_MAJOR_EXCLUSIVE)
        list(APPEND arguments "-D${variable}=${${variable}}")
    endforeach()
    # Discover HEAD's active ref at build time, including worktrees and packed refs.
    # Keep compiler and SDK outputs content-stable when the revision has not changed.
    add_custom_command(OUTPUT "${stamp}"
        COMMAND "${Python3_EXECUTABLE}" "${dependency_script}" "${PROJECT_SOURCE_DIR}" "${stamp}" "${depfile}" "${CMAKE_COMMAND}"
            "-DHORO_SOURCE_ROOT=${PROJECT_SOURCE_DIR}"
            "-DHORO_SOURCE_REVISION_HEADER=${header}"
            "-DHORO_EXTENSION_SDK_PACKAGE_DIR=${HORO_EXTENSION_SDK_PACKAGE_DIR}"
            ${arguments}
            -P "${refresh_script}"
        BYPRODUCTS "${header}" "${sdk}/CompatibilityMatrix.json" "${sdk}/MigrationGuide.md"
        DEPENDS "${dependency_script}" "${refresh_script}" "${CMAKE_CURRENT_FUNCTION_LIST_FILE}"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/HoroExtensionSdk.cmake"
            "${PROJECT_SOURCE_DIR}/sdk/CompatibilityMatrix.json.in" "${PROJECT_SOURCE_DIR}/sdk/MigrationGuide.md.in"
        DEPFILE "${depfile}"
        COMMENT "Refreshing application and Extension SDK source revision"
        VERBATIM)
    add_custom_target(HoroSourceRevision DEPENDS "${stamp}")
endfunction()
