add_library(HoroEditorModalHost STATIC editor/modals/EditorModalHost.cpp)
add_library(HoroEngine::EditorModalHost ALIAS HoroEditorModalHost)
target_compile_features(HoroEditorModalHost PUBLIC cxx_std_20)
target_link_libraries(HoroEditorModalHost
    PUBLIC HoroEngine::EditorDataBus HoroEngine::EditorLocalization HoroEngine::Foundation HoroEngine::Input
    PRIVATE HoroEditorGuiLiveApi HoroEditorServiceErrorsInternal)

add_library(HoroEditorBuildReleaseModalSessionInternal STATIC
    editor/modals/build_release/BuildReleaseModalSession.cpp)
target_compile_features(HoroEditorBuildReleaseModalSessionInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorBuildReleaseModalSessionInternal PUBLIC HoroEngine::ReleaseVerification)

set(_horo_release_modal_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-build-release-modal")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/build_release/BuildReleaseModalSession.h"
    "${_horo_release_modal_headers}/editor/modals/build_release/BuildReleaseModalSession.h")
target_include_directories(HoroEditorBuildReleaseModalSessionInternal INTERFACE "${_horo_release_modal_headers}")

add_library(HoroEditorGameplayBehaviorAuthoringInternal STATIC
    editor/modals/gameplay_behavior/GameplayBehaviorFilenameModalState.cpp
    editor/screens/workspace/gameplay/GameplayBehaviorDestination.cpp
    editor/screens/workspace/gameplay/GameplayBehaviorRequestValidation.cpp)
target_compile_features(HoroEditorGameplayBehaviorAuthoringInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorGameplayBehaviorAuthoringInternal PUBLIC HoroEngine::Foundation)

set(_horo_behavior_authoring_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-gameplay-behavior-authoring")
foreach(header IN ITEMS
    editor/modals/gameplay_behavior/GameplayBehaviorFilenameModalState.h
    editor/screens/workspace/gameplay/GameplayBehaviorDestination.h
    editor/screens/workspace/gameplay/GameplayBehaviorRequest.h
    editor/screens/workspace/gameplay/GameplayBehaviorRequestValidation.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${header}" "${_horo_behavior_authoring_headers}/${header}")
endforeach()
target_include_directories(HoroEditorGameplayBehaviorAuthoringInternal INTERFACE "${_horo_behavior_authoring_headers}")
