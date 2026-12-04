include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/HoroTargetBoundaries.cmake")

function(horo_render_extension_sdk_provenance source_root package_root)
    foreach(artifact IN ITEMS CompatibilityMatrix.json MigrationGuide.md)
        configure_file(
            "${source_root}/sdk/${artifact}.in"
            "${package_root}/share/horo/extension-sdk/${artifact}"
            @ONLY)
    endforeach()
endfunction()

function(_horo_prune_extension_sdk package_root expected_files)
    # Inventory directories separately so old subtrees and symlinks cannot
    # survive under names reserved for regular files or directories.
    set(expected_directories)
    foreach(path IN LISTS expected_files)
        cmake_path(GET path PARENT_PATH parent)
        while(parent)
            list(APPEND expected_directories "${parent}")
            cmake_path(GET parent PARENT_PATH parent)
        endwhile()
    endforeach()
    list(REMOVE_DUPLICATES expected_directories)

    # CMP0009 is NEW under the project's minimum, so this does not follow links.
    file(GLOB_RECURSE entries LIST_DIRECTORIES TRUE RELATIVE "${package_root}" "${package_root}/*")
    list(SORT entries ORDER DESCENDING)
    foreach(entry IN LISTS entries)
        set(path "${package_root}/${entry}")
        if(IS_SYMLINK "${path}")
            file(REMOVE "${path}")
        elseif(IS_DIRECTORY "${path}")
            if(NOT entry IN_LIST expected_directories)
                file(REMOVE_RECURSE "${path}")
            endif()
        elseif(NOT entry IN_LIST expected_files)
            file(REMOVE "${path}")
        endif()
    endforeach()
endfunction()

