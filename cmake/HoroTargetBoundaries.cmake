include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/HoroHeaderPaths.cmake")

if(NOT CMAKE_SCRIPT_MODE_FILE)
    include(GNUInstallDirs)
    set(HORO_TARGET_INCLUDE_ROOT "${CMAKE_BINARY_DIR}/target-includes" CACHE INTERNAL
        "Per-target build-tree include views")
    # App and test subdirectories can stage headers after the Source ownership inventory.
    cmake_language(DEFER DIRECTORY "${PROJECT_SOURCE_DIR}" CALL _horo_write_build_header_provenance)
endif()

# Record the declared producer by full output path. Two different declarations
# for one path cannot provide exact compiler evidence.
function(horo_record_build_header_provenance source_header output_header operation)
    set(output_path "${output_header}")
    cmake_path(ABSOLUTE_PATH output_path BASE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" NORMALIZE)
    cmake_path(IS_PREFIX CMAKE_BINARY_DIR "${output_path}" NORMALIZE in_build)
    if(NOT in_build)
        return()
    endif()
    file(RELATIVE_PATH output "${CMAKE_BINARY_DIR}" "${output_path}")
    if(output MATCHES "[\t\r\n;]")
        return()
    endif()

    set(row "")
    cmake_path(IS_PREFIX PROJECT_SOURCE_DIR "${source_header}" NORMALIZE in_project)
    if(in_project)
        set(source_path "${source_header}")
        cmake_path(NORMAL_PATH source_path)
        file(RELATIVE_PATH source "${PROJECT_SOURCE_DIR}" "${source_path}")
        if(NOT source MATCHES "[\t\r\n;]")
            set(row "${output}\t${source}\t${operation}")
        endif()
    endif()

    set(output_key "${output}")
    if(CMAKE_HOST_WIN32)
        string(TOLOWER "${output_key}" output_key)
    endif()
    set(key "HORO_BUILD_HEADER_PROVENANCE_${output_key}")
    get_property(registered GLOBAL PROPERTY "${key}" SET)
    if(registered)
        get_property(previous GLOBAL PROPERTY "${key}")
        if(NOT previous STREQUAL row)
            set_property(GLOBAL PROPERTY "${key}" "")
        endif()
    else()
        set_property(GLOBAL PROPERTY "${key}" "${row}")
        set_property(GLOBAL APPEND PROPERTY HORO_BUILD_HEADER_PROVENANCE_KEYS "${key}")
    endif()
endfunction()

function(_horo_write_build_header_provenance)
    # An exported source tree has no index, even inside another checkout.
    # Record only regular files in this checkout's index. Git is optional for
    # configuring and compiling an exported tree.
    if(EXISTS "${PROJECT_SOURCE_DIR}/.git")
        execute_process(
            COMMAND git --no-optional-locks -c core.quotePath=false ls-files --stage
            WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
            RESULT_VARIABLE result
            OUTPUT_VARIABLE entries
            ENCODING UTF-8
            ERROR_QUIET)
        if(result STREQUAL "0")
            string(REPLACE "\n" ";" entries "${entries}")
            foreach(entry IN LISTS entries)
                if(entry MATCHES "^100(644|755) [0-9a-f]+ 0\t([^\"\t\r]+)$")
                    set("tracked_${CMAKE_MATCH_2}" TRUE)
                endif()
            endforeach()
        endif()
    endif()

    file(REAL_PATH "${PROJECT_SOURCE_DIR}" real_source_root)
    file(REAL_PATH "${CMAKE_BINARY_DIR}" real_build_root)
    get_property(keys GLOBAL PROPERTY HORO_BUILD_HEADER_PROVENANCE_KEYS)
    set(rows)
    foreach(key IN LISTS keys)
        get_property(row GLOBAL PROPERTY "${key}")
        if(NOT row MATCHES "^([^\t]+)\t([^\t]+)\t(forward|copy)$")
            continue()
        endif()
        set(output "${CMAKE_MATCH_1}")
        set(source "${CMAKE_MATCH_2}")
        if(NOT DEFINED "tracked_${source}")
            continue()
        endif()
        set(source_path "${real_source_root}/${source}")
        set(output_path "${real_build_root}/${output}")
        file(REAL_PATH "${source_path}" real_source)
        file(REAL_PATH "${output_path}" real_output)
        if(real_source STREQUAL source_path AND real_output STREQUAL output_path
                AND EXISTS "${source_path}" AND EXISTS "${output_path}"
                AND NOT IS_DIRECTORY "${source_path}" AND NOT IS_DIRECTORY "${output_path}")
            list(APPEND rows "${row}")
        endif()
    endforeach()
    list(SORT rows)
    set(inventory "${HORO_TARGET_INCLUDE_ROOT}/header-provenance.tsv")
    if(rows)
        list(JOIN rows "\n" provenance)
        file(CONFIGURE OUTPUT "${inventory}" CONTENT "@provenance@" @ONLY NEWLINE_STYLE UNIX)
        return()
    endif()
    # file(CONFIGURE) appends a newline even for empty content.
    set(current_size 1)
    if(EXISTS "${inventory}")
        file(SIZE "${inventory}" current_size)
    endif()
    if(current_size GREATER 0)
        file(WRITE "${inventory}" "")
    endif()
endfunction()

# Stage an include name while leaving source-content dependencies to the compiler.
function(horo_forward_build_header source_header output_header)
    if(NOT IS_ABSOLUTE "${source_header}" OR NOT EXISTS "${source_header}")
        message(FATAL_ERROR "Build header source must be an existing absolute path: ${source_header}")
    endif()
    file(CONFIGURE OUTPUT "${output_header}"
        CONTENT "#pragma once\n#include \"@source_header@\"\n" @ONLY)
    horo_record_build_header_provenance("${source_header}" "${output_header}" forward)
    cmake_path(IS_PREFIX PROJECT_SOURCE_DIR "${source_header}" NORMALIZE in_project)
    if(in_project)
        file(RELATIVE_PATH relative_source "${PROJECT_SOURCE_DIR}" "${source_header}")
        set_property(GLOBAL APPEND PROPERTY HORO_FORWARDED_BUILD_HEADERS "${relative_source}")
    endif()
endfunction()

function(horo_write_forwarded_header_inventory)
    if(CMAKE_SCRIPT_MODE_FILE)
        return()
    endif()

    get_property(headers GLOBAL PROPERTY HORO_FORWARDED_BUILD_HEADERS)
    list(REMOVE_DUPLICATES headers)
    list(SORT headers)
    list(JOIN headers "\n" forwarded)
    file(CONFIGURE OUTPUT "${HORO_TARGET_INCLUDE_ROOT}/forwarded-headers.txt" CONTENT "@forwarded@\n" @ONLY)
endfunction()

function(horo_configure_target_header_boundary target)
    cmake_parse_arguments(ARG "" "" "PUBLIC_HEADERS" ${ARGN})
    if(ARG_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "Unknown arguments for ${target}: ${ARG_UNPARSED_ARGUMENTS}")
    endif()

    # Ownership is configuration-independent. Optional targets still own their
    # contracts when a headless or backend-limited profile omits the target.
    foreach(header IN LISTS ARG_PUBLIC_HEADERS)
        if(NOT header MATCHES "${HORO_REGISTERED_HEADER_REGEX}")
            message(FATAL_ERROR
                "Public header '${header}' for ${target} must be relative to include/ and use a supported header extension")
        endif()
        if(NOT CMAKE_SCRIPT_MODE_FILE AND NOT EXISTS "${PROJECT_SOURCE_DIR}/include/${header}")
            message(FATAL_ERROR "Registered public header does not exist: include/${header}")
        endif()

        string(MAKE_C_IDENTIFIER "${header}" header_key)
        get_property(existing_owner GLOBAL PROPERTY "HORO_PUBLIC_HEADER_OWNER_${header_key}")
        if(existing_owner)
            message(FATAL_ERROR
                "Public header '${header}' is owned by both ${existing_owner} and ${target}")
        endif()
        set_property(GLOBAL PROPERTY "HORO_PUBLIC_HEADER_OWNER_${header_key}" "${target}")
    endforeach()
    set_property(GLOBAL APPEND PROPERTY HORO_REGISTERED_PUBLIC_HEADERS ${ARG_PUBLIC_HEADERS})

    if(NOT TARGET "${target}")
        return()
    endif()

    get_target_property(target_type "${target}" TYPE)
    get_target_property(public_includes "${target}" INTERFACE_INCLUDE_DIRECTORIES)
    if(public_includes AND NOT public_includes STREQUAL "public_includes-NOTFOUND")
        list(REMOVE_ITEM public_includes
            "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src"
            "${PROJECT_SOURCE_DIR}/src/"
            "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/src>"
        )
        set_property(TARGET "${target}" PROPERTY INTERFACE_INCLUDE_DIRECTORIES "${public_includes}")
    endif()

    if(NOT target_type STREQUAL "INTERFACE_LIBRARY")
        get_target_property(private_includes "${target}" INCLUDE_DIRECTORIES)
        if(private_includes AND NOT private_includes STREQUAL "private_includes-NOTFOUND")
            list(REMOVE_ITEM private_includes
                "${PROJECT_SOURCE_DIR}/include"
                "${PROJECT_SOURCE_DIR}/src"
                "${PROJECT_SOURCE_DIR}/src/"
                "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/src>"
            )
            set_property(TARGET "${target}" PROPERTY INCLUDE_DIRECTORIES "${private_includes}")
        endif()
        # Implementation headers remain source-tree-private. They are never a
        # usage requirement and therefore cannot leak to target consumers.
        target_include_directories("${target}" PRIVATE "${PROJECT_SOURCE_DIR}/src")
    endif()

    set(stage_root "${HORO_TARGET_INCLUDE_ROOT}/${target}/public")
    # Remove only headers that belonged to this target in an earlier
    # configuration. Ownership can move between targets while an existing
    # build directory is reused; leaving the old staged file would let
    # include-order shadow the current owning target's header. Preserve current
    # staged files so a reconfigure does not force an unnecessary rebuild.
    file(GLOB_RECURSE staged_headers RELATIVE "${stage_root}" "${stage_root}/${HORO_HEADER_CANDIDATE_GLOB}")
    list(FILTER staged_headers INCLUDE REGEX "${HORO_HEADER_SUFFIX_REGEX}")
    foreach(staged_header IN LISTS staged_headers)
        list(FIND ARG_PUBLIC_HEADERS "${staged_header}" owned_header_index)
        if(owned_header_index EQUAL -1)
            file(REMOVE "${stage_root}/${staged_header}")
        endif()
    endforeach()

    foreach(header IN LISTS ARG_PUBLIC_HEADERS)
        horo_forward_build_header("${PROJECT_SOURCE_DIR}/include/${header}" "${stage_root}/${header}")
    endforeach()
    set(membership_file "${HORO_TARGET_INCLUDE_ROOT}/${target}/public-headers.txt")
    if(ARG_PUBLIC_HEADERS OR EXISTS "${membership_file}")
        set(headers ${ARG_PUBLIC_HEADERS})
        list(SORT headers)
        list(JOIN headers "\n" membership)
        file(CONFIGURE OUTPUT "${membership_file}" CONTENT "@membership@\n" @ONLY)
    endif()

    set(usage_includes "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
    if(ARG_PUBLIC_HEADERS)
        list(PREPEND usage_includes "$<BUILD_INTERFACE:${stage_root}>")
    endif()
    if(target_type STREQUAL "INTERFACE_LIBRARY")
        set(usage_scope INTERFACE)
    else()
        set(usage_scope PUBLIC)
    endif()
    target_include_directories("${target}" ${usage_scope} ${usage_includes})

    set_property(TARGET "${target}" PROPERTY HORO_PUBLIC_HEADERS "${ARG_PUBLIC_HEADERS}")
    set_property(GLOBAL APPEND PROPERTY HORO_HEADER_BOUNDARY_TARGETS "${target}")
endfunction()

function(horo_configure_target_header_boundary_from_manifest target manifest)
    file(STRINGS "${manifest}" headers ENCODING UTF-8)
    if(CMAKE_SCRIPT_MODE_FILE OR _horo_check_public_headers_before_ninja_regeneration)
        string(SHA256 digest "${headers}")
        set_property(GLOBAL APPEND PROPERTY HORO_PUBLIC_HEADER_MANIFESTS "${manifest}")
        set_property(GLOBAL APPEND PROPERTY HORO_PUBLIC_HEADER_MANIFEST_DIGESTS "${digest}")
    endif()
    if(NOT CMAKE_SCRIPT_MODE_FILE AND
            (TARGET "${target}" OR NOT _horo_check_public_headers_before_ninja_regeneration))
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${manifest}")
    endif()
    horo_configure_target_header_boundary("${target}" PUBLIC_HEADERS ${headers})
endfunction()

function(_horo_verify_public_header_paths repository_headers)
    get_property(registered_headers GLOBAL PROPERTY HORO_REGISTERED_PUBLIC_HEADERS)
    list(SORT registered_headers)
    if(repository_headers STREQUAL registered_headers)
        return()
    endif()

    set(missing_headers "${registered_headers}")
    list(REMOVE_ITEM missing_headers ${repository_headers})
    if(missing_headers)
        list(GET missing_headers 0 missing)
        message(FATAL_ERROR "Registered public header does not exist: include/${missing}")
    endif()

    list(REMOVE_ITEM repository_headers ${registered_headers})
    list(JOIN repository_headers "\n  " formatted_headers)
    message(FATAL_ERROR
        "Public headers must have exactly one owning target. Unowned headers:\n  ${formatted_headers}")
endfunction()

function(_horo_collect_repository_public_headers output)
    set(configure_depends CONFIGURE_DEPENDS)
    if(CMAKE_SCRIPT_MODE_FILE OR _horo_check_public_headers_before_ninja_regeneration)
        set(configure_depends)
    endif()
    file(GLOB_RECURSE repository_headers
        ${configure_depends}
        RELATIVE "${PROJECT_SOURCE_DIR}/include"
        "${PROJECT_SOURCE_DIR}/include/Horo/${HORO_HEADER_CANDIDATE_GLOB}")
    list(FILTER repository_headers INCLUDE REGEX "${HORO_HEADER_SUFFIX_REGEX}")
    list(SORT repository_headers)
    set(${output} "${repository_headers}" PARENT_SCOPE)
endfunction()

function(_horo_fingerprint_public_header_inputs output repository_headers manifests digests)
    # Membership affects configure. The compiler tracks changes to header contents.
    file(SHA256 "${HORO_HEADER_OWNERSHIP_REGISTRY}" registry_digest)
    string(SHA256 fingerprint "${registry_digest}\n${repository_headers}\n${manifests}\n${digests}")
    set(${output} "${fingerprint}" PARENT_SCOPE)
endfunction()

function(_horo_record_verified_public_header_inputs repository_headers)
    get_property(manifests GLOBAL PROPERTY HORO_PUBLIC_HEADER_MANIFESTS)
    get_property(digests GLOBAL PROPERTY HORO_PUBLIC_HEADER_MANIFEST_DIGESTS)
    _horo_fingerprint_public_header_inputs(fingerprint "${repository_headers}" "${manifests}" "${digests}")
    string(JOIN "\n" state "${fingerprint}" ${manifests})
    file(CONFIGURE OUTPUT "${HORO_TARGET_INCLUDE_ROOT}/public-header-inventory.cache" CONTENT "@state@\n" @ONLY)
endfunction()

function(horo_public_header_inventory_is_current output)
    set(${output} FALSE PARENT_SCOPE)
    set(cache "${HORO_TARGET_INCLUDE_ROOT}/public-header-inventory.cache")
    if(NOT EXISTS "${cache}" OR NOT EXISTS "${HORO_TARGET_INCLUDE_ROOT}/public-headers.txt")
        return()
    endif()

    file(STRINGS "${cache}" manifests ENCODING UTF-8)
    if(NOT manifests)
        return()
    endif()
    list(POP_FRONT manifests expected)
    set(digests)
    foreach(manifest IN LISTS manifests)
        if(NOT EXISTS "${manifest}")
            return()
        endif()
        file(STRINGS "${manifest}" headers ENCODING UTF-8)
        string(SHA256 digest "${headers}")
        list(APPEND digests "${digest}")
    endforeach()
    _horo_collect_repository_public_headers(repository_headers)
    _horo_fingerprint_public_header_inputs(actual "${repository_headers}" "${manifests}" "${digests}")
    if(actual STREQUAL expected)
        set(${output} TRUE PARENT_SCOPE)
    endif()
endfunction()

function(horo_verify_public_header_inventory)
    _horo_collect_repository_public_headers(repository_headers)
    _horo_verify_public_header_paths("${repository_headers}")
    list(JOIN repository_headers "\n" membership)
    file(CONFIGURE OUTPUT "${HORO_TARGET_INCLUDE_ROOT}/public-headers.txt" CONTENT "@membership@\n" @ONLY)

    get_property(boundary_targets GLOBAL PROPERTY HORO_HEADER_BOUNDARY_TARGETS)
    foreach(target IN LISTS boundary_targets)
        get_target_property(public_includes "${target}" INTERFACE_INCLUDE_DIRECTORIES)
        foreach(include_directory IN LISTS public_includes)
            if(include_directory STREQUAL "${PROJECT_SOURCE_DIR}/include"
                    OR include_directory STREQUAL "${PROJECT_SOURCE_DIR}/src"
                    OR include_directory STREQUAL "${PROJECT_SOURCE_DIR}/src/"
                    OR include_directory STREQUAL "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>"
                    OR include_directory STREQUAL "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/src>")
                message(FATAL_ERROR
                    "${target} publishes repository-wide include path '${include_directory}'. "
                    "Register its owned headers instead.")
            endif()
        endforeach()
    endforeach()
    if(CMAKE_SCRIPT_MODE_FILE OR _horo_check_public_headers_before_ninja_regeneration)
        _horo_record_verified_public_header_inputs("${repository_headers}")
    endif()
endfunction()

function(horo_add_public_header_inventory_check registry)
    if(NOT HORO_ISOLATED_BUILD_MODULE OR NOT CMAKE_GENERATOR MATCHES "^Ninja" OR CMAKE_SUPPRESS_REGENERATION)
        return()
    endif()

    set(stamp "${CMAKE_CURRENT_BINARY_DIR}/public-header-inventory.check")
    set(check_script "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/HoroPublicHeaderInventoryCheck.cmake")
    file(CONFIGURE OUTPUT "${stamp}" CONTENT "valid\n" @ONLY)
    # Validate before Ninja refreshes its graph. Stable stamp contents let
    # Ninja restat the check without regenerating an otherwise current graph.
    add_custom_target(HoroPublicHeaderInventoryCheckInternal
        BYPRODUCTS "${stamp}"
        COMMAND "${CMAKE_COMMAND}"
            "-DPROJECT_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
            "-DHORO_TARGET_INCLUDE_ROOT=${HORO_TARGET_INCLUDE_ROOT}"
            "-DHORO_HEADER_OWNERSHIP_REGISTRY=${registry}"
            "-DHORO_HEADER_INVENTORY_STAMP=${stamp}"
            -P "${check_script}"
        COMMENT "Validating public header ownership"
        VERBATIM)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${stamp}" "${check_script}")
    # dev.py can reuse this check's validated inventory within one routing pass.
    # The version identifies an unconditional check with stable stamp contents.
    file(RELATIVE_PATH stamp_name "${CMAKE_BINARY_DIR}" "${stamp}")
    set(HORO_NINJA_PUBLIC_HEADER_CHECK_V1 "${stamp_name}" CACHE INTERNAL "Ninja public header verification stamp")
    set(HORO_HEADER_OWNERSHIP_REGISTRY "${registry}" PARENT_SCOPE)
    set(_horo_check_public_headers_before_ninja_regeneration TRUE PARENT_SCOPE)
endfunction()

function(horo_add_public_header_consumer_targets)
    get_property(boundary_targets GLOBAL PROPERTY HORO_HEADER_BOUNDARY_TARGETS)
    foreach(target IN LISTS boundary_targets)
        get_target_property(headers "${target}" HORO_PUBLIC_HEADERS)
        if(NOT headers OR headers STREQUAL "headers-NOTFOUND")
            continue()
        endif()

        set(generated_sources)
        foreach(header IN LISTS headers)
            string(MAKE_C_IDENTIFIER "${header}" source_name)
            set(source "${CMAKE_CURRENT_BINARY_DIR}/public_header_consumers/${target}/${source_name}.cpp")
            file(GENERATE OUTPUT "${source}" CONTENT "#include <${header}>\n")
            list(APPEND generated_sources "${source}")
        endforeach()

        set(consumer_target "${target}PublicHeaderConsumer")
        add_library("${consumer_target}" OBJECT ${generated_sources})
        target_compile_features("${consumer_target}" PRIVATE cxx_std_20)
        if(MSVC)
            # Header consumers do not link and need no shared compiler PDB.
            # Embedded debug records also keep independent translation units
            # deterministic when several consumer targets build concurrently.
            target_compile_options("${consumer_target}" PRIVATE "$<$<CONFIG:Debug>:/Z7>")
        endif()
        target_link_libraries("${consumer_target}" PRIVATE "${target}")
        set_target_properties("${consumer_target}" PROPERTIES FOLDER "Tests/Header Boundaries")
    endforeach()
endfunction()
