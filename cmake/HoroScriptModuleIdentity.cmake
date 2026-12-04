include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/HoroHeaderPreparation.cmake")

# Configuration tracks membership. The build hashes content only for consumers
# of the runtime signature, without regenerating unrelated targets.
function(horo_add_script_module_binding_identity directory)
    file(GLOB_RECURSE inputs CONFIGURE_DEPENDS RELATIVE "${PROJECT_SOURCE_DIR}"
        "${PROJECT_SOURCE_DIR}/src/extensions/script/*.h"
        "${PROJECT_SOURCE_DIR}/src/extensions/script/*.cpp"
        "${PROJECT_SOURCE_DIR}/include/Horo/Extensions/*.h")
    list(APPEND inputs
        src/extensions/registry/BackendServiceRegistry.cpp
        src/extensions/ExtensionAuthorityIdentityValidation.h
        src/extensions/host/ModuleScriptHostBridge.h
        src/extensions/host/ModuleScriptHostBridge.cpp
        src/extensions/host/ModuleScriptNativePort.cpp
        src/extensions/host/ModuleScriptActiveArtifacts.cpp
        src/extensions/host/NativeExtensionServiceCalls.cpp
        src/extensions/host/NativeExtensionServicePublication.cpp
        src/extensions/host/NativeExtensionScriptSession.cpp)
    list(SORT inputs)
    set(source_paths)
    foreach(input IN LISTS inputs)
        list(APPEND source_paths "${PROJECT_SOURCE_DIR}/${input}")
    endforeach()
    list(JOIN inputs "\n" input_manifest)
    set(manifest "${directory}/binding-inputs.txt")
    set(header "${directory}/ScriptModuleBindingIdentity.h")
    horo_register_preparable_compile_product("${header}" stable)
    set(writer "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/WriteHoroScriptModuleBindingIdentity.cmake")
    file(CONFIGURE OUTPUT "${manifest}" CONTENT "@input_manifest@\n" @ONLY)
    add_custom_command(OUTPUT "${header}"
        COMMAND "${CMAKE_COMMAND}" "-DSOURCE_ROOT=${PROJECT_SOURCE_DIR}"
            "-DINPUT_MANIFEST=${manifest}" "-DOUTPUT_HEADER=${header}" -P "${writer}"
        DEPENDS "${writer}" "${manifest}" ${source_paths}
        COMMENT "Hashing script module binding sources"
        VERBATIM)
    add_custom_target(HoroScriptModuleBindingIdentity DEPENDS "${header}")
endfunction()

function(horo_configure_script_module_identity target archive_definition archive_sha)
    set(directory "${PROJECT_BINARY_DIR}/generated/script-module-identity")
    if(NOT TARGET HoroScriptModuleBindingIdentity)
        horo_add_script_module_binding_identity("${directory}")
    endif()
    add_dependencies(${target} HoroScriptModuleBindingIdentity)
    target_include_directories(${target} PRIVATE "${directory}")
    set(profile "horo.module-build-profile.v1")
    foreach(variable IN ITEMS CMAKE_SYSTEM_NAME CMAKE_SYSTEM_VERSION CMAKE_SYSTEM_PROCESSOR
            CMAKE_CXX_COMPILER_ID CMAKE_CXX_COMPILER_VERSION CMAKE_CXX_COMPILER_TARGET
            CMAKE_CXX_COMPILER_FRONTEND_VARIANT CMAKE_CXX_FLAGS CMAKE_OSX_ARCHITECTURES
            CMAKE_OSX_DEPLOYMENT_TARGET CMAKE_OSX_SYSROOT CMAKE_SYSROOT
            CMAKE_MSVC_RUNTIME_LIBRARY CMAKE_INTERPROCEDURAL_OPTIMIZATION)
        string(APPEND profile "|${variable}=${${variable}}")
    endforeach()
    foreach(config IN ITEMS DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
        string(APPEND profile "|${config}=${CMAKE_CXX_FLAGS_${config}}")
    endforeach()
    string(SHA256 profile_sha "${profile}")
    target_compile_definitions(${target} PRIVATE
        "${archive_definition}=\"${archive_sha}\""
        "HORO_SCRIPT_MODULE_BUILD_PROFILE=\"${profile_sha}:$<CONFIG>\"")
endfunction()