function(horo_configure_extension_sdk)
    cmake_parse_arguments(PARSE_ARGV 0 sdk "" "" "STAGED_TOOLS")
    # Source-free authoring artifacts identify a snapshot, not merely the
    # repeatedly used development SDK version. Standalone packaging fixtures
    # deliberately have no engine checkout/revision authority.
    if(NOT DEFINED HORO_ENGINE_VERSION)
        set(HORO_ENGINE_VERSION "${HORO_EXTENSION_SDK_VERSION}")
    endif()
    if(NOT DEFINED HORO_SOURCE_REVISION)
        set(HORO_SOURCE_REVISION "unknown")
    endif()
    set(package_parent "${CMAKE_BINARY_DIR}/sdk/extensions")
    cmake_path(NORMAL_PATH package_parent)
    set(package_root "${package_parent}/${HORO_EXTENSION_SDK_VERSION}")
    cmake_path(NORMAL_PATH package_root)
    cmake_path(IS_PREFIX package_parent "${package_root}" NORMALIZE
        package_root_is_versioned)
    if(NOT package_root_is_versioned OR package_root STREQUAL package_parent)
        message(FATAL_ERROR
            "Extension SDK package root must be a versioned directory under ${package_parent}")
    endif()

    set(package_cmake_dir
        "${package_root}/lib/cmake/HoroEngineExtensionSdk")

    set(headers
        include/Horo/Extensions/ExtensionAbi.h
        include/Horo/Extensions/EditorActivityAbi.h
        include/Horo/Extensions/EditorPageAbi.h
        include/Horo/Extensions/EditorInspectorAbi.h
        include/Horo/Extensions/EditorViewportAbi.h
        include/Horo/Extensions/ExtensionServiceAbi.h)
    set(metadata
        README.md
        share/horo/extension-sdk/CompatibilityMatrix.json
        share/horo/extension-sdk/MigrationGuide.md
        share/horo/extension-sdk/extension-sdk.json
        share/horo/extension-sdk/extension-manifest-v1.schema.json
        share/horo/extension-sdk/ci/extension-author-ci.yml
        share/horo/extension-sdk/ci/extension-ci.lock.json)
    set(expected_files ${headers} ${metadata} LICENSE bin/project.py
        lib/cmake/HoroEngineExtensionSdk/HoroEngineExtensionSdkConfig.cmake
        lib/cmake/HoroEngineExtensionSdk/HoroEngineExtensionSdkConfigVersion.cmake)
    foreach(tool IN LISTS sdk_STAGED_TOOLS)
        list(APPEND expected_files "bin/${tool}${CMAKE_EXECUTABLE_SUFFIX}")
    endforeach()

    file(REAL_PATH "${CMAKE_BINARY_DIR}" build_real)
    set(relative_root "sdk/extensions/${HORO_EXTENSION_SDK_VERSION}")
    foreach(directory IN ITEMS sdk sdk/extensions "${relative_root}")
        if(IS_SYMLINK "${build_real}/${directory}")
            message(FATAL_ERROR "Extension SDK package path contains a symlink: ${directory}")
        endif()
    endforeach()
    file(REAL_PATH "${relative_root}" package_real BASE_DIRECTORY "${build_real}")
    if(NOT package_real STREQUAL "${build_real}/${relative_root}")
        message(FATAL_ERROR "Extension SDK package path traverses an unexpected directory: ${package_real}")
    endif()
    _horo_prune_extension_sdk("${package_root}" "${expected_files}")
    file(MAKE_DIRECTORY
        "${package_root}/bin"
        "${package_root}/include/Horo/Extensions"
        "${package_root}/share/horo/extension-sdk"
        "${package_root}/share/horo/extension-sdk/ci"
        "${package_cmake_dir}")

    foreach(header IN LISTS headers)
        configure_file("${PROJECT_SOURCE_DIR}/${header}" "${package_root}/${header}" COPYONLY)
        horo_record_build_header_provenance("${PROJECT_SOURCE_DIR}/${header}" "${package_root}/${header}" copy)
    endforeach()
    configure_file(
        "${PROJECT_SOURCE_DIR}/LICENSE"
        "${package_root}/LICENSE"
        COPYONLY)
    configure_file(
        "${PROJECT_SOURCE_DIR}/scripts/project.py"
        "${package_root}/bin/project.py"
        COPYONLY)
    configure_file(
        "${PROJECT_SOURCE_DIR}/sdk/ci/extension-author-ci.yml"
        "${package_root}/share/horo/extension-sdk/ci/extension-author-ci.yml"
        COPYONLY)
    configure_file(
        "${PROJECT_SOURCE_DIR}/sdk/ci/extension-ci.lock.json.in"
        "${package_root}/share/horo/extension-sdk/ci/extension-ci.lock.json"
        @ONLY)
    configure_file(
        "${PROJECT_SOURCE_DIR}/sdk/schemas/extension-manifest-v1.schema.json"
        "${package_root}/share/horo/extension-sdk/extension-manifest-v1.schema.json"
        COPYONLY)
    configure_file(
        "${PROJECT_SOURCE_DIR}/sdk/extension-sdk.json.in"
        "${package_root}/share/horo/extension-sdk/extension-sdk.json"
        @ONLY)
    configure_file(
        "${PROJECT_SOURCE_DIR}/sdk/ExtensionSdkREADME.md.in"
        "${package_root}/README.md"
        @ONLY)
    horo_render_extension_sdk_provenance("${PROJECT_SOURCE_DIR}" "${package_root}")

    configure_package_config_file(
        "${PROJECT_SOURCE_DIR}/sdk/cmake/HoroEngineExtensionSdkConfig.cmake.in"
        "${package_cmake_dir}/HoroEngineExtensionSdkConfig.cmake"
        INSTALL_DESTINATION "lib/cmake/HoroEngineExtensionSdk"
        NO_SET_AND_CHECK_MACRO)
    write_basic_package_version_file(
        "${package_cmake_dir}/HoroEngineExtensionSdkConfigVersion.cmake"
        VERSION "${HORO_EXTENSION_SDK_VERSION}"
        COMPATIBILITY SameMajorVersion
        ARCH_INDEPENDENT)

    set(HORO_EXTENSION_SDK_PACKAGE_DIR "${package_root}" CACHE INTERNAL
        "Self-contained extension C ABI SDK package")

    install(DIRECTORY "${package_root}/"
        DESTINATION
            "${CMAKE_INSTALL_DATADIR}/horo/sdk/extensions/${HORO_EXTENSION_SDK_VERSION}"
        COMPONENT HoroExtensionSdk)
endfunction()
