add_library(HoroAnimationStateMachineInternal INTERFACE)
target_include_directories(HoroAnimationStateMachineInternal INTERFACE
        ${CMAKE_CURRENT_LIST_DIR}/state_machine)

set(_horo_animation_blend_tree_headers "${CMAKE_CURRENT_BINARY_DIR}/animation_blend_tree_headers")
file(MAKE_DIRECTORY "${_horo_animation_blend_tree_headers}")
file(GENERATE OUTPUT "${_horo_animation_blend_tree_headers}/AnimationBlendTreeGeometry.h"
    CONTENT "#pragma once\n#include \"${CMAKE_CURRENT_LIST_DIR}/api/AnimationBlendTreeGeometry.h\"\n")
add_library(HoroAnimationBlendTreeMathInternal INTERFACE)
target_include_directories(HoroAnimationBlendTreeMathInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_animation_blend_tree_headers}>")
target_link_libraries(HoroAnimationBlendTreeMathInternal INTERFACE HoroEngine::AnimationApi)

set(_horo_animation_graph_commit_headers "${CMAKE_CURRENT_BINARY_DIR}/animation_graph_commit_headers")
file(MAKE_DIRECTORY "${_horo_animation_graph_commit_headers}")
file(GENERATE OUTPUT "${_horo_animation_graph_commit_headers}/AnimationGraphSceneCommitAccess.h"
    CONTENT "#pragma once\n#include \"${CMAKE_CURRENT_LIST_DIR}/internal/AnimationGraphSceneCommitAccess.h\"\n")
add_library(HoroAnimationGraphCommitInternal INTERFACE)
target_include_directories(HoroAnimationGraphCommitInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_animation_graph_commit_headers}>")
target_link_libraries(HoroAnimationGraphCommitInternal INTERFACE HoroEngine::AnimationApi)

set(_horo_animation_clip_program_headers "${CMAKE_CURRENT_BINARY_DIR}/animation_clip_program_headers")
file(MAKE_DIRECTORY "${_horo_animation_clip_program_headers}")
file(GENERATE OUTPUT "${_horo_animation_clip_program_headers}/AnimationClipSceneProgramAccess.h"
    CONTENT "#pragma once\n#include \"${CMAKE_CURRENT_LIST_DIR}/api/AnimationClipSceneProgramAccess.h\"\n")
add_library(HoroAnimationClipProgramInternal INTERFACE)
target_include_directories(HoroAnimationClipProgramInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_animation_clip_program_headers}>")
target_link_libraries(HoroAnimationClipProgramInternal INTERFACE HoroEngine::AnimationApi)

add_library(HoroAnimationRuntime STATIC
        ${CMAKE_CURRENT_LIST_DIR}/runtime/AnimationActionPreparation.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/AnimationActionCommands.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/AnimationActionTraversal.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/AnimationActionExecution.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/AnimationActionPublication.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/AnimationClipNotifyPreparation.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/AnimationClipNotifyIntervals.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/AnimationClipNotifyTraversal.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/AnimationClipNotifyQueues.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/AnimationClipNotifyLifecycle.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/AnimationBlendTreePreparation.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/AnimationBlendTreeWeights.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/AnimationBlendTreeExecution.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/AnimationGraphSync.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/AnimationGraphSyncMapping.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/AnimationGraphStateExecution.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/AnimationGraphStateBranches.cpp
        ${CMAKE_CURRENT_LIST_DIR}/state_machine/AnimationStateMachineValidation.cpp
        ${CMAKE_CURRENT_LIST_DIR}/state_machine/AnimationStateMachineSelection.cpp
        ${CMAKE_CURRENT_LIST_DIR}/state_machine/AnimationStateMachineStep.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/AnimationParameterCurve.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/AnimationGraphInstance.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/AnimationPoseComposition.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/AnimationGraphExecution.cpp
        ${CMAKE_CURRENT_LIST_DIR}/runtime/AnimationGraphRootMotion.cpp)
add_library(HoroEngine::AnimationRuntime ALIAS HoroAnimationRuntime)
target_compile_features(HoroAnimationRuntime PUBLIC cxx_std_20)
target_link_libraries(HoroAnimationRuntime PUBLIC HoroEngine::AnimationApi)
target_link_libraries(HoroAnimationRuntime PRIVATE HoroAnimationStateMachineInternal
    HoroAnimationBlendTreeMathInternal HoroAnimationGraphCommitInternal)
