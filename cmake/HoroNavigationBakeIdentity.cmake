include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/HoroHeaderPreparation.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/HoroHeaderPaths.cmake")

# Use the same aliases and link edges as the application. The header registry
# supplies each target's public surface without consulting its staged copies.
function(horo_collect_navigation_bake_inputs output target)
    set(source_root "${PROJECT_SOURCE_DIR}/src")
    set(host_root "${PROJECT_SOURCE_DIR}/apps/shared/navigation")
    file(GLOB_RECURSE inputs CONFIGURE_DEPENDS
        "${PROJECT_SOURCE_DIR}/src/runtime/navigation/*.cpp"
        "${PROJECT_SOURCE_DIR}/src/runtime/navigation/*.h"
        "${PROJECT_SOURCE_DIR}/src/application/navigation/*.cpp"
        "${PROJECT_SOURCE_DIR}/src/application/navigation/*.h"
        "${PROJECT_SOURCE_DIR}/src/foundation/math/*.cpp"
        "${PROJECT_SOURCE_DIR}/src/foundation/math/*.h")
    set(pending "${target}")
    set(visited)
    set(private_directories)
    while(pending)
        list(POP_FRONT pending dependency)
        _horo_unwrap_link_dependency(dependency "${dependency}")
        _horo_canonical_target(owner "${dependency}")
        if(NOT TARGET "${owner}" OR NOT owner MATCHES "^Horo" OR owner MATCHES "^HoroThirdParty" OR owner IN_LIST visited)
            continue()
        endif()
        list(APPEND visited "${owner}")

        get_target_property(headers "${owner}" HORO_PUBLIC_HEADERS)
        if(headers)
            list(TRANSFORM headers PREPEND "${PROJECT_SOURCE_DIR}/include/")
            list(APPEND inputs ${headers})
        endif()
        get_target_property(owner_sources ${owner} SOURCES)
        get_target_property(owner_directory ${owner} SOURCE_DIR)
        if(owner_sources)
            foreach(source IN LISTS owner_sources)
                cmake_path(ABSOLUTE_PATH source BASE_DIRECTORY "${owner_directory}" NORMALIZE OUTPUT_VARIABLE input)
                cmake_path(IS_PREFIX source_root "${input}" NORMALIZE in_engine)
                cmake_path(IS_PREFIX host_root "${input}" NORMALIZE in_host)
                if((in_engine OR in_host) AND EXISTS "${input}")
                    list(APPEND inputs "${input}")
                    cmake_path(GET input PARENT_PATH directory)
                    list(APPEND private_directories "${directory}")
                endif()
            endforeach()
        endif()
        foreach(property IN ITEMS LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
            get_target_property(links "${owner}" "${property}")
            if(links)
                list(APPEND pending ${links})
            endif()
        endforeach()
        foreach(property IN ITEMS INCLUDE_DIRECTORIES INTERFACE_INCLUDE_DIRECTORIES)
            get_target_property(include_roots "${owner}" "${property}")
            if(NOT include_roots)
                continue()
            endif()
            foreach(include_root IN LISTS include_roots)
                if(include_root MATCHES "^\\\$<TARGET_PROPERTY:([^,<>]+),INTERFACE_INCLUDE_DIRECTORIES>$")
                    list(APPEND pending "${CMAKE_MATCH_1}")
                    continue()
                endif()
                string(REGEX REPLACE "^\\\$<BUILD_(LOCAL_)?INTERFACE:([^<>]+)>$" "\\2" include_root "${include_root}")
                cmake_path(IS_PREFIX source_root "${include_root}" NORMALIZE in_engine)
                if(in_engine AND NOT include_root STREQUAL source_root)
                    list(APPEND private_directories "${include_root}")
                endif()
            endforeach()
        endforeach()
    endwhile()

    # Private implementation headers may be omitted from SOURCES.
    list(REMOVE_DUPLICATES private_directories)
    if(private_directories)
        list(TRANSFORM private_directories APPEND "/${HORO_HEADER_CANDIDATE_GLOB}" OUTPUT_VARIABLE header_patterns)
        file(GLOB private_headers LIST_DIRECTORIES false CONFIGURE_DEPENDS ${header_patterns})
        list(FILTER private_headers INCLUDE REGEX "${HORO_HEADER_SUFFIX_REGEX}")
        list(APPEND inputs ${private_headers})
    endif()
    list(REMOVE_DUPLICATES inputs)
    list(SORT inputs)
    set("${output}" "${inputs}" PARENT_SCOPE)
endfunction()

function(horo_configure_navigation_bake_identity target)
    horo_collect_navigation_bake_inputs(inputs "${target}")
    list(JOIN inputs "\n" inventory)
    set(material "recast=${HORO_RECAST_NAVIGATION_REVISION};enabled=${HORO_BUILD_NAVIGATION_RECAST_DETOUR};compiler=${CMAKE_CXX_COMPILER_ID}/${CMAKE_CXX_COMPILER_VERSION};target=${CMAKE_CXX_COMPILER_TARGET};system=${CMAKE_SYSTEM_NAME}/${CMAKE_SYSTEM_PROCESSOR};architectures=${CMAKE_OSX_ARCHITECTURES};pointer=${CMAKE_SIZEOF_VOID_P};flags=${CMAKE_CXX_FLAGS};debug=${CMAKE_CXX_FLAGS_DEBUG};release=${CMAKE_CXX_FLAGS_RELEASE};relwithdebinfo=${CMAKE_CXX_FLAGS_RELWITHDEBINFO};minsize=${CMAKE_CXX_FLAGS_MINSIZEREL};definitions=DT_POLYREF64,RC_DISABLE_ASSERTS")

    set(directory "${CMAKE_CURRENT_BINARY_DIR}/navigation-bake-identity")
    set(inventory_file "${directory}/inputs.txt")
    set(material_file "${directory}/toolchain.txt")
    file(CONFIGURE OUTPUT "${inventory_file}" CONTENT "@inventory@" @ONLY)
    file(CONFIGURE OUTPUT "${material_file}" CONTENT "@material@" @ONLY)

    set(generator "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/GenerateNavigationBakeIdentity.cmake")
    set(header "${directory}/$<CONFIG>/GeneratedNavigationBakeIdentity.h")
    horo_register_preparable_compile_product("${header}" stable)
    set(stamp "${directory}/$<CONFIG>/identity.stamp")
    add_custom_command(OUTPUT "${stamp}"
        BYPRODUCTS "${header}"
        COMMAND "${CMAKE_COMMAND}"
            "-DSOURCE_ROOT=${PROJECT_SOURCE_DIR}"
            "-DINPUTS_FILE=${inventory_file}"
            "-DMATERIAL_FILE=${material_file}"
            "-DCONFIGURATION=$<CONFIG>"
            "-DOUTPUT_HEADER=${header}"
            -P "${generator}"
        COMMAND "${CMAKE_COMMAND}" -E touch "${stamp}"
        DEPENDS "${generator}" "${inventory_file}" "${material_file}" ${inputs}
        COMMENT "Fingerprinting native Navigation bake compatibility inputs"
        VERBATIM)
    add_custom_target(HoroNavigationBakeIdentity DEPENDS "${stamp}" "${header}")
    add_dependencies(${target} HoroNavigationBakeIdentity)
    target_include_directories(${target} PRIVATE "${directory}/$<CONFIG>")
endfunction()
