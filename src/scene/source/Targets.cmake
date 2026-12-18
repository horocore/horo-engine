add_library(HoroSceneSourceModel INTERFACE)
add_library(HoroEngine::SceneSourceModel ALIAS HoroSceneSourceModel)
target_compile_features(HoroSceneSourceModel INTERFACE cxx_std_20)
target_link_libraries(HoroSceneSourceModel INTERFACE
        HoroEngine::SceneIdentity
        HoroEngine::PrefabOverrideModel
        HoroEngine::Foundation
        HoroEngine::GameplayAuthoringModel
        HoroEngine::AnimationSceneModel
        HoroEngine::AISceneModel
        HoroEngine::Prefab
        HoroEngine::SceneAuthoring
        HoroEngine::ScenePrimitiveValues
)

add_library(HoroSceneSourceFilesInternal STATIC "${CMAKE_CURRENT_LIST_DIR}/SceneSourceFiles.cpp")
target_compile_features(HoroSceneSourceFilesInternal PUBLIC cxx_std_20)
target_link_libraries(HoroSceneSourceFilesInternal PUBLIC HoroEngine::FoundationCore)
set(_horo_scene_source_files_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/scene-source-files")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/SceneSourceFiles.h"
    "${_horo_scene_source_files_headers}/SceneSourceFiles.h")
target_include_directories(HoroSceneSourceFilesInternal INTERFACE "$<BUILD_INTERFACE:${_horo_scene_source_files_headers}>")
horo_verify_isolated_links(HoroSceneSourceFilesInternal HoroFoundationCore)

add_library(HoroSceneSource STATIC
        ${CMAKE_CURRENT_LIST_DIR}/SceneSource.cpp
        ${CMAKE_CURRENT_LIST_DIR}/SceneSourceCommon.cpp
        ${CMAKE_CURRENT_LIST_DIR}/SceneSourceComponents.cpp
        ${CMAKE_CURRENT_LIST_DIR}/SceneSourceAnimation.cpp
        ${CMAKE_CURRENT_LIST_DIR}/SceneSourcePhysics.cpp
        ${CMAKE_CURRENT_LIST_DIR}/SceneSourceCharacter.cpp
        ${CMAKE_CURRENT_LIST_DIR}/SceneSourceCharacterParsing.cpp
        ${CMAKE_CURRENT_LIST_DIR}/SceneSourceComponentParsing.cpp
        ${CMAKE_CURRENT_LIST_DIR}/SceneSourceNavigationParsing.cpp
        ${CMAKE_CURRENT_LIST_DIR}/SceneSourceNavigationSourceParsing.cpp
        ${CMAKE_CURRENT_LIST_DIR}/SceneSourcePhysicsParsing.cpp
        ${CMAKE_CURRENT_LIST_DIR}/SceneSourceScene.cpp
        ${CMAKE_CURRENT_LIST_DIR}/SceneSourceHierarchy.cpp
        ${CMAKE_CURRENT_LIST_DIR}/SceneSourceGenerated.cpp
        ${CMAKE_CURRENT_LIST_DIR}/NavigationAgentJson.cpp
)
add_library(HoroEngine::SceneSource ALIAS HoroSceneSource)
target_compile_features(HoroSceneSource PUBLIC cxx_std_20)
target_link_libraries(HoroSceneSource
        PUBLIC HoroEngine::SceneSourceModel
        PRIVATE HoroSceneSourceFilesInternal HoroFoundationJsonInternal nlohmann_json::nlohmann_json
            HoroJsonEncodingInternal HoroEngine::PrefabAuthoring HoroEngine::ScenePrimitiveCatalog
)
target_include_directories(HoroSceneSource PRIVATE
        $<TARGET_PROPERTY:HoroPhysicsReferenceValidationInternal,INTERFACE_INCLUDE_DIRECTORIES>)

# Non-installed, narrow codec bridge for existing Editor JSON adapters.
# Headless applications consume SceneSource, never these implementation headers.
add_library(HoroSceneSourceCodecInternal INTERFACE)
target_include_directories(HoroSceneSourceCodecInternal INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}>
        $<BUILD_INTERFACE:$<TARGET_PROPERTY:HoroPhysicsReferenceValidationInternal,INTERFACE_INCLUDE_DIRECTORIES>>
)
target_link_libraries(HoroSceneSourceCodecInternal INTERFACE
        HoroEngine::SceneSource HoroSceneSourceFilesInternal nlohmann_json::nlohmann_json HoroJsonEncodingInternal
)
