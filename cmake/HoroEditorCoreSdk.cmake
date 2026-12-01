include_guard(GLOBAL)
include(CMakePackageConfigHelpers)
include(FetchContent)

# Export the same libraries the authoring build uses, including the private
# static-link closure. Reject new external dependencies until packaged explicitly.
function(horo_install_editor_core_sdk)
    set(targets)
    foreach(root IN LISTS ARGN)
        horo_collect_linked_targets(closure "${root}")
        list(APPEND targets ${closure})
    endforeach()
    list(REMOVE_DUPLICATES targets)

    set(component HoroEditorCoreSdk)
    foreach(path_variable CMAKE_INSTALL_INCLUDEDIR CMAKE_INSTALL_LIBDIR CMAKE_INSTALL_DATADIR)
        cmake_path(NORMAL_PATH ${path_variable} OUTPUT_VARIABLE install_path)
        if(IS_ABSOLUTE "${install_path}" OR install_path MATCHES "^\\.\\.(/|$)")
            message(FATAL_ERROR "The relocatable Editor Core SDK requires a prefix-relative ${path_variable}")
        endif()
    endforeach()
    foreach(target IN LISTS targets)
        if(NOT target MATCHES "^Horo" AND NOT target STREQUAL "nlohmann_json")
            message(FATAL_ERROR "Editor Core SDK dependency ${target} needs an explicit packaging contract")
        endif()
        get_target_property(headers "${target}" HORO_PUBLIC_HEADERS)
        if(headers)
            foreach(header IN LISTS headers)
                cmake_path(GET header PARENT_PATH directory)
                install(FILES "${PROJECT_SOURCE_DIR}/include/${header}"
                    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/${directory}" COMPONENT "${component}")
            endforeach()
        endif()
    endforeach()

    set_target_properties(HoroEditorSceneDocument PROPERTIES EXPORT_NAME SceneDocument)
    set_target_properties(HoroEditorScenePersistence PROPERTIES EXPORT_NAME ScenePersistence)
    set_target_properties(HoroEditorDocumentRecovery PROPERTIES EXPORT_NAME DocumentRecovery)
    set_target_properties(HoroEditorSourceDocuments PROPERTIES EXPORT_NAME SourceDocuments)
    set_target_properties(HoroEditorSourceSnapshots PROPERTIES EXPORT_NAME SourceSnapshots)
    set_target_properties(HoroEditorSourceInteraction PROPERTIES EXPORT_NAME SourceInteraction)
    set_target_properties(HoroEditorChangeProposals PROPERTIES EXPORT_NAME ChangeProposals)
    set_target_properties(HoroWorkspaceCommandContracts PROPERTIES EXPORT_NAME WorkspaceCommandContracts)

    FetchContent_GetProperties(nlohmann_json SOURCE_DIR json_source)
    if(JSON_MultipleHeaders)
        set(json_headers "${json_source}/include")
    else()
        set(json_headers "${json_source}/single_include")
    endif()
    install(DIRECTORY "${json_headers}/nlohmann"
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}" COMPONENT "${component}")
    install(FILES "${json_source}/LICENSE.MIT"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/HoroEditorCore/licenses" COMPONENT "${component}"
        RENAME nlohmann-json.txt)
    if(MSVC)
        install(FILES "${json_source}/nlohmann_json.natvis" DESTINATION "." COMPONENT "${component}")
    endif()
    install(FILES "${PROJECT_SOURCE_DIR}/LICENSE"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/HoroEditorCore/licenses" COMPONENT "${component}"
        RENAME HoroEngine.txt)

    set(config_dir "${CMAKE_INSTALL_LIBDIR}/cmake/HoroEditorCore")
    install(TARGETS ${targets} EXPORT HoroEditorCoreTargets
        ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT "${component}")
    install(EXPORT HoroEditorCoreTargets NAMESPACE HoroEditorCore::
        DESTINATION "${config_dir}" COMPONENT "${component}")
    configure_package_config_file("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/HoroEditorCoreConfig.cmake.in"
        "${CMAKE_CURRENT_BINARY_DIR}/HoroEditorCoreConfig.cmake" INSTALL_DESTINATION "${config_dir}"
        NO_SET_AND_CHECK_MACRO)
    write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/HoroEditorCoreConfigVersion.cmake"
        VERSION "${HORO_ENGINE_VERSION}" COMPATIBILITY ExactVersion)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/HoroEditorCoreConfig.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/HoroEditorCoreConfigVersion.cmake"
        DESTINATION "${config_dir}" COMPONENT "${component}")
endfunction()
