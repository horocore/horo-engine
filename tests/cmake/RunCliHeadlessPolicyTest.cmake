if(NOT HORO_ENGINE_SOURCE_DIR OR NOT HORO_TEST_BINARY_DIR)
    message(FATAL_ERROR "HORO_ENGINE_SOURCE_DIR and HORO_TEST_BINARY_DIR are required")
endif()

function(dependency_policy_case root forbidden diagnostic)
    set(target "${forbidden}")
    if(forbidden STREQUAL "none")
        set(target "")
    endif()
    string(REPLACE ":" "_" case_name "${root}-${forbidden}")
    execute_process(COMMAND "${CMAKE_COMMAND}"
        -S "${HORO_ENGINE_SOURCE_DIR}/tests/cmake/cli_headless_policy"
        -B "${HORO_TEST_BINARY_DIR}/${case_name}"
        "-DHORO_ENGINE_SOURCE_DIR=${HORO_ENGINE_SOURCE_DIR}" "-DHORO_TEST_ROOT=${root}"
        "-DHORO_FORBIDDEN_TARGET=${target}"
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(forbidden STREQUAL "none")
        if(NOT result EQUAL 0)
            message(FATAL_ERROR "Neutral ${root} dependencies were rejected: ${output}\n${error}")
        endif()
    elseif(result EQUAL 0 OR NOT "${output}\n${error}" MATCHES "${diagnostic}")
        message(FATAL_ERROR "Forbidden ${root} dependency ${forbidden} was not rejected: ${output}\n${error}")
    endif()
endfunction()

if(HORO_SCENE_DOCUMENT_POLICY)
    foreach(forbidden none HoroEditorModel HoroAI HoroGameplayApi HoroNetworkApi HoroRenderApi
            HoroPrimitiveMesh HoroRuntimeScene HoroRuntimeUi HoroWorldStreaming HoroApplication HoroSecurity
            HoroAssets HoroThirdPartyUfbx HoroAudioApi HoroNavigationApi mbedcrypto)
        dependency_policy_case(HoroEditorSceneDocument "${forbidden}" "Editor scene document dependency violation:")
    endforeach()
    foreach(forbidden none HoroEditorServices HoroRenderApi HoroAssets)
        dependency_policy_case(HoroEditorScenePersistence "${forbidden}" "Editor scene document dependency violation:")
    endforeach()
    foreach(forbidden none HoroCliHost HoroMcpController HoroPlatform HoroXRApi)
        dependency_policy_case(HoroEditorCore "${forbidden}" "Editor scene document dependency violation:")
    endforeach()
    foreach(forbidden HoroEditorDesignSystem HoroEditorModalHost HoroEditorGlobalDockChromeInternal HoroThirdPartyImGui)
        dependency_policy_case(HoroEditorCore "${forbidden}" "reaches UI target[ \r\n]+${forbidden}")
    endforeach()
    return()
endif()

foreach(forbidden none HoroGui HoroEditor HoroRenderOpenGL HoroRenderMetal HoroRenderVulkan HoroRenderD3D12
        HoroThirdPartyImGui imgui glfw OpenGL::GL Vulkan::Vulkan HoroAudioSdl3 HoroAudioPipeWire HoroAudioNativeRuntime)
    dependency_policy_case(host "${forbidden}" "CLI headless dependency violation:")
endforeach()

foreach(forbidden none HoroRenderApi HoroRenderFrontend HoroRenderNull HoroRuntimeScene HoroGameplayRuntime HoroPhysics HoroAudio HoroNetworking HoroMcpController)
    dependency_policy_case(horopak "${forbidden}" "CLI headless dependency violation:")
endforeach()

foreach(forbidden none HoroSecurity mbedcrypto)
    dependency_policy_case(HoroMcpController "${forbidden}" "CLI headless dependency violation:")
endforeach()
