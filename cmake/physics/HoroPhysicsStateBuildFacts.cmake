# The configured profile and compilation database are inputs, never imported cache authority.
include("${CMAKE_CURRENT_LIST_DIR}/../HoroHeaderPreparation.cmake")
function(horo_physics_state_json output value)
    string(REPLACE "\\" "\\\\" escaped "${value}")
    string(REPLACE "\"" "\\\"" escaped "${escaped}")
    string(REPLACE "\n" "\\n" escaped "${escaped}")
    string(REPLACE "\r" "\\r" escaped "${escaped}")
    set(${output} "\"${escaped}\"" PARENT_SCOPE)
endfunction()

function(horo_collect_physics_state_dependencies output tool_root jolt_source jolt_binary_dir facts_root)
    # The collector depfile tracks public source headers and their owning
    # include roots' membership files. This inventory covers the private inputs.
    file(GLOB_RECURSE sources LIST_DIRECTORIES false CONFIGURE_DEPENDS
        "${PROJECT_SOURCE_DIR}/src/physics/*"
        "${PROJECT_SOURCE_DIR}/src/foundation/*"
        "${PROJECT_SOURCE_DIR}/src/runtime/scene/physics_validation/*"
        "${jolt_source}/Jolt/*")
    file(GLOB_RECURSE pch_sources LIST_DIRECTORIES false CONFIGURE_DEPENDS
        "${jolt_binary_dir}/CMakeFiles/Jolt.dir/cmake_pch.hxx"
        "${jolt_binary_dir}/CMakeFiles/Jolt.dir/cmake_pch.hxx.cxx"
        "${jolt_binary_dir}/CMakeFiles/Jolt.dir/cmake_pch.cxx")
    list(APPEND sources ${pch_sources})
    list(SORT sources)
    # Membership changes must invalidate even when an added file's mtime
    # predates the last successful generation.
    list(JOIN sources "\n" inventory)
    set(inventory_path "${facts_root}/input-paths.txt")
    file(GENERATE OUTPUT "${inventory_path}" CONTENT "${inventory}\n")
    set(${output}
        ${sources}
        "${inventory_path}"
        "${facts_root}/profile.json"
        "${PROJECT_SOURCE_DIR}/src/runtime/scene/PhysicsSceneComponents.cpp"
        "${PROJECT_SOURCE_DIR}/src/runtime/scene/CharacterSceneComponents.cpp"
        "${PROJECT_SOURCE_DIR}/cmake/HoroPhysicsDependency.cmake"
        "${PROJECT_SOURCE_DIR}/cmake/patches/HoroJoltConstraintReservation.cmake"
        "${jolt_source}/Build/CMakeLists.txt"
        "${jolt_source}/LICENSE"
        "${tool_root}/collect_physics_state_build_facts.py"
        "${tool_root}/generate_physics_state_build_facts.py"
        PARENT_SCOPE)
endfunction()

function(horo_configure_physics_state_build_facts)
    get_target_property(jolt_build_source Jolt SOURCE_DIR)
    get_target_property(jolt_binary_dir Jolt BINARY_DIR)
    get_filename_component(jolt_source "${jolt_build_source}" DIRECTORY)
    set(tool_root "${PROJECT_SOURCE_DIR}/cmake/physics")
    set(facts_root "${CMAKE_CURRENT_BINARY_DIR}/physics-state/$<CONFIG>")

    # Read the actual reviewed declaration instead of maintaining a second pin.
    file(READ "${PROJECT_SOURCE_DIR}/cmake/HoroPhysicsDependency.cmake" dependency)
    string(REGEX MATCH "JoltPhysics/tar.gz/([0-9a-f]+)" revision_match "${dependency}")
    set(revision "${CMAKE_MATCH_1}")
    string(REGEX MATCH "URL_HASH SHA256=([0-9a-f]+)" archive_match "${dependency}")
    set(archive_sha "${CMAKE_MATCH_1}")
    if(NOT revision OR NOT archive_sha)
        message(FATAL_ERROR "Cannot identify the declared canonical Physics dependency")
    endif()
    file(SHA256 "${PROJECT_SOURCE_DIR}/cmake/patches/HoroJoltConstraintReservation.cmake" patch_sha)

    horo_physics_state_json(source_json "${PROJECT_SOURCE_DIR}")
    horo_physics_state_json(build_json "${CMAKE_BINARY_DIR}")
    horo_physics_state_json(jolt_json "${jolt_source}")
    horo_physics_state_json(compiler_json "${CMAKE_CXX_COMPILER_ID}:${CMAKE_CXX_COMPILER_VERSION}:${CMAKE_CXX_COMPILER}")
    horo_physics_state_json(target_json "${CMAKE_SYSTEM_NAME}:${CMAKE_SYSTEM_PROCESSOR}:${CMAKE_CXX_COMPILER_TARGET}:${CMAKE_OSX_ARCHITECTURES}")
    horo_physics_state_json(abi_json "pointer=${CMAKE_SIZEOF_VOID_P};frontend=${CMAKE_CXX_COMPILER_FRONTEND_VARIANT};simulate=${CMAKE_CXX_SIMULATE_ID}")
    file(GENERATE OUTPUT "${facts_root}/profile.json" CONTENT
"{
  \"version\": 1,
  \"sourceRoot\": ${source_json},
  \"buildRoot\": ${build_json},
  \"joltRoot\": ${jolt_json},
  \"solver\": {\"revision\": \"${revision}\", \"archiveSha256\": \"${archive_sha}\", \"patchSha256\": \"${patch_sha}\", \"solverSchema\": 1},
  \"physics\": {\"snapshotSchema\": 2, \"orderingSchema\": 1},
  \"platform\": {\"compiler\": ${compiler_json}, \"target\": ${target_json}, \"abi\": ${abi_json}, \"buildMode\": \"$<CONFIG>\"}
}
")

    # Only the same native MSVC CRT can authentically observe its command-string recipes.
    # Passing the original compiler command as lpCommandLine never executes that compiler.
    set(windows_argv_arguments)
    if(WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
        add_executable(HoroPhysicsWindowsArgvExporter EXCLUDE_FROM_ALL
            "${tool_root}/PhysicsWindowsArgvExporter.cpp")
        target_compile_features(HoroPhysicsWindowsArgvExporter PRIVATE cxx_std_20)
        set(windows_check_stamp "${facts_root}/windows-argv-checked.stamp")
        add_custom_command(OUTPUT "${windows_check_stamp}"
            COMMAND "${Python3_EXECUTABLE}" "${tool_root}/check_physics_windows_argv.py"
                --exporter "$<TARGET_FILE:HoroPhysicsWindowsArgvExporter>"
            COMMAND "${CMAKE_COMMAND}" -E touch "${windows_check_stamp}"
            DEPENDS HoroPhysicsWindowsArgvExporter
                "${tool_root}/check_physics_windows_argv.py"
                "${tool_root}/collect_physics_state_build_facts.py"
                "${tool_root}/generate_physics_state_build_facts.py"
            COMMENT "Checking authentic configured MSVC CRT argument decoding"
            VERBATIM)
        add_custom_target(HoroPhysicsWindowsArgvCheck DEPENDS "${windows_check_stamp}")
        list(APPEND windows_argv_arguments --windows-argv-exporter "$<TARGET_FILE:HoroPhysicsWindowsArgvExporter>")
    endif()

    horo_collect_physics_state_dependencies(facts_dependencies "${tool_root}" "${jolt_source}"
        "${jolt_binary_dir}" "${facts_root}")
    if(TARGET HoroPhysicsWindowsArgvCheck)
        list(APPEND facts_dependencies "${windows_check_stamp}" HoroPhysicsWindowsArgvExporter)
    endif()
    set(facts_stamp "${facts_root}/checked.stamp")
    set(facts_header "${facts_root}/HoroPhysicsStateBuildFacts.h")
    # Windows authenticates the argument decoder with a native helper executable.
    if(NOT TARGET HoroPhysicsWindowsArgvCheck)
        horo_register_preparable_compile_product("${facts_header}" stable)
    endif()
    set(facts_manifest "${facts_root}/manifest.json")
    set(facts_report "${facts_root}/report.json")
    set(facts_depfile "${facts_root}/inputs.d")
    set(facts_recipes "${facts_root}/compile-recipes.json")
    set(facts_collector "${tool_root}/collect_physics_state_build_facts.py")
    set(compile_database "${CMAKE_BINARY_DIR}/compile_commands.json")
    # Keep one stable recipe input so unrelated database changes stop at this edge.
    add_custom_command(OUTPUT "${facts_recipes}"
        COMMAND "${Python3_EXECUTABLE}" "${facts_collector}" select
            --profile "${facts_root}/profile.json"
            --compile-commands "${compile_database}" --recipes "${facts_recipes}"
        DEPENDS "${compile_database}" "${facts_root}/profile.json" "${facts_collector}"
            "${tool_root}/generate_physics_state_build_facts.py"
        COMMENT "Selecting configured Physics and Jolt compiler recipes"
        VERBATIM)
    # The stamp advances on success even if the content-addressed header does not.
    add_custom_command(OUTPUT "${facts_stamp}"
        COMMAND "${Python3_EXECUTABLE}" "${facts_collector}" collect
            --profile "${facts_root}/profile.json"
            --recipes "${facts_recipes}"
            --manifest "${facts_manifest}"
            --depfile "${facts_depfile}" --depfile-target "${facts_stamp}"
            ${windows_argv_arguments}
        COMMAND "${Python3_EXECUTABLE}" "${tool_root}/generate_physics_state_build_facts.py"
            --manifest "${facts_manifest}"
            --header "${facts_header}"
            --report "${facts_report}"
        COMMAND "${CMAKE_COMMAND}" -E touch "${facts_stamp}"
        BYPRODUCTS "${facts_header}" "${facts_manifest}" "${facts_report}"
        DEPENDS ${facts_dependencies} "${facts_recipes}"
        DEPFILE "${facts_depfile}"
        COMMENT "Checking canonical Physics state compatibility inputs from configured recipes"
        VERBATIM)
    add_custom_target(HoroPhysicsStateBuildFacts DEPENDS "${facts_stamp}")
    if(TARGET HoroPhysicsWindowsArgvCheck)
        add_dependencies(HoroPhysicsStateBuildFacts HoroPhysicsWindowsArgvCheck)
    endif()
    if(CMAKE_GENERATOR STREQUAL "Ninja")
        # Track the content-stable header only on the sources that include it.
        string(REPLACE "$<CONFIG>" "${CMAKE_BUILD_TYPE}" facts_compile_header "${facts_header}")
        set_property(TARGET HoroPhysicsStateBuildFacts PROPERTY HORO_PHYSICS_STATE_FACTS_HEADER "${facts_compile_header}")
        set_property(SOURCE
            physics/PhysicsStateBuildFacts.cpp
            physics/state/canonical/build/CanonicalPhysicsStateBuild.cpp
            APPEND PROPERTY OBJECT_DEPENDS "${facts_compile_header}")
    else()
        add_dependencies(HoroPhysics HoroPhysicsStateBuildFacts)
    endif()
    target_include_directories(HoroPhysics PRIVATE "${facts_root}")
endfunction()
